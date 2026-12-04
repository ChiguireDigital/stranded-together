// Story tools (docs/dev-tools.md "Story tools"), the pure part: the episodes, the mission states, the episode hash the game
// keeps in its CurrentEpisodeHashFact, the summary line, the [Slot] text of a save, and which session may load a story
// point. No game memory, no Windows: unit-tested in tests/story_rules_tests.cpp. The game side is story_state.cpp.
//
// The rule (a hard one): reading the story state is allowed everywhere the dev tools are on. Loading a story point
// replaces the world a save keeps, so it runs only in a game whose saves are sandboxed (the launcher's Local test with a
// test save, a hidden run), never in a session that plays on a real save, and never on a host-held save session's guest
// (the host's game holds the world: the host loads, M1 brings the guest along).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "dev_rules.hpp"

namespace st::storyrules {

// ---------------------------------------------------------------- episodes (ds/mission/system/mission_goals.core Episodes[])
inline constexpr int kEpisodeCount = 16;  // 0 = the prologue, 1..15
inline const char* EpisodeName(int i) noexcept {
    static const char* const kNames[kEpisodeCount] = {
        "Prologue: Porter", "Bridget",  "Amelie",   "Fragile",        "Unger",   "Mama",      "Deadman", "Clifford",
        "Heartman",         "Higgs",    "Die-Hardman", "Clifford Unger", "Bridges", "Sam Strand", "Lou",   "Tomorrow is in Your Hands",
    };
    return i >= 0 && i < kEpisodeCount ? kNames[i] : "?";
}
// "Prologue" / "Episode 2" (the short label of the page and the log).
inline void EpisodeLabel(int i, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    if (i == 0) std::snprintf(out, cap, "Prologue");
    else if (i > 0 && i < kEpisodeCount) std::snprintf(out, cap, "Episode %d", i);
    else std::snprintf(out, cap, "episode unknown");
}

// The value the game writes into CurrentEpisodeHashFact for an episode resource (SetEpisode 0x14335F3A0, read back by the
// getter 0x14333C820): the SSE4.2 crc32 instruction (CRC-32C, reflected 0x82F63B78) over the GUID's two little-endian
// qwords, start value 0, no final inversion.
inline std::uint32_t Crc32cByte(std::uint32_t crc, std::uint8_t b) noexcept {
    crc ^= b;
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
    return crc;
}
inline std::uint32_t Crc32cU64(std::uint32_t crc, std::uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) crc = Crc32cByte(crc, static_cast<std::uint8_t>(v >> (8 * i)));
    return crc;
}
inline std::uint32_t EpisodeHash(std::uint64_t guid_lo, std::uint64_t guid_hi) noexcept { return Crc32cU64(Crc32cU64(0, guid_lo), guid_hi); }

// The episode from the two facts: the index fact when it holds 0..15; -2 (SetEpisode / ClearEpisode leave it so) or
// anything else: the hash fact matched against the Episodes array's hashes. -1 when neither says.
inline int ResolveEpisode(std::int32_t index_fact, std::uint32_t hash_fact, const std::uint32_t* hashes, int count) noexcept {
    if (index_fact >= 0 && index_fact < kEpisodeCount) return index_fact;
    if (!hash_fact || !hashes) return -1;
    for (int i = 0; i < count && i < kEpisodeCount; ++i)
        if (hashes[i] == hash_fact) return i;
    return -1;
}

// ---------------------------------------------------------------- missions (DSMissionInfo +0x2C, EDSMissionState)
inline const char* MissionStateName(std::uint16_t s) noexcept {
    switch (s) {
        case 0: return "invalid";
        case 1: return "available";
        case 2: return "ready";
        case 4: return "in progress";
        case 8: return "failed";
        case 16: return "done";
        case 32: return "cancelled";
        case 64: return "not available";
        case 128: return "returned";
        case 256: return "used";
        case 512: return "missing";
        case 1024: return "consigned";
        case 2048: return "complete (automation)";
        default: return "?";
    }
}
inline constexpr std::uint16_t kStateProgress = 4, kStateSuccess = 16;
// DSMissionInfo +0x2A: EDSMissionOrderState, the order's story progress (CountCompletedMissions 0x1433CBD90 counts == 4).
// +0x2C above is the current attempt's state (Progress while the order is being played).
inline constexpr std::uint8_t kOrderNotStarted = 1, kOrderNotCompleted = 2, kOrderCompleted = 4;
inline const char* OrderStateName(std::uint8_t s) noexcept {
    switch (s) {
        case 0: return "none";
        case kOrderNotStarted: return "not started";
        case kOrderNotCompleted: return "started";
        case kOrderCompleted: return "completed";
        default: return "?";
    }
}

