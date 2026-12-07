// Round 41 (M7 G60): pings, native only. See ping_relay.hpp; the pure part is ping_rules.hpp, unit-tested in
// tests/ping_rules_tests.cpp.
#include "ping_relay.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "bt_sense.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_map.hpp"
#include "partner_map_rules.hpp"
#include "ping_rules.hpp"
#include "save_guard.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"

namespace st::ping {
namespace {
namespace R = pingrules;
namespace S = scenerules;

// DSGameState bits during which the pool is never touched (as partner_map): Loading 22, Setup 26, AreaChanging 29, FastTravel 12.
constexpr std::uint64_t kGsBusy = (1ull << 22) | (1ull << 26) | S::kGsAreaChanging | S::kGsFastTravel;

int g_role = 0;
bool g_host_save = false;
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false;
bool g_pool_off_logged = false;
double g_next = 0, g_now = 0;

// the sender
R::Detect g_det;
std::uint32_t g_seq = 0;
double g_last_send = -1e18;
unsigned g_sent = 0, g_unsent = 0, g_skipped_gap = 0, g_no_peer = 0;
const char* g_det_why = "not run yet";

// the receiver
R::Show g_show;
std::uint32_t g_gen = 0;
bool g_gen_set = false;
unsigned g_rx = 0, g_rx_bad = 0, g_placed = 0, g_removed = 0, g_dropped = 0, g_gone = 0, g_fails = 0, g_no_letter = 0;
const char* g_show_why = "none";
const char* g_show_why_logged = "";
double g_last_rx_ms = -1;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
const char* PartnerRole() { return g_role == 1 ? "guest" : "host"; }

void PartnerName(char (&name)[64]) {
    std::uint32_t gen = 0;
    if (!link::PeerName(name, sizeof(name), &gen, nullptr) || !name[0]) std::snprintf(name, sizeof(name), g_role == 1 ? "Your partner" : "The host");
}

void Notice(const char* text) {
    const bool queued = nativeui::Post(text);
    Log("[ping] %s: notice: \"%s\"%s", RoleName(), text,
        queued ? " (queued for the info log)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}

bool LocalPos(game::Entity* local, double (&p)[3]) {
    game::WorldTransform me{};
    if (!local || !game::TryGetTransform(local, &me)) return false;
    p[0] = me.pos.x, p[1] = me.pos.y, p[2] = me.pos.z;
    return true;
}

// ---------------------------------------------------------------- sending
bool SendMsg(R::PingMsg& m, double now, const char* what) {
    if (!scene::PeerTakesPing()) {
        ++g_no_peer;
        Log("[ping] %s: %s NOT sent: the partner does not take PNG1 (kCapPing; an older build, its ping_relay=0 or no link)", RoleName(), what);
        return false;
    }
    m.seq = ++g_seq;
    std::uint8_t b[R::kSize];
    const std::size_t n = R::Encode(m, b, sizeof(b));
    if (!n || !link::SendCombat(b, n)) {
        ++g_unsent;
        Log("[ping] %s: %s NOT sent (%s)", RoleName(), what, n ? "the link's channel 6 refused it" : "it does not encode");
        return false;
    }
    ++g_sent;
    g_last_send = now;
    return true;
}

// ---------------------------------------------------------------- receiving
void OnPing(const R::PingMsg& m, double now, game::Entity* local) {
    ++g_rx;
    g_last_rx_ms = now;
    double me[3] = {};
    const bool me_ok = LocalPos(local, me);
    std::uint16_t my_area = S::kNoArea;
    const bool area_ok = game::ReadArea(&my_area);
    const bool other_map = area_ok && m.area != my_area;
    const double dist = me_ok ? R::FlatDistM(me[0], me[1], m.pos[0], m.pos[1]) : -1;
    const char* dir = me_ok ? R::Compass8(me[0], me[1], m.pos[0], m.pos[1]) : "?";
    char slot[4];
    devrules::MarkerName(m.letter, m.number, slot);
    Log("[ping] %s: rx #%u from the %s (seq %u): %s%s at (%.1f, %.1f, %.1f)%s, area %u (here %u), %.0f m %s of Sam", RoleName(), g_rx, PartnerRole(),
        m.seq, m.kind == R::kKindTest ? "a test ping" : "a new map marker ", m.kind == R::kKindTest ? "" : slot, m.pos[0], m.pos[1], m.pos[2],
        m.flags & R::kFlagGround ? " on the ground" : "", m.area, my_area, dist, dir);
    if (g_gate == R::Gate::marker) {
        if (g_show.pending) Log("[ping] guest: the ping before it (seq %u) was never shown: replaced", g_show.msg.seq);
        g_show.pending = true;
        g_show.msg = m;
        g_show.rx_ms = now;
        g_next = 0;  // the next tick shows it
        if (other_map) {
            char name[64], text[160];
            PartnerName(name);
            R::PingText(name, -1, nullptr, -1, true, text, sizeof(text));
            Notice(text);
        }
        return;
    }
    char name[64], text[160];
    PartnerName(name);
    R::PingText(name, dist, dir, -1, other_map, text, sizeof(text));
    if (g_role == 1) Log("[ping] host: no marker on the host's map (his real save would keep it): the info log only");
    Notice(text);
}

// ---------------------------------------------------------------- the step
// true: it added or removed a marker (the pool changed)
bool ShowStep(double now, bool touch, const devrules::Marker* mk, int n, bool (&used)[5], game::Entity* local) {
    R::ShowIn in;
    in.now = now;
    in.touch = touch;
    in.session = coop::Active() && coop::SessionRole() == 2 && coop::WorldReady(nullptr);
    in.saving = saveguard::ReadsOk() && saveguard::Busy();
    std::uint16_t my_area = S::kNoArea;
    in.same_map = game::ReadArea(&my_area) && my_area == g_show.msg.area;
    const devrules::Marker* ours = nullptr;
    for (int i = 0; touch && i < n; ++i) {
        if (!ours && R::IsOurs(g_show, mk[i].letter, mk[i].number, mk[i].id, mk[i].pos[0], mk[i].pos[1])) {
            if (mk[i].id != g_show.id && g_show.active)
                Log("[ping] guest: the ping marker found again in route %c (id %llu, the same spot): a reload brought it back", 'A' + mk[i].letter,
                    static_cast<unsigned long long>(mk[i].id));
            ours = &mk[i];
            g_show.id = mk[i].id;
            if (!g_show.active) g_show.active = true, g_show.placed_ms = -1e18;  // a leftover of ours after a reload: removed below
            continue;
        }
        if (mk[i].letter >= 0 && mk[i].letter < 5) used[mk[i].letter] = true;
    }
    in.have = ours != nullptr;
    const R::ShowOut o = R::ShowDecide(g_show, in);
    g_show_why = o.why;
    char nm[4];
    bool acted = false;
    switch (o.act) {
        case R::ShowAct::add: {
            int pm_letter = -1;
            pmap::OurMarker(&pm_letter, nullptr);
            if (pm_letter >= 0 && pm_letter < 5) used[pm_letter] = true;  // never the partner marker's route
            const int letter = g_show.active ? g_show.letter : pmaprules::PickLetter(used);
            if (letter < 0) {
                ++g_no_letter;
                Log("[ping] guest: ping seq %u NOT shown: all five routes (A..E) hold markers", g_show.msg.seq);
                R::Dropped(g_show);
                break;
            }
            const R::PingMsg m = g_show.msg;
            acted = true;
            if (!dev::MapMarkerAdd(m.pos[0], m.pos[1], m.pos[2], letter, 0)) {
                ++g_fails;
                Log("[ping] guest: the ping marker add in route %c FAILED (the game's add is off or faulted)", 'A' + letter);
                R::Dropped(g_show);
                break;
            }
            // the marker the add put there (its id, where the pool says it is)
            devrules::Marker after[dev::kMapMarkerSlots];
            const int na = dev::MapMarkersRead(after);
            std::uint64_t id = 0;
            double at[3] = {m.pos[0], m.pos[1], m.pos[2]};
            for (int i = 0; i < na; ++i)
                if (after[i].letter == letter && after[i].number == 0) {
                    id = after[i].id;
                    at[0] = after[i].pos[0], at[1] = after[i].pos[1], at[2] = after[i].pos[2];
                }
            const double waited = (now - g_show.rx_ms) / 1000.0;
            R::Placed(g_show, letter, id, now);
            ++g_placed;
            devrules::MarkerName(letter, 0, nm);
            double me[3] = {};
            const bool me_ok = LocalPos(local, me);
            const double dist = me_ok ? R::FlatDistM(me[0], me[1], m.pos[0], m.pos[1]) : -1;
            const char* dir = me_ok ? R::Compass8(me[0], me[1], m.pos[0], m.pos[1]) : "?";
            Log("[ping] guest: ping marker %s (id %llu) placed at (%.1f, %.1f, %.1f), %.2f m from the ping's spot (%.1f, %.1f), %.1f s after it came, "
                "%.0f m %s of her (%s); removed in 15 s", nm, static_cast<unsigned long long>(id), at[0], at[1], at[2],
                R::FlatDistM(at[0], at[1], m.pos[0], m.pos[1]), m.pos[0], m.pos[1], waited, dist, dir, o.why);
            char name[64], text[160];
            PartnerName(name);
            R::PingText(name, dist, dir, letter, false, text, sizeof(text));
            Notice(text);
            break;
        }
        case R::ShowAct::remove: {
            devrules::MarkerName(g_show.letter, 0, nm);
            const int slot = ours ? ours->slot : g_show.letter * 10;
            acted = true;
            if (!dev::MapMarkerRemove(slot)) {
                ++g_fails;
                Log("[ping] guest: the ping marker %s remove FAILED (the game's remove is off or faulted)", nm);
                break;
            }
            ++g_removed;
            Log("[ping] guest: ping marker %s removed: %s (%.1f s after it was placed)", nm, o.why,
                g_show.placed_ms > -1e17 ? (now - g_show.placed_ms) / 1000.0 : -1.0);
            R::Removed(g_show);
            break;
        }
        case R::ShowAct::gone:
            ++g_gone;
            devrules::MarkerName(g_show.letter, 0, nm);
            Log("[ping] guest: ping marker %s: %s, %.1f s after it was placed", nm, o.why, (now - g_show.placed_ms) / 1000.0);
            R::Removed(g_show);
            break;
        case R::ShowAct::drop:
            ++g_dropped;
            Log("[ping] guest: ping seq %u dropped: %s", g_show.msg.seq, o.why);
            R::Dropped(g_show);
            break;
        default:
            if (std::strcmp(o.why, g_show_why_logged) != 0 && g_show.pending) Log("[ping] guest: ping seq %u: %s", g_show.msg.seq, o.why);
            break;
    }
    g_show_why_logged = o.why;
    return acted;
}

void Step(double now, game::Entity* local) {
    const dev::MapPool pool = dev::MapMarkerPool();
    const bool need_write = g_gate == R::Gate::marker;
    if (!pool.read || (need_write && (!pool.add || !pool.remove))) {
        if (!g_pool_off_logged) {
            g_pool_off_logged = true;
            Log("[ping] %s: the map markers' byte checks failed (%s): %s", RoleName(), pool.off && pool.off[0] ? pool.off : "?",
                pool.read ? "no ping marker shown here (pings are still sent)" : "pings neither sent nor shown as markers");
        }
        if (!pool.read) return;
    }
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    double me[3] = {};
    const bool me_ok = LocalPos(local, me);
    bool touch = gs_ok && !((cur | req) & kGsBusy) && me_ok;
    devrules::Marker m[dev::kMapMarkerSlots];
    const int n = touch ? dev::MapMarkersRead(m) : -1;
    if (n < 0) touch = false;
    std::uint16_t area = S::kNoArea;
    game::ReadArea(&area);

    // the receiver first (its add must not look like a marker of this player's)
    bool used[5] = {};
    const bool acted = need_write && pool.add && pool.remove && ShowStep(now, touch, m, n, used, local);
    const int n2 = touch && acted ? dev::MapMarkersRead(m) : n;  // after an add / remove: the pool as it is now

    // the sender: a new marker of this player's (never the partner marker's slot nor the ping marker's)
    std::uint64_t exclude = 0;
    int pm_letter = -1;
    // only while the partner marker is in the pool: its route letter outlives a removal, and a marker of hers in that slot is a ping
    if (pmap::OurMarker(&pm_letter, nullptr) && pm_letter >= 0 && pm_letter < 5) exclude |= 1ull << (pm_letter * 10);
    if (g_show.active && g_show.letter >= 0 && g_show.letter < 5) exclude |= 1ull << (g_show.letter * 10);
    int bs_letter = -1;  // round 46 (M12 G104): bt_sense's host-only marker is never this player's ping
    if (bt::sense::OurMarker(&bs_letter) && bs_letter >= 0 && bs_letter < 5) exclude |= 1ull << (bs_letter * 10);
    R::Seen seen[dev::kMapMarkerSlots];
    const int ns = touch && n2 >= 0 ? n2 : -1;
    for (int i = 0; i < ns; ++i) seen[i].slot = m[i].slot, seen[i].id = m[i].id;
    const int k = R::DetectStep(g_det, touch && n2 >= 0, coop::LocalWorldSerial(), area, seen, ns, exclude, &g_det_why);
    if (k < 0) return;
    const devrules::Marker& mk = m[k];
    char nm[4];
    devrules::MarkerName(mk.letter, mk.number, nm);
    const double dist = R::FlatDistM(me[0], me[1], mk.pos[0], mk.pos[1]);
    const char* dir = R::Compass8(me[0], me[1], mk.pos[0], mk.pos[1]);
    if (!R::SendAllowed(g_last_send, now)) {
        ++g_skipped_gap;
        Log("[ping] %s: new map marker %s (id %llu) at (%.1f, %.1f, %.1f) not sent: the last ping went %.1f s ago (one per 2 s)", RoleName(), nm,
            static_cast<unsigned long long>(mk.id), mk.pos[0], mk.pos[1], mk.pos[2], (now - g_last_send) / 1000.0);
        return;
    }
    R::PingMsg p;
    p.kind = R::kKindMarker;
    p.letter = static_cast<std::uint8_t>(mk.letter), p.number = static_cast<std::uint8_t>(mk.number);
    p.flags = mk.snapped ? R::kFlagGround : 0;
    p.pos[0] = static_cast<float>(mk.pos[0]), p.pos[1] = static_cast<float>(mk.pos[1]), p.pos[2] = static_cast<float>(mk.pos[2]);
    p.area = area;
    p.id = static_cast<std::uint32_t>(mk.id);
    if (!SendMsg(p, now, "a new map marker")) return;
    Log("[ping] %s: sent #%u (seq %u): this player's new map marker %s (id %llu) at (%.1f, %.1f, %.1f)%s, %.0f m %s of Sam, area %u", RoleName(), g_sent,
        p.seq, nm, static_cast<unsigned long long>(mk.id), mk.pos[0], mk.pos[1], mk.pos[2], mk.snapped ? " on the ground" : "", dist, dir, area);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_host_save = cfg.host_save;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.ping_relay);
    g_on = g_gate == R::Gate::marker || g_gate == R::Gate::notice;
    if (g_role == 0) return;
    Log("[ping] %s: pings %s; this player's own new map markers are sent to the partner", RoleName(), R::GateText(g_gate));
}

bool Takes() noexcept { return g_on; }

void Tick(double now_ms, game::Entity* local) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    std::uint8_t b[link::kPingMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopPing(b, sizeof(b), n, gen)) {
        if (!g_gen_set || gen != g_gen) g_gen = gen, g_gen_set = true;
        R::PingMsg m;
        if (!R::Decode(b, n, m)) {
            ++g_rx_bad;
            Log("[ping] %s: rx: a bad PNG1 (%zu B) dropped", RoleName(), n);
            continue;
        }
        OnPing(m, now_ms, local);
    }
    if (now_ms < g_next) return;
    g_next = now_ms + R::kStepMs;
    Step(now_ms, local);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 1) {
        if (!g_on) return std::snprintf(msg, cap, "ping: %s", R::GateText(g_gate)), false;
        game::Entity* local = nullptr;
        double me[3] = {};
        if (!game::TryGetLocalPlayer(&local) || !LocalPos(local, me)) return std::snprintf(msg, cap, "ping 1: Sam is not there"), false;
        std::uint16_t area = S::kNoArea;
        game::ReadArea(&area);
        R::PingMsg p;
        p.kind = R::kKindTest;
        p.pos[0] = static_cast<float>(me[0] + v[1]), p.pos[1] = static_cast<float>(me[1] + v[2]), p.pos[2] = static_cast<float>(me[2]);
        p.area = area;
        if (!SendMsg(p, g_now, "a test ping")) return std::snprintf(msg, cap, "test ping not sent (logged)"), false;
        Log("[ping] %s: sent #%u (seq %u): a test ping at (%.1f, %.1f, %.1f), %.0f m east %.0f m north of Sam, area %u (no marker here)", RoleName(),
            g_sent, p.seq, p.pos[0], p.pos[1], p.pos[2], v[1], v[2], area);
        return std::snprintf(msg, cap, "test ping #%u sent", g_sent), true;
    }
    if (op != 0) return std::snprintf(msg, cap, "ping: 0 status (log), 1 <m east> <m north> a test ping to the partner"), false;
    char nm[4];
    devrules::MarkerName(g_show.letter, 0, nm);
    Log("[ping] status (%s): %s; partner takes PNG1: %s; sender: %u sent, %u not sent, %u held by the 2 s gap, %u without a partner, last step: %s; "
        "receiver: %u rx, %u bad, %u placed, %u removed, %u gone, %u dropped, %u fail(s), %u without a free route; ping marker %s id %llu at "
        "(%.1f, %.1f, %.1f) placed %.1f s ago; %s",
        RoleName(), R::GateText(g_gate), scene::PeerTakesPing() ? "yes" : "no", g_sent, g_unsent, g_skipped_gap, g_no_peer, g_det_why, g_rx, g_rx_bad,
        g_placed, g_removed, g_gone, g_dropped, g_fails, g_no_letter, g_show.active ? nm : "none", static_cast<unsigned long long>(g_show.id),
        g_show.pos[0], g_show.pos[1], g_show.pos[2], g_show.active ? (g_now - g_show.placed_ms) / 1000.0 : -1.0, g_show_why);
    const dev::MapPool pool = dev::MapMarkerPool();
    devrules::Marker m[dev::kMapMarkerSlots];
    const int n = pool.read ? dev::MapMarkersRead(m) : -1;
    int pings = 0;
    for (int i = 0; i < n; ++i) {
        char name[4];
        devrules::MarkerName(m[i].letter, m[i].number, name);
        const bool mine = g_show.active && m[i].letter == g_show.letter && m[i].number == 0 && m[i].id == g_show.id;
        pings += mine ? 1 : 0;
        Log("[ping] pool %s: id %llu at (%.1f, %.1f, %.1f)%s", name, static_cast<unsigned long long>(m[i].id), m[i].pos[0], m[i].pos[1], m[i].pos[2],
            mine ? " (the ping marker)" : "");
    }
    Log("[ping] pool: %d user marker(s), %d of them the ping marker", n < 0 ? 0 : n, pings);
    return std::snprintf(msg, cap, "pings: %u sent, %u received, %u shown; %d map marker(s)", g_sent, g_rx, g_placed, n < 0 ? 0 : n), true;
}

}  // namespace st::ping
