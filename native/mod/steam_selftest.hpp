// Round 49 (M15 G131; docs/debug-actions.md "Steam selftest", docs/coop-session.md "Steam networking"): the one-PC proofs of
// the Steam path, in the real game against the user's logged-in Steam client (one account, no partner, no network peer).
//   P  an in-process connection pair (ISteamNetworkingSockets012::CreateSocketPair, no network loopback): two of OUR
//      SteamTransports on the connection leg with the send config applied (SetConfigValue on the real steamclient), two
//      link v2 harness ends: handshake, 500 frames, 64 reliable messages in order, every message released.
//   M  Messages to our own SteamID on a test channel (0x5354, never the link's 0x4D47): whether steamclient delivers
//      SendMessageToUser(self) in one process. A second process on the same account is not tried (one account, one
//      identity: Steam has no second endpoint to route to).
// Hidden runs, or dev tools on a sandboxed save only. Nothing here reaches another PC; no game-server call.
#pragma once
#include <cstddef>

#include "config.hpp"

namespace st::steamtest {

void Install(const Config& cfg) noexcept;
// op 0 status (the last verdict); 1 run the self-test on its own thread ('[steamtest] ...' lines, the verdict last).
bool Command(int op, char* msg, std::size_t cap) noexcept;

}  // namespace st::steamtest
