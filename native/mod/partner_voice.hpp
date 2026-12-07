// Partner voice (docs/audio-research.md section 15, Phase 2; session.ini voice_sync=1): each player hears the
// other's voice, played by the game itself from the player's own install.
//
//   Sender (game thread, Tick): the talk handler's hook (self_voice.cpp FilterTalk, job threads) copies every
//   talk addressed to the local player (Sam's spoken lines and his grunts, efforts and breathing: one path,
//   section 12.1) into a lock-free ring; the tick drains it and sends one STS1 frame per talk on the link's
//   reliable channel: kind 0 with the sentences' GUIDs while this player's character is Sam, kind 1 (no
//   GUIDs) otherwise, so a player who is not Sam never sends Sam's lines (a Fragile guest's partner hears
//   nothing of Sam from her).
//   Receiver (game thread, OnSpeech): a kind 0 frame's GUIDs are resolved among the SentenceResources of the
//   local player's resident situation group ([player + 0x4500 + 0x28], DSSituationSentenceGroupResource,
//   RTTI-checked; built once per group, fault-free reads) and the first one is played with the game's
//   DSTalkComponent::PlaySentence (0x1422D3FE0, vtable +0x68, byte-checked, SEH-guarded) on the DSTalkComponent
//   of the partner's talking entity: the invisible echo entity player_sync spawns next to the partner body
//   (partner_voice / voice_sync) and keeps at the body's head. Skipped (counted, logged) while the local game
//   is paused, in a menu, a cutscene or loading (DSGameState stopping events, GameModule load mask), while
//   the local player is asleep, beyond kMaxDistanceM, with no talking entity, or when a GUID does not resolve.
//   Subtitles (voice_subtitles=0, the default): the subtitle method that builds MsgShowSubtitle (0x14361A6C0,
//   byte-checked; any thread) drops a subtitle whose text is the Text of a line the partner voice played in
//   the last kSubtitleWindowMs (one-shot per line; lock-free table). With voice_subtitles=1 it only counts.
//
//   Our own PlaySentence calls never come back as sent lines: they send MsgStartTalk (not MsgDSStartTalk) to the
//   echo entity, whose owner is never the local player.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"
#include "pose_wire.hpp"

