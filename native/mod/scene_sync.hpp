// Round 32 B: the cutscene presence (docs/real-partner-body.md section 44; the pure part in scene_rules.hpp).
//
// Each game reads its own cutscene state every tick: the kind from DSGameState (current | requested), and while its Sam is
// bound to a sequence the root sequence's GUID, its frame and stop frame. It tells the partner over SCN1 (channel 6, after the
// partner's SCN1 HELLO): CUT on a change and at 2 Hz while in a cutscene. The other game shows "<name> is in a cutscene"; in a
// host_save=1 session a guest whose host is in a cutscene is also held (its input blocked, input::SetWaitBlock through the
// co-op view) until that cutscene is over, the link drops or 10 min pass. The host is never held. Both games in the same
// cutscene (the same root GUID first seen within 5 s) are "linked": nobody is held.
//
// Also the round 32 probes P1 / P2 / P3 (debug action "scene"): the state log, the change probe, the cutscene pause opened,
// closed and skipped through the game's own calls, and logging-only detours on the pause menu's OnOpen / OnClose / OnSkip and
// the sequence seek-all (hidden runs or dev_tools only, installed at start-up). Every game address is byte-checked at Install;
// a mismatch turns off only its own part, with one log line. Every game read is SEH-safe, every game call SEH-wrapped.
#pragma once

#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"
#include "scene_rules.hpp"

namespace st::scene {

// Bootstrap thread, after seh_guard and MH_Initialize (dllmain): the byte checks, and the probe detours in hidden runs or
// with dev_tools. Any role but none.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp Tick, right after coop::Tick), in every mode (host_save 0 or 1, solo hidden runs):
// the local detection, the probe, SCN1 in and out, the presence and the hold.
void Tick(double now_ms, game::Entity* local) noexcept;
// What the co-op view shows for the partner's cutscene (coop_session.cpp BuildView / NoticeTick, game thread): the banner
// ("" none) and whether this game (a guest) is held.
struct View {
    char banner[240] = {};
    bool hold = false;
    // Round 32 D (story_warn=1, host_save=0): "Your story differs from <name>'s ..." while the two games' stories (SCN1
    // STORYTAG) differ, "" otherwise. Cosmetic only: coop's NoticeTick shows it.
    char story[160] = {};
    // Round 32 E (section 46): the banner is the host's linear section / moment ("<host> is in a flashback (WW1)"), not a
    // cutscene: coop's story-follow banner goes over it.
    bool section = false;
};
View GetView() noexcept;
// Round 32 E (design section 7, docs/real-partner-body.md section 46): the host's section edges from its area tracker (game
// thread; coop_session.cpp HostStoryTick arms story follow on each new one whose `story` is set). edges counts every start,
// end and move; story is false for the first reading and for an area reached by a save load (not announced by AreaChanging).
struct SectionEvents {
    std::uint32_t edges = 0;
    int edge = 0;                 // the last one: 1 start, 2 end, 3 moved (scenerules::SectionEdge)
    bool story = false;
    bool cancelled = false;       // an end: the announced entry did not come within 3 s (its start arm is dropped)
    std::uint16_t from = 0xFFFF, to = 0xFFFF, section = 0;
};
SectionEvents GetSectionEvents() noexcept;
// A linear area's short name ("WW1", "the Beach", "nightmare 1"; "?" for another area).
const char* SectionLabel(std::uint16_t area) noexcept;
// The local cutscene as the tick last read it (game thread; story_jump.cpp's story_cut play log): kind 0 none, its root
// SequenceResource GUID, the frame and the stop frame.
struct LocalCutView {
    int kind = 0;
    std::uint32_t cut_no = 0, frame = 0, stop = 0;
    std::uint8_t guid[16] = {};
};
LocalCutView GetLocalCut() noexcept;
// Round 33 S3 (cut_follow.cpp, game thread, right after this tick's reads): what the cut follow needs. root is this tick's
// root sequence (Sam bound), valid for this tick only.
struct CutSync {
    int kind = 0;
    std::uint32_t cut_no = 0;
    double begin_ms = 0;              // this cutscene's start (local clock; 0 none)
    std::uint8_t guid[16] = {};       // its root SequenceResource GUID (zero: not bound / not read)
    bool bound = false, root_frame_ok = false;
    std::uintptr_t root = 0;
    std::uint32_t frame = 0, stop = 0, root_frame = 0;  // Sam's sequence frame / stop frame, the root's frame
    std::uint16_t area = 0xFFFF;      // this game's area (0xFFFF unknown)
    bool pause_open = false;          // this game's cutscene pause is open
    bool link_up = false, peer_plan = false;  // the link; the partner's HELLO has kCapCutPlan
    bool partner_cut = false;         // the partner's CUT is fresh, kind != 0
    std::uint8_t partner_kind = 0, partner_flags = 0;
    std::uint32_t partner_cut_no = 0, partner_frame = 0;
    double partner_rx_ms = 0;
    std::uint8_t partner_guid[16] = {};
    bool linked = false;              // the presence's episode is linked (both play the same root sequence)
    double linked_ms = 0;             // since (local clock)
};
CutSync GetCutSync() noexcept;
// Sends the host's CUTPLAN (game thread). false and why: not sent (no partner taking CUTPLAN, the link, the encoder).
bool SendCutPlan(const scenerules::CutPlanMsg& m, const char** why) noexcept;
// Debug action "scene" (debug_actions.cpp; game thread): 0 the state once; 1 <1|0> the probe; hidden runs or dev_tools:
// 2 [mode] open the cutscene pause (DemoPause, mode default 3), 3 close it (OnContinue), 4 skip (OnSkip, while it is open);
// 5 / 6 pause / resume (Stage C); 7 the linear section state once (Stage E, any mode).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::scene
