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
    // round 39 G41: the guest lock's stand-in (story_order 2 on the guest): only the lab tier, only on her sandboxed copy, only
    // with guest_lock_test; the sandbox tier and every other session keep their refusals
    CHECK(DecideJump(S(true, true, 2, true), JumpTier::lab, true, true).route == Route::local_only);
    CHECK(DecideJump(S(true, true, 2, true), JumpTier::lab, false, true).route == Route::local_only);
    CHECK(std::strcmp(DecideJump(S(true, true, 2, true), JumpTier::lab, true, false).why, kJumpGuestReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, true, 2, true), JumpTier::sandbox, true, true).why, kJumpGuestReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, false, 2, true), JumpTier::lab, true, true).why, kJumpGuestReason) == 0);
    CHECK(std::strcmp(DecideJump(S(false, true, 2, true), JumpTier::lab, true, true).why, st::devrules::kOffReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, false, 1, true), JumpTier::lab, true, true).why, kJumpRealReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, true, 0, false), JumpTier::lab, false, true).why, kJumpLabReason) == 0);
}

// Round 39 (M5 G41): the guest lock's bits, the kinds it refuses, the session.ini value and the banners.
void TestGuestLock() {
    static_assert(kLockDefault == 3 && kLockMain == 1 && kLockSub == 2, "the bits");
    // the kind: kind 0..1 with an Order No.; category 0 main, any other sub; standard orders (kind 2+) and no Order No.: none
    CHECK(LockKindOf(0, 0, 5) == LockKind::main && LockKindOf(1, 0, 1) == LockKind::main);
    CHECK(LockKindOf(0, 1, 6) == LockKind::sub && LockKindOf(1, 3, 12) == LockKind::sub);
    CHECK(LockKindOf(2, 0, 5) == LockKind::none && LockKindOf(0xFF, 0, 5) == LockKind::none);
    CHECK(LockKindOf(0, 0, 0) == LockKind::none && LockKindOf(0, 1, -1) == LockKind::none);
    CHECK(std::strcmp(LockKindName(LockKind::main), "main") == 0 && std::strcmp(LockKindName(LockKind::sub), "sub") == 0);
    // every bit pattern against every kind
    for (int bits = 0; bits <= 3; ++bits) {
        CHECK(LockRefusesSuccess(bits, LockKind::main) == ((bits & 1) != 0));
        CHECK(LockRefusesSuccess(bits, LockKind::sub) == ((bits & 2) != 0));
        CHECK(!LockRefusesSuccess(bits, LockKind::none));
        CHECK(LockRefusesStart(bits, LockKind::main) == ((bits & 1) != 0));
        CHECK(!LockRefusesStart(bits, LockKind::sub) && !LockRefusesStart(bits, LockKind::none));
    }
    // session.ini: 0..3, the words; anything else malformed (the default stays)
    CHECK(ParseLockBits("0") == 0 && ParseLockBits("1") == 1 && ParseLockBits("2") == 2 && ParseLockBits("3") == 3);
    CHECK(ParseLockBits("true") == 3 && ParseLockBits("on") == 3 && ParseLockBits("yes") == 3);
    CHECK(ParseLockBits("false") == 0 && ParseLockBits("off") == 0 && ParseLockBits("no") == 0);
    CHECK(ParseLockBits("4") == -1 && ParseLockBits("") == -1 && ParseLockBits("13") == -1 && ParseLockBits("-1") == -1 && ParseLockBits(nullptr) == -1);
    CHECK(std::strcmp(LockBitsText(3), "main and sub orders") == 0 && std::strcmp(LockBitsText(1), "main orders") == 0);
    CHECK(std::strcmp(LockBitsText(2), "sub orders") == 0 && std::strcmp(LockBitsText(0), "nothing") == 0);
    // banners
    char b[160];
    CHECK(LockBanner(LockNote::delivery, "Sam", b, sizeof(b)) && std::strcmp(b, "Deliveries count on Sam's game; relay comes later") == 0);
    CHECK(LockBanner(LockNote::delivery, "", b, sizeof(b)) && std::strcmp(b, "Deliveries count on the host's game; relay comes later") == 0);
    CHECK(LockBanner(LockNote::start, "Sam", b, sizeof(b)) && std::strcmp(b, "Orders start in Sam's game: Sam leads the story") == 0);
    CHECK(LockBanner(LockNote::terminal, nullptr, b, sizeof(b)) && std::strstr(b, "the host's game; relay comes later") != nullptr);
    CHECK(LockBanner(LockNote::none, "Sam", b, sizeof(b)) == 0 && b[0] == 0);
    CHECK(LockBanner(LockNote::delivery, "Sam", b, 8) == 7);  // cut, terminated
    CHECK(LockNoteOf(true) == LockNote::delivery && LockNoteOf(false) == LockNote::start);
}

