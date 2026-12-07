#pragma once
// Round 43 (M9 G71): cargo in shared vehicles (docs/coop-session.md "Vehicle cargo"; the pure part in vehicle_cargo_rules.hpp).
// The host's census of each shared vehicle's DSBaggage2 carrier is the truth: his pieces there get session ids in world_cargo's
// table and go to the guest as VCAR (BAG1 type 8, only to a partner whose scene CAPS says kCap2VehicleCargo). The guest's sandbox
// copy of that carrier is cleared of his pieces (the game's DeleteBaggage; nothing duplicates) and she sees them as collision-off
// props in her copy of the vehicle. Her unload is a request through the hand-over (a grant gives her the proxy, G69); her load
// of a proxy into his vehicle is refused with one line in her game's own info log (no sanctioned game path puts a piece into his
// carrier on his real save). No custom UI.
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::vcargo {

// Bootstrap thread, after wcargo::Install and handover::Install.
void Install(const Config& cfg) noexcept;
bool Takes() noexcept;
// Game thread (player_sync), every tick.
void Tick(double now_ms) noexcept;
// Debug action "Vehicle cargo": 0 status; 1 census (both, read only); 2 [k] [vehicle] the guest's unload request for the host's
// k-th piece in his shared vehicles; 3 [code] [slot type] the host: a probe of the game's own cargo menu move of a piece Sam
// carries into the nearest shared vehicle (dev tools and sandboxed saves only; round 43: on a truck's Default slot it runs only
// the vehicle branch's capacity check, returns 0 and nothing moves; its PassengerSeat (69) refuses 3: logged, checked 1.5 s
// later); 4 the guest: her proxy's load into the nearest shared vehicle through the store guard's detour (refused; nothing moves).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// The host: the piece at slot idx (NameCode code) lies in a shared vehicle's carrier NOW (round 43 review fix: wcargo::LiveWhere,
// a live read of its holder's carrier; Sam's carrier wins; the last census is not asked).
bool InSharedCarrier(std::uint32_t idx, std::uint32_t code) noexcept;
// Both: the piece at slot idx lies in a shared vehicle's carrier (world_cargo's ground census leaves it out).
bool SkipInCensus(std::uint16_t idx) noexcept;
// The guest: vehicle_sync leaves the cargo props of this shared vehicle to vehicle_cargo (the host's VCAR is fresh and lists a piece in it).
bool DrawsOn(std::uintptr_t vehicle_entity) noexcept;
// The guest, store_guard's detour on the cargo menu's move (list, destination slot): non-zero when this guard refuses the move
// (1 a load of a host-owned piece into his vehicle, 2 a take of his uncleared piece from it); the line is posted here.
int MoveCheck(std::uintptr_t list, std::uintptr_t dst) noexcept;

}  // namespace st::vcargo
