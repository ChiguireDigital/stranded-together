// Round 43 (M9 G69, docs/coop-session.md "Hand-over"): one of the host's pieces carried by the guest, as a proxy in her sandbox.
//
// The trigger is world_cargo's (G68): her pick-up request for a piece of his lying on the ground (her prop of it; the debug op
// world_cargo 2; or her own copy of a piece both worlds hold, picked up natively in her world after a follow load). The host's
// table asks this module (wcargo::SetGrantHandler) and grants only order cargo (handover_rules.hpp KindOf) to a guest whose
// scene CAPS says kCap2Handover. Then:
//  * His piece stays where it lies in his world: the mod never deletes, moves or makes a piece of the host's. The table says
//    the guest owns it; his census says so (kOwnGuest). So any crash, link drop or save on his side keeps it exactly once in
//    his world (the NEVER-LOSE rule: his next save has it once, where it lies).
//  * Her game gets a proxy on her Sam (BAG1 type 4 HAND): the game's own CreateAndAddBaggageToPlayer with his NameCode
//    (guestkit::GiveToSam), its contents life and coating then set to his piece's (the game's condition fields, the getters
//    byte-checked first); or her own copy of it, adopted. Her proxy's state goes back (BAG1 type 5 PROXY: made, failed, gone,
//    removed, dropped, picked up, gone with her world). Her census names the proxy with his piece's session id (the table binds
//    it); his census draws nothing twice; partner_gear draws the proxy on her partner body on his screen like any carried piece.
//  * The grant ends on: the link going, her world loaded again (her death's reload, a follow load), his own pick-up of the
//    piece, her proxy gone from her world, no proxy made in time, the session's end. Her proxy is deleted (cargostrip::
//    ProxyDelete: the game's own DeleteBaggage) or went with her world; the host's hold logs the return exactly once, with a
//    count of that NameCode's pieces in his world ("in his world: 1 piece").
// Her proxy is never her kit (guest_kit) and never stripped by G50 while the grant lasts (cargo_strip). One line in each game's
// own info log at the hand-over and at the return (native UI only); no banner, no pin. Only with handover=1, world_cargo on,
// host_save=1, and on the guest only on redirected saves (automation::SavesRedirected).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::handover {

// Bootstrap thread (dllmain, after wcargo::Install): the gate (role, host_save, handover, world_cargo on); the grant handler
// (host) / answer handler (guest) set on world_cargo. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes the hand-over (scene_sync's CAPS says kCap2Handover only then).
bool Takes() noexcept;
// Game thread, every tick (player_sync.cpp, after wcargo::Tick): the host's holds, her proxies.
void Tick(double now_ms) noexcept;
// Game thread (cargo_strip's pass, guest_kit's reads, world_cargo's census): baggage `idx` with NameCode `code` is one of her
// proxies (or the piece a proxy being made may be: a held piece of that NameCode not on her Sam before the create).
bool IsProxy(std::uint32_t idx, std::uint32_t code) noexcept;
// Debug action "Hand-over" (debug_actions.cpp; game thread): 0 status (holds, proxies, counters); 1 <NameCode> the pieces of
// that NameCode in this world (on Sam / on the ground / elsewhere): the save proof's count.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// ---- round 43 (M9 G67, delivery.cpp): her delivery of a piece of his (game thread)
// Host: the open hold of session id `sid` (false: none open).
struct HoldView {
    bool carried = false;  // her proxy reported made (the table's owner: the guest)
    std::uint16_t sid = 0;
    std::uint32_t code = 0, order = 0;
    int host_slot = -1;
};
bool HoldOf(std::uint16_t sid, HoldView* out) noexcept;
// Host: the hold of `sid` ends because her delivery consumed his piece in his world (the game's own delivery path): no give-back,
// no revoke, the table's grant released; true once (the first time).
bool EndForDelivery(std::uint16_t sid) noexcept;
// Guest: her proxies now (made ones: on her Sam or on the ground in her world).
struct ProxyView {
    std::uint16_t sid = 0;
    std::uint32_t code = 0, order = 0;
    int slot = -1;
    std::uint8_t life = 0xFF, coat = 0xFF;
};
unsigned ProxiesNow(ProxyView* out, unsigned cap) noexcept;
// Guest: the session id of her made proxy at baggage `idx` with NameCode `code` (0: not a proxy).
std::uint16_t ProxySidAt(std::uint32_t idx, std::uint32_t code) noexcept;
// Guest: the host's game delivered his piece: her proxy of `sid` is deleted (the game's own DeleteBaggage), no "back" line; false
// when she has no proxy of it any more. `removed`: the delete went through.
bool ProxyDelivered(std::uint16_t sid, bool* removed) noexcept;
// Guest: while this says a delivery of `sid` waits for the host, his census does not end her grant (his game is delivering it).
void SetDeliveringFn(bool (*fn)(std::uint16_t sid) noexcept) noexcept;

// ---- round 43 (M9 G73, mule_theft.cpp): a MULE's grab at her steals one of her proxies (game thread)
// Host: the open holds whose proxy she carries (made), with `dropped` set when her last report says it lies on the ground in her
// world. Returns the count written.
struct CarriedView {
    std::uint16_t sid = 0;
    std::uint32_t code = 0;
    int host_slot = -1;
    bool dropped = false;
};
unsigned CarriedNow(CarriedView* out, unsigned cap) noexcept;
// Host: the hold of `sid` ends because a MULE stole it (his piece already moved into his MULE post by the caller, checked): no
// give-back line, no revoke (the THEFT message removes her proxy), the table's grant released; true once (the first time).
bool EndForTheft(std::uint16_t sid) noexcept;
// Guest: a MULE stole her proxy of `sid`: deleted (the game's own DeleteBaggage), no "back" line; false when she has no proxy of
// it any more. `removed`: the delete went through.
bool ProxyStolen(std::uint16_t sid, bool* removed) noexcept;

}  // namespace st::handover
