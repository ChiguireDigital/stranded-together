// Round 44 (M10 G83, docs/coop-session.md "Vehicle battery"): a shared vehicle's battery follows its owner. The pure part:
// vehicle_battery_rules.hpp (VBT1, the owner rule, the apply decision).
//
// The owner of a shared vehicle (VOWN, vehicle_drive.cpp: the host, or the guest while she drives it under his grant) sends its
// battery once a second (the owned vehicles within 600 m of its Sam, nearest 16) and at once when the ownership leaves it (a
// handoff at the grant / release). The other game writes the owner's fraction of its own maximum into the vehicle entity's battery
// object (+0x898 -> +0x08) and calls the game's own battery notify 0x142F5A260 (flags +0x48 bit 0 set first), so the HUD and the
// game's own battery logic see it. Her charge (the user's decision, 2026-12-05: charging is free, not a HOST PAYS item): while she
// owns it, her rise reaches the host's world too, once per change (session.ini vehicle_battery_guest_charge, default 1; 0: her rise
// is log only there). Every game call is byte-checked and SEH-guarded (a fault: logged, the battery copy off for the run). No UI.
#pragma once
#include <cstddef>

#include "config.hpp"

namespace st::vbattery {

// Bootstrap thread (dllmain, after the shared vehicles' Install): the gate, the byte checks, the SVM1 type 54 handler.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes VBT1 (scene_sync's CAPS says kCap2VehicleBattery only then).
bool Takes() noexcept;
// Game thread, every tick (player_sync.cpp): the owner's sends and handoffs.
void Tick(double now_ms) noexcept;
// Debug action "Vehicle battery" (debug_actions.cpp; game thread): 0 status; 1 [m] read the nearest shared vehicle's battery (and
// our VOWN view of it); 2 <fraction 0..1> [m] (dev tools and redirected saves only) set the nearest shared vehicle's battery to
// that fraction of its maximum (the game's notify; the owner's next VBT1 carries it).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::vbattery
