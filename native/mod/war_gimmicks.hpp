// Round 47 (M13 G111, docs/coop-session.md "War-section gimmicks"): the war sections' gimmicks for two games. The pure part is
// war_rules.hpp, unit-tested in tests/war_rules_tests.cpp.
//
// WW1 (area 500), WW2 (510) and Vietnam (520) run the mission content in each world: each spawns its own shell launchers
// (DSShellLauncherGameActor), airplanes (DSAirplaneGameActor) and fixed guns (DSFixedGunGameActor), and her world's launchers aim at
// her Sam and hurt her locally. This module:
//  * the census (both games, read only): the registry walked (enemy::CensusRegistry, ReadProcessMemory only) for those three classes
//    every 5 s while in a war section; one "[war] census ..." line at the first and when the counts change (launchers enabled /
//    bursting / aimed at this Sam, airplanes, fixed guns);
//  * the launcher's fire (both games): one byte-checked MinHook detour on its fire 0x142DF9460 (the launcher update 0x142DFEC00 calls
//    it at 0x142DFEE8B: it makes the DSShell, aims it and adds it to the world). The host's fires run as always and are counted;
//    while it runs, FiringLauncher() names the launcher (throw_sync attributes the shell's init to it). On a host_save=1 guest in the
//    same war section as the host (warrules::FreezeOf) the detour does NOT call the original: her launcher makes no shell (its
//    counters still step in its update: nothing else changes), so her launchers fire 0 times; counted and logged as held;
//  * the host's shells drawn on her screen: throw_sync's second detour on DSShell's MsgEntityInit (Kind::war_shell, THR1 to a guest
//    whose scene CAPS say kCap2WarShells); a collision-off prop along the streamed arc; the blast and its damage stay in his world.
// Her airplanes' bombs and the fixed guns are counted, not frozen (no separate lever was reversed: open). No icon, banner or
// marker (the user's native-UI rule): log lines only. Neither save changes. session.ini war_gimmicks (default 1).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"

namespace st::war {

// Bootstrap thread (dllmain, after MH_Initialize): the role and the switch; with war_gimmicks=1 in a co-op role the byte checks and
// the fire detour. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: war_gimmicks=1 in a co-op role.
bool Takes() noexcept;
// Any thread: this game takes the host's war shells (war_gimmicks=1 and throw_sync=1: THR1 Kind::war_shell is drawn here); scene_sync's
// CAPS says kCap2WarShells only then.
bool TakesShells() noexcept;
// Any thread (throw_sync's DSShell init detour): the launcher actor whose fire runs on this thread right now, 0 when none.
std::uintptr_t FiringLauncher() noexcept;
// Any thread: `launcher` is the one the last test burst (war_gimmicks 1) set (its shells are always logged).
bool IsBurstLauncher(std::uintptr_t launcher) noexcept;

struct TickIn {
    game::Entity* local = nullptr;  // our Sam
    bool local_ok = false;
    std::uint8_t role = 0;          // 1 host, 2 guest, 0 solo
};
// Game thread, every tick (player_sync.cpp, after throws::Tick): the freeze gate, the fire counters' log, the census.
void Tick(const TickIn& in, double now_ms) noexcept;

// Debug action "war_gimmicks" (debug_actions.cpp; game thread): 0 the status line and the census with the nearest launchers in the
// log; 1 [shots] [radius m] hidden runs, or dev tools on redirected saves: the nearest launcher that can aim (within radius, default
// 600 m) gets a burst of `shots` (default 3, at most 10): its shots left and its burst flag set, the game's own update fires them
// (held on a frozen guest).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::war