// What future story sync can compare: one per game, read by story_state.cpp. `crc` folds every (MissionId, order state,
// state) of the game's main/sub list in its order, so two games at the same story point have the same value.
struct Summary {
    bool valid = false;
    int episode = -1;                 // 0 prologue .. 15; -1 unknown
    std::int32_t index_fact = -3;     // CurrentEpisodeIndexFact as read (-2: the hash fact decides)
    std::uint32_t hash_fact = 0;      // CurrentEpisodeHashFact as read
    int main_total = 0, main_done = 0, sub_total = 0, sub_done = 0;  // done = order state completed
    int main_started = 0;             // main orders started, not completed (order state 2)
    int available = 0;                // missions in state available / ready (+0x2C 1 / 2)
    int highest_done_order = 0;       // the highest Order No. of a completed main order
    static constexpr int kMaxProgress = 6;
    int progress_count = 0;           // missions in progress (main and sub)
    int progress_order[kMaxProgress] = {};
    std::uint64_t progress_id[kMaxProgress] = {};
    bool progress_main[kMaxProgress] = {};
    std::uint32_t crc = 0;
    // Story follow (round 32 D): a CRC-32C over (id, completed) only, so an attempt in progress (order state 2, mission state)
    // does not move it; completed_count = main_done + sub_done.
    std::uint32_t done_crc = 0;
    int completed_count = 0;
};
inline std::uint32_t FoldDone(std::uint32_t crc, std::uint64_t id, bool completed) noexcept {
    return Crc32cByte(Crc32cU64(crc, id), completed ? 1 : 0);
}
inline std::uint32_t FoldState(std::uint32_t crc, std::uint64_t id, std::uint8_t order_state, std::uint16_t state) noexcept {
    return Crc32cU64(Crc32cU64(crc, id), (static_cast<std::uint64_t>(order_state) << 16) | state);
}
inline void AddProgress(Summary& s, std::uint64_t id, int order, bool main) noexcept {
    if (s.progress_count >= Summary::kMaxProgress) return;
    s.progress_id[s.progress_count] = id;
    s.progress_order[s.progress_count] = order;
    s.progress_main[s.progress_count] = main;
    ++s.progress_count;
}
inline bool SameStory(const Summary& a, const Summary& b) noexcept {
    return a.valid == b.valid && a.episode == b.episode && a.crc == b.crc && a.main_done == b.main_done && a.sub_done == b.sub_done &&
           a.main_started == b.main_started && a.progress_count == b.progress_count;
}

// One line: Episode 2 "Amelie" | in progress: Order 5 (main, id 60) | main done 4/48 (highest Order 4, 1 started), sub done 0/34 |
// crc 0x...
inline std::size_t FormatSummary(const Summary& s, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!s.valid) {
        std::snprintf(out, cap, "no story state (not in a world)");
        return std::strlen(out);
    }
    char ep[24];
    EpisodeLabel(s.episode, ep, sizeof(ep));
    char prog[200] = {};
    std::size_t p = 0;
    for (int i = 0; i < s.progress_count && p + 1 < sizeof(prog); ++i) {
        const int k = std::snprintf(prog + p, sizeof(prog) - p, "%sOrder %d (%s, id %llu)", i ? ", " : "", s.progress_order[i],
                                    s.progress_main[i] ? "main" : "sub", static_cast<unsigned long long>(s.progress_id[i]));
        if (k < 0) break;
        p += static_cast<std::size_t>(k) < sizeof(prog) - p ? static_cast<std::size_t>(k) : sizeof(prog) - p - 1;
    }
    std::snprintf(out, cap, "%s \"%s\" | in progress: %s | main done %d/%d (highest Order %d, %d started), sub done %d/%d | crc 0x%08X", ep,
                  EpisodeName(s.episode), s.progress_count ? prog : "none", s.main_done, s.main_total, s.highest_done_order, s.main_started,
                  s.sub_done, s.sub_total, s.crc);
    return std::strlen(out);
}

