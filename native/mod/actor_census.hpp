// Actor census (milestone M3 gap G28; docs/debug-actions.md "Actor census"): a read-only list of this world's delivery bots
// (DSDeliveryBotGameActor), floating carriers (DSCartGameActor) and cargo pieces (the baggage manager's DSBaggage2 array), each
// with a key that does not depend on actor ids (actor_census_rules.hpp), so the host's and the guest's logs compare
// (tools/testenv/actor-census-compare.py prints the match rates).
//
//   action actor_census <tag> [kinds: 1 bots, 2 carts, 4 cargo; 0 = all] [radius m: item lines only within; 0 = all]
//
// Lines ("[census] ..."): the byte checks once; per item "[census] tag=T bot|cart NNN id 0x.. <class> state S key K at (x, y, z)
// hdg H, D m; ..." or "[census] tag=T cargo NNNN idx I code C key K at (x, y, z) D m; state A/B held H holder K0/K1 ...";
// per kind "[census] tag=T <kind summary>" (count, CRC over the sorted keys); "[census] actor census done tag=T (...)".
// Nothing is written to the game and no game function is called: the registry (enemy::CensusRegistry, the enemy census's
// byte-checked walk) and the baggage manager [0x147BF4968] are read with ReadProcessMemory; every layout is byte-checked first
// (a kind whose checks fail is left out with one line). Not a dev tool: no tier gate (like enemy_census).
#pragma once
#include <cstddef>

namespace st::actorcensus {

// Game thread (a debug action). False with a reason in msg when nothing could be read (no world, every check failed).
bool Census(int tag, double kinds_arg, double radius_m, char* msg, std::size_t cap) noexcept;

}  // namespace st::actorcensus
