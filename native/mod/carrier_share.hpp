// Round 44 (M10 G76, docs/coop-session.md "Floating carriers"): floating carriers as the fourth shared vehicle kind in a
// host_save=1 session. The pure part: carrier_rules.hpp (the gate, the identity match, the hold, the ownership, CAR1, the mirror's
// extrapolation, the place error).
//
// Both games walk their world's carriers (DSCartGameActor actors; the entity's puller +0x77C, chain +0x774, our Sam's id +0x314,
// his parent +0x70) and record each one's home (its first place after the world load). The world whose Sam pulls / rides a carrier
// (or whose vehicle tows it) holds it; the host owns every carrier and grants the guest's CLAIM unless his own Sam / vehicle holds
// his copy (the VOWN pattern: a host-validated request; RELEASE 2 s after her hold ends, the host's BACK). The owner sends CAR1
// frames (15 a second while it moves, then 3 at rest once a second; the hold, the towing vehicle's host id, the home, place,
// rotation and velocity); the other world poses its matched copy (actor id + home within 2 m) every tick with the actor teleport
// 0x1422F8D90, held asleep (only the bit we set; released 3 s after the last frame), and logs the place error. A carrier of
// the partner's with no matching copy here (a fresh deploy) is log only. No UI. Every game call is byte-checked and SEH-guarded.
#pragma once
#include <cstddef>

#include "config.hpp"

namespace st::carshare {

// Bootstrap thread (dllmain, after the shared vehicles' Install): the gate, the byte checks, the SVM1 type 53 handler.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes CAR1 (scene_sync's CAPS says kCap2Carriers only then).
bool Takes() noexcept;
// Game thread, every tick (player_sync.cpp): the census, the holds, the claims / grants, the owner's frames, the mirrors.
void Tick(double now_ms) noexcept;
// Debug action "Carriers" (debug_actions.cpp; game thread): 0 status; 1 [m] the carrier census (read only); 2 [m] (dev tools and
// redirected saves only) "deploy": our nearest carrier placed 3 m beside our Sam (a stand-in for a fresh deploy, which would have
// no copy in the partner's world); 3 <1|0> (dev) pull: the game's own cart attach 0x14265A260 (our Sam as the puller) on the
// deployed carrier, plus the dev tow (the carrier put 2.5 m behind Sam whenever it is over 4 m from him; counted apart from the
// game's own pull) / 0 detach and tow off; 4 the place-error summary (v[1] = 1 resets it); 5 the deployed carrier's distance from
// its home and from our Sam.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::carshare
