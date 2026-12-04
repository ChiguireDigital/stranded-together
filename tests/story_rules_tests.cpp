// Story tools' pure part (native/mod/story_rules.hpp): the episode names and labels, the episode hash (CRC-32C as the game's
// crc32 instruction computes it), the episode from the two facts, the mission states, the summary line and its state fold,
// the story-point load rule for every session kind, and the [Slot] text of a checkpoint.dat. No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>

#include "story_catalogue.hpp"
#include "scene_rules.hpp"
#include "story_rules.hpp"

using namespace st::storyrules;
using st::devrules::Route;
using st::devrules::Session;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

Session S(bool enabled, bool redirected, int role, bool host_save) {
    Session s;
    s.enabled = enabled;
    s.saves_redirected = redirected;
    s.role = role;
    s.host_save = host_save;
    return s;
}

void TestEpisodes() {
    CHECK(std::strcmp(EpisodeName(0), "Prologue: Porter") == 0);
    CHECK(std::strcmp(EpisodeName(2), "Amelie") == 0);
    CHECK(std::strcmp(EpisodeName(15), "Tomorrow is in Your Hands") == 0);
    CHECK(std::strcmp(EpisodeName(16), "?") == 0 && std::strcmp(EpisodeName(-1), "?") == 0);
    char b[24];
    EpisodeLabel(0, b, sizeof(b));
    CHECK(std::strcmp(b, "Prologue") == 0);
    EpisodeLabel(9, b, sizeof(b));
    CHECK(std::strcmp(b, "Episode 9") == 0);
    EpisodeLabel(-1, b, sizeof(b));
    CHECK(std::strcmp(b, "episode unknown") == 0);
}

void TestCrc() {
    // the CRC-32C check value: "123456789" with the usual start ~0 and final inversion is 0xE3069283
    std::uint32_t c = 0xFFFFFFFFu;
    for (const char* p = "123456789"; *p; ++p) c = Crc32cByte(c, static_cast<std::uint8_t>(*p));
    CHECK((c ^ 0xFFFFFFFFu) == 0xE3069283u);
    // the qword step is the eight bytes little-endian (as the crc32 r64 instruction)
    const std::uint64_t v = 0x0807060504030201ull;
    std::uint32_t b = 0x12345678u;
    for (int i = 1; i <= 8; ++i) b = Crc32cByte(b, static_cast<std::uint8_t>(i));
    CHECK(Crc32cU64(0x12345678u, v) == b);
    CHECK(Crc32cU64(0, 0) == 0);  // start 0, no inversion: zero stays zero
    CHECK(EpisodeHash(1, 2) == Crc32cU64(Crc32cU64(0, 1), 2));
    CHECK(EpisodeHash(1, 2) != EpisodeHash(2, 1));
}

void TestResolve() {
    const std::uint32_t h[4] = {0x11u, 0x22u, 0x33u, 0x44u};
    CHECK(ResolveEpisode(3, 0x11u, h, 4) == 3);    // the index fact wins when it holds 0..15
    CHECK(ResolveEpisode(0, 0, h, 4) == 0);
    CHECK(ResolveEpisode(-2, 0x33u, h, 4) == 2);   // -2: SetEpisode / ClearEpisode left it; the hash decides
    CHECK(ResolveEpisode(-2, 0x99u, h, 4) == -1);  // an unknown hash
    CHECK(ResolveEpisode(-2, 0, h, 4) == -1);      // ClearEpisode: hash 0
    CHECK(ResolveEpisode(16, 0x44u, h, 4) == 3);   // out of range index: the hash
    CHECK(ResolveEpisode(-2, 0x44u, nullptr, 4) == -1);
    CHECK(ResolveEpisode(-2, 0x44u, h, 3) == -1);  // only the first `count` hashes count
}

