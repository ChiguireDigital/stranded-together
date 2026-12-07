// Round 39 (M5 G48, docs/coop-session.md "The host's subtitles on the guest"): the host's subtitle lines shown by the guest's
// OWN game, in its native subtitles. No custom box (native UI only).
//
// The host (sub_relay=1, cutscene_sync=1): the subtitle request 0x14361A6C0 (ui, LocalizedTextResource* text, speaker, the
// 16-byte line key, p5, p6; partner_voice's hook, byte-checked there) reports every request to an observer here (any thread,
// fault-free reads only): the text's GUID, its bytes (+0x20, +0x28; his language) and subtitle mode (+0x2A), the speaker's GUID
// and name, the key and the two floats are copied into a ring. The removal 0x143618BA0 (ui, key: MsgRemoveSubtitle; hooked
// here, byte-checked) goes into the same ring. The game-thread tick sends each line his game showed (not one the partner voice
// dropped, not a 'never shown' text; at most 4 a second) as SUB1 show with his context (his cutscene kind, his radio call), and
// the removal of a line it sent as SUB1 remove, only to a guest whose SCN1 HELLO says kCapSub.
//
// The guest: each SUB1 show is decided (sub_rules.hpp Decide: the host in a cutscene, a movie or a radio call, or she is held;
// never while her own game is in a cutscene, has the same text up already or is loading) and shown through her game's own
// subtitle request (pvoice::CallSubtitle: the trampoline, SEH-wrapped) on her player's subtitle owner ([player 0 + 0xD0], the
// path 0x1430064B0 reads; its vtable checked) with a LocalizedTextResource of the mod's (its vtable 0x143C1E730, the host's
// GUID, a refcount the game never brings to 1, the host's bytes, mode 1: shown whatever her subtitles option says, since she
// cannot hear his audio), one of 32 reused at least 20 s apart. His removal removes it (the game's 0x143618BA0, SEH-wrapped);
// a line he never removed goes after 15 s, all of them when the link drops. Each one is logged "[sub] rx n: ...".
//
// Every ds.exe address is byte-checked at Install; a mismatch turns the relay off with one log line ("[sub] ... NOT ...").
#pragma once
#include <cstddef>

#include "config.hpp"

namespace st::subrelay {

// Bootstrap thread, after pvoice::Install (MH_Initialize done): the byte checks, the subtitle hook (pvoice::EnsureSubtitleHook)
// and, on the host, the removal hook.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes SUB1 (sub_relay=1 for a host or guest; the guest: her native path's byte checks passed). scene_sync's
// HELLO says kCapSub only then.
bool Takes() noexcept;
// Game thread, every tick (player_sync.cpp, after orders::Tick).
void Tick(double now_ms) noexcept;
// Debug action "Sub relay" (debug_actions.cpp; game thread): 0 the status line; dev tools (or a hidden run): 1 [s] a test line
// ("Stranded Together: subtitle test #n") in this game's own subtitles through the same path as a relayed line, removed after s
// seconds (default 4).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::subrelay
