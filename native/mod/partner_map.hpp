// Round 41 (M7 G59, docs/coop-session.md "The host on her map"): the partner on the map, native only.
//
// The guest (host_save=1, partner_map_marker=1, the default) gets one of the game's own user markers (the map screen's route
// pins) on the host's position: the game draws it on her map, on her compass and as its in-world marker with the distance.
// Once a second, from the host's newest pose (STP1, sync::PartnerNewestPose) while his fresh AREA (scene::HostArea) names her
// open region: placed with the game's own add 0x142F22C90 (with its ground snap) in a route letter that holds no marker of
// hers (E first), number 0; moved by the same add in the same slot (the game replaces it: one marker, never a second) once he
// is 3 m from it; removed with the game's own remove 0x142F378B0 when he is near (under 50 m: his name tag shows him; shown
// again from 80 m), his pose goes stale (the link, the session's end), he is on another map, a save of hers is pending, or
// the switch goes off. A marker of ours found again after a load of a save of hers (her dummy folder's quick save) is taken
// back, never doubled. One line in her game's own info log per link session: "<host> is on your map: route E".
//
// The host never gets one: user markers are saved with the world (his real save would keep it), and no non-persistent marker
// kind or removal before each of his saves is proven. Logged once. No overlay pip, edge arrow or compass strip (native UI only).
//
// Pure part: partner_map_rules.hpp. The pool's reads, add and remove: dev_tools.cpp (byte-checked; a fault turns them off).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"

namespace st::pmap {

// Bootstrap thread (dllmain): the role and the switch, one log line.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp, after scene::Tick): the 1 Hz step on the guest.
void Tick(double now_ms, game::Entity* local) noexcept;
// Debug action "partner_map" (debug_actions.cpp; game thread): 0 the state and the pool's markers in the log; 1 <0|1> off / on
// for now (removed at once; 1 places it again on the next step).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Round 41 (M7 G60, ping_relay.cpp; game thread): the partner marker's route (letter, number 0; -1 none chosen yet) and id; true
// while it is in the pool. The ping relay never sends it as a ping and never puts its ping marker in that route.
bool OurMarker(int* letter, std::uint64_t* id) noexcept;

}  // namespace st::pmap