void TestStates() {
    CHECK(std::strcmp(MissionStateName(4), "in progress") == 0);
    CHECK(std::strcmp(MissionStateName(16), "done") == 0);
    CHECK(std::strcmp(MissionStateName(64), "not available") == 0);
    CHECK(std::strcmp(MissionStateName(3), "?") == 0);
    static_assert(kStateProgress == 4 && kStateSuccess == 16, "EDSMissionState Progress / Success");
}

void TestSummary() {
    Summary s;
    char line[320];
    FormatSummary(s, line, sizeof(line));
    CHECK(std::strcmp(line, "no story state (not in a world)") == 0);
    s.valid = true;
    s.episode = 2;
    s.main_total = 48, s.main_done = 4, s.sub_total = 34, s.sub_done = 1, s.highest_done_order = 4, s.main_started = 1;
    AddProgress(s, 60, 5, true);
    AddProgress(s, 65, 6, false);
    s.crc = 0xABCDEF01u;
    FormatSummary(s, line, sizeof(line));
    CHECK(std::strcmp(line, "Episode 2 \"Amelie\" | in progress: Order 5 (main, id 60), Order 6 (sub, id 65) | main done 4/48 (highest Order 4, "
                            "1 started), sub done 1/34 | crc 0xABCDEF01") == 0);
    char small[16];
    CHECK(FormatSummary(s, small, sizeof(small)) == 15);  // truncated, terminated
    for (int i = 0; i < 10; ++i) AddProgress(s, 100 + i, 10 + i, true);
    CHECK(s.progress_count == Summary::kMaxProgress);
    Summary t = s;
    CHECK(SameStory(s, t));
    t.crc ^= 1;
    CHECK(!SameStory(s, t));
    t = s;
    t.main_started = 2;
    CHECK(!SameStory(s, t));
    // the fold: order and values matter (the order state and the attempt's state both)
    CHECK(FoldState(FoldState(0, 10, 4, 16), 20, 2, 4) != FoldState(FoldState(0, 20, 2, 4), 10, 4, 16));
    CHECK(FoldState(0, 10, 4, 16) != FoldState(0, 10, 4, 4));
    CHECK(FoldState(0, 10, 4, 0) != FoldState(0, 10, 2, 0));
    CHECK(std::strcmp(OrderStateName(kOrderCompleted), "completed") == 0 && std::strcmp(OrderStateName(kOrderNotCompleted), "started") == 0);
    CHECK(std::strcmp(OrderStateName(kOrderNotStarted), "not started") == 0 && std::strcmp(OrderStateName(9), "?") == 0);
    Summary p;
    p.valid = true;
    p.episode = 0;
    FormatSummary(p, line, sizeof(line));
    CHECK(std::strncmp(line, "Prologue \"Prologue: Porter\" | in progress: none |", 49) == 0);
}

void TestLoadRule() {
    // the dev tools off: refused with the launcher hint
    CHECK(!DecideLoad(S(false, true, 0, false)).ok());
    CHECK(std::strcmp(DecideLoad(S(false, true, 0, false)).why, st::devrules::kOffReason) == 0);
    // a real save (solo, the online host with host_save=1, a host_save=0 host or guest): refused with the reason
    for (const Session& s : {S(true, false, 0, false), S(true, false, 1, true), S(true, false, 1, false), S(true, false, 2, false)}) {
        const auto v = DecideLoad(s);
        CHECK(!v.ok() && std::strcmp(v.why, kLoadRealReason) == 0);
    }
    // the host-held save session's guest: never (its world is the host's), even sandboxed
    CHECK(std::strcmp(DecideLoad(S(true, true, 2, true)).why, kLoadGuestReason) == 0);
    CHECK(std::strcmp(DecideLoad(S(true, false, 2, true)).why, kLoadGuestReason) == 0);
    // sandboxed: solo / a host_save=0 pair (this world only), the sandboxed host of a host-held save session (the guest follows)
    CHECK(DecideLoad(S(true, true, 0, false)).route == Route::local_only);
    CHECK(DecideLoad(S(true, true, 2, false)).route == Route::local_only);
    CHECK(DecideLoad(S(true, true, 1, false)).route == Route::local_only);
    CHECK(DecideLoad(S(true, true, 1, true)).route == Route::local);
    CHECK(std::strstr(kLoadRealReason, "real save") != nullptr);
    // slots
    CHECK(ValidLoadSlot(0) && ValidLoadSlot(10) && ValidLoadSlot(22));
    CHECK(!ValidLoadSlot(-1) && !ValidLoadSlot(23));
    static_assert(kPackFirstSlot + kPackSlots - 1 <= kMaxManualSlot, "the library's slots are manual slots");
    static_assert(kPackFirstSlot > 6, "never M1's guest slots 5 / 6");
}

