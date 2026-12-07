// Round 46 (M12 G101, docs/coop-session.md "Throws"): throwables seen on the other screen. The pure part is throw_rules.hpp,
// unit-tested in tests/throw_rules_tests.cpp.
//
// The sender: one detour on DSThrowable's MsgEntityInit handler 0x14292CB20 (byte-checked with the class's message table entry
// 0x144BDF3B0 / 0x144BDF3B8 and its thunk, DSJavelin's own init calling it at 0x142DFB849, the ejector's weapon id write at
// 0x14291A85F and GetThrower 0x1435FCDB0; logged and off when a check fails) calls the original first and only notes the object in a
// ring. The game thread reads each new throwable fault-free: its class (DSThrowable or DSJavelin, a MULE's spear), +0x430 the weapon
// id, +0x431 the ammo byte, +0x358 the thrower (- 0x20). This game's Sam's throws, and in the world that runs them its enemies'
// spears and grenades (never a frozen mirror's), stream as THR1 samples (channel 6, every 100 ms in flight, 500 ms lying still) to
// a partner whose scene CAPS says kCap2Throw; the end is sent when the game removes it (a burst) or it is lost.
// The receiver draws each as a collision-off cutscene prop of the same model (partner_gear's w_* props; a pool kept for reuse)
// along the streamed arc (the newest sample moved on by its velocity). The throwable itself, its blast, its smoke and its damage
// stay in the thrower's world only: nothing here creates a throwable or an explosion. Her grenade's blast on a frozen mirror of a
// host MULE is named hers by enemy_combat's capture (OwnThrowNear + throwrules::ThrowOurs) and goes through the existing HIT relay.
// No icon, banner or marker (the user's native-UI rule): log lines only. Neither save changes. session.ini throw_sync (default 1).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"

namespace st::throws {

// Bootstrap thread (dllmain, after MH_Initialize): the role and the switch; with throw_sync=1 in a co-op role the byte checks and
// the detour. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes THR1 (throw_sync=1 and a co-op role): scene_sync's CAPS says kCap2Throw only then.
bool Takes() noexcept;

struct TickIn {
    game::Entity* local = nullptr;  // our Sam
    bool local_ok = false;
    bool net = false;               // a host / guest link (not solo)
    std::uint8_t role = 0;          // 1 host, 2 guest, 0 solo
};
// Game thread, every tick (player_sync.cpp, after shots::Tick): this game's throws out, the partner's drawn.
void Tick(const TickIn& in, double now_ms) noexcept;

// Any thread (enemy_combat's OursFor): this game's Sam's newest throw (a real one or a test throw): the ms since it was thrown (or
// last tracked), its last place's distance to (x, y, z), and whether an electric grenade of hers flew in the last 15 s. False when
// she threw nothing this session.
bool OwnThrowNear(double x, double y, double z, double* ms_since, double* dist_m, bool* electric) noexcept;

// Debug action "throw_sync" (debug_actions.cpp; game thread): 0 the state in the log; 1 <kind> [speed m/s] [deg up] a test throw
// (hidden runs, or dev tools on redirected saves): no game entity, a computed arc from Sam's hand forward, sent as THR1 (flag kTest)
// through the real send path and taken as her newest throw (OwnThrowNear); kind 1 grenade, 2 hematic, 3 electric, 4 smoke, 5 EX,
// 6 shell, 7 spear; 2 [kind | 0 all] the props of those kinds loaded now (hidden, for the next of the partner's throws).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::throws