// ---------------------------------------------------------------- story points (a save library, docs/dev-tools.md)
// tools/testenv/Story-Library.ps1 -Pack writes library entry NN as manualsave(10 + NN) of a seed folder (testenv-saves\
// story-pack): the hidden runs' -SeedSaves and the launcher's Local test test save. M1's guest uses manualsave5 / 6.
inline constexpr int kPackFirstSlot = 10, kPackSlots = 10;
inline constexpr int kMaxManualSlot = 22;  // the game's manual slots: manualsave0 .. manualsave22
inline bool ValidLoadSlot(int slot) noexcept { return slot >= 0 && slot <= kMaxManualSlot; }

inline constexpr const char* kLoadRealReason =
    "refused: this game plays on its real save; loading a story point would replace your progress at the next autosave (use the "
    "launcher's Local test with a test save, or a hidden run)";
inline constexpr const char* kLoadGuestReason =
    "refused on the guest: the host's game holds the world (load the story point on the host; its load comes to you)";

inline devrules::Verdict DecideLoad(const devrules::Session& s) noexcept {
    devrules::Verdict v;
    if (!s.enabled) return v.why = devrules::kOffReason, v;
    if (s.role == 2 && s.host_save) return v.why = kLoadGuestReason, v;
    if (!s.saves_redirected) return v.why = kLoadRealReason, v;
    v.route = s.role == 1 && s.host_save ? devrules::Route::local : devrules::Route::local_only;
    return v;
}

// ---------------------------------------------------------------- story jumps (docs/dev-tools.md "Story jump tools")
// Two tiers over DecideLoad: sandbox (story_save, story_area, story_order 1/5, story_episode, story_cut, story_movie) and
// lab (story_order 2 / 4: they fake an order result the game may report online). lab_ok = a hidden run, or story_lab=1 in
// session.ini. Reading (story_order 0, story_cut 0 / 4, story_area -2) needs only the dev tools on.
enum class JumpTier : std::uint8_t { sandbox, lab };
inline constexpr const char* kJumpRealReason =
    "refused: this game plays on its real save; a story jump changes what the next autosave keeps (use the launcher's Local "
    "test with a test save, or a hidden run)";
inline constexpr const char* kJumpGuestReason =
    "refused on the guest: the host's game holds the world (jump on the host; story follow brings its next save to you)";
inline constexpr const char* kJumpLabReason =
    "refused: lab tool, it fakes an order result the game may report online (hidden runs, or story_lab=1 in session.ini)";

inline devrules::Verdict DecideJump(const devrules::Session& s, JumpTier t, bool lab_ok) noexcept {
    devrules::Verdict v = DecideLoad(s);
    if (!v.ok()) {
        if (v.why == kLoadRealReason) v.why = kJumpRealReason;
        if (v.why == kLoadGuestReason) v.why = kJumpGuestReason;
        return v;
    }
    if (t == JumpTier::lab && !lab_ok) return devrules::Verdict{devrules::Route::refused, kJumpLabReason};
    return v;
}
// The host of a host-held save session jumps alone (the guest follows only the next offered save): logged once.
inline bool JumpIsHostOnly(const devrules::Session& s) noexcept { return s.enabled && s.role == 1 && s.host_save; }