void TestJumpRule() {
    // off, real save, guest of a host-held session: the load's refusals, in the jump's words
    CHECK(std::strcmp(DecideJump(S(false, true, 0, false), JumpTier::sandbox, true).why, st::devrules::kOffReason) == 0);
    for (const Session& s : {S(true, false, 0, false), S(true, false, 1, true), S(true, false, 1, false), S(true, false, 2, false)}) {
        for (JumpTier t : {JumpTier::sandbox, JumpTier::lab}) {
            const auto v = DecideJump(s, t, true);
            CHECK(!v.ok() && std::strcmp(v.why, kJumpRealReason) == 0);
        }
    }
    CHECK(std::strcmp(DecideJump(S(true, true, 2, true), JumpTier::sandbox, true).why, kJumpGuestReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, false, 2, true), JumpTier::lab, true).why, kJumpGuestReason) == 0);
    // sandboxed: the sandbox tier always, the lab tier only with lab_ok
    CHECK(DecideJump(S(true, true, 0, false), JumpTier::sandbox, false).route == Route::local_only);
    CHECK(DecideJump(S(true, true, 1, true), JumpTier::sandbox, false).route == Route::local);
    {
        const auto v = DecideJump(S(true, true, 0, false), JumpTier::lab, false);
        CHECK(!v.ok() && std::strcmp(v.why, kJumpLabReason) == 0);
    }
    CHECK(DecideJump(S(true, true, 0, false), JumpTier::lab, true).route == Route::local_only);
    CHECK(DecideJump(S(true, true, 1, true), JumpTier::lab, true).route == Route::local);
    // the real save beats the lab reason (the stronger refusal shows)
    CHECK(std::strcmp(DecideJump(S(true, false, 0, false), JumpTier::lab, false).why, kJumpRealReason) == 0);
    CHECK(JumpIsHostOnly(S(true, true, 1, true)) && !JumpIsHostOnly(S(true, true, 1, false)) && !JumpIsHostOnly(S(true, true, 0, true)));
}

