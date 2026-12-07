# Fragile voice lines: community submissions and the launcher's line browser

Status (2026-12-07): **the tracking sheet and the Discord channels exist; the in-game replacement and the launcher tab
are ideas, not built.** Background: a player who is not Sam has Sam's voice muted
([audio-research.md](audio-research.md), section 14). This feature is about giving a Fragile player real Fragile voice
lines in those places instead of silence.

## What exists

- **The sheet** (Google Sheets, view-only for the public): one row per Sam line the game's player voice system can
  play, 1,566 lines in 423 situations (720 spoken, 846 non-verbal). Columns: Line ID, Type, Situation, Length (s),
  Status (dropdown), Submitted by, Link / Discord post, Notes. It holds no dialogue text and no audio.
  <https://docs.google.com/spreadsheets/d/1g4KGJfM-P_hvbTmGKk9wVD_0aD52JsORvgne1gHhdaU/edit?usp=sharing>
- **Where it comes from:** `tools/voicelines/build_sheet.py` reads the player's installed game with
  `tools/re/ds_archive.py` (needs decima-workshop's `dsdc_types.json.gz`, see [game-data-index.md](game-data-index.md))
  and writes `dist/voice-lines/fragile-voice-lines.xlsx` and `.csv`. Output is git-ignored; do not commit extracted data.
- **Line ID** = `L-` + the first 8 hex digits of the sentence's GUID in `localized/sentences/ds_lines_sam/...`
  (e.g. `L-0EE821F1`). It is stable across runs and unique in the sheet.
- **Discord:** category "Fragile Voice Lines" with `voice-line-guide`, `voice-line-submissions` and
  `voice-line-status` (the sheet link is pinned there). The server is set up by `tools/discord-setup/setup.mjs`
  (re-runnable; the token lives in the git-ignored `tools/discord-setup/.env`).

## Idea: a "Voice lines" tab in the launcher (not built)

Let a contributor **listen to Sam's original line by its Line ID** before recording a replacement, and let a player
hear which Fragile replacements are installed.

What it would do:

- A new launcher tab listing the same rows as the sheet (Line ID, Type, Situation, Length, Status), with search and a
  filter by Type / Situation / Status.
- A **Play** button per row that plays the original Sam line.
- Optionally a second **Play Fragile** button when a replacement for that ID is installed, and a "Preview in game" action.
- The list is generated from the player's own install at first run (like `build_sheet.py`), so the launcher ships no
  game data; the status column comes from a small file downloaded from the sheet / the repo.

Open questions (nothing here is checked yet):

1. **Playing the original audio.** Sam's lines are Wwise external sources: `LocalizedSimpleSoundResource.WemIDs`
   has one `.wem` id per language (26 slots), and the audio is in the game's packfiles / streamed banks. The launcher
   would have to find the `.wem` for the player's language, read it with the packfile reader, and decode it
   (Wwise Vorbis or Opus) to something it can play. That decode is the main unknown. Nothing is extracted or shipped;
   it must all happen at runtime from the player's install, as with the rest of the mod.
2. **Which language slot** is the English one (the index order of the 26 `WemIDs`/`LengthInSeconds` entries is not
   confirmed; the sheet uses the median of the non-zero lengths).
3. **Spoken lines have no transcript in the sheet** on purpose (the game's dialogue is copyrighted). Hearing the
   original in the launcher would solve the "what do I say?" problem for contributors without publishing text.
4. **Playing replacements in the game** is a separate, bigger piece: the mod would load a Fragile audio file for a
   Line ID and post it where the muted Sam line was (the hook point is `self_voice`, see audio-research.md sections
   14 and 18). Format, loudness and length limits for the files are not decided; the Discord guide only asks for
   WAV / MP3 / OGG, dry, and close to the original length.

Suggested order: (1) prove one `.wem` can be read and decoded from the install, (2) launcher tab with the list and
the original-line Play button, (3) a replacement file format and the in-game playback, (4) installed-replacement
column and "Play Fragile".
