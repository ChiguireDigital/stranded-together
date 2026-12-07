// Round 41 (M7 G59): the partner on the guest's map. See partner_map.hpp; the pure part is partner_map_rules.hpp, unit-tested
// in tests/partner_map_rules_tests.cpp.
#include "partner_map.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_map_rules.hpp"
#include "player_sync.hpp"
#include "save_guard.hpp"
#include "scene_sync.hpp"

namespace st::pmap {
namespace {
namespace R = pmaprules;
namespace S = scenerules;

// DSGameState bits during which the pool is never touched: Loading 22, Setup 26, AreaChanging 29, FastTravel 12.
constexpr std::uint64_t kGsBusy = (1ull << 22) | (1ull << 26) | S::kGsAreaChanging | S::kGsFastTravel;
constexpr double kMoveLogMs = 10000.0;  // a move line at most this often (with the count since the last one)

int g_role = 0;
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false;       // a host_save=1 guest with partner_map_marker=1, the pool's byte checks not failed
bool g_user_off = false;  // the debug action's 'off for now'
R::State g_st;
double g_next = 0, g_now = 0;

// our marker (route g_letter, number 0)
int g_letter = -1;
std::uint64_t g_id = 0;
double g_placed[3] = {};
double g_placed_ms = -1e18;
bool g_have = false;           // the last step found it in the pool
bool g_prev_touch = false;     // the last step could touch the pool
std::uint32_t g_prev_serial = 0;
bool g_removed_by_us = false;  // the last step removed it (no vanish then)

// the last step's view (the status)
double g_host[3] = {};
double g_host_age = -1, g_dist = -1;
bool g_same_map = false;
const char* g_why = "not run yet";
const char* g_why_logged = "";
unsigned g_adds = 0, g_moves = 0, g_removes = 0, g_fails = 0, g_reached = 0, g_user_removed = 0, g_adopted = 0, g_no_letter = 0;
unsigned g_moves_since_log = 0;
double g_move_log_ms = -1e18;
std::uint32_t g_posted_gen = 0;
bool g_posted = false;

void Name(int letter, char (&out)[4]) { devrules::MarkerName(letter, 0, out); }

// Ours in the pool (route g_letter, number 0, our id; or, after a reload, the same spot: taken back). used[] the letters any
// other marker is in.
bool FindOurs(const devrules::Marker* m, int n, bool (&used)[5], const devrules::Marker** ours) {
    *ours = nullptr;
    for (int i = 0; i < n; ++i) {
        const devrules::Marker& k = m[i];
        const bool mine = g_letter >= 0 && k.letter == g_letter && k.number == 0 &&
                          (k.id == g_id || R::SameSpot(k.pos[0], k.pos[1], g_placed[0], g_placed[1]));
        if (mine && !*ours) {
            if (k.id != g_id) {
                ++g_adopted;
                Log("[pmap] guest: the partner marker found again in route %c (id %llu, the same spot as id %llu): a reload brought it back; "
                    "it is ours (no second one)", 'A' + g_letter, static_cast<unsigned long long>(k.id), static_cast<unsigned long long>(g_id));
                g_id = k.id;
            }
            *ours = &k;
            continue;
        }
        if (k.letter >= 0 && k.letter < 5) used[k.letter] = true;
    }
    return *ours != nullptr;
}

void PostOnce(int letter) {
    char name[64] = {};
    std::uint32_t gen = 0;
    if (!link::PeerName(name, sizeof(name), &gen, nullptr) || !name[0]) std::snprintf(name, sizeof(name), "The host");
    if (g_posted && gen == g_posted_gen) return;
    g_posted = true, g_posted_gen = gen;
    char text[128];
    R::MarkedText(name, letter, text, sizeof(text));
    const bool queued = nativeui::Post(text);
    Log("[pmap] guest: notice: \"%s\"%s", text, queued ? " (queued for the info log)" : nativeui::Enabled() ? " (not queued: the queue is full)"
                                                                                                    : " (log only: the native notices are off)");
}

// The id of the marker now in (letter, 0), after our add (0 when not found).
std::uint64_t IdAt(int letter) {
    devrules::Marker m[dev::kMapMarkerSlots];
    const int n = dev::MapMarkersRead(m);
    for (int i = 0; i < n; ++i)
        if (m[i].letter == letter && m[i].number == 0) return m[i].id;
    return 0;
}

bool Place(int letter, const double (&hp)[3], double now) {
    if (!dev::MapMarkerAdd(hp[0], hp[1], hp[2], letter, 0)) {
        ++g_fails;
        return false;
    }
    g_letter = letter;
    g_id = IdAt(letter);
    g_placed[0] = hp[0], g_placed[1] = hp[1], g_placed[2] = hp[2];
    g_placed_ms = now;
    return true;
}

void Step(double now, game::Entity* local) {
    const dev::MapPool pool = dev::MapMarkerPool();
    if (!pool.read || !pool.add || !pool.remove) {
        g_on = false;
        Log("[pmap] guest: partner marker OFF: the map markers' byte checks failed (%s): no marker on her map", pool.off && pool.off[0] ? pool.off : "?");
        return;
    }
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    game::WorldTransform me{};
    const bool me_ok = local && game::TryGetTransform(local, &me);
    R::In in;
    in.now = now;
    in.touch = gs_ok && !((cur | req) & kGsBusy) && me_ok;
    const std::uint32_t serial = coop::LocalWorldSerial();
    devrules::Marker m[dev::kMapMarkerSlots];
    const int n = in.touch ? dev::MapMarkersRead(m) : -1;
    if (n < 0) in.touch = false;
    bool used[5] = {};
    const devrules::Marker* ours = nullptr;
    const bool have = in.touch && FindOurs(m, n, used, &ours);

    double hp[3] = {};
    double rx = 0;
    bool riding = false;
    in.pose_ok = sync::PartnerNewestPose(hp, nullptr, &riding, &rx);
    in.pose_age_ms = in.pose_ok ? now - rx : 1e18;
    S::AreaMsg am;
    double since = 0;
    std::uint16_t my_area = S::kNoArea;
    const bool area_ok = scene::HostArea(now, &am, &since);
    const bool my_ok = game::ReadArea(&my_area);
    in.same_map = area_ok && my_ok && am.phase == S::kSecOpen && !am.section && am.pending == S::kNoArea && am.area == my_area && S::OpenArea(my_area) &&
                  in.pose_ok && S::HostPoseInArea(rx, since);
    in.session = coop::Active() && coop::SessionRole() == 2 && coop::WorldReady(nullptr);
    in.saving = saveguard::ReadsOk() && saveguard::Busy();
    in.paused_by_user = g_user_off;
    in.dist_m = in.pose_ok && me_ok ? R::FlatDistM(me.pos.x, me.pos.y, hp[0], hp[1]) : -1;
    in.have = have;
    in.moved_m = have ? R::FlatDistM(ours->pos[0], ours->pos[1], hp[0], hp[1]) : 0;
    in.since_place_ms = now - g_placed_ms;
    g_host[0] = hp[0], g_host[1] = hp[1], g_host[2] = hp[2];
    g_host_age = in.pose_ok ? in.pose_age_ms : -1;
    g_dist = in.dist_m;
    g_same_map = in.same_map;

    // vanished between two played steps of the same world, not by us: reached (the game's own removal) or removed on her map
    if (in.touch && g_prev_touch && g_have && !have && !g_removed_by_us && serial == g_prev_serial) {
        char nm[4];
        Name(g_letter, nm);
        if (R::NoteVanished(g_st, in.dist_m, now)) {
            ++g_reached;
            Log("[pmap] guest: the partner marker %s is gone %.0f m from the host (the game's own 'reached' removal): hidden below %.0f m, "
                "shown again from %.0f m", nm, in.dist_m, g_st.reach_m, R::ShowM(g_st));
        } else {
            ++g_user_removed;
            Log("[pmap] guest: the partner marker %s is gone %.0f m from the host (removed on her map)%s", nm, in.dist_m,
                now < g_st.paused_until ? ": not placed again for 120 s" : ": placed again");
        }
    }
    g_removed_by_us = false;

    const R::Out o = R::Decide(g_st, in);
    g_why = o.why;
    char nm[4];
    switch (o.act) {
        case R::Act::add: {
            const int letter = R::PickLetter(used);
            if (letter < 0) {
                if (g_no_letter++ == 0 || std::strcmp(g_why_logged, "no free route") != 0)
                    Log("[pmap] guest: no partner marker: all five routes (A..E) hold her own markers");
                g_why_logged = "no free route";
                g_why = "all five routes hold her own markers";
                break;
            }
            if (!Place(letter, hp, now)) {
                Log("[pmap] guest: the partner marker add in route %c FAILED (the game's add is off or faulted)", 'A' + letter);
                break;
            }
            ++g_adds;
            Name(letter, nm);
            Log("[pmap] guest: partner marker %s (id %llu) placed at the host (%.1f, %.1f, %.1f)%s, %.0f m from her, his pose %.1f s old (%s)", nm,
                static_cast<unsigned long long>(g_id), hp[0], hp[1], hp[2], riding ? " in his vehicle" : "", in.dist_m, in.pose_age_ms / 1000.0, o.why);
            g_why_logged = o.why;
            g_moves_since_log = 0;
            PostOnce(letter);
            break;
        }
        case R::Act::move: {
            const double moved = in.moved_m;
            if (!Place(g_letter, hp, now)) {
                Log("[pmap] guest: the partner marker move FAILED (the game's add is off or faulted)");
                break;
            }
            ++g_moves;
            ++g_moves_since_log;
            if (now - g_move_log_ms >= kMoveLogMs) {
                Name(g_letter, nm);
                Log("[pmap] guest: partner marker %s moved %.1f m to the host (%.1f, %.1f, %.1f), %.0f m from her (%u move(s) since the last line)", nm, moved,
                    hp[0], hp[1], hp[2], in.dist_m, g_moves_since_log);
                g_move_log_ms = now;
                g_moves_since_log = 0;
            }
            break;
        }
        case R::Act::remove: {
            Name(g_letter, nm);
            const int slot = ours ? ours->slot : g_letter * 10;
            if (!dev::MapMarkerRemove(slot)) {
                ++g_fails;
                Log("[pmap] guest: the partner marker %s remove FAILED (the game's remove is off or faulted)", nm);
                break;
            }
            ++g_removes;
            g_removed_by_us = true;
            Log("[pmap] guest: partner marker %s removed: %s (the host %.0f m from her)", nm, o.why, in.dist_m);
            g_why_logged = o.why;
            break;
        }
        default:
            if (std::strcmp(o.why, g_why_logged) != 0 && std::strcmp(o.why, "in place") != 0) {
                Log("[pmap] guest: no partner marker: %s", o.why);
                g_why_logged = o.why;
            }
            break;
    }
    g_have = o.act == R::Act::add || o.act == R::Act::move ? true : o.act == R::Act::remove ? false : have;
    if (o.act == R::Act::add && g_id == 0) g_have = false;  // the add did not show up in the pool
    g_prev_touch = in.touch;
    g_prev_serial = serial;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.partner_map_marker);
    g_on = g_gate == R::Gate::on;
    if (g_role == 0) return;
    if (g_role == 1) Log("[pmap] host: partner marker %s", R::GateText(g_gate));
    else Log("[pmap] guest: partner marker %s%s", R::GateText(g_gate),
             g_on ? ": one of the game's own user markers on the host, in a route of its own, moved about once a second" : "");
}

void Tick(double now_ms, game::Entity* local) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    if (now_ms < g_next) return;
    g_next = now_ms + R::kStepMs;
    Step(now_ms, local);
}