void TestAreas() {
    int known = 0;
    for (int a = -5; a <= 2000; ++a) known += KnownArea(a) ? 1 : 0;
    CHECK(known == kAreaCount);
    CHECK(ValidJumpArea(500) && ValidJumpArea(0) && ValidJumpArea(1400) && !ValidJumpArea(300) && !ValidJumpArea(800) && !ValidJumpArea(-1));
    CHECK(std::strcmp(AreaName(500), "WW1") == 0 && std::strcmp(AreaName(520), "Vietnam") == 0 && std::strcmp(AreaName(700), "Frange") == 0);
    CHECK(std::strcmp(AreaWorld(510), "_l510_warrior02") == 0 && std::strcmp(AreaName(9), "?") == 0);
    for (std::uint16_t a : kAreas) CHECK(std::strcmp(AreaName(a), "?") != 0 && std::strcmp(AreaWorld(a), "?") != 0);
    CHECK(AreaJumpRefusal(500, 200) == nullptr);
    CHECK(std::strcmp(AreaJumpRefusal(500, 500), "same area") == 0);
    CHECK(std::strcmp(AreaJumpRefusal(123, 200), "not a known area") == 0);
    {
        ArrivalPose ap{};
        for (int a : {500, 510, 520, 600}) {
            CHECK(ArrivalPoint(a, &ap));
            CHECK(ap.pos[2] > 80.0 && ap.locator != nullptr);
            const float det = ap.rot[0] * (ap.rot[4] * ap.rot[8] - ap.rot[5] * ap.rot[7]) - ap.rot[3] * (ap.rot[1] * ap.rot[8] - ap.rot[2] * ap.rot[7]) +
                              ap.rot[6] * (ap.rot[1] * ap.rot[5] - ap.rot[2] * ap.rot[4]);
            CHECK(det > 0.99f && det < 1.01f);  // a rotation, not a scale
        }
        CHECK(!ArrivalPoint(200, &ap) && !ArrivalPoint(100, &ap) && !ArrivalPoint(-1, &ap));
        CHECK(ArrivalFell(87.4, 80.0) && !ArrivalFell(87.4, 87.6) && !ArrivalFell(87.4, 85.0));
    }
    CHECK(std::strstr(AreaJumpRefusal(300, 200), "stub") != nullptr);
}

