// Round 42 (M7 G60 follow-up, docs/coop-session.md "The Hey relay"): the 'Hey' call relayed, native only.
//
// The user decided (2026-12-04) that Sam's 'Hey' call is synced: when either player calls out (the pad's shout: the game's
// input function kDSFunctionCommon_Shout 0xE2), the partner's game plays the same shout from the partner body.
//
// The sender: two return-address-filtered detours on the game's voice-manager enqueues see this game's own shout, both
// byte-checked (logged and off when a check fails; the detours call the original first and only read):
//   * on foot: the shout handler 0x1428C51F0 queues one of its shout situations (a counter cycles a table of 4, or 12 with a
//     gesture) with `call 0x1427352E0` at 0x1428C54C8 (add rcx,0x4500; jmp 0x1426A6330, the locked enqueue): the detour on
//     0x1426A6330 takes the call whose return address is 0x1428C54CD;
//   * on a zipline: 0x14285B750 queues situation 0x50E4B74E with `call 0x142735300` at 0x14285BED2 (jmp 0x1426A63C0): the detour
//     on 0x1426A63C0 takes the call whose return address is 0x14285BED7.
// The game thread's Tick sends one HEY1 per shout the game queued (hey_rules.hpp; channel 6, 20 B; at most one per 2 s; only to a
// partner whose scene CAPS says kCap2Hey: to an older build nothing is sent, logged).
// Round 45 (the user's decision (d) of 2026-12-05): when this game draws the partner body as Fragile's porter suit
// (realbody::SlotIsFragileSuit), the partner's shout plays Fragile's radio line "Hey Sam." from that body instead (hey_rules.hpp
// kFragileHeyCore / kFragileHeyGuid): loaded on demand with a StreamingRef (the story_jump MovieRef pattern, byte-checked, every
// call SEH-guarded), played with partner_voice's PlaySentenceRes, held 15 s after its last play, then released. A failed load or
// play is logged and plays nothing (never Sam's voice from her body). No new wire flag: the receiver's own view decides.
// The receiver plays the same situation with partner_voice's PlaySituation: its DSTalkComponent::PlaySentence on the invisible
// echo that player_sync keeps at the partner body's head (positional; the line's own subtitle, never dropped). Not played: a
// partner who is not Sam (his shout is Sam's voice), voice_sync=1 on both games (the partner's STS1 talk already plays it),
// under 1.5 s after the last, a duplicate, the local game paused / in a menu / a cutscene / loading, the partner over 100 m away.
// When voice_sync defers it, 2.5 s later the log says whether the partner's STS1 talk did play one of that situation's sentences
// within 3 s of the HEY1 ("heard once, as the partner's talk" or "NOT heard").
// No icon, banner or info-log line (the user's native-UI rule): log lines only. Presentation only: neither save changes.
// session.ini hey_relay (default 1; the launcher does not write it).
#pragma once
#include <cstddef>

#include "config.hpp"
#include "game_api.hpp"
#include "partner_voice.hpp"

namespace st::hey {

// Bootstrap thread (dllmain, after MH_Initialize): the role and the switch; with hey_relay=1 in a co-op role the byte checks and
// the two detours. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes HEY1 (hey_relay=1 and a co-op role): scene_sync's CAPS says kCap2Hey only then.
bool Takes() noexcept;
// Any thread: the detour on 0x1426A6330 is in (its bytes were checked first): audio_probe's byte check of that function accepts it.
bool EnqueueHooked() noexcept;
// Game thread, every tick (player_sync.cpp, after pvoice::Tick, with the same frame): this game's shouts out, the partner's played.
void Tick(const pvoice::Frame& f, double now_ms) noexcept;
// Debug action "hey" (debug_actions.cpp; game thread): 0 the state in the log; 1 [n] a sandbox-only dev shout: the game's own
// voice-manager enqueue (0x1427352E0, as the shout handler calls it) with the on-foot shout situation n (0..3) on this player's
// Sam, sent to the partner as a shout (flag kDev); 2 <0|1> test only: this player's shouts are sent as Sam's (a partner who is
// not Sam is never played; this tests that direction with a Fragile guest). 1 and 2: dev tools and redirected saves only.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::hey