// The area table (0x143EA5A60, {world name, area} x 13; RequestSwitchArea refuses any other). 300 (_l300_area03) is a
// stub world: refused.
inline constexpr int kAreaCount = 13;
inline constexpr std::uint16_t kAreas[kAreaCount] = {0, 100, 200, 300, 400, 500, 510, 520, 600, 700, 1100, 1200, 1400};
inline constexpr std::uint16_t kNoArea = 0xFFFF;  // the area manager's +0x4C while no change is pending
inline bool KnownArea(int area) noexcept {
    for (std::uint16_t a : kAreas)
        if (a == area) return true;
    return false;
}
inline bool ValidJumpArea(int area) noexcept { return KnownArea(area) && area != 300; }
// The game's world name (the table's strings) and what it is in the story.
inline const char* AreaWorld(int area) noexcept {
    switch (area) {
        case 0: return "_l000_area00";
        case 100: return "_l100_area01";
        case 200: return "_l200_area02";
        case 300: return "_l300_area03";
        case 400: return "_l400_area04";
        case 500: return "_l500_warrior01";
        case 510: return "_l510_warrior02";
        case 520: return "_l520_warrior03";
        case 600: return "_l600_beach01";
        case 700: return "_l700_frange01";
        case 1100: return "nm01";
        case 1200: return "nm02";
        case 1400: return "nm04";
        default: return "?";
    }
}
// Where a forward area jump lands Sam (the arrival transform the game's own ChangeArea node sets). The linear worlds have no
// designed spawn: their only AIMarker is P_1, a placeholder at (0, 0, 1990), and with no arrival the spawn put Sam ~100 m under
// the WW1 terrain (run 20261128-123913). These are the game's own mission locators on the ground (Z-up, read from the
// archive), +1 m on Z; the spawn adds 0.2 more. Other areas: none (the game's spawn, as before).
struct ArrivalPose {
    double pos[3];
    float rot[9];  // Col0, Col1, Col2 (the WorldTransform layout after the position)
    const char* locator;
};
inline bool ArrivalPoint(int area, ArrivalPose* out) noexcept {
    constexpr float kId[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float* rot = kId;
    constexpr float kYaw36[9] = {0.809017f, 0.587785f, 0, -0.587785f, 0.809017f, 0, 0, 0, 1};
    switch (area) {
        case 500: *out = {{-4.907, -65.943, 86.434 + 1.0}, {}, "00320_marker_cliff_area_05"}; rot = kYaw36; break;
        case 510: *out = {{59.351, 91.847, 103.094 + 1.0}, {}, "locator_00500_marker_gate"}; break;
        case 520: *out = {{134.859, -76.338, 150.435 + 1.0}, {}, "locator_00630_marker_cliff_01"}; break;
        case 600: *out = {{10.154, 21.786, 102.252 + 1.0}, {}, "locator_00650_knot_space_sam_position"}; break;
        default: return false;
    }
    for (int i = 0; i < 9; ++i) out->rot[i] = rot[i];
    return true;
}
// Round 35 rematch: story_area <area> <preset> lands at a named locator instead of ArrivalPoint's (scenarios write the name,
// "story_area 600 b01"; the automation parser turns it into the preset number, the menu takes the number). 0 = none (the
// area's own ArrivalPoint, unchanged). Preset 1 b01 = ch_area_locator_b01_from_04_m00610 (ds/resident/area_change_locators;
// the private room's Sleep graph input 35 next to M20615): (-694.44, 165.39, 102.98), Col0 (-0.998, -0.061), Beach01 only,
// ~133 m from the cs07_00800 origin (-596, 75, 60). +1 m on Z as ArrivalPoint's.
inline constexpr int kArrivalPresetCount = 1;
inline int ArrivalPresetId(const char* name) noexcept {  // "b01" -> 1, "none" / "0" -> 0, -1 unknown
    if (!name) return -1;
    if (std::strcmp(name, "none") == 0 || std::strcmp(name, "0") == 0) return 0;
    if (std::strcmp(name, "b01") == 0) return 1;
    return -1;
}
inline const char* ArrivalPresetName(int preset) noexcept { return preset == 1 ? "b01" : preset == 0 ? "none" : "?"; }
// The pose of `preset` for a jump to `area`: true and *out; false when the preset is unknown or not for that area (`why`).
inline bool ArrivalPresetPoint(int area, int preset, ArrivalPose* out, const char** why) noexcept {
    if (why) *why = nullptr;
    if (preset == 1) {
        if (area != 600) {
            if (why) *why = "preset b01 is a Beach01 locator: area 600 only";
            return false;
        }
        constexpr float c = -0.99814f, s = -0.06101f;  // Col0 (-0.998, -0.061) normalised; Col1 = Col0 turned +90 degrees; Col2 up
        *out = {{-694.44, 165.39, 102.98 + 1.0}, {c, s, 0, -s, c, 0, 0, 0, 1}, "ch_area_locator_b01_from_04_m00610"};
        return true;
    }
    if (why) *why = "unknown arrival preset (1 b01)";
    return false;
}
// After the 3 s stand: Sam fell (no ground at the pose) when he is more than 3 m under it.
inline bool ArrivalFell(double target_z, double z) noexcept { return z < target_z - 3.0; }
inline const char* AreaName(int area) noexcept {
    switch (area) {
        case 0: return "area00";
        case 100: return "East (area01)";
        case 200: return "Central (area02)";
        case 300: return "area03 (stub)";
        case 400: return "West (area04)";
        case 500: return "WW1";
        case 510: return "WW2";
        case 520: return "Vietnam";
        case 600: return "Beach/Higgs/Ending";
        case 700: return "Frange";
        case 1100: return "nm01";
        case 1200: return "nm02";
        case 1400: return "nm04";
        default: return "?";
    }
}
// The area a jump may go to, from the user's number: why it is refused, or nullptr.
inline const char* AreaJumpRefusal(int target, int current) noexcept {
    if (!KnownArea(target)) return "not a known area";
    if (target == 300) return "area 300 is a stub world";
    if (target == current) return "same area";
    return nullptr;
}

// ---------------------------------------------------------------- orders: may this one start? (story_order 1)
// The linear-world orders the game starts from another order's area (m320 WW1, m500 WW2, m615 / m630 Vietnam / Beach, m650):
// no capacity or area refusal for them (DSMission data, docs/dev-tools.md "Story jump tools").
inline bool OrderSkipsCapacity(std::uint64_t id) noexcept { return id == 320 || id == 500 || id == 615 || id == 630; }
inline bool OrderSkipsArea(std::uint64_t id) noexcept { return OrderSkipsCapacity(id) || id == 650; }
inline constexpr std::uint16_t kStateComplete = 0x800;  // EDSMissionState 2048 (the attempt the game's automation leaves)
inline bool AttemptRunning(std::uint16_t attempt) noexcept { return attempt == kStateProgress || attempt == kStateComplete; }

struct OrderStartIn {
    int order_no = 0;
    std::uint64_t id = 0;
    std::uint8_t order_state = 0;   // +0x2A
    std::uint16_t attempt = 0;      // +0x2C
    int other_running_order = 0;    // another main order with attempt 4 / 0x800 (its Order No.), 0 = none
    int start_area = -1;            // the order point's area, -1 unknown
    int current_area = -1;          // the area manager's +0x48, -1 unknown
};
// true when the start may be requested; else `why` says why (the page and the log).
inline bool OrderStartCheck(const OrderStartIn& in, char* why, std::size_t cap) noexcept {
    if (why && cap) why[0] = 0;
    auto say = [&](const char* fmt, int a, int b) {
        if (why && cap) std::snprintf(why, cap, fmt, a, b, b);
        return false;
    };
    if (in.order_state == kOrderCompleted) return say("Order %d is completed in this save; load an earlier story point", in.order_no, 0);
    if (in.attempt >= 2) return say("Order %d is already running (attempt state %d)", in.order_no, in.attempt);
    if (in.other_running_order > 0 && in.other_running_order != in.order_no && !OrderSkipsCapacity(in.id))
        return say("Order %d is in progress; complete it or load a point", in.other_running_order, 0);
    if (in.start_area >= 0 && in.current_area >= 0 && in.start_area != in.current_area && !OrderSkipsArea(in.id))
        return say("Order %d starts in area %d; story_area %d first", in.order_no, in.start_area);
    return true;
}
// Round 35 S2, story_order_id <op> <id> (route C: a mission by its id, 0x14333B210): ops 0 log, 5 go to its order point, 1 start
// only (never 2 complete or 4 fail: those fake a result the game may report online); the id a whole number 1 .. 2^32 - 1.
inline constexpr bool OrderIdOpOk(int op) noexcept { return op == 0 || op == 1 || op == 5; }
inline constexpr bool OrderIdOk(double id) noexcept { return id >= 1.0 && id <= 4294967295.0 && static_cast<double>(static_cast<std::uint64_t>(id)) == id; }

// Round 35 rematch, story_scene <op> <id>: a mission's large scene by its mission id (ActivateMissionLargeScene 0x1433C7010:
// the SceneActivationFact in DSMissionSceneContext). 0 log (read only), 1 on, 2 off. Same id rule as story_order_id.
inline constexpr bool SceneOpOk(int op) noexcept { return op == 0 || op == 1 || op == 2; }
// The ops that write (1 / 2): sandbox tier, never on the guest. 0 logs (also sandbox tier, never on the guest: its
// IsRunningMissionLargeScene read is skipped while the game's scene list is still empty, so the game's lazy fill is not run).
inline constexpr bool SceneOpWrites(int op) noexcept { return op == 1 || op == 2; }
// The missions whose large scene story_scene 1 / 2 may write, with the area that scene is in (ds/mission data: 615 and 20615
// Beach01, 600; 20610 Nm04, 1400). -1: never (every other id, so every ranking 25xxx / category-3 mission).
inline constexpr int SceneWriteArea(std::uint64_t id) noexcept { return id == 615 || id == 20615 ? 600 : id == 20610 ? 1400 : -1; }
struct SceneWriteIn {
    int op = 0;                 // 1 on, 2 off
    std::uint64_t id = 0;
    bool info_ok = false;       // the order's info read (attempt +0x2C)
    std::uint16_t attempt = 0;
    int current_area = -1;      // the area manager's +0x48, -1 unknown
    bool boss_battle = false;   // gs bit 15
    bool higgs_fight = false;   // gs bit 34
};
// Why story_scene 1 / 2 is refused in this state, or nullptr. On: only inside the mission's own running order (attempt 4 /
// 0x800), in the scene's area, with BossBattle held (route 1 step 3), so the shared scene fact (615 and 20615 share
// ldfp_00615_mission_scene_condition) is never set with no mission running. Off: never under a running order or a boss
// fight (the scene would unload under a live boss actor or cutscene); scenarios end with quit instead.
inline const char* SceneWriteRefusal(const SceneWriteIn& in) noexcept {
    const int area = SceneWriteArea(in.id);
    if (area < 0) return "story_scene 1 / 2 writes only 615, 20615 or 20610 (never a ranking 25xxx mission)";
    if (!in.info_ok) return "the order's info is unreadable";
    if (in.op == 1) {
        if (!AttemptRunning(in.attempt)) return "its order is not running (story_order_id 1 first: attempt 4 or 0x800)";
        if (in.current_area != area) return area == 600 ? "not in its scene's area (600)" : "not in its scene's area (1400)";
        if (!in.boss_battle) return "BossBattle (gs bit 15) is not set: the order does not hold its boss fight";
        return nullptr;
    }
    if (in.op == 2) {
        if (in.boss_battle || in.higgs_fight) return "a boss fight is on (BossBattle / HiggsFight): never unload the scene under it; quit instead";
        if (AttemptRunning(in.attempt)) return "its order is running: never unload the scene under it; quit instead (no save)";
        return nullptr;
    }
    return "story_scene: 1 on or 2 off";
}
// The mission's ObjectUUID in memory order (GGUUID: data1..3 little-endian, data4 as is), the fallback when the mission is not
// in the Order list (the resource's own +8 is used first). ds/mission data (names and GUIDs only): 615 8043b3b9-8b87-d543-
// 82ae-8977a0c80d7b, 20615 d2dc90c2-d7c8-6a4e-b170-12f286b9ad50, 20610 5ac2a802-ddcd-e842-ba55-761c68e6625c. Every use is
// checked by the game's own GUID lookup (0x14333B970) and the found resource's id (+0x38).
inline bool MissionGuidOf(std::uint64_t id, std::uint8_t (&out)[16]) noexcept {
    static constexpr std::uint8_t k615[16] = {0xB9, 0xB3, 0x43, 0x80, 0x87, 0x8B, 0x43, 0xD5, 0x82, 0xAE, 0x89, 0x77, 0xA0, 0xC8, 0x0D, 0x7B};
    static constexpr std::uint8_t k20615[16] = {0xC2, 0x90, 0xDC, 0xD2, 0xC8, 0xD7, 0x4E, 0x6A, 0xB1, 0x70, 0x12, 0xF2, 0x86, 0xB9, 0xAD, 0x50};
    static constexpr std::uint8_t k20610[16] = {0x02, 0xA8, 0xC2, 0x5A, 0xCD, 0xDD, 0x42, 0xE8, 0xBA, 0x55, 0x76, 0x1C, 0x68, 0xE6, 0x62, 0x5C};
    const std::uint8_t* g = id == 615 ? k615 : id == 20615 ? k20615 : id == 20610 ? k20610 : nullptr;
    if (!g) return false;
    std::memcpy(out, g, 16);
    return true;
}
// "d2dc90c2-d7c8-6a4e-b170-12f286b9ad50" from the memory-order bytes (out at least 37 bytes).
inline void GuidText(const std::uint8_t (&g)[16], char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6], g[8], g[9],
                  g[10], g[11], g[12], g[13], g[14], g[15]);
}