void TestOrderStart() {
    char why[200];
    OrderStartIn in;
    in.order_no = 4;
    in.id = 50;
    in.order_state = kOrderNotStarted;
    in.attempt = 1;
    in.start_area = 100;
    in.current_area = 100;
    CHECK(OrderStartCheck(in, why, sizeof(why)) && why[0] == 0);
    // completed: never restarted
    OrderStartIn c = in;
    c.order_state = kOrderCompleted;
    CHECK(!OrderStartCheck(c, why, sizeof(why)) && std::strcmp(why, "Order 4 is completed in this save; load an earlier story point") == 0);
    // running already
    c = in;
    c.attempt = kStateProgress;
    CHECK(!OrderStartCheck(c, why, sizeof(why)) && std::strcmp(why, "Order 4 is already running (attempt state 4)") == 0);
    // another main order in progress: refused, unless the order is one of the linear ones
    c = in;
    c.other_running_order = 5;
    CHECK(!OrderStartCheck(c, why, sizeof(why)) && std::strcmp(why, "Order 5 is in progress; complete it or load a point") == 0);
    c.id = 320;
    c.start_area = 500;
    CHECK(OrderStartCheck(c, why, sizeof(why)));  // m320 (Order 39) skips the capacity and the area checks
    // area mismatch
    c = in;
    c.start_area = 200;
    CHECK(!OrderStartCheck(c, why, sizeof(why)) && std::strcmp(why, "Order 4 starts in area 200; story_area 200 first") == 0);
    c.id = 650;
    CHECK(OrderStartCheck(c, why, sizeof(why)));  // m650 skips the area check only
    c.other_running_order = 7;
    CHECK(!OrderStartCheck(c, why, sizeof(why)));
    // round 35 S2, story_order_id: ops 0 / 1 / 5 only (never 2 complete, 4 fail), a whole id 1 .. 2^32 - 1
    CHECK(OrderIdOpOk(0) && OrderIdOpOk(1) && OrderIdOpOk(5));
    CHECK(!OrderIdOpOk(2) && !OrderIdOpOk(3) && !OrderIdOpOk(4) && !OrderIdOpOk(-1) && !OrderIdOpOk(6));
    CHECK(OrderIdOk(20615) && OrderIdOk(1) && OrderIdOk(4294967295.0));
    CHECK(!OrderIdOk(0) && !OrderIdOk(-5) && !OrderIdOk(20615.5) && !OrderIdOk(4294967296.0));
    // round 35 rematch, story_scene: ops 0 log / 1 on / 2 off; 1 and 2 write
    CHECK(SceneOpOk(0) && SceneOpOk(1) && SceneOpOk(2) && !SceneOpOk(3) && !SceneOpOk(-1) && !SceneOpOk(4) && !SceneOpOk(5));
    CHECK(!SceneOpWrites(0) && SceneOpWrites(1) && SceneOpWrites(2));
    {  // review: the ids 1 / 2 may write and the state they need (the order running, its area, BossBattle; off never under a fight)
        CHECK(SceneWriteArea(20615) == 600 && SceneWriteArea(615) == 600 && SceneWriteArea(20610) == 1400);
        CHECK(SceneWriteArea(25610) == -1 && SceneWriteArea(25615) == -1 && SceneWriteArea(610) == -1 && SceneWriteArea(0) == -1);
        SceneWriteIn on;
        on.op = 1, on.id = 20615, on.info_ok = true, on.attempt = 4, on.current_area = 600, on.boss_battle = true;
        CHECK(SceneWriteRefusal(on) == nullptr);
        SceneWriteIn x = on;
        x.attempt = 0x800;
        CHECK(SceneWriteRefusal(x) == nullptr);
        x = on, x.attempt = 1;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "not running"));
        x = on, x.attempt = 0;
        CHECK(SceneWriteRefusal(x) != nullptr);
        x = on, x.current_area = 200;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "(600)"));
        x = on, x.boss_battle = false;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "BossBattle"));
        x = on, x.info_ok = false;
        CHECK(SceneWriteRefusal(x) != nullptr);
        x = on, x.id = 25610;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "ranking"));
        x = on, x.id = 20610, x.current_area = 1400;
        CHECK(SceneWriteRefusal(x) == nullptr);
        SceneWriteIn off;
        off.op = 2, off.id = 20615, off.info_ok = true, off.attempt = 1, off.current_area = 600;
        CHECK(SceneWriteRefusal(off) == nullptr);
        x = off, x.attempt = 4;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "running"));
        x = off, x.boss_battle = true;
        CHECK(SceneWriteRefusal(x) != nullptr);
        x = off, x.higgs_fight = true;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "HiggsFight"));
        x = off, x.info_ok = false;
        CHECK(SceneWriteRefusal(x) != nullptr);
        x = off, x.op = 0;
        CHECK(SceneWriteRefusal(x) != nullptr);
    }
    {  // the mission GUID table in memory order, and its text form (the ds/mission data's GUID strings)
        std::uint8_t g[16] = {};
        char t[40];
        CHECK(MissionGuidOf(20615, g) && g[0] == 0xC2 && g[3] == 0xD2 && g[15] == 0x50);
        GuidText(g, t, sizeof(t));
        CHECK(std::strcmp(t, "d2dc90c2-d7c8-6a4e-b170-12f286b9ad50") == 0);
        CHECK(MissionGuidOf(615, g));
        GuidText(g, t, sizeof(t));
        CHECK(std::strcmp(t, "8043b3b9-8b87-d543-82ae-8977a0c80d7b") == 0);
        CHECK(MissionGuidOf(20610, g));
        GuidText(g, t, sizeof(t));
        CHECK(std::strcmp(t, "5ac2a802-ddcd-e842-ba55-761c68e6625c") == 0);
        CHECK(!MissionGuidOf(610, g) && !MissionGuidOf(25610, g) && !MissionGuidOf(0, g));
        // the DSMissionSceneContext GUID bytes story_jump checks at 0x144DD95F0 read as the data's 182b9aef-6257-af4d-9840-...
        const std::uint8_t ctx[16] = {0xEF, 0x9A, 0x2B, 0x18, 0x57, 0x62, 0x4D, 0xAF, 0x98, 0x40, 0xE1, 0xF4, 0x26, 0xC1, 0xA1, 0xC2};
        GuidText(ctx, t, sizeof(t));
        CHECK(std::strcmp(t, "182b9aef-6257-af4d-9840-e1f426c1a1c2") == 0);
    }
    {  // story_area's arrival presets: b01 on the Beach only; none keeps ArrivalPoint
        CHECK(ArrivalPresetId("b01") == 1 && ArrivalPresetId("none") == 0 && ArrivalPresetId("0") == 0);
        CHECK(ArrivalPresetId("B01") == -1 && ArrivalPresetId("b02") == -1 && ArrivalPresetId("") == -1 && ArrivalPresetId(nullptr) == -1);
        CHECK(std::strcmp(ArrivalPresetName(1), "b01") == 0 && std::strcmp(ArrivalPresetName(0), "none") == 0);
        ArrivalPose p{};
        const char* w = nullptr;
        CHECK(ArrivalPresetPoint(600, 1, &p, &w) && !w);
        CHECK(std::strcmp(p.locator, "ch_area_locator_b01_from_04_m00610") == 0);
        CHECK(p.pos[0] == -694.44 && p.pos[1] == 165.39 && p.pos[2] > 103.97 && p.pos[2] < 103.99);
        CHECK(p.rot[0] < -0.99f && p.rot[1] < -0.06f && p.rot[1] > -0.062f && p.rot[8] == 1.0f);
        const double len0 = static_cast<double>(p.rot[0]) * p.rot[0] + static_cast<double>(p.rot[1]) * p.rot[1];
        CHECK(len0 > 0.9999 && len0 < 1.0001);  // Col0 unit length
        CHECK(p.rot[3] == -p.rot[1] && p.rot[4] == p.rot[0]);  // Col1 = Col0 turned +90 degrees
        // ~133 m (horizontal) from the cs07_00800 origin (-596, 75), inside its 250 m radius
        const double dx = p.pos[0] - -596.0, dy = p.pos[1] - 75.0;
        CHECK(dx * dx + dy * dy > 125.0 * 125.0 && dx * dx + dy * dy < 140.0 * 140.0);
        CHECK(!ArrivalPresetPoint(500, 1, &p, &w) && w && std::strstr(w, "area 600 only"));
        CHECK(!ArrivalPresetPoint(600, 2, &p, &w) && w && std::strstr(w, "unknown"));
        CHECK(!ArrivalPresetPoint(600, 0, &p, &w) && w);  // 0 is "none": not a preset pose (AreaCmd uses ArrivalPoint then)
        ArrivalPose a{};
        CHECK(ArrivalPoint(600, &a) && std::strcmp(a.locator, "locator_00650_knot_space_sam_position") == 0);  // unchanged without a preset
    }
    // a mission not in the Order list (order_no -1): its own start checks as story_order 1's
    OrderStartIn x;
    x.order_no = -1;
    x.id = 20615;
    x.order_state = kOrderCompleted;
    CHECK(!OrderStartCheck(x, why, sizeof(why)));
    x.order_state = kOrderNotStarted;
    CHECK(OrderStartCheck(x, why, sizeof(why)));
    // an unknown start area is not a refusal
    c = in;
    c.start_area = -1;
    CHECK(OrderStartCheck(c, nullptr, 0));
    CHECK(OrderSkipsCapacity(500) && OrderSkipsCapacity(615) && OrderSkipsCapacity(630) && !OrderSkipsCapacity(650) && OrderSkipsArea(650));
    CHECK(AttemptRunning(4) && AttemptRunning(0x800) && !AttemptRunning(16) && !AttemptRunning(1));
}

