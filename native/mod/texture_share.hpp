// Fragile's edited textures over the link (STT1 on channel 5, texture_wire.hpp; docs/textures.md, docs/real-partner-body.md
// section 29). The SENDER is whoever plays Fragile in the porter suit (host or guest): it sends its look (which blobs her
// suit wears); the RECEIVER (the other game, whose partner body is that Fragile) answers which blobs it already has (its
// disk cache) and which it wants; the sender sends the wanted ones in 980-byte pieces, paced (about 128 KB/s in the world,
// 400 KB/s at the title or on a loading screen, nothing while the save channel is busy). The receiver validates every blob
// strictly against its own slot table (tex_blob ValidateBlob) before anything else sees it, caches it (LRU 256 MB) and
// shows the look once all its blobs are there; until then the previous look (or her own). With both players Fragile each
// game is both: one dispatcher pops the asset queue and hands each message to its side (twire::Route), and each side keeps
// its own epoch, budget window and session state. Game thread (player_sync's tick).
#pragma once
#include <string>

#include "fragile_textures.hpp"

namespace st::texshare {

struct Settings {
    bool on = false;          // fragile_textures=1 and a host or a guest
    bool sender = false;      // this game's own body is Fragile (porter suit): it sends its look (either role)
    bool receiver = false;    // it shows the partner's look when one comes (either role; a Sam partner sends none)
    bool host = false;        // log wording only: the partner is "the guest" (host) or "the host" (guest)
    bool send = true, receive = true;
    bool tint = false;        // sender: this game's fragile_suit_colour (LOOK flags bit 1, so the receiver draws the same)
    bool logo = true;         // sender: this game's fragile_logo (LOOK flags bit 2, so the receiver draws the same; round 20)
    std::wstring cache;       // the receiver's partner cache folder (<mod dir>\cache\partner-textures, a hidden run's OutDir)
};
void Configure(const Settings& s) noexcept;
void Tick(double now_ms, bool in_world) noexcept;
// A new link session (player_sync): the receiver forgets the previous partner's look, boots style, tint and half-received
// blobs (the new partner sends its own LOOK; one that sends none shows her own look). The sender sends its look again.
void NewSession(std::uint32_t generation) noexcept;
// Sender: the look her own Fragile wears now (have = settled), sent to the partner on every change.
void SetOwnLook(bool have, const ftex::Look& look, int colour) noexcept;
// Sender: her boots (docs/real-partner-body.md section 30): the boot type (-1 unknown), worn, and the boots style (own:
// her own boots, no prop on the partner's screen). Sent in the LOOK (flags bit 0, boots, worn); a change sends it again.
void SetOwnBoots(int type, bool worn, bool own_style) noexcept;
// Receiver: the partner's boots style from its newest LOOK (flags bit 0): -1 none received yet, 0 prop, 1 own.
int PartnerBootsStyle() noexcept;
// Receiver: the partner's v0.23 tint choice from its newest LOOK (flags bit 1): -1 none received yet, 0 off, 1 on.
int PartnerTint() noexcept;
// Sender: its fragile_logo now (`gear 39 0/1` changes it): a change sends the LOOK again. Receiver: the partner's choice from its
// newest LOOK (flags bit 2): -1 none received yet, 0 BRIDGES, 1 the Fragile Express logo (round 20).
void SetOwnLogo(bool on) noexcept;
int PartnerLogo() noexcept;
// Receiver: the partner's newest complete look (always true; empty = her own look or nothing received).
bool PartnerLook(ftex::Look* out) noexcept;
void LogStatus() noexcept;

}  // namespace st::texshare
