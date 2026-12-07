// Round 41 (M7 G60, docs/coop-session.md "Pings"): pings, native only.
//
// The ping is the game's own map marker: a player who places a user marker on the map (the map screen's route pins; the cuff map)
// pings that spot. Twice a second each game reads its own user-marker pool (dev_tools' byte-checked read, the same as Teleport to
// map marker) and a marker that was not there at the last read of the same world and area (never the save's own markers, never
// the mod's partner marker or ping marker) goes to the partner as PNG1 (channel 6, 32 B; only to a game whose SCN1 HELLO says
// kCapPing; at most one per 2 s).
//
// The partner:
//   * a host_save=1 guest (her sandbox world): one of her game's own user markers at that spot for 15 s (the game's add
//     0x142F22C90 with its ground snap, in a route letter that holds no marker of hers and is not the partner marker's, number 0;
//     the game's remove 0x142F378B0 after 15 s, at once when the session ends or her game saves); her game draws it on her map,
//     her compass and in the world with its distance. A ping that comes while her world is not played (a load, an area change,
//     a fast travel) waits up to 30 s; one on another map is not placed. One info-log line: "<host> marked a spot 60 m north-east
//     of you: route D, 15 s".
//   * the host (his real save keeps every user marker: no marker on his map, as partner_map) and a host_save=0 guest: one line
//     in the game's own info log, "<guest> marked a spot 60 m north-east of you".
// No overlay pin, chat wheel or text chat (the user's native-UI rule). The 'Hey' call has its own relay (hey_relay.hpp, round 42).
//
// Pure part: ping_rules.hpp (tests/ping_rules_tests.cpp). session.ini ping_relay (default 1; the launcher does not write it).
#pragma once
#include <cstddef>

#include "config.hpp"
#include "game_api.hpp"

namespace st::ping {

// Bootstrap thread (dllmain): the role and the switch, one log line.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes PNG1 (ping_relay=1 and a co-op role): scene_sync's HELLO says kCapPing only then.
bool Takes() noexcept;
// Game thread, every tick (player_sync.cpp, after pmap::Tick): the received pings, the twice-a-second pool step.
void Tick(double now_ms, game::Entity* local) noexcept;
// Debug action "ping" (debug_actions.cpp; game thread): 0 the state in the log; 1 <m east> <m north> send a test ping at that
// offset from Sam without a marker of this game's (the partner's side exactly as for a marker).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::ping