void TestCatalogue() {
    using namespace st::storycat;
    static_assert(kCutCount == 611 && kDemoCount == 51 && kMovieCount == 54, "catalogue sizes");
    // cs00_s00200: "9dc1f9f5-26c7-b543-987e-978839d9041d" (Windows text), the raw bytes are its bytes_le
    const std::uint8_t g[16] = {0xf5, 0xf9, 0xc1, 0x9d, 0xc7, 0x26, 0x43, 0xb5, 0x98, 0x7e, 0x97, 0x88, 0x39, 0xd9, 0x04, 0x1d};
    CHECK(CutName(g) && std::strcmp(CutName(g), "cs00_s00200") == 0);
    const int r = FindCut(g);
    CHECK(r >= 0 && std::strcmp(Cut(r)->orders, "1") == 0 && std::strcmp(Cut(r)->episode, "0") == 0);
    std::uint8_t z[16] = {};
    CHECK(FindCut(z) == -1 && FindDemo(z) == -1 && CutName(nullptr) == nullptr);  // the two demo rows with no GUID never match
    CHECK(!Cut(-1) && !Cut(kCutCount) && Demo(0) && !Movie(kMovieCount));
    const int m = FindName(kMovies, "sq_cs02_s00400");
    CHECK(m >= 0 && FindMovie(Movie(m)->guid) == m);
    const int d = FindName(kDemos, "cs00_s00100");
    CHECK(d == 0 && Demo(d)->order == 1 && Demo(d)->area == 0 && FindDemo(Demo(d)->guid) == 0);
    for (int i = 0; i < kDemoCount; ++i) CHECK(st::storyrules::KnownArea(kDemos[i].area));
    // the root sequence network (round 32): cs02_s00850's is 2a5c9947-c960-9948-bbfa-4797e798a102 (bytes_le); 49 of 51 rows have one
    const int r16 = FindName(kDemos, "cs02_s00850");
    const std::uint8_t n16[16] = {0x47, 0x99, 0x5c, 0x2a, 0x60, 0xc9, 0x48, 0x99, 0xbb, 0xfa, 0x47, 0x97, 0xe7, 0x98, 0xa1, 0x02};
    CHECK(r16 == 16 && std::memcmp(Demo(r16)->net, n16, 16) == 0);
    int with_net = 0;
    for (int i = 0; i < kDemoCount; ++i) with_net += GuidZero(kDemos[i].net) ? 0 : 1;
    CHECK(with_net == 49);
    // the play fact (round 32): ldfn_00060_Cs02S00850_play, 25cf7359-105c-5344-ac80-1b6b480f7929, Global, not persistent
    const std::uint8_t p16[16] = {0x59, 0x73, 0xcf, 0x25, 0x5c, 0x10, 0x44, 0x53, 0xac, 0x80, 0x1b, 0x6b, 0x48, 0x0f, 0x79, 0x29};
    CHECK(std::memcmp(Demo(r16)->play, p16, 16) == 0 && std::strcmp(Demo(r16)->play_name, "ldfn_00060_Cs02S00850_play") == 0 && Demo(r16)->play_persistent == 0);
    int with_play = 0, persistent = 0;
    for (int i = 0; i < kDemoCount; ++i) {
        with_play += GuidZero(kDemos[i].play) ? 0 : 1;
        persistent += kDemos[i].play_persistent;
        CHECK(GuidZero(kDemos[i].play) == (kDemos[i].play_name[0] == 0));  // a GUID has its name
    }
    CHECK(with_play == 49);
    CHECK(persistent == 8);  // ldf_00010_Cs00S00300_play and seven ldfp_: story_cut puts their value back
    // round 33 review fix (the cut follow's binding): a demo scene's root network, with its play fact or without one
    CHECK(FindDemoNet(n16, nullptr) == 16 && FindDemoNet(n16, z) == 16 && FindDemoNet(n16, p16) == 16);
    CHECK(FindDemoNet(n16, n16) == -1);  // another play fact: not that row's
    CHECK(FindDemoNet(z, nullptr) == -1 && FindDemoNet(nullptr, p16) == -1 && FindDemoNet(p16, nullptr) == -1);
    // every row's GUID is unique in its list
    for (int i = 0; i < kMovieCount; ++i) CHECK(FindMovie(kMovies[i].guid) == i);
}