namespace st::pvoice {

inline constexpr double kMaxDistanceM = 100.0;        // farther: the line is not played (doc section 8 "Distance")
inline constexpr double kHeadFallbackM = 1.55;         // emitter height over the root when the body has no readable head
inline constexpr double kSubtitleWindowMs = 2000.0;    // a played partner line's subtitle is dropped when it comes this soon (0-31 ms seen)
inline constexpr double kSelfSubtitleWindowMs = 5000.0; // the local player's own muted line (self_voice silencing): its subtitle

// Bootstrap thread, after MH_Initialize (before the frame pump): remembers the settings; with voice_sync=1
// installs the subtitle hook (byte-checked; logged either way).
void Install(const Config& cfg) noexcept;
bool Enabled() noexcept;  // voice_sync=1

struct Frame {
    game::Entity* local = nullptr;     // the local player (or null)
    bool local_ok = false;             // active and valid this tick
    game::Entity* emitter = nullptr;   // the partner's talking entity (the voice echo), or null
    game::Entity* body = nullptr;      // the partner body the emitter follows (for the head-tracking log), or null
    bool net = false;                  // a link (host / guest); false: role echo (our own lines come back to us)
};
// Game thread, every tick: sends the captured talks, logs the emitter tracking and the counters.
void Tick(const Frame& f, double now_ms) noexcept;
// Game thread: a received STS1 (role echo: our own, through encode / decode).
void OnSpeech(const wire::Speech& s, double now_ms) noexcept;
// Game thread: a new link session (the duplicate filter starts again).
void NewSession() noexcept;
// Where the talking entity goes: the partner body's head joint (realbody::HeadWorld) when it reads, else
// kHeadFallbackM over `root`; the rotation is root's. Returns true when the head joint was used.
bool EmitterTransform(game::Entity* body, const game::WorldTransform& root, game::WorldTransform* out) noexcept;

// Any thread (the subtitle hook): true = drop this subtitle (its text is a partner line's, voice_subtitles=0).
bool FilterSubtitle(const void* text) noexcept;
// Any thread (the talk handler's job threads for self): drop the next subtitle request with this LocalizedTextResource once.
// self = the local player's own muted line (always dropped); else a partner line (dropped unless voice_subtitles=1).
void ArmSubtitleText(std::uintptr_t text, bool self) noexcept;

// Round 39 (M5 G48, sub_relay.cpp): the subtitle request 0x14361A6C0 for the subtitle relay.
// Bootstrap thread: installs the subtitle hook when pvoice::Install did not (once; byte-checked, logged). true: hooked.
bool EnsureSubtitleHook() noexcept;
// The request's byte checks passed (its vtable slot, its bytes, MsgShowSubtitle): CallSubtitle can call it.
bool SubtitleCallable() noexcept;
// Any thread (the hook): called for every request after the partner voice's filter, with its arguments and the filter's result
// (0 shown, 1 a partner line dropped, 2 the local player's own muted line dropped). It must only read (fault-free).
using SubtitleObserver = void (*)(void* ui, const void* text, const void* speaker, const void* key16, std::uint32_t p5, std::uint32_t p6,
                                  int filtered);
void SetSubtitleObserver(SubtitleObserver obs) noexcept;
// Game thread: the game's own subtitle request (ui, LocalizedTextResource* text, speaker or null, the 16-byte line key, p5, p6),
// through the hook's trampoline when hooked (the hook and its observer never see it), SEH-wrapped. 1 called, 0 not callable
// (the byte checks, an argument), -1 it faulted.
int CallSubtitle(void* ui, void* text, void* speaker, const void* key16, std::uint32_t p5, std::uint32_t p6) noexcept;

// Game thread: nullptr while the local game is being played; otherwise why not (no or sleeping local player,
// loading, paused, a menu or a cutscene: the DSGameState stopping events). The partner sounds share it.
const char* LocalGate(game::Entity* local) noexcept;

// Round 42 (the Hey relay, hey_relay.cpp; game thread, any voice_sync): plays one sentence of the local player's resident
// situation `hash` (DSSentenceSituationResource.SituationStringHash, RTTI-checked; sentence seq % count) on f.emitter, through
// the same gates and DSTalkComponent::PlaySentence as a partner line, its subtitle never dropped (the game's own). 1 played, 0 a
// gate or the game refused it (the [pvoice] line says why), -1 the situation or sentence is not there (why). sentence_out: the
// SentenceResource tried (or 0).
int PlaySituation(const Frame& f, std::uint32_t hash, std::uint32_t seq, double now, std::uintptr_t* sentence_out, char* why, std::size_t cap) noexcept;
// Round 45 (the Hey relay, a Fragile-suit partner: the user's decision (d)): plays the SentenceResource `sentence` (RTTI-checked; the
// caller holds its reference while it plays) on f.emitter through the same gates and DSTalkComponent::PlaySentence as
// PlaySituation, its subtitle the game's own. `what` names it in the [pvoice] line. 1 played, 0 a gate or the game refused it
// (why), -1 not a SentenceResource.
int PlaySentenceRes(const Frame& f, std::uintptr_t sentence, std::uint32_t seq, double now, const char* what, char* why, std::size_t cap) noexcept;
// Game thread: the last partner line (STS1, voice_sync=1) the game took (PlaySentence = 1): when (this game's ms clock) and its
// SentenceResource; false before the first. The Hey relay checks that the partner's talk carried the shout it did not play.
bool LastPartnerLine(double* ms, std::uintptr_t* sentence) noexcept;
// Game thread: 1 the sentence is one of this player's resident situation `hash`'s, 0 not, -1 unknown (no group / situation).
int SituationHas(game::Entity* local, std::uint32_t hash, std::uintptr_t sentence) noexcept;


// Debug command (game thread; `action voice_sync <op> [a]`, docs/debug-actions.md "Voice sync"):
//   0 log the counters, 1 <n> play sentence n of the resident group on the talking entity (as a received line; the
//   action succeeds when the line was tried: a refusal by the receiver's checks is logged and in the result text),
//   2 <0|1> test only: send Sam's lines even when this player is not Sam (1) / as normal (0),
//   3 rebuild the GUID map and log it.
bool DebugCommand(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::pvoice
