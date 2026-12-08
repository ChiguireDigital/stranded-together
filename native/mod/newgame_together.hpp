// GitHub issue #5 (newgame_together_auto=1, the default): the guest walks none of the title's New Game pages. The host's title menu is
// watched read only (title_wait::InstallHostWatch) and HOST_TITLE tells her title label where he is (dialog, difficulty, confirm, text
// size); his INVITE carries his difficulty and starts her new world with it (title_wait: the text-size accept's own start, her text
// size kept).
// GitHub issue #3 (docs/coop-session.md "New Game together"): when the host of a host_save=1 session starts a New Game, a guest whose
// scene CAPS say kCap2NewGameTogether starts her own New Game in her sandbox (the game's own "start a new game?" dialog opens on her
// title: title_wait.cpp), both games play the in-world first-run prompts (HDR / SDR settings, birthday), and whoever decides the
// birthday page first is held on the game's own decided panel until the partner has decided hers too: then both pages go on and the
// scripted opening starts on both within one link latency. At the host's first real save she loads it at the story-follow gate (as
// before), or adopts it without a load (newgame_together_adopt=1, off by default).
//
// The messages are STX1 kind 10 NGT (save_xfer.hpp) on the save channel; the pure rules are coop_rules.hpp namespace ngt
// (tests/save_xfer_tests.cpp). The game hooks, all byte-checked at Install (any mismatch: off, the CAPS bit left out, so the guest
// joins at the host's first save as before):
//   * the birthday page's decided press 0x1430EE600 (OnPressAcceptDecidedBirthdayMenu: the UI system's "page finished"): held = the
//     original not called, the decided panel stays; the release calls the original, exactly the game's own action;
//   * the birthday page's input cancel 0x1430EEFE0: consumed while held (the decided panel stays);
//   * the birthday page's OnPageOn 0x1430EDDC0 (a log line, the prompts stage);
//   * the per-frame Update slot (vt[14], the shared no-op 0x1418E9B10) of the birthday, HDR and SDR pages' vtables, pointed at our
//     own function: the page's own update proves it alive, and the release runs there (the menu thread, the page proved).
// No custom UI: the game's own panels and the log only.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "save_xfer.hpp"

namespace st::ngt {

// coop::Install (bootstrap thread, MinHook initialised; role 1 host, 2 guest of an active session): the keys, the byte checks, the
// hooks. Logged either way.
void Install(const Config& cfg, int role) noexcept;
// Any thread: this game takes NGT (scene_sync advertises kCap2NewGameTogether only then).
bool Takes() noexcept;
// Worker thread (coop_session's save-channel drain): an NGT from the partner.
void OnMessage(const stx::Ngt& m, double now) noexcept;
// Game thread, every coop tick: heartbeats, the guest's title dialog events, the "passed without a hold" stage, the hold's safety.
void Tick(double now, bool session, bool in_world) noexcept;

// ---- the host
// H_newworld (game thread): invite the partner to this New Game. False (and *why) when not: today's "joins at the first save".
bool HostInvite(std::uint32_t load_counter, const char** why) noexcept;
// The host's game left the New Game world (back at the title): ABORT to the partner. Any thread.
void HostCancel(const char* why) noexcept;
// Worker: the New Game's first save is offered next: FIRST_SAVE first (the same channel, so before the OFFER).
void HostFirstSave(std::uint32_t load_counter) noexcept;
// Worker: the partner's RESULT ok for a load of ours: she is in our world again (her body shows again).
void HostPartnerLoaded(std::uint32_t load_counter) noexcept;
// Game thread (HostStoryTick): the host's story done crc as last read (0 unknown): FIRST_SAVE carries it (the adoption's check).
void HostStoryCrc(std::uint32_t crc) noexcept;
// The New Game together of the host's world (the invite sent, not cancelled): its number, else 0.
std::uint32_t HostActive() noexcept;

// ---- the guest
// The host's open invite (0: none, or she co-started already). GitHub issue #5: also for 10 s after her auto-start, whatever an ABORT
// or the lapse rule did meanwhile (her fade's H_flow and the ticket must still find it).
std::uint32_t GuestInvite() noexcept;
// GitHub issue #5 (the title label): her New Game starts with the host's difficulty: the invite can start it (at most 5 s, then the
// "select to join" fallback) or it started less than 10 s ago.
bool GuestAutoStarting() noexcept;
// GitHub issue #5 (the title label): the host's step in his New Game pages (stx::NgtTitleStep, 0 when none came for 10 s) and his
// chosen difficulty (-1 none).
void GuestHostStep(std::uint8_t* step, int* diff) noexcept;
// H_flow passed the title's New Game start for the invite (game thread).
void GuestFlowPassed() noexcept;
// H_newworld (game thread): the invite's ticket, taken once: her own new world starts. local_serial: coop::LocalWorldSerial.
bool GuestTakeTicket(std::uint32_t* id, std::uint32_t local_serial) noexcept;
// Her world is a co-started New Game and no save of the host's has been loaded into it yet.
bool GuestCoStarted() noexcept;
// A save of the host's reached her world (or was adopted): the co-start is over, she is in the host's world.
void GuestJoined(bool adopted, std::uint32_t load_counter) noexcept;
// Back at her title (QuitGame after the host, a lost link): the co-start is over (STAGE 6 to the host).
void GuestCoStartCancelled(const char* why) noexcept;
// The adoption's facts for a first-save offer of load_counter (FIRST_SAVE seen for it): what rules::ngt::AdoptIn needs.
struct AdoptFacts {
    bool host_allows = false, same_id = false, released_together = false;
    std::uint32_t host_story_crc = 0, costart_serial = 0;
};
bool GuestAdoptFacts(std::uint32_t load_counter, AdoptFacts* out) noexcept;

// ---- both
// False while the two games are not in one world because of a co-start: the guest plays her own New Game opening and has not loaded
// (or adopted) the host's first save yet. player_sync shows no partner body (nor its tag and collision) then, on both games.
bool PartnerInSharedWorld() noexcept;
// Debug action coop_session 10 (hidden runs; game thread): 0 the status; 1 the HDR / SDR settings page finishes at its next update
// (the game's own "page finished"; the accept itself needs a hold of the pad that a hidden run may not pass).
bool TestCommand(int sub, char* msg, std::size_t cap) noexcept;

}  // namespace st::ngt