void TestSceneDiff() {
    // the wide lock: every kind refused, start and success, whatever the bits; off: the bits as before
    for (int bits = 0; bits <= 3; ++bits)
        for (LockKind k : {LockKind::none, LockKind::main, LockKind::sub}) {
            CHECK(LockRefusesSuccessIn(bits, k, true) && LockRefusesStartIn(bits, k, true));
            CHECK(LockRefusesSuccessIn(bits, k, false) == LockRefusesSuccess(bits, k));
            CHECK(LockRefusesStartIn(bits, k, false) == LockRefusesStart(bits, k));
        }
    CHECK(std::strcmp(LockKindLabel(LockKind::none), "other") == 0 && std::strcmp(LockKindLabel(LockKind::sub), "sub") == 0);
    // the snapshot from a summary
    Summary s;
    s.valid = true;
    s.episode = 2;
    s.done_crc = 0xD841EB8A;
    s.crc = 0x11112222;
    s.completed_count = 12;
    s.main_started = 1;
    s.available = 3;
    AddProgress(s, 60, 5, true);
    AddProgress(s, 65, 6, false);
    SceneSnap a;
    a.world = 4;
    SnapStory(a, s);
    CHECK(a.valid && a.episode == 2 && a.done_crc == 0xD841EB8A && a.state_crc == 0x11112222 && a.completed == 12);
    CHECK(a.progress_count == 2 && a.progress_id[1] == 65 && a.progress_order[0] == 5 && a.progress_main[0] && !a.progress_main[1]);
    SceneSnap unread;
    SnapStory(unread, Summary{});
    CHECK(!unread.valid);
    // the held pieces' CRC: order-free, never 0, the order counts
    const std::uint32_t h1 = HeldPieceHash(0x1234, 60), h2 = HeldPieceHash(0x5678, 0);
    CHECK(h1 != 0 && h2 != 0 && h1 != h2 && HeldPieceHash(0x1234, 61) != h1 && HeldPieceHash(0x1234, 60) == h1);
    CHECK(h1 + h2 == h2 + h1);
    a.held_read = true;
    a.held = 2;
    a.order_pieces = 1;
    a.held_crc = h1 + h2;
    a.crystals_read = true;
    a.crystals = 120;
    // the same: unchanged
    SceneSnap b = a;
    SceneDiff d = DiffScenes(a, b);
    CHECK(d.compared && d.moved == 0 && d.started_n == 0 && d.ended_n == 0);
    char t[600];
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "unchanged (progress and done crc unchanged") == t);
    // not compared: unread, a reload in between
    d = DiffScenes(unread, b);
    CHECK(!d.compared && std::strstr(d.why, "before") != nullptr);
    d = DiffScenes(a, unread);
    CHECK(!d.compared && std::strstr(d.why, "now") != nullptr);
    b.world = 5;
    d = DiffScenes(a, b);
    CHECK(!d.compared && std::strstr(d.why, "loaded in between") != nullptr);
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "not compared: a save of the host's") == t);
    b.world = a.world;
    // each part alone
    b.episode = 3;
    CHECK(DiffScenes(a, b).moved == kMoveEpisode);
    b = a;
    b.done_crc ^= 1;
    CHECK(DiffScenes(a, b).moved == kMoveDone);
    b = a;
    b.completed = 13;
    CHECK(DiffScenes(a, b).moved == kMoveDone);
    b = a;
    b.state_crc ^= 1;
    CHECK(DiffScenes(a, b).moved == kMoveState);
    b = a;
    b.available = 4;
    CHECK(DiffScenes(a, b).moved == kMoveAvailable);
    b = a;
    b.held = 3;
    CHECK(DiffScenes(a, b).moved == kMoveHeld);
    b = a;
    b.held_crc ^= 4;
    CHECK(DiffScenes(a, b).moved == kMoveHeld);
    b.held_read = false;  // not read on one side: not counted
    CHECK(DiffScenes(a, b).moved == 0);
    b = a;
    b.crystals = 150;
    d = DiffScenes(a, b);
    CHECK(d.moved == kMoveCrystals && (d.moved & kMoveStory) == 0);
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "MOVED (not her story: progress and done crc unchanged): chiral crystals 120 -> 150") == t);
    b.crystals_read = false;
    CHECK(DiffScenes(a, b).moved == 0);
    b = a;
    b.main_started = 2;
    CHECK(DiffScenes(a, b).moved == kMoveProgress);
    // orders in progress: one new, one gone (order-free)
    b = a;
    b.progress_id[0] = 65;
    b.progress_id[1] = 61;
    d = DiffScenes(a, b);
    CHECK(d.moved == kMoveProgress && d.started_n == 1 && d.started[0] == 61 && d.ended_n == 1 && d.ended[0] == 60);
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "MOVED (her story): orders in progress (2 -> 2, main started 1 -> 1): + id 61 - id 60") == t);
    CHECK(t[std::strlen(t) - 1] != ';');
    b = a;
    b.progress_id[0] = 65;
    b.progress_id[1] = 60;
    CHECK(DiffScenes(a, b).moved == 0);  // the same orders in another order
    b = a;
    b.progress_count = 3;
    b.progress_id[2] = 70;
    b.done_crc = 7;
    d = DiffScenes(a, b);
    CHECK(d.moved == (kMoveProgress | kMoveDone) && d.started_n == 1 && d.started[0] == 70 && d.ended_n == 0);
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "done crc 0xD841EB8A -> 0x00000007 (12 -> 12 completed)") != nullptr);
    CHECK(FormatSceneDiff(d, a, b, t, 20) == 19 && std::strlen(t) == 19);  // cut, terminated
    // the snapshot line
    CHECK(FormatSceneSnap(a, t, sizeof(t)) > 0);
    CHECK(std::strstr(t, "Episode 2, done crc 0xD841EB8A (12 completed), in progress: Order 5 (main, id 60), Order 6 (sub, id 65), 1 main started, 3 available") == t);
    CHECK(std::strstr(t, "Sam holds 2 (1 order pieces, crc 0x") != nullptr && std::strstr(t, "chiral crystals 120") != nullptr);
    a.held_read = a.crystals_read = false;
    CHECK(FormatSceneSnap(a, t, sizeof(t)) > 0 && std::strstr(t, "Sam's baggage not read; chiral crystals not read") != nullptr);
    CHECK(FormatSceneSnap(unread, t, sizeof(t)) > 0 && std::strcmp(t, "story not read") == 0);
    // the wide lock's window and its one extension
    CHECK(SceneLockUntil(1000, 30) == 31000 && SceneLockUntil(1000, 0) == 0);
    d = DiffScenes(a, a);
    CHECK(!SceneLockExtends(d, false));
    SceneSnap c = a;
    c.available = 9;
    d = DiffScenes(a, c);
    CHECK(SceneLockExtends(d, false) && !SceneLockExtends(d, true));
    c.world = 99;
    CHECK(!SceneLockExtends(DiffScenes(a, c), false));  // not compared: no extension
    static_assert(kSceneDiffAfterMs == 30000 && kSceneLockDefaultS == 30, "the 30 s");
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