std::string Checkpoint(const std::string& ini, bool pad_garbage) {
    char sizes[24] = {};
    std::snprintf(sizes, 8, "%zu", ini.size());
    if (pad_garbage) sizes[5] = 'x';  // seen in real saves: bytes after the digits are not always NUL
    std::snprintf(sizes + 8, 8, "%d", 4);
    std::snprintf(sizes + 16, 8, "%d", 8);
    return std::string(sizes, 24) + ini + "\x89PNG" + std::string("\x1D\x1E\x39\xC0rest", 8);
}

void TestSlotText() {
    const std::string ini =
        "[Slot]\r\nTitle                           = Order In Progress: No. 5 %22Rare Metal Delivery%22 - 02:34:08\r\n"
        "Detail                          = Head west!%0A%0AWaystation West of Capital Knot City\r\nUserParam = #004356D3\r\n"
        "ModificationTime                = 63787658560000000\r\n";
    const std::string f = Checkpoint(ini, false);
    SlotText t;
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(f.data()), f.size(), &t));
    CHECK(std::strcmp(t.title, "Order In Progress: No. 5 \"Rare Metal Delivery\" - 02:34:08") == 0);
    CHECK(std::strcmp(t.detail, "Head west! / Waystation West of Capital Knot City") == 0);
    const std::string g = Checkpoint(ini, true);
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(g.data()), g.size(), &t));
    // a leading %0A gives no separator; '+' is a space; a bad escape stays literal
    const std::string h = Checkpoint("[Slot]\nTitle = a+b%zz\nDetail = %0A%0ACapital Knot City\n", false);
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(h.data()), h.size(), &t));
    CHECK(std::strcmp(t.title, "a b%zz") == 0);
    CHECK(std::strcmp(t.detail, "Capital Knot City") == 0);
    // not a checkpoint: no sizes, no [Slot], too short, no title
    const std::string bad1 = "garbage that is long enough to be checked for a header";
    CHECK(!ParseSlotText(reinterpret_cast<const std::uint8_t*>(bad1.data()), bad1.size(), &t));
    const std::string bad2 = Checkpoint("[Nope]\nTitle = x\n", false);
    CHECK(!ParseSlotText(reinterpret_cast<const std::uint8_t*>(bad2.data()), bad2.size(), &t));
    const std::string bad3 = Checkpoint("[Slot]\nDetail = x\n", false);
    CHECK(!ParseSlotText(reinterpret_cast<const std::uint8_t*>(bad3.data()), bad3.size(), &t));
    CHECK(!ParseSlotText(nullptr, 100, &t));
    CHECK(!ParseSlotText(reinterpret_cast<const std::uint8_t*>(f.data()), 20, &t));
    // a header cut short (only the first bytes read): the title comes out (cut where the bytes end)
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(f.data()), 24 + 100, &t));
    // long values are cut, terminated
    const std::string longt = Checkpoint("[Slot]\nTitle = " + std::string(400, 'A') + "\n", false);
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(longt.data()), longt.size(), &t));
    CHECK(std::strlen(t.title) == sizeof(t.title) - 1);
}

}  // namespace

// Round 35 puppet phase 2: the cut follow's boss-fight refusal (scenerules::BossFightCutMission) holds for every catalogued row of
// mission 615 (Higgs: cs07_00800 / 00850 / 00900) and for no other row.
void TestBossFightRows() {
    int n = 0;
    for (int i = 0; i < st::storycat::kDemoCount; ++i) {
        const st::storycat::DemoRow* d = st::storycat::Demo(i);
        const int m = st::scenerules::BossFightCutMission(d->play_name);
        if (!m) continue;
        ++n;
        CHECK(m == 615 && d->order == 65 && d->area == 600 && std::strncmp(d->name, "cs07_00", 7) == 0);
    }
    CHECK(n == 3);
}

int main() {
    TestEpisodes();
    TestCrc();
    TestResolve();
    TestStates();
    TestSummary();
    TestLoadRule();
    TestJumpRule();
    TestAreas();
    TestOrderStart();
    TestCatalogue();
    TestSlotText();
    TestBossFightRows();
    std::printf("story_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
