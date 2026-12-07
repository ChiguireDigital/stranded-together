// Round 47 (M13 G111, docs/coop-session.md "War-section gimmicks"): the war sections' gimmicks, the pure part. WW1 (area 500), WW2
// (510) and Vietnam (520) run their mission content in each world: each world spawns its own soldiers (mirrored since round 34), its
// own shell launchers (DSShellLauncherGameActor), airplanes (DSAirplaneGameActor), fixed guns (DSFixedGunGameActor) and their
// shells (DSShell, DSMortarShell, DSPoisonGasShell). Her world's launchers aim at her Sam and hurt her locally. war_gimmicks.cpp:
// a census of those actors (read only), the guest's launchers frozen (a byte-checked detour on the launcher's fire 0x142DF9460 that
// does not call the original while frozen: no shell is made, nothing else changes), and the host's shells replayed on her screen
// (throw_sync's THR1, Kind::war_shell: a collision-off prop along the streamed arc; the blast stays in his world). Unit-tested in
// tests/war_rules_tests.cpp. No game.
#pragma once
#include <cmath>
#include <cstdint>

namespace st::warrules {

// ---------------------------------------------------------------- the areas
inline constexpr bool WarArea(int area) noexcept { return area == 500 || area == 510 || area == 520; }
inline const char* WarName(int area) noexcept { return area == 500 ? "WW1" : area == 510 ? "WW2" : area == 520 ? "Vietnam" : "not a war section"; }

// ---------------------------------------------------------------- the guest's freeze of her launchers
// Frozen only on a host_save=1 guest (her sandbox), war_gimmicks=1, the fire detour installed, in a war section, and the host's
// fresh AREA names the same section (he runs the real gimmicks there and his shells are replayed). Once frozen, the freeze holds
// while she stays in that section (held: the host left first or his AREA went quiet; her follow takes her out a moment later, and
// her launchers must not wake up meanwhile: run 20261206-084211). Anything else: her launchers fire as the game wants (her own world,
// as before this round).
enum class Freeze : std::uint8_t { off_ini, not_guest, real_save, not_hooked, not_war, host_unknown, host_elsewhere, frozen, held };
struct FreezeIn {
    bool on = false;          // war_gimmicks=1
    int role = 0;             // 1 host, 2 guest
    bool host_save = false;   // a host-held save session (her sandbox)
    bool hooked = false;      // the fire detour is in
    int area = -1;            // this game's area (-1 unknown)
    bool host_known = false;  // the host's AREA is fresh
    int host_area = -1;       // and its settled area
    int frozen_area = -1;     // the section her launchers are frozen in now (-1 not frozen)
};
inline Freeze FreezeOf(const FreezeIn& in) noexcept {
    if (!in.on) return Freeze::off_ini;
    if (in.role != 2) return Freeze::not_guest;
    if (!in.host_save) return Freeze::real_save;
    if (!in.hooked) return Freeze::not_hooked;
    if (!WarArea(in.area)) return Freeze::not_war;
    if (in.host_known && in.host_area == in.area) return Freeze::frozen;
    if (in.frozen_area == in.area) return Freeze::held;
    if (!in.host_known) return Freeze::host_unknown;
    return Freeze::host_elsewhere;
}
inline bool Frozen(Freeze f) noexcept { return f == Freeze::frozen || f == Freeze::held; }
inline const char* FreezeText(Freeze f) noexcept {
    switch (f) {
        case Freeze::off_ini: return "off (war_gimmicks=0)";
        case Freeze::not_guest: return "not frozen (not a guest: this world's gimmicks are the real ones)";
        case Freeze::real_save: return "not frozen (a real-save guest: host_save=0)";
        case Freeze::not_hooked: return "not frozen (the launcher fire is not hooked: a byte check failed)";
        case Freeze::not_war: return "not frozen (not in a war section)";
        case Freeze::host_unknown: return "not frozen (the host's area is not known: no fresh AREA)";
        case Freeze::host_elsewhere: return "not frozen (the host is not in this section)";
        case Freeze::held: return "frozen (held until she leaves this section: the host left it or his area is not known)";
        default: return "frozen: her launchers make no shell; the host's shells are drawn here";
    }
}

// ---------------------------------------------------------------- the fire counters' log
// Each fire is counted; the log names the first kFireLogFirst and then every kFireLogEvery-th (a launcher burst is several shells).
inline constexpr unsigned kFireLogFirst = 6, kFireLogEvery = 10;
inline bool FireLogged(unsigned n) noexcept { return n >= 1 && (n <= kFireLogFirst || n % kFireLogEvery == 0); }

// ---------------------------------------------------------------- the census
// A shell launcher actor (DSShellLauncherGameActor, size 0x100; its update 0x142DFEC00): +0xB0 the reload timer, +0xB4 the shot
// timer, +0xB8 the shots left in the burst, +0xBC enabled (fires bursts on its own timer), +0xBD a burst under way, +0xC4 the target
// mode (0 the entity at +0xC8, an entity ref = entity + 0x20; 1 the point +0xE0), +0xF8 the scatter radius.
struct Launcher {
    std::uint32_t id = 0;
    bool have_pos = false;
    double pos[3] = {};
    double dist = -1;          // m from this Sam, -1 unknown
    bool enabled = false, burst = false;
    std::int32_t shots = 0;
    std::int32_t mode = -1;
    bool target_entity = false;  // mode 0 with an entity
    bool target_us = false;      // ... and that entity is this game's Sam
};
struct Census {
    unsigned launchers = 0, enabled = 0, bursting = 0, aimed_us = 0, airplanes = 0, fixed_guns = 0;
    bool operator==(const Census& o) const noexcept {
        return launchers == o.launchers && enabled == o.enabled && bursting == o.bursting && aimed_us == o.aimed_us && airplanes == o.airplanes &&
               fixed_guns == o.fixed_guns;
    }
    bool operator!=(const Census& o) const noexcept { return !(*this == o); }
};
inline void Count(Census& c, const Launcher& l) noexcept {
    ++c.launchers;
    c.enabled += l.enabled ? 1u : 0u;
    c.bursting += l.burst ? 1u : 0u;
    c.aimed_us += l.target_us ? 1u : 0u;
}
// The census line is logged at the first in a section and when the counts change, at most every kCensusLogMs (the walk runs every
// kCensusMs while in a war section).
inline constexpr double kCensusMs = 5000.0, kCensusLogMs = 20000.0;
inline bool CensusLogDue(bool first, bool changed, double since_log_ms) noexcept { return first || (changed && since_log_ms >= kCensusLogMs); }

// ---------------------------------------------------------------- the test burst (war_gimmicks 1)
// The nearest launcher within radius_m that can aim: mode 1 (its point), or mode 0 with a target entity (a launcher with no target
// would fire at the world's origin). Its shots left set to n and its burst flag on: the game's own update fires them (frozen on her
// side: held). -1: none.
inline int PickBurst(const Launcher* l, int n, double radius_m) noexcept {
    int best = -1;
    for (int i = 0; i < n; ++i) {
        const Launcher& x = l[i];
        if (!(x.dist >= 0) || x.dist > radius_m) continue;
        if (!(x.mode == 1 || (x.mode == 0 && x.target_entity))) continue;
        if (best < 0 || x.dist < l[best].dist) best = i;
    }
    return best;
}
inline constexpr int kBurstMax = 10;
inline int BurstShots(double v) noexcept {
    if (!(v >= 1)) return 3;
    return v > kBurstMax ? kBurstMax : static_cast<int>(v);
}
inline double BurstRadius(double v) noexcept { return v >= 10 && v <= 2000 ? v : 600.0; }

}  // namespace st::warrules
