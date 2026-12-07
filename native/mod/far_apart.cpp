// Round 41 (M7 G61): the players far apart. See far_apart.hpp; the pure part is far_rules.hpp, unit-tested in
// tests/far_rules_tests.cpp.
#include "far_apart.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "coop_session.hpp"
#include "enemy_sync.hpp"
#include "far_rules.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "player_sync.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"
#include "vehicle_share.hpp"

namespace st::farapart {
namespace {
namespace R = farrules;
namespace S = scenerules;

// DSGameState bits during which nothing is decided: Loading 22, Setup 26, AreaChanging 29, FastTravel 12.
constexpr std::uint64_t kGsBusy = (1ull << 22) | (1ull << 26) | S::kGsAreaChanging | S::kGsFastTravel;

int g_role = 0;
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false;
double g_radius = 250;
R::State g_st;
double g_next = 0;

// the last step's view (the status)
double g_dist = -1, g_pose_age = -1;
int g_host_area = -1, g_my_area = -1;
const char* g_why = "not run yet";
const char* g_why_logged = "";
unsigned g_far_lines = 0, g_other_lines = 0, g_back_lines = 0, g_quiet = 0, g_returns = 0;

// the check 5 s after a return
struct Check {
    bool due = false;
    double at = 0, back_ms = 0;
    unsigned mirrors0 = 0;
    std::size_t bound0 = 0;
    std::uint64_t replaced0 = 0;
    std::uint32_t regroups0 = 0;
} g_check;

unsigned MirrorCount() {
    std::uint32_t ids[64];
    std::uintptr_t actors[64], ents[64];
    return esync::FrozenCopies(ids, actors, ents, 64);
}

void HostName(char (&name)[64]) {
    if (!link::PeerName(name, sizeof(name), nullptr, nullptr) || !name[0]) std::snprintf(name, sizeof(name), "The host");
}

void Post(const char* text, const char* what) {
    const bool queued = nativeui::Post(text);
    Log("[far] guest: notice (%s): \"%s\"%s", what, text,
        queued ? " (queued for the info log)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}

void Step(double now, game::Entity* local) {
    R::In in;
    in.now = now;
    in.radius_m = g_radius;
    // the session itself (a reset only at its end); the guest's coop loads (story follow, the death reload) count as busy:
    // the decided zone and the 2 min repost window are kept across them
    in.session = coop::Active() && coop::SessionRole() == 2;
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    in.busy = !gs_ok || ((cur | req) & kGsBusy) != 0 || !coop::WorldReady(nullptr);
    in.partner_travel = scene::PartnerTravelling();
    double hp[3] = {};
    double rx = 0;
    bool riding = false;
    in.pose_ok = sync::PartnerNewestPose(hp, nullptr, &riding, &rx);
    in.pose_age_ms = in.pose_ok ? now - rx : 1e18;
    std::uint16_t my_area = S::kNoArea;
    const bool my_ok = game::ReadArea(&my_area);
    in.my_area = my_ok ? my_area : -1;
    in.my_open = my_ok && my_area != S::kNoArea && S::OpenArea(my_area);
    S::AreaMsg am;
    double since = 0;
    const bool area_ok = scene::HostArea(now, &am, &since);
    in.area_known = area_ok && my_ok;
    if (in.area_known) {
        in.host_area = am.area;
        in.area_settled = am.phase == S::kSecOpen && !am.section && am.pending == S::kNoArea && am.area != S::kNoArea && !(am.gs & S::kGsAreaChanging);
        in.host_open = S::OpenArea(am.area);
        in.area_pose = in.pose_ok && S::HostPoseInArea(rx, since);
    }
    game::WorldTransform me{};
    if (in.pose_ok && local && game::TryGetTransform(local, &me)) {
        const double dx = me.pos.x - hp[0], dy = me.pos.y - hp[1], dz = me.pos.z - hp[2];
        in.dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    g_dist = in.dist_m, g_pose_age = in.pose_ok ? in.pose_age_ms : -1, g_host_area = in.host_area, g_my_area = in.my_area;

    const R::Zone before = g_st.zone;
    const R::Out o = R::Step(g_st, in);
    g_why = o.why;
    if (!in.session && before != R::Zone::none) Log("[far] guest: the session or her world is gone: the far state starts afresh");
    if (!o.changed) {
        // an undecided reason, logged once per change of reason (the 1 Hz steps stay quiet)
        if (R::Classify(in, nullptr) == R::Zone::none && in.session && std::strcmp(o.why, g_why_logged) != 0) {
            Log("[far] guest: undecided (%s); the decided state stays %s", o.why, R::ZoneName(g_st.zone));
            g_why_logged = o.why;
        }
    } else {
        g_why_logged = "";
        char name[64];
        HostName(name);
        char text[200] = {};
        Log("[far] guest: %s -> %s: the host %.0f m from her (far beyond %.0f m, back within %.0f m), his area %d, hers %d, pose %.1f s old%s (%s)",
            R::ZoneName(o.from), R::ZoneName(o.to), in.dist_m, R::FarM(g_radius), R::BackM(g_radius), in.host_area, in.my_area, in.pose_age_ms / 1000.0,
            riding ? ", riding" : "", R::ActName(o.act));
        switch (o.act) {
            case R::Act::far_line:
                R::FarText(name, text, sizeof(text));
                Post(text, "far");
                ++g_far_lines;
                break;
            case R::Act::other_line:
                R::OtherText(name, in.host_area, text, sizeof(text));
                Post(text, "another region");
                ++g_other_lines;
                break;
            case R::Act::back_line:
                R::BackText(name, text, sizeof(text));
                Post(text, "back in range");
                ++g_back_lines;
                break;
            case R::Act::far_quiet:
            case R::Act::back_quiet: ++g_quiet; break;
            case R::Act::none: break;
        }
        if (o.returned) {
            ++g_returns;
            vshare::Regroup("the host is back in range");
            const vshare::BindView bv = vshare::GuestBinding();
            g_check = Check{};
            g_check.due = true;
            g_check.at = now + R::kCheckAfterMs;
            g_check.back_ms = now;
            g_check.mirrors0 = MirrorCount();
            g_check.bound0 = bv.bound;
            g_check.replaced0 = bv.replaced;
            g_check.regroups0 = bv.regroups;
            Log("[far] guest: back in range: enemy mirrors %u now; vehicles: %s (table %zu, bound %zu): the host's table asked for now",
                g_check.mirrors0, bv.on ? (bv.real ? "shared" : "shared, the host silent") : "not shared (vehicle_sync is not the real one here)", bv.table, bv.bound);
        }
    }
}

void CheckTick(double now) {
    if (!g_check.due || now < g_check.at) return;
    g_check.due = false;
    const vshare::BindView bv = vshare::GuestBinding();
    const bool table_new = bv.on && bv.table_ms >= g_check.back_ms;
    Log("[far] guest: %.0f s after back in range: enemy mirrors %u (%u at the return); vehicles: %s, table %zu, bound %zu (%zu at the return), "
        "re-placed %llu since, regroup asks %u, %s",
        (now - g_check.back_ms) / 1000.0, MirrorCount(), g_check.mirrors0, bv.on ? "shared" : "not shared", bv.table, bv.bound, g_check.bound0,
        static_cast<unsigned long long>(bv.replaced - g_check.replaced0), bv.regroups - g_check.regroups0,
        !bv.on ? "no table" : table_new ? "the host's table came after the return" : bv.pending ? "the host's table not yet here" : "no new table");
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.far_notice);
    g_on = g_gate == R::Gate::on;
    g_radius = cfg.enemy_mirror_radius;
    if (g_role == 0) return;
    if (g_role == 1) Log("[far] host: far notice %s", R::GateText(g_gate));
    else Log("[far] guest: far notice %s", R::GateText(g_gate));
    if (g_on)
        Log("[far] guest: far beyond %.0f m for %.0f s, another region for %.0f s, back within %.0f m for %.0f s; one info-log line each, the same "
            "not again within %.0f s",
            R::FarM(g_radius), R::kFarHoldMs / 1000.0, R::kOtherHoldMs / 1000.0, R::BackM(g_radius), R::kBackHoldMs / 1000.0, R::kRepostMs / 1000.0);
}

void Tick(double now_ms, game::Entity* local) noexcept {
    if (!g_on) return;
    CheckTick(now_ms);
    if (now_ms < g_next) return;
    g_next = now_ms + R::kStepMs;
    Step(now_ms, local);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (static_cast<int>(v[0]) != 0) return std::snprintf(msg, cap, "far_apart: 0 status (log)"), false;
    Log("[far] status (%s): %s; state %s (%s); the host %.0f m from her, his pose %.1f s old, his area %d, hers %d; far beyond %.0f m, back within %.0f m; "
        "lines: far %u, other region %u, back %u, quiet %u; returns %u",
        g_role == 2 ? "guest" : g_role == 1 ? "host" : "solo", R::GateText(g_gate), R::ZoneName(g_st.zone), g_why, g_dist, g_pose_age / 1000.0, g_host_area,
        g_my_area, R::FarM(g_radius), R::BackM(g_radius), g_far_lines, g_other_lines, g_back_lines, g_quiet, g_returns);
    return std::snprintf(msg, cap, "far notice %s: %s, the host %.0f m away", g_on ? "on" : "off", R::ZoneName(g_st.zone), g_dist), true;
}

}  // namespace st::farapart