// G29 (round 37): "Order N" is the running record, else the story order, never a nightmare rematch that shares its Order No.
OrderCandidate Cand(std::uint64_t id, bool order_record, bool has_info, std::uint16_t attempt) {
    OrderCandidate c;
    c.id = id;
    c.order_record = order_record;
    c.has_info = has_info;
    c.attempt = attempt;
    return c;
}
void TestOrderPick() {
    CHECK(NightmareMissionId(25320) && NightmareMissionId(20615) && NightmareMissionId(25130) && !NightmareMissionId(20) && !NightmareMissionId(615) &&
          !NightmareMissionId(19999) && !NightmareMissionId(30000));
    CHECK(PickOrderRecord(nullptr, 0) == -1);
    // point 11 (probe run 20261203-204052): 25320 first in the list, 20 in progress -> 20
    const OrderCandidate p11[] = {Cand(25320, false, true, 1), Cand(20, true, true, 4)};
    CHECK(PickOrderRecord(p11, 2) == 1);
    // the same when the nightmare record reads as an order record too (its RTTI is not known before the run)
    const OrderCandidate p11b[] = {Cand(25320, true, true, 1), Cand(20, true, true, 4)};
    CHECK(PickOrderRecord(p11b, 2) == 1);
    // point 12 before story_order 1 4: nothing runs -> the story order (40), not 25500
    const OrderCandidate p12[] = {Cand(25500, true, true, 1), Cand(40, true, true, 1)};
    CHECK(PickOrderRecord(p12, 2) == 1);
    // a nightmare record that runs (the old lab start of 25500) is what 'story 0' lists: picked while it runs
    const OrderCandidate p12r[] = {Cand(25500, true, true, 4), Cand(40, true, true, 1)};
    CHECK(PickOrderRecord(p12r, 2) == 0);
    const OrderCandidate p12c[] = {Cand(25500, true, true, 0x800), Cand(40, true, true, 1)};
    CHECK(PickOrderRecord(p12c, 2) == 0);
    // both run: the story order
    const OrderCandidate both[] = {Cand(25500, true, true, 4), Cand(40, true, true, 4)};
    CHECK(PickOrderRecord(both, 2) == 1);
    // no info: the attempt is not read, so not running
    const OrderCandidate noinfo[] = {Cand(40, true, false, 4), Cand(41, true, true, 1)};
    CHECK(PickOrderRecord(noinfo, 2) == 1);
    // a story order record beats another story-range record of another type; ties keep the list's order
    const OrderCandidate kinds[] = {Cand(70, false, true, 1), Cand(71, true, true, 1), Cand(72, true, true, 1)};
    CHECK(PickOrderRecord(kinds, 3) == 1);
    // one record (a sub order): itself, whatever it reads
    const OrderCandidate sub[] = {Cand(65, true, true, 4)};
    CHECK(PickOrderRecord(sub, 1) == 0);
    const OrderCandidate lone[] = {Cand(25610, false, false, 0)};
    CHECK(PickOrderRecord(lone, 1) == 0);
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

// Round 39 (M5 G44): the world progress (the connection levels, the Q-pid units): its CRC (order-free), the summary, the line,
// the story key's mix, the sandbox level raise's pick.
void TestProgress() {
    using st::storyrules::ProgressItem;
    using st::storyrules::ProgressKind;
    ProgressItem a[4] = {
        {ProgressKind::household, 101, 300, 2, 0}, {ProgressKind::household, 102, 0, 0, 0},
        {ProgressKind::qpid, 7, 3, 4, 0},          {ProgressKind::qpid, 8, 1, 0, 0},
    };
    ProgressItem b[4] = {a[3], a[1], a[0], a[2]};   // another table order
    const std::uint32_t ca = ProgressCrc(a, 4), cb = ProgressCrc(b, 4);
    CHECK(ca != 0 && ca == cb);
    CHECK(ProgressCrc(a, 0) == 0 && ProgressCrc(nullptr, 3) == 0);
    // Every field counts: a level, points, the delivered flag, a Q-pid state, its bandwidth, the kind.
    auto changed = [&](void (*f)(ProgressItem*)) {
        ProgressItem c[4];
        for (int i = 0; i < 4; ++i) c[i] = a[i];
        f(c);
        return ProgressCrc(c, 4) != ca;
    };
    CHECK(changed([](ProgressItem* c) { c[0].b = 3; }));
    CHECK(changed([](ProgressItem* c) { c[0].a = 301; }));
    CHECK(changed([](ProgressItem* c) { c[1].c = 1; }));
    CHECK(changed([](ProgressItem* c) { c[3].a = 2; }));
    CHECK(changed([](ProgressItem* c) { c[2].b = 5; }));
    CHECK(changed([](ProgressItem* c) { c[3].kind = ProgressKind::household; }));
    CHECK(changed([](ProgressItem* c) { c[1].id = 103; }));
    // The summary.
    Progress p;
    SummarizeProgress(a, 4, true, true, false, p);
    CHECK(p.valid && p.places == 2 && p.connected == 1 && p.stars == 2 && p.points == 300);
    CHECK(p.units == 2 && p.joined == 1 && p.uca == 1 && !p.cut && p.crc == ProgressCrc(b, 4));
    Progress q;
    SummarizeProgress(b, 4, true, true, false, q);
    CHECK(SameProgress(p, q));
    Progress none;
    SummarizeProgress(a, 4, false, false, false, none);
    CHECK(!none.valid && !SameProgress(p, none));
    char line[200];
    FormatProgress(none, line, sizeof(line));
    CHECK(std::strcmp(line, "not read") == 0);
    FormatProgress(p, line, sizeof(line));
    CHECK(std::strstr(line, "stars 2 at 2 places (1 connected), points 300") && std::strstr(line, "Q-pid 2 units, 1 joined (1 UCA)"));
    Progress half;
    SummarizeProgress(a, 2, true, false, true, half);
    FormatProgress(half, line, sizeof(line));
    CHECK(half.valid && std::strstr(line, "Q-pid not read") && std::strstr(line, "(cut)"));
    char tiny[8];
    CHECK(FormatProgress(p, tiny, sizeof(tiny)) == 7);
    // The key's mix: nothing read keeps the key; anything read moves it (never to 0), and differently per CRC.
    CHECK(ProgressMix(0) == 0 && ProgressMix(1) != 0 && ProgressMix(ca) != 0 && ProgressMix(ca) != ProgressMix(ca ^ 1));
    // The level raise's pick (story 5 n).
    const int lv[5] = {-1, 0, 5, 3, 1};
    const char* why = nullptr;
    CHECK(PickRaise(lv, 5, 0, &why) == 3 && why && !*why);   // the first connected one below 5 (level 0 is not connected)
    CHECK(PickRaise(lv, 5, 4, &why) == 3);
    CHECK(PickRaise(lv, 5, 5, &why) == 4);
    CHECK(PickRaise(lv, 5, 1, &why) < 0 && std::strstr(why, "no friendship entry"));
    CHECK(PickRaise(lv, 5, 3, &why) < 0 && std::strstr(why, "level 5 already"));
    CHECK(PickRaise(lv, 5, 6, &why) < 0 && std::strstr(why, "no such household"));
    CHECK(PickRaise(lv, 5, 2, &why) == 1);   // by its number: level 0 -> 1 is allowed
    const int top[2] = {5, 0};
    CHECK(PickRaise(top, 2, 0, &why) < 0 && std::strstr(why, "no connected household"));
    CHECK(PickRaise(nullptr, 0, 0, &why) < 0 && std::strstr(why, "residents"));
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

// Round 41 (M7 G58): the facilities the region follow lands at, and Frange's arrival.
void TestFacilities() {
    double d = 0;
    const Facility* f = FacilityNear(100, 1431.92, 701.45, &d);  // the ckc place (tools/testenv/places.txt)
    CHECK(f && std::strcmp(f->name, "Capital Knot City") == 0 && f->game_arrival && d > 11 && d < 13);
    f = FacilityNear(200, 2580, 2010, &d);
    CHECK(f && std::strcmp(f->name, "Lake Knot City") == 0 && d < 6);
    f = FacilityNear(400, -600, 160);
    CHECK(f && std::strcmp(f->name, "Edge Knot City") == 0);
    f = FacilityNear(400, -190, 900);
    CHECK(f && std::strcmp(f->name, "Distribution Center North of Edge Knot City") == 0);
    CHECK(!FacilityNear(300, 0, 0, &d) && d == -1);  // the stub: none
    CHECK(!FacilityNear(600, 0, 0) && !FacilityNear(700, 0, 0) && !FacilityNear(1100, 0, 0) && !FacilityNear(1200, 0, 0) &&
          !FacilityNear(1400, 0, 0));  // the linear areas: their arrival, never a facility
    CHECK(FacilityDefault(100) && std::strcmp(FacilityDefault(100)->name, "Port Knot City") == 0);
    CHECK(FacilityDefault(200) && std::strcmp(FacilityDefault(200)->name, "Lake Knot City") == 0);
    CHECK(FacilityDefault(400) && std::strcmp(FacilityDefault(400)->name, "Edge Knot City") == 0);
    CHECK(FacilityDefault(0) && !FacilityDefault(300) && !FacilityDefault(1100) && !FacilityDefault(-1));
    int n[5] = {};
    for (const Facility& x : kFacilities) {  // every row: an open region, a name, a sane point
        CHECK(x.area == 0 || x.area == 100 || x.area == 200 || x.area == 400);
        CHECK(x.name && x.name[0] && x.pos[2] > 50 && x.pos[2] < 900);
        n[x.area / 100]++;
    }
    CHECK(n[1] >= 2 && n[2] >= 2 && n[4] >= 2 && kFacilityCount == n[0] + n[1] + n[2] + n[4]);
    ArrivalPose a{};
    FacilityArrival(*FacilityDefault(200), &a);
    CHECK(a.pos[0] == 2584.62 && a.pos[2] == 208.63 + 1.0 && a.rot[0] == 1 && a.rot[4] == 1 && a.rot[8] == 1 &&
          std::strcmp(a.locator, "Lake Knot City") == 0);
    CHECK(FrangeArrival(&a) && std::strcmp(a.locator, "firing_entrance_start") == 0 && a.pos[0] == 1455.38 &&
          a.pos[2] == 182.00 + 1.0 && a.rot[1] == 1 && a.rot[3] == -1);
    CHECK(!ArrivalPoint(700, &a) && !ArrivalPoint(1100, &a) && !ArrivalPoint(1200, &a) && !ArrivalPoint(1400, &a));  // unchanged
}

int main() {
    TestEpisodes();
    TestCrc();
    TestResolve();
    TestStates();
    TestSummary();
    TestLoadRule();
    TestJumpRule();
    TestGuestLock();
    TestSceneDiff();
    TestAreas();
    TestOrderStart();
    TestOrderPick();
    TestCatalogue();
    TestSlotText();
    TestProgress();
    TestBossFightRows();
    TestFacilities();
    std::printf("story_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