// ---------------------------------------------------------------- the [Slot] text of a checkpoint.dat
// Three 8-byte decimal sizes (ini, PNG, data), then the ini ("Key = Value" lines, values URL-encoded: %22, %0A).
struct SlotText {
    char title[128] = {};
    char detail[128] = {};
};
// %XX and '+' decoded; control characters (the %0A line breaks) become " / " between non-empty parts.
inline void UrlDecodeLine(const char* in, std::size_t n, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::size_t o = 0;
    bool pending_sep = false;
    auto hex = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (std::size_t i = 0; i < n && in[i]; ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == '%' && i + 2 < n && hex(in[i + 1]) >= 0 && hex(in[i + 2]) >= 0) {
            c = static_cast<unsigned char>(hex(in[i + 1]) * 16 + hex(in[i + 2]));
            i += 2;
        } else if (c == '+') {
            c = ' ';
        }
        if (c < 0x20) {
            pending_sep = o > 0;
            continue;
        }
        if (c > 0x7E) c = '?';
        if (pending_sep) {
            for (const char* s = " / "; *s && o + 1 < cap; ++s) out[o++] = *s;
            pending_sep = false;
        }
        if (o + 1 < cap) out[o++] = static_cast<char>(c);
    }
    out[o] = 0;
}
// false when the bytes are not a checkpoint.dat header (the sizes, the "[Slot]" line).
inline bool ParseSlotText(const std::uint8_t* data, std::size_t size, SlotText* out) noexcept {
    if (!data || !out || size < 24 + 6) return false;
    *out = SlotText{};
    std::size_t ini = 0;
    for (int i = 0; i < 8 && data[i] >= '0' && data[i] <= '9'; ++i) ini = ini * 10 + (data[i] - '0');
    if (ini < 6 || ini > 64 * 1024) return false;
    const char* p = reinterpret_cast<const char*>(data + 24);
    const std::size_t n = ini < size - 24 ? ini : size - 24;
    if (n < 6 || std::memcmp(p, "[Slot]", 6) != 0) return false;
    for (std::size_t i = 0; i < n;) {
        std::size_t e = i;
        while (e < n && p[e] != '\n' && p[e] != '\r') ++e;
        const char* line = p + i;
        const std::size_t len = e - i;
        const char* eq = static_cast<const char*>(std::memchr(line, '=', len));
        if (eq) {
            std::size_t klen = static_cast<std::size_t>(eq - line);
            while (klen && line[klen - 1] == ' ') --klen;
            const char* val = eq + 1;
            while (val < line + len && *val == ' ') ++val;
            const std::size_t vlen = static_cast<std::size_t>(line + len - val);
            if (klen == 5 && std::memcmp(line, "Title", 5) == 0) UrlDecodeLine(val, vlen, out->title, sizeof(out->title));
            else if (klen == 6 && std::memcmp(line, "Detail", 6) == 0) UrlDecodeLine(val, vlen, out->detail, sizeof(out->detail));
        }
        i = e + 1;
    }
    return out->title[0] != 0;
}

}  // namespace st::storyrules
