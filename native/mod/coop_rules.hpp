// The host-held save session's decision rules (docs/coop-session.md section 5), pure and unit-tested
// (tests/save_xfer_tests.cpp). coop_session.cpp feeds them what the game and the link show.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "room_outfit_rules.hpp"
#include "save_xfer.hpp"

namespace st::coop::rules {

// A local player entity counts once it has been the same entity this long: while a world loads the game re-creates it
// two or three times within ~5 s (hidden run 20261119-065746).
inline constexpr double kStableMs = 5000;
// A load request this soon after a detected load, before a new player is stable, belongs to that load.
inline constexpr double kFollowUpMs = 10000;

// The in-world load request 0x14362D750 (type, index) on the host: the game's own follow-up of a load the host's hooks
// already saw (index -2 right after a title Continue, run 20261118-223454), or a load of its own (Retry for -2, an
// in-world Load otherwise)?
inline bool IsFollowUp(bool session_zero, double now_ms, double last_detect_ms, bool player_since_detect, int type, int index,
                       int last_type, int last_index) noexcept {
    if (session_zero) return true;
    const bool fresh = now_ms - last_detect_ms < kFollowUpMs && !player_since_detect;
    return fresh && (index == -2 || (type == last_type && index == last_index));
}

// The host's phase for STATE.
inline stx::HostPhase HostPhaseOf(bool session, bool stable_player, bool load_pending) noexcept {
    if (session && stable_player && !load_pending) return stx::HostPhase::world;
    if (load_pending || session) return stx::HostPhase::loading;
    return stx::HostPhase::title;
}

// The host offers its newest save to a partner without the current world (late join, back at its title after a lost
// link, a failed load): only in the world, with nothing being sent, versions equal, the partner's state fresh, at most
// once per kReofferMs.
inline constexpr double kReofferMs = 30000;
struct LateJoinIn {
    bool connected = false;
    bool have_gstate = false;
    double gstate_age_ms = 1e18;
    stx::HostPhase host_phase = stx::HostPhase::title;
    bool new_game_pending = false;
    bool sender_busy = false;
    bool sender_done = false;            // the current offer reached RESULT ok
    std::uint32_t current_counter = 0;   // the current offer's load_counter
    stx::Sha256 current_sha{};
    bool version_mismatch = false;
    stx::GState gstate;
    double since_last_offer_ms = 1e18;
};
enum class LateJoin : std::uint8_t { none, waiting_partner, older_world };
inline LateJoin WantLateJoin(const LateJoinIn& in) noexcept {
    if (!in.connected || !in.have_gstate || in.gstate_age_ms >= 3000 || in.host_phase != stx::HostPhase::world || in.new_game_pending ||
        in.sender_busy || in.version_mismatch || in.gstate.phase == stx::GuestPhase::refused || in.since_last_offer_ms <= kReofferMs)
        return LateJoin::none;
    if (in.gstate.phase == stx::GuestPhase::waiting) return LateJoin::waiting_partner;
    const bool has_current = in.sender_done && in.gstate.loaded_load_counter == in.current_counter && in.gstate.loaded_sha == in.current_sha;
    if (in.gstate.phase == stx::GuestPhase::world && !has_current) return LateJoin::older_world;
    return LateJoin::none;
}

// On a new link session, an offer nobody answered yet (phase offered) for a title load or a late join is stale once the
// host is in the world: cancelled, and the late-join rule offers the newest save instead. Any other running offer is
// announced again (the guest resumes it).
inline bool StaleOnReconnect(stx::HostPhase host_phase, bool offered_unanswered, stx::Reason reason) noexcept {
    return host_phase == stx::HostPhase::world && offered_unanswered &&
           (reason == stx::Reason::title_continue || reason == stx::Reason::title_load || reason == stx::Reason::late_join);
}

// The guest's GSTATE phase as its game really is: a save loaded earlier but the game back at its title = waiting.
inline stx::GuestPhase GuestPhaseOf(stx::GuestPhase receiver_phase, bool at_title, bool in_world) noexcept {
    return receiver_phase == stx::GuestPhase::world && at_title && !in_world ? stx::GuestPhase::waiting : receiver_phase;
}

// The guest's slots: manualsave5 / manualsave6 alternating (never the one just loaded, never an autosave).
inline int NextGuestSlot(int last) noexcept { return last == 5 ? 6 : 5; }

// The guest's title load is called only once its title menu is up. With the guest's title in the game's own menu
// (title_wait.cpp) the mod sees the title page itself: NativeTitleReady, the relabelled title page on screen without a
// break for kNativeTitleSettleMs (the page's first updates keep its black cover; a player pressing CONTINUE that soon
// is normal). Without it (the native title failed its byte checks) time stands in: the title menu comes about 20 s
// after the game starts (four boot logos, no "press any button" screen; notices such as the offline-mode one are dialogs
// on the title page itself) and the mod's first tick is ~5 s after the start, so: kTitleBootMs after the first tick,
// and the session global 0 without a break for kTitleSettleMs (after QuitGame, the title menu is rebuilt after the
// world's teardown). The time rule also stays the backstop when no title page is ever seen. Until then the received
// save waits. first_tick_ms / title_since_ms: when the first tick ran / since when the session has been 0;
// native_since_ms: since when the relabelled title page has been on screen (0 = not now). All on now_ms's clock.
inline constexpr double kTitleBootMs = 25000;
inline constexpr double kTitleSettleMs = 8000;
inline constexpr double kNativeTitleSettleMs = 3000;
inline bool TitleReady(double now_ms, double first_tick_ms, bool at_title, double title_since_ms) noexcept {
    return at_title && now_ms - first_tick_ms >= kTitleBootMs && now_ms - title_since_ms >= kTitleSettleMs;
}
inline bool NativeTitleReady(double now_ms, bool at_title, double native_since_ms) noexcept {
    return at_title && native_since_ms > 0 && now_ms - native_since_ms >= kNativeTitleSettleMs;
}
// Either rule (the guest's title load may start).
inline bool GuestTitleLoadReady(double now_ms, double first_tick_ms, bool at_title, double title_since_ms, double native_since_ms) noexcept {
    return NativeTitleReady(now_ms, at_title, native_since_ms) || TitleReady(now_ms, first_tick_ms, at_title, title_since_ms);
}

// ---- The guest's title screen (title_wait.cpp): the game's own menu shows the session's state on NEW GAME's label.

// The host's name as the game's font can show it: printable ASCII only, at most 16 characters (cut with "..."); anything
// else (empty, non-ASCII: the font may have no glyph) is "the host".
inline std::string SafeHostName(const char* name) {
    std::string out;
    if (!name) return "the host";
    for (const char* p = name; *p; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c < 0x20 || c > 0x7E) return "the host";
        out.push_back(static_cast<char>(c));
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    std::size_t lead = 0;
    while (lead < out.size() && out[lead] == ' ') ++lead;
    out.erase(0, lead);
    if (out.empty()) return "the host";
    if (out.size() > 16) out = out.substr(0, 13) + "...";
    return out;
}

// What the guest's title says, most important first: a version mismatch, our own load of the host's save, the link,
// the transfer, then where the host is. Short: at most 46 characters (the menu item is about that wide).
struct TitleLabelIn {
    std::string host = "the host";   // SafeHostName
    bool connected = false, ever_connected = false;
    bool version_mismatch = false;
    bool loading = false;            // the guest's own load of the host's save runs (or the game took it)
    bool receiving = false;
    std::uint32_t have = 0, size = 0;
    bool no_reply = false;           // linked for a while without the host's session messages
    bool have_host_state = false;
    stx::HostPhase host_phase = stx::HostPhase::title;
    bool new_game_pending = false;
};
inline std::string TitleLabel(const TitleLabelIn& in) {
    const std::string& h = in.host;
    if (in.version_mismatch) return "Game versions differ: update both games";
    if (in.loading) return "Loading " + h + "'s save...";
    if (!in.connected) return (in.ever_connected ? "Reconnecting to " : "Connecting to ") + h + "...";
    if (in.receiving && in.size) {
        const std::uint64_t pct = std::min<std::uint64_t>(100, static_cast<std::uint64_t>(in.have) * 100 / in.size);
        return "Receiving " + h + "'s save: " + std::to_string(pct) + "%";
    }
    if (in.no_reply) return "No reply from " + h + "'s save session";
    if (!in.have_host_state) return "Waiting for " + h + "...";
    if (in.new_game_pending) return "Waiting for " + h + "'s first save";
    switch (in.host_phase) {
        case stx::HostPhase::loading: return "Waiting while " + h + " loads the game";
        case stx::HostPhase::world: return "Joining " + h + "'s game...";
        case stx::HostPhase::title: break;
    }
    return "Waiting for " + h + " to start the game";
}

// The title menu's items (lst_title_menu_list, by element name) the waiting guest's title hides with SetVisible: all but
// NEW GAME (it carries the label) and EXIT GAME (the way out), and the three the data source's bools hide already
// (CONTINUE, LOAD GAME: "has a save"; the PS4->PS5 item: its own bool). An item a later game build adds is hidden too.
inline bool TitleItemHidden(const char* name) {
    if (!name || !*name) return false;
    const std::string n = name;
    return n != "itm_new_game" && n != "itm_exit_game_menu" && n != "itm_continue" && n != "itm_load_game" &&
           n != "itm_load_game_PS4_to_PS5";
}

// "The newest save" (a Retry: autosaves only; a late join or "offer now": any slot) as the host's CURRENT world allows:
// only slots written at or after that world's load (world_ft, FILETIME; 0 = not known: every slot), newest first, at
// most three (one that cannot be read is skipped for the next). None: the current world's own slot (the one the host
// loaded, world_slot; "" = not known), when it is still on disk (in `slots`), and *own_slot = true. An older world's
// newer-looking autosave is never offered for the world the host plays now.
struct SlotTime {
    std::string name;
    std::uint64_t time = 0;   // checkpoint.dat's last write (FILETIME)
};
inline std::vector<std::string> NewestCandidates(std::vector<SlotTime> slots, bool autosave_only, std::uint64_t world_ft, const std::string& world_slot,
                                                 bool* own_slot = nullptr) {
    if (own_slot) *own_slot = false;
    std::vector<SlotTime> ok;
    bool world_there = false;
    for (const SlotTime& s : slots) {
        if (!world_slot.empty() && s.name == world_slot) world_there = true;
        if (autosave_only && s.name.compare(0, 8, "autosave") != 0) continue;
        if (s.time >= world_ft) ok.push_back(s);
    }
    std::sort(ok.begin(), ok.end(), [](const SlotTime& a, const SlotTime& b) { return a.time != b.time ? a.time > b.time : a.name < b.name; });
    std::vector<std::string> out;
    for (std::size_t i = 0; i < ok.size() && i < 3; ++i) out.push_back(ok[i].name);
    if (out.empty() && world_there) {
        out.push_back(world_slot);
        if (own_slot) *own_slot = true;
    }
    return out;
}

// ---------------------------------------------------------------- story follow (round 32 D; docs/coop-session.md "Story follow")
// The host's story (story::Summary: done_crc, which an attempt in progress never moves, and the episode) is watched at 1 Hz
// and at each save start. A change arms the trigger; more changes while it is armed are coalesced (the target moves). The
// host never forces a save: the game's own next save (auto or manual) whose story at its start is the target is offered
// (reason 6), at most one per kStoryMinGapMs (a newer matched save replaces one that waits).
inline constexpr double kStoryMinGapMs = 20000;
inline constexpr double kStoryNoSaveMs = 180000;   // armed this long without a matching save: the host is told (no save forced)
inline std::uint32_t StoryKey(std::uint32_t done_crc, int episode) noexcept {
    return done_crc ^ (static_cast<std::uint32_t>(episode & 0xFF) * 0x9E3779B1u);
}
// Round 32 E (design section 7): a linear section's start, end or move (scene_sync's host area tracker) arms the trigger
// whatever the story (StorySectionArm): the game's next save after it is offered at once (no kStoryMinGapMs), so the guest
// follows into the section, and back out of it, by save. A story that goes back to the partner's then does not disarm it.
enum class SectionArm : std::uint8_t { none = 0, start = 1, end = 2, moved = 3 };
inline const char* SectionArmName(SectionArm a) noexcept {
    return a == SectionArm::start ? "section start" : a == SectionArm::end ? "section end" : a == SectionArm::moved ? "section moved" : "";
}
struct StoryTrigger {
    bool have_base = false;
    std::uint32_t base = 0;     // the story the partner has (the world's start, or the last story offered)
    bool armed = false;
    double armed_ms = 0;
    std::uint32_t target = 0;   // the newest story seen since the arm
    int changes = 0;            // changes coalesced into this arm
    bool snap = false;          // a save started while armed: the story at its start
    std::uint32_t snap_story = 0;
    bool queued = false;        // a matched save waits (the gap, the sender, the partner)
    int q_type = 0, q_index = 0;
    double last_offer_ms = -1e18;
    bool told_no_save = false;
    SectionArm section = SectionArm::none;    // armed by a section edge (round 32 E)
    SectionArm q_section = SectionArm::none;  // the queued save is a section's: no gap
};
enum class StoryEvent : std::uint8_t { none, armed, coalesced, back };
inline StoryEvent StoryObserve(StoryTrigger& t, double now_ms, std::uint32_t story) noexcept {
    if (!t.have_base) {
        t.have_base = true;
        t.base = story;
        return StoryEvent::none;
    }
    if (!t.armed) {
        if (story == t.base) return StoryEvent::none;
        t.armed = true;
        t.armed_ms = now_ms;
        t.target = story;
        t.changes = 1;
        t.snap = false;
        t.told_no_save = false;
        t.section = SectionArm::none;
        return StoryEvent::armed;
    }
    if (story == t.target) return StoryEvent::none;
    if (story == t.base && t.section == SectionArm::none) {   // back where the partner is: nothing to follow
        t.armed = false;
        t.snap = false;
        return StoryEvent::back;
    }
    t.target = story;
    ++t.changes;
    return StoryEvent::coalesced;
}
// The partner's story differs after a story-follow load (its GSTATE story_mismatch): armed again on the current story.
inline void StoryRearm(StoryTrigger& t, double now_ms, std::uint32_t story) noexcept {
    t.have_base = true;
    t.base = ~story;
    t.armed = false;
    StoryObserve(t, now_ms, story);
}
// A section edge: armed on the current story (a save that started before it is not the section's: the snap goes).
inline void StorySectionArm(StoryTrigger& t, double now_ms, std::uint32_t story, SectionArm kind) noexcept {
    if (!t.have_base) {
        t.have_base = true;
        t.base = story;
    }
    if (!t.armed) {
        t.armed = true;
        t.armed_ms = now_ms;
        t.changes = 0;
        t.told_no_save = false;
    }
    t.target = story;
    ++t.changes;
    t.snap = false;
    t.section = kind;
}
// A save started (the save system went busy): the story read at that moment (observed first, so a change and its save in
// the same second still arm).
inline StoryEvent StorySaveStarted(StoryTrigger& t, double now_ms, std::uint32_t story) noexcept {
    const StoryEvent e = StoryObserve(t, now_ms, story);
    if (t.armed) {
        t.snap = true;
        t.snap_story = story;
    }
    return e;
}
// A save finished: true when it is the target's (ok, a manual or auto slot, started while armed with the target's story):
// queued, and the partner's story is the target from now on.
inline bool StorySaveFinished(StoryTrigger& t, bool ok, int type, int index) noexcept {
    const bool match = t.armed && t.snap && t.snap_story == t.target && ok && index >= 0 && (type == 1 || type == 4);
    t.snap = false;
    if (!match) return false;
    t.queued = true;
    t.q_type = type;
    t.q_index = index;
    t.q_section = t.section;
    t.section = SectionArm::none;
    t.base = t.target;
    t.armed = false;
    return true;
}
// The queued save is offered now: the partner can take it and the gap since the last story offer is over (a section's save:
// at once).
inline bool StoryDue(StoryTrigger& t, double now_ms, bool can_send) noexcept {
    if (!t.queued || !can_send) return false;
    if (t.q_section == SectionArm::none && now_ms - t.last_offer_ms < kStoryMinGapMs) return false;
    t.queued = false;
    t.last_offer_ms = now_ms;
    return true;
}
// An announced section entry that did not come (scene_sync: the change did not settle within 3 s; SectionEvents.cancelled):
// its start arm goes. The trigger stays armed, as a plain story arm, only when the story itself has moved off the partner's;
// a section-start save queued meanwhile (written during the change, in the open world) is dropped. True: something dropped.
inline bool StorySectionCancel(StoryTrigger& t, std::uint32_t story) noexcept {
    bool dropped = false;
    if (t.queued && t.q_section == SectionArm::start) {
        t.queued = false;
        t.q_section = SectionArm::none;
        dropped = true;
    }
    if (t.armed && t.section == SectionArm::start) {
        t.section = SectionArm::none;
        dropped = true;
        if (story == t.base) {
            t.armed = false;
            t.snap = false;
        }
    }
    return dropped;
}
inline bool StoryNoSave(StoryTrigger& t, double now_ms) noexcept {
    if (!t.armed || t.told_no_save || now_ms - t.armed_ms < kStoryNoSaveMs) return false;
    t.told_no_save = true;
    return true;
}

// The guest's gate for a story-follow load (in the world only): the first reason its game is not in a clean state, or
// nullptr. A cutscene first (roomoutfit::CutsceneState: the playable private room is not one, it is "PrivateRoom"), then
// the DSGameState flags (current | requested) that a load must not cut into, a load or setup, a ride.
inline const char* StoryFollowBlock(std::uint64_t gs, bool gs_ok, bool loading, bool carried) noexcept {
    if (!gs_ok) return "no game state";
    if (roomoutfit::CutsceneState(gs)) return (gs & roomoutfit::kGsMovie) ? "Movie" : (gs & roomoutfit::kGsInGameCut) ? "InGameCutscene" : "Cutscene";
    struct Bit {
        int bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {
        {13, "GameOver"},   {14, "Faint"},       {17, "Annihilation"},     {15, "BossBattle"},       {16, "AfterBeatBoss"},
        {10, "StrideAreaEvent"}, {11, "Result"},  {12, "FastTravel"},       {29, "AreaChanging"},     {22, "Loading"},
        {26, "Setup"},      {28, "SystemPause"}, {20, "InGameActing"},     {8, "Subspace"},          {9, "KnotSpace"},
        {0, "TerminalOperation"}, {1, "TerminalOperationSimple"}, {2, "PauseMenu"}, {3, "PrivateRoom"}, {39, "StayPrivateRoom"},
        {5, "HandcuffDevice"},   // the cuff menu (the pad's START; run 20261128-145520)
    };
    for (const Bit& b : kBits)
        if (gs & (1ull << b.bit)) return b.name;
    if (loading) return "Loading";
    if (carried) return "riding";
    return nullptr;
}
// The never-cut-into set, for the cap (story_follow_wait_s) and for the re-check just before the load call: the first
// reason, or nullptr. Without the game state nothing is known (no cutscene check is possible): never loaded then. A
// cutscene; the states that end in the game's own load or retry (KnotSpace 9, FastTravel 12, GameOver 13, Faint 14,
// Annihilation 17); a load, a setup or an area change (22, 26, 29); LoadOrSetup.
inline const char* StoryCapBlock(std::uint64_t gs, bool gs_ok, bool loading) noexcept {
    if (!gs_ok) return "no game state";
    if (roomoutfit::CutsceneState(gs)) return (gs & roomoutfit::kGsMovie) ? "Movie" : (gs & roomoutfit::kGsInGameCut) ? "InGameCutscene" : "Cutscene";
    struct Bit {
        int bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {
        {13, "GameOver"}, {14, "Faint"}, {17, "Annihilation"}, {12, "FastTravel"}, {9, "KnotSpace"}, {29, "AreaChanging"}, {22, "Loading"}, {26, "Setup"},
    };
    for (const Bit& b : kBits)
        if (gs & (1ull << b.bit)) return b.name;
    if (loading) return "Loading";
    return nullptr;
}
// Load now: clean for kStoryCleanMs and the banner up for kStoryBannerMs; or past the cap (story_follow_wait_s) unless a
// cutscene or a load runs (those are never cut into: the caller passes StoryCapBlock != nullptr as `cutscene`).
inline constexpr double kStoryCleanMs = 3000;
inline constexpr double kStoryBannerMs = 5000;
enum class StoryGate : std::uint8_t { wait, load, load_cap };
inline StoryGate StoryFollowGate(double now_ms, double since_ms, double clean_since_ms, double cap_ms, bool cutscene, bool loading) noexcept {
    if (clean_since_ms > 0 && now_ms - clean_since_ms >= kStoryCleanMs && now_ms - since_ms >= kStoryBannerMs) return StoryGate::load;
    if (now_ms - since_ms >= cap_ms && !cutscene && !loading) return StoryGate::load_cap;
    return StoryGate::wait;
}

}  // namespace st::coop::rules
