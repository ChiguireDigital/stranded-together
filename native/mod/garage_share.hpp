// Round 44 (M10 G82, docs/coop-session.md "Garages and online vehicles"): the garages in co-op. The pure part: garage_rules.hpp
// (PARK, the census compare, the store decision, the online-vehicle admission).
//
// The parking manager "DSParkingMenuInfo" ([0x147BF5798]) serves the garage of the facility its owner stands in: the facility id
// +0x38, the commit mode +0xC8, 9 slots of 0x58 bytes at +0xD0 (state byte, the vehicle record at +8, a flag at +0x4C, the out
// unit id at +0x50) and the menu's copy of them at +0x478, the lift unit +0x460. The script export StoreVehicleToParking
// (0x142D6EEA0, through the thunk 0x142D6DC80) stores: mode 0 the lift vehicle goes down (teleport to the garage floor, repair and
// charge 0x142D567B0, unit +0x19C |= 0x10); mode 1 the menu's slots are committed (0x142D33260: a store where a slot goes to state
// 2, a take-out through 0x142D5CB20, the cargo moves 0x142D32560).
//
//   census (both games, 1 Hz)  the manager (facility, mode, the 9 slots) and the shared vehicles' live units per kind, and how many
//                              of them carry the in-garage bit. The host sends PARK (SVM1 type 55) when it changes and every 30 s
//                              to a partner whose scene CAPS has kCap2Garage; the guest compares it with hers and logs
//                              "[garage] guest: census vs the host: ...". The STATE join check of the roadmap reads these lines.
//   store guard (guest)        a store of a vehicle bound to one of the host's (vshare::BoundHostIdOfLocal) is refused in her
//                              sandbox while the real sharing is in effect: the export returns 0 without the game's store, one
//                              native info-log line ("Garage storing is on hold in co-op: ..."). The host's game has no path that
//                              stores a vehicle in a garage he is not standing in, so the host-validated store request is not
//                              built (docs/coop-session.md). Her own vehicles (not bound) store as without the mod.
//
// Every game address is byte-checked at Install (a mismatch: that part off, logged); every read is SEH-guarded; the detour only
// passes or refuses. session.ini garage_sync (the census) and garage_guard (the store guard), both on by default. No UI but the
// native info-log line.
#pragma once
#include <cstddef>

#include "config.hpp"

namespace st::garage {

// Bootstrap thread (dllmain, after the shared vehicles' Install): the byte checks, the SVM1 type 55 handler, the guest's detour.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes PARK (scene_sync's CAPS says kCap2Garage only then).
bool Takes() noexcept;
// Game thread, every tick (player_sync.cpp): the 1 Hz census, the host's sends, the guest's compare.
void Tick(double now_ms) noexcept;
// Debug action "Garage" (debug_actions.cpp; game thread): 0 status; 1 our census now (logged); 2 the last compare with the host's
// census (guest); 3 [m] the store decision for the nearest shared vehicle within m (default 30) as if it stood on the lift: on the
// guest a refusal posts the same native line as the guard (hidden runs cannot drive the garage menu).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::garage
