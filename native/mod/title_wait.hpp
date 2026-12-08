// The guest's title screen in the game's own menu (docs/coop-session.md "The guest's title screen"). While a host-held
// save session's guest waits at its title, the game's own title menu carries the session's state:
//
//   * NEW GAME's label (data-source key 0x06F2B2AF) reads "Waiting for <host> to start the game" / "Receiving <host>'s
//     save: 45%" / "Loading <host>'s save..." / ... (rules::TitleLabel);
//   * CONTINUE and LOAD GAME are hidden through the data source's "has a save" bool (0x7339FA72), the PS4->PS5 item
//     through its own bool (0x1A8722BC); OPTIONS, UPDATE INFO and CREDITS with the menu's SetVisible (by element name);
//   * pressing the label does nothing (OnNewGame / OnContinueGame / OnSelectLoadSlot return at once); EXIT GAME is
//     untouched and quits the game as always.
//
// Everything is done with the writes and calls the game's own title menu makes, from post-hooks on the menu's two
// per-frame updates (DSUITitleMenuDataSource::Update vt[5], DSUITitleMenuFunction::Update vt[14]): on the game's own
// menu thread, after the original, each guarded by a vtable check. When the session stops (or wants the game's menu
// back) the next update puts back what was changed: the saved labels and bools, the hidden items. Every address is
// byte-checked at start-up (kSites in title_wait.cpp); a mismatch leaves this off and the full-screen waiting panel
// (overlay CoopView) is used instead. At run time the panel (without the input block) also comes back while the title page
// is up without our label for 2 s, or no title page came 45 s after the start (coop_session.cpp BuildView).
#pragma once
#include <cstddef>
#include <cstdint>

namespace st::title_wait {

// Bootstrap thread (coop::Install, the guest of a host-held save session, MinHook initialised): byte checks and hooks.
// False with a one-line reason in `why` when off (the overlay's full-screen waiting panel is used then). skip_logos
// (guest_skip_logos): also the boot-logo skip, the splash page's own skip-all branch taken at its first update, so the
// title page comes ~12 s sooner; its own byte checks, a mismatch leaves only the skip off (the logos play).
bool Install(char* why, std::size_t cap, bool skip_logos) noexcept;
bool Installed() noexcept;
// Hidden runs' quickstart (quickstart.cpp) in a game that is not a host-held save guest: only the title menu's Update hook, which
// watches (nothing is written; Installed() stays false) for TitlePageUpMs, plus the boot-logo skip with skip_logos. True when
// already in (Install or an earlier call). False with a one-line reason. The hook is shared with InstallHostWatch: whichever
// comes first puts it in, and the boot-logo skip is still armed here when the host's watch went in first.
bool InstallObserver(bool skip_logos, char* why, std::size_t cap) noexcept;
// GitHub issue #5 (newgame_together.cpp, the host of a host-held save session; bootstrap thread): the title menu's Update hook reads,
// read only, where the host is in the title's New Game pages (dialog, difficulty, confirm, text size, starting) and his chosen
// difficulty. Its own byte checks (kHostSites); false with a one-line reason (only the HOST_TITLE progress is off then).
bool InstallHostWatch(char* why, std::size_t cap) noexcept;
// Game thread: the host's step (stx::NgtTitleStep; 0 when no title menu updated within 2 s) and chosen difficulty (-1 none).
void HostStep(int* step, int* diff) noexcept;
// How long the title page has been up without a pause (now_ms on link::NowMsPrecise's clock; another page in front restarts it),
// -1 when no title page updated within the last 0.5 s (or neither Install nor InstallObserver ran).
double TitlePageUpMs(double now_ms) noexcept;
// A title page has had its first update in this game (since the start).
bool PageSeen() noexcept;
// Game thread (coop Tick): whether the guest's title shows the session (`label` = NEW GAME's text, ASCII) or the game's
// own menu. Applied by the menu's next update. Logs each new label.
void Set(bool want, const char* label) noexcept;
// The relabelled menu is on screen: wanted, the label written into the current title page's data source and the
// title page's per-frame update seen within the last 1.5 s (now_ms on link::NowMsPrecise's clock).
bool Showing(double now_ms) noexcept;
// The run-time failure the waiting panel falls back on: the session wants the label and the title page's per-frame update
// was seen within the last 1.5 s, but the label is not in its data source (a fault in the write, the NEW GAME key not
// found, a data source whose vtable does not match). The caller waits a moment (a new page gets the label at its first
// data-source update).
bool LabelMissing(double now_ms) noexcept;
// Faults in the title data source write so far (the fallback's reason).
unsigned Faults() noexcept;
// GitHub issue #3 (New Game together, newgame_together.cpp; game thread): the host's open invite (0: none). While one is open and
// the label is in the title page, the menu's next update opens the game's own "start a new game?" dialog (kind 1) once per invite
// on the plain title, and NEW GAME opens it again when pressed (the start flow and the new world then pass the gate once:
// coop_session.cpp). TakeInviteEvents: what happened since the last call (bits).
// GitHub issue #5: with the host's difficulty (diff 0..4, -1 none: a v1.0.2 host) and auto_key (newgame_together_auto=1) the menu's
// next update on the plain title starts her new world at once instead (the text-size accept's own start with diff, her text size
// kept, no dialog, no pages; kInviteAutoStarted), as does NEW GAME when pressed. Its byte checks failing (AutoStartOk false) or a
// fault before the start leaves the v1.0.2 dialog.
inline constexpr unsigned kInviteOpened = 1, kInviteDeclined = 2, kInviteAutoStarted = 4;
void SetInvite(std::uint32_t ng_id, int diff, bool auto_key) noexcept;
bool AutoStartOk() noexcept;
unsigned TakeInviteEvents() noexcept;
// One line for the log / the hidden tests: applied state, the items hidden, the presses ignored.
void Describe(char* out, std::size_t cap) noexcept;

}  // namespace st::title_wait