bool OurMarker(int* letter, std::uint64_t* id) noexcept {
    if (letter) *letter = g_on ? g_letter : -1;
    if (id) *id = g_id;
    return g_on && g_have;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 1) {
        if (g_role != 2 || g_gate != R::Gate::on) return std::snprintf(msg, cap, "partner_map 1: %s", R::GateText(g_gate)), false;
        g_user_off = v[1] == 0;
        g_next = 0;  // the next tick decides
        Log("[pmap] guest: partner marker switched %s for now (debug action)", g_user_off ? "off" : "on");
        return std::snprintf(msg, cap, "partner marker %s", g_user_off ? "off for now" : "on"), true;
    }
    if (op != 0) return std::snprintf(msg, cap, "partner_map: 0 status (log), 1 <0|1> off / on for now (guest)"), false;
    char nm[4];
    Name(g_letter, nm);
    Log("[pmap] status (%s): %s; %s; marker %s id %llu at (%.1f, %.1f, %.1f) %.1f m from the host's pose (%.1f, %.1f, %.1f) (pose %.1f s old, "
        "on her map %s, %.0f m from her); placed %.1f s ago; %u add(s), %u move(s), %u remove(s), %u fail(s), %u reached, %u removed on her map, "
        "%u taken back; hidden below %.0f m, shown from %.0f m",
        g_role == 2 ? "guest" : g_role == 1 ? "host" : "solo", R::GateText(g_gate), g_why, g_have ? nm : "none", static_cast<unsigned long long>(g_id),
        g_placed[0], g_placed[1], g_placed[2], g_have ? R::FlatDistM(g_placed[0], g_placed[1], g_host[0], g_host[1]) : -1.0, g_host[0], g_host[1],
        g_host[2], g_host_age / 1000.0, g_same_map ? "yes" : "no", g_dist, g_have ? (g_now - g_placed_ms) / 1000.0 : -1.0, g_adds, g_moves, g_removes,
        g_fails, g_reached, g_user_removed, g_adopted, g_st.reach_m, R::ShowM(g_st));
    const dev::MapPool pool = dev::MapMarkerPool();
    devrules::Marker m[dev::kMapMarkerSlots];
    const int n = pool.read ? dev::MapMarkersRead(m) : -1;
    int partner = 0;
    for (int i = 0; i < n; ++i) {
        char name[4];
        devrules::MarkerName(m[i].letter, m[i].number, name);
        const bool mine = g_have && m[i].letter == g_letter && m[i].number == 0 && m[i].id == g_id;
        partner += mine ? 1 : 0;
        Log("[pmap] pool %s: id %llu at (%.1f, %.1f, %.1f)%s", name, static_cast<unsigned long long>(m[i].id), m[i].pos[0], m[i].pos[1], m[i].pos[2],
            mine ? " (the partner marker)" : "");
    }
    Log("[pmap] pool: %d user marker(s), %d of them the partner marker", n < 0 ? 0 : n, partner);
    if (!g_have) return std::snprintf(msg, cap, "partner marker: none (%s); %d map marker(s)", g_why, n < 0 ? 0 : n), true;
    return std::snprintf(msg, cap, "partner marker %s: %.1f m from the host's pose, %.0f m from her; %d map marker(s)", nm,
                         R::FlatDistM(g_placed[0], g_placed[1], g_host[0], g_host[1]), g_dist, n < 0 ? 0 : n),
           true;
}

}  // namespace st::pmap
