// The scene presence, the pure part (native/mod/scene_rules.hpp, round 32 B): the kind from the game state, the SCN1 codecs
// (strict: exact sizes, version, pads), Linked, the guest hold (and its releases), the banner and GUID text; round 32 C: MaySkip,
// the cutscene_guest_skip value, the PAUSE / RESUME / SKIP decisions (the pause mirror), SkipLanded; round 33 S3: CUTPLAN, the
// follow's linked window, its gate, start window, teleport and catch-up seek.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "scene_rules.hpp"

using namespace st::scenerules;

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

namespace ro = st::roomoutfit;

void TestKind() {
    CHECK(KindOf(0) == kNone);
    CHECK(KindOf(ro::kGsCutscene) == kCutscene);
    CHECK(KindOf(ro::kGsCutscene | ro::kGsPrivateRoom) == kCutscene);                    // the bed close-ups
    CHECK(KindOf(ro::kGsCutscene | ro::kGsPrivateRoom | ro::kGsStayRoom) == kNone);      // the playable room
    CHECK(KindOf(ro::kGsInGameCut) == kInGameCut);
    CHECK(KindOf(ro::kGsInGameCut | ro::kGsCutscene) == kInGameCut);
    CHECK(KindOf(ro::kGsMovie | ro::kGsInGameCut) == kMovie);
    CHECK(KindOf(ro::kGsPrivateRoom | ro::kGsStayRoom | ro::kGsMovie) == kMovie);
    CHECK(KindOf(0x1) == kNone);
    CHECK(FlagsOf(ro::kGsPrivateRoom, true) == (kFlagBound | kFlagInRoom));
    CHECK(FlagsOf(0, false) == 0);
    CHECK(std::strcmp(KindName(kMovie), "movie") == 0 && std::strcmp(KindName(9), "?") == 0);
}

void TestHello() {
    std::uint8_t b[kScnMax];
    HelloMsg m;
    m.caps = kCapCut;
    m.role = 2;
    const std::size_t n = EncodeHello(7, m, b, sizeof(b));
    CHECK(n == kScnHelloSize);
    CHECK(std::memcmp(b, "SCN1", 4) == 0 && b[4] == 1 && b[5] == kScnHello && b[6] == 7 && b[7] == 0);
    HelloMsg r;
    CHECK(DecodeHello(b, n, r) && r.caps == kCapCut && r.role == 2);
    CHECK(!DecodeHello(b, n - 1, r));
    b[11] = 1;  // the pad
    CHECK(!DecodeHello(b, n, r));
    b[11] = 0;
    b[4] = 2;  // a version this build does not know
    CHECK(!DecodeHello(b, n, r));
    b[4] = 1;
    b[10] = 3;  // role
    CHECK(!DecodeHello(b, n, r));
    m.role = 0;
    CHECK(EncodeHello(1, m, b, sizeof(b)) == 0);
    m.role = 1;
    CHECK(EncodeHello(1, m, b, kScnHelloSize - 1) == 0);
    CHECK(!LooksLikeScn(reinterpret_cast<const std::uint8_t*>("BTS1xxxx"), 8));
}

void TestCut() {
    std::uint8_t b[kScnMax];
    CutMsg m;
    m.kind = kInGameCut;
    m.flags = kFlagBound;
    for (int i = 0; i < 16; ++i) m.guid[i] = static_cast<std::uint8_t>(0x10 + i);
    m.frame = 1234;
    m.stop = 0xFFFFFFFFu;
    m.cut_no = 5;
    m.kind_ms = 4100;
    m.guid_ms = 3900;
    const std::size_t n = EncodeCut(0x1234, m, b, sizeof(b));
    CHECK(n == kScnCutSize && n == 46);
    ScnHeader h;
    CHECK(DecodeScnHeader(b, n, h) && h.type == kScnCut && h.seq == 0x1234);
    CutMsg r;
    CHECK(DecodeCut(b, n, r));
    CHECK(r.kind == kInGameCut && r.flags == kFlagBound && GuidEq(r.guid, m.guid) && r.frame == 1234 && r.stop == 0xFFFFFFFFu &&
          r.cut_no == 5 && r.kind_ms == 4100 && r.guid_ms == 3900);
    CHECK(!CutChanged(m, r));
    r.frame = 99;
    CHECK(!CutChanged(m, r));  // frame alone: the 2 Hz repeat
    r.guid[3] ^= 1;
    CHECK(CutChanged(m, r));
    CHECK(!DecodeCut(b, n + 1, r));
    HelloMsg hm;
    CHECK(!DecodeHello(b, n, hm));  // a CUT is not a HELLO
    b[8] = 4;  // kind out of range
    CHECK(!DecodeCut(b, n, r));
    b[8] = kCutscene;
    b[9] = kFlagPaused | kFlagHeld;  // Stage C's flags
    CHECK(DecodeCut(b, n, r) && r.flags == (kFlagPaused | kFlagHeld));
    b[9] = 16;  // unknown flag
    CHECK(!DecodeCut(b, n, r));
    m.kind = 4;
    CHECK(EncodeCut(1, m, b, sizeof(b)) == 0);
}

void TestReserved() {
    std::uint8_t b[kScnMax];
    {
        PauseMsg m{77, 3, kPauseHeld};
        const std::size_t n = EncodePause(1, m, b, sizeof(b));
        PauseMsg r;
        CHECK(n == kScnPauseSize && DecodePause(b, n, r) && r.cut_no == 77 && r.kind == 3 && r.flags == kPauseHeld);
        CHECK(b[12] == 3 && b[13] == kPauseHeld);
        b[14] = 1;
        CHECK(!DecodePause(b, n, r));
        b[14] = 0;
        b[12] = 5;  // page kind out of range
        CHECK(!DecodePause(b, n, r));
        b[12] = 4;
        b[13] = 2;  // unknown flag
        CHECK(!DecodePause(b, n, r));
        m.kind = 5;
        CHECK(EncodePause(1, m, b, sizeof(b)) == 0);
        m.kind = 0;
        m.flags = 2;
        CHECK(EncodePause(1, m, b, sizeof(b)) == 0);
    }
    {
        ResumeMsg m{78, kPauseHeld};
        const std::size_t n = EncodeResume(2, m, b, sizeof(b));
        ResumeMsg r;
        CHECK(n == kScnResumeSize && n == 16 && DecodeResume(b, n, r) && r.cut_no == 78 && r.flags == kPauseHeld);
        PauseMsg p;
        CHECK(!DecodePause(b, n, p));  // a RESUME is not a PAUSE (the same size, another type)
        b[15] = 1;
        CHECK(!DecodeResume(b, n, r));
        b[15] = 0;
        b[12] = 2;
        CHECK(!DecodeResume(b, n, r));
        CHECK(!DecodeResume(b, 12, r));  // round 32 B's 12-byte RESUME
    }
    {
        SkipMsg m;
        m.cut_no = 79;
        m.guid[0] = 0xAB;
        m.guid[15] = 0xCD;
        const std::size_t n = EncodeSkip(3, m, b, sizeof(b));
        SkipMsg r;
        CHECK(n == kScnSkipSize && DecodeSkip(b, n, r) && r.cut_no == 79 && r.guid[0] == 0xAB && r.guid[15] == 0xCD);
        CHECK(!DecodeSkip(b, n - 2, r));
    }
    {  // Stage E: AREA (no longer reserved)
        AreaMsg m;
        m.area = 500;
        m.prev = 100;
        m.pending = kNoArea;
        m.phase = kSecIn;
        m.section = 500;
        m.section_no = 7;
        m.gs = kGsWW1 | kGsNight;
        const std::size_t n = EncodeArea(4, m, b, sizeof(b));
        AreaMsg r;
        CHECK(n == kScnAreaSize && n == 30 && DecodeArea(b, n, r) && r.area == 500 && r.prev == 100 && r.pending == kNoArea && r.phase == kSecIn &&
              r.section == 500 && r.section_no == 7 && r.gs == (kGsWW1 | kGsNight));
        CHECK(!AreaChanged(m, r));
        CHECK(!DecodeArea(b, n - 1, r));
        b[15] = 1;  // the pad
        CHECK(!DecodeArea(b, n, r));
        b[15] = 0;
        b[14] = 4;  // phase out of range
        CHECK(!DecodeArea(b, n, r));
        b[14] = kSecIn;
        CHECK(DecodeArea(b, n, r));
        AreaMsg bad = m;
        bad.section = 0;  // in a section without one
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.section = 100;  // not a linear area
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.phase = kSecOpen;  // open with a section
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.gs |= 1ull << 3;  // a bit outside kAreaGsMask
        CHECK(!AreaMsgOk(bad));
        AreaMsg moved = m;
        moved.section_no = 8;
        CHECK(AreaChanged(m, moved));
        moved = m;
        moved.prev = 200;  // prev alone is no change
        CHECK(!AreaChanged(m, moved));
    }
    {
        StoryTagMsg m;
        m.episode = 3;
        m.main_done = 41;
        m.sub_done = 300;
        m.highest_order = 1234;
        m.done_crc = 0xDEADBEEFu;
        const std::size_t n = EncodeStoryTag(5, m, b, sizeof(b));
        StoryTagMsg r;
        CHECK(n == kScnStoryTagSize && DecodeStoryTag(b, n, r) && r.episode == 3 && r.main_done == 41 && r.sub_done == 300 &&
              r.highest_order == 1234 && r.done_crc == 0xDEADBEEFu);
        b[9] = 1;
        CHECK(!DecodeStoryTag(b, n, r));
    }
    // an unknown type
    std::uint8_t u[12] = {'S', 'C', 'N', '1', 1, 9, 0, 0, 0, 0, 0, 0};
    ScnHeader h;
    CHECK(!DecodeScnHeader(u, sizeof(u), h));
    for (std::uint8_t t = 0; t <= kScnCutPlan; ++t) CHECK(ScnSizeOf(t) >= kScnHeader && ScnSizeOf(t) <= kScnMax);
}

// Round 33 S3: CUTPLAN (type 7, 60 B), strict like the others; an older build's decoder refuses the type (rx_bad).
void TestCutPlan() {
    std::uint8_t b[kScnMax];
    CutPlanMsg m;
    m.cut_no = 12;
    m.kind = kPlanIdle;
    m.area = 0x1F4;
    for (int i = 0; i < 16; ++i) m.net[i] = static_cast<std::uint8_t>(0x10 + i);
    m.pos[0] = -1234.5f;
    m.pos[1] = 88.25f;
    m.pos[2] = 7.0f;
    static_assert(kScnCutPlanSize == 60 && kScnCutPlanSize <= kScnMax, "60 B");
    CHECK(ScnSizeOf(kScnCutPlan) == kScnCutPlanSize);
    std::size_t n = EncodeCutPlan(5, m, b, sizeof(b));
    CHECK(n == kScnCutPlanSize);
    CHECK(b[5] == kScnCutPlan && b[12] == kPlanIdle && b[13] == 0 && b[16] == 0x10 && b[31] == 0x1F);
    CutPlanMsg r;
    CHECK(DecodeCutPlan(b, n, r) && r.cut_no == 12 && r.kind == kPlanIdle && r.area == 0x1F4 && std::memcmp(r.net, m.net, 16) == 0 &&
          GuidZero(r.play) && r.pos[0] == -1234.5f && r.pos[1] == 88.25f && r.pos[2] == 7.0f);
    CHECK(!DecodeCutPlan(b, n - 1, r));  // exact size
    b[13] = 1;                           // the pad
    CHECK(!DecodeCutPlan(b, n, r));
    b[13] = 0;
    b[12] = 3;  // an unknown kind
    CHECK(!DecodeCutPlan(b, n, r));
    b[12] = kPlanFact;  // a play fact plan without its fact
    CHECK(!DecodeCutPlan(b, n, r));
    b[12] = kPlanIdle;
    b[40] = 1;  // an idle start with a play fact
    CHECK(!DecodeCutPlan(b, n, r));
    b[40] = 0;
    CHECK(DecodeCutPlan(b, n, r));
    // the play fact kind
    m.kind = kPlanFact;
    CHECK(EncodeCutPlan(5, m, b, sizeof(b)) == 0);  // no play fact
    m.play[0] = 0xAA;
    n = EncodeCutPlan(6, m, b, sizeof(b));
    CHECK(n == kScnCutPlanSize && DecodeCutPlan(b, n, r) && r.kind == kPlanFact && r.play[0] == 0xAA);
    // refused to encode: no network, a position not finite or far off, a small buffer
    CutPlanMsg z = m;
    std::memset(z.net, 0, 16);
    CHECK(EncodeCutPlan(1, z, b, sizeof(b)) == 0);
    z = m;
    z.pos[1] = std::nanf("");
    CHECK(EncodeCutPlan(1, z, b, sizeof(b)) == 0);
    z = m;
    z.pos[2] = 2.0e6f;
    CHECK(EncodeCutPlan(1, z, b, sizeof(b)) == 0);
    z = m;  // review fix: all zero is no position (the host's Sam was not read)
    z.pos[0] = z.pos[1] = z.pos[2] = 0.0f;
    CHECK(!CutPlanOk(z) && EncodeCutPlan(1, z, b, sizeof(b)) == 0);
    z.pos[2] = 0.5f;  // one axis off zero is a position
    CHECK(CutPlanOk(z));
    CHECK(EncodeCutPlan(1, m, b, kScnCutPlanSize - 1) == 0);
    // another type's bytes are not a CUTPLAN
    CutMsg c;
    const std::size_t cn = EncodeCut(1, c, b, sizeof(b));
    CHECK(cn > 0 && !DecodeCutPlan(b, cn, r));
    // the HELLO cap
    static_assert(kCapCutPlan == 0x20 && (kCapCutPlan & (kCapCut | kCapPause | kCapSkip | kCapArea | kCapStoryTag)) == 0, "a new HELLO bit");
    CHECK(std::strcmp(PlanKindName(kPlanIdle), "idle start") == 0 && std::strcmp(PlanKindName(kPlanFact), "play fact") == 0 &&
          std::strcmp(PlanKindName(0), "?") == 0);
}

void TestLinked() {
    std::uint8_t a[16] = {1, 2, 3}, b[16] = {1, 2, 3}, z[16] = {}, c[16] = {9};
    CHECK(Linked(a, 1000, b, 1000));
    CHECK(Linked(a, 1000, b, 6000));
    CHECK(!Linked(a, 1000, b, 6001));
    CHECK(Linked(a, 6000, b, 1000));
    CHECK(!Linked(z, 1000, z, 1000));
    CHECK(!Linked(a, 1000, c, 1000));
    // round 33 S3: a followed cutscene links within kFollowLinkWindowMs (the guest starts it after the plan, a teleport, a stream-in)
    static_assert(kFollowLinkWindowMs == 30000, "30 s");
    CHECK(!Linked(a, 1000, b, 12000));
    CHECK(Linked(a, 1000, b, 12000, kFollowLinkWindowMs));
    CHECK(Linked(a, 31000, b, 1000, kFollowLinkWindowMs));
    CHECK(!Linked(a, 1000, b, 31001, kFollowLinkWindowMs));
    CHECK(!Linked(a, 1000, c, 1000, kFollowLinkWindowMs));
}

// Round 33 S3: the cut follow's rules.
void TestBossFightCut() {
    CHECK(BossFightCutMission("ldfn_00615_demo_playing_Cs07s00800") == 615);
    CHECK(BossFightCutMission("ldfp_00615_demo_playing_Cs07s00850") == 615);
    CHECK(BossFightCutMission("ldfn_20615_x") == 20615);
    CHECK(BossFightCutMission("ldfp_20610_x") == 20610);
    CHECK(BossFightCutMission("ldfn_00060_Cs02S00850_play") == 0);   // another mission
    CHECK(BossFightCutMission("ldfn_00610_x") == 0);                 // the mission before (not a fight)
    CHECK(BossFightCutMission("ldfx_00615_x") == 0);                 // not ldfn_ / ldfp_
    CHECK(BossFightCutMission("ldfn_0615_x") == 0);                  // four digits
    CHECK(BossFightCutMission("ldfn_00615") == 0);                   // no '_' after the id
    CHECK(BossFightCutMission("") == 0 && BossFightCutMission(nullptr) == 0);
    char t[160];
    BossFightCutText("cs07_00800", 615, t, sizeof(t));
    CHECK(std::strcmp(t, "cs07_00800 is mission 615's boss-fight cutscene (never followed on the guest)") == 0);
    BossFightCutText(nullptr, 20615, t, sizeof(t));
    CHECK(std::strcmp(t, "? is mission 20615's boss-fight cutscene (never followed on the guest)") == 0);
}

void TestCutFollow() {
    // the start names the cutscene that begins up to 10 s after it, or 2 s before it
    CHECK(PlanStartMatches(1000, 1000));
    CHECK(PlanStartMatches(1000, 11000));
    CHECK(!PlanStartMatches(1000, 11001));
    CHECK(PlanStartMatches(3000, 1000));
    CHECK(!PlanStartMatches(3001, 1000));
    CHECK(!PlanStartMatches(0, 1000));
    CHECK(!PlanStartMatches(1000, 0));
    // review fix: which start names the cutscene (begin at 20000)
    PlanCand pc[4];
    CHECK(PickPlanStart(pc, 0, 20000).index == -1 && std::strcmp(PickPlanStart(pc, 0, 20000).why, "no catalogued network start at its begin") == 0);
    pc[0] = {11000, kPlanFact, 16, true};  // story_cut's play fact, 9 s before
    pc[1] = {19500, kPlanIdle, 3, true};   // an idle catalogued network streaming in later
    PlanPick pp = PickPlanStart(pc, 2, 20000);
    CHECK(pp.index == 0 && std::strcmp(pp.why, "a play fact start") == 0);  // the fact start wins over a later idle start
    pc[0] = {19000, kPlanIdle, -1, true};  // an idle start of a network outside the catalogue (ambient, gameplay)
    pp = PickPlanStart(pc, 1, 20000);
    CHECK(pp.index == -1 && std::strncmp(pp.why, "only starts of networks outside", 31) == 0);
    pc[1] = {19500, kPlanIdle, 3, true};
    CHECK(PickPlanStart(pc, 2, 20000).index == 1);
    pc[1].at = 17999;  // an idle start more than 2 s before the begin: not this cutscene's
    CHECK(PickPlanStart(pc, 2, 20000).index == -1);
    pc[1].at = 22000;  // 2 s after: still
    CHECK(PickPlanStart(pc, 2, 20000).index == 1);
    pc[1].at = 19500;
    pc[1].running = false;  // its network no longer runs (idle again, or gone)
    CHECK(PickPlanStart(pc, 2, 20000).index == -1);
    pc[1].running = true;
    pc[2] = {19800, kPlanIdle, 7, true};  // two catalogued networks at the begin: it cannot be told which
    pp = PickPlanStart(pc, 3, 20000);
    CHECK(pp.index == -1 && std::strncmp(pp.why, "more than one catalogued network", 32) == 0);
    pc[2].row = 3;  // the same network twice: the latest
    CHECK(PickPlanStart(pc, 3, 20000).index == 2);
    pc[3] = {9000, kPlanFact, 16, true};  // a fact start more than 10 s before: not this cutscene's
    CHECK(PickPlanStart(pc + 3, 1, 20000).index == -1);
    // the guest's gate
    CutFollowIn in;
    in.local_guest = in.host_save = in.session = in.in_world = true;
    CHECK(CutFollowGate(in).step == CutFollowStep::start);
    in.host_area = in.local_area = 500;
    CHECK(CutFollowGate(in).step == CutFollowStep::start);
    in.local_area = 510;
    CHECK(CutFollowGate(in).step == CutFollowStep::wait && std::strcmp(CutFollowGate(in).why, "the host is in another area") == 0);
    in.local_area = -1;  // unknown: no area check
    CHECK(CutFollowGate(in).step == CutFollowStep::start);
    in.local_cut = true;
    CHECK(CutFollowGate(in).step == CutFollowStep::wait && std::strcmp(CutFollowGate(in).why, "this game plays a cutscene of its own") == 0);
    in.area_change = true;
    CHECK(CutFollowGate(in).step == CutFollowStep::wait && std::strcmp(CutFollowGate(in).why, "an area change is under way") == 0);
    in.in_world = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::wait && std::strcmp(CutFollowGate(in).why, "not in the world") == 0);
    in.catalogued = false;  // review fix: a network no demo scene of the catalogue has: never started
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strncmp(CutFollowGate(in).why, "its network is not a catalogued", 31) == 0);
    in.catalogued = true;
    in.session = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strcmp(CutFollowGate(in).why, "the co-op save session is off") == 0);
    in.host_save = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strcmp(CutFollowGate(in).why, "host_save=0") == 0);
    in.local_guest = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strcmp(CutFollowGate(in).why, "not a guest") == 0);
    in.enabled = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strcmp(CutFollowGate(in).why, "cut_follow=0") == 0);
    // 3 s from the plan, or from a teleport after it
    CHECK(!CutFollowExpired(1000, 0, 4000));
    CHECK(CutFollowExpired(1000, 0, 4001));
    CHECK(!CutFollowExpired(1000, 2500, 5500));
    CHECK(CutFollowExpired(1000, 2500, 5501));
    CHECK(CutFollowExpired(1000, 500, 4001));  // a teleport before the plan does not count
    // review fix: the registry first; the teleport only for a network that must stream in, to its scene's origin
    CutGoIn g;
    g.here = CutNetHere::present;
    g.dist_m = 5000;  // far, but the network is here: no teleport
    CHECK(CutFollowNext(g).go == CutGo::start);
    g.here = CutNetHere::never;  // it runs, it has played: held, nothing moved
    CHECK(CutFollowNext(g).go == CutGo::hold);
    g.here = CutNetHere::unknown;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.here = CutNetHere::absent;
    g.scene_known = false;  // not here, its scene not in this world: held, nothing moved
    CHECK(CutFollowNext(g).go == CutGo::hold);
    g.scene_known = true;
    g.radius_m = 400;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.dist_m = 400;  // within its radius: it streams in by itself
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.radius_m = 10;  // a small radius: at least 40 m
    g.dist_m = 40;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.dist_m = 40.5;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.tried = true;  // once per plan
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.tried = false;
    g.dist_m = -1;  // Sam's position unknown: no teleport
    CHECK(CutFollowNext(g).go == CutGo::wait);
    // the host's frame, extrapolated at 30 a second while it plays, at most kPartnerStaleMs on
    CHECK(HostFrameNow(100, 1000, 1000, false) == 100);
    CHECK(HostFrameNow(100, 1000, 2000, false) == 130);
    CHECK(HostFrameNow(100, 1000, 2000, true) == 100);
    CHECK(HostFrameNow(100, 1000, 900, false) == 100);
    CHECK(HostFrameNow(100, 1000, 60000, false) == 190);  // 3 s at most
    CHECK(HostFrameNow(0xFFFFFFF0u, 1000, 4000, false) == 0xFFFFFFFFu);
    // the catch-up seek
    CatchUpIn c;
    c.linked = c.partner_fresh = true;
    c.now = 10000;
    c.linked_ms = 5000;
    c.local_frame = 100;
    c.local_stop = 2000;
    c.host_frame = 131;
    CatchUpOut o = CatchUp(c);
    CHECK(o.seek && o.target == 131 && o.behind == 31 && std::strcmp(o.why, "behind the host") == 0);
    c.host_frame = 130;
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "within 30 frames") == 0);
    c.host_frame = 50;  // ahead of the host: never seeked back
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "not behind (never seeked back)") == 0);
    c.host_frame = 100;
    CHECK(!CatchUp(c).seek);
    c.host_frame = 500;
    c.last_seek_ms = 8001;
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "seeked less than 2 s ago") == 0);
    c.last_seek_ms = 8000;
    CHECK(CatchUp(c).seek);
    c.host_frame = 5000;  // past the guest's stop frame: to its last frame
    o = CatchUp(c);
    CHECK(o.seek && o.target == 1999);
    c.local_stop = 0xFFFFFFFFu;  // unknown stop: the host's frame
    o = CatchUp(c);
    CHECK(o.seek && o.target == 5000);
    c.local_stop = 101;
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "at its end") == 0);
    c.local_stop = 2000;
    c.now = 5999;  // linked less than 1 s ago
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "just started") == 0);
    c.now = 10000;
    c.paused = true;
    CHECK(!CatchUp(c).seek && std::strcmp(CatchUp(c).why, "a pause is open") == 0);
    c.paused = false;
    c.partner_fresh = false;
    CHECK(!CatchUp(c).seek && std::strcmp(CatchUp(c).why, "no fresh CUT from the host") == 0);
    c.partner_fresh = true;
    c.linked = false;
    CHECK(!CatchUp(c).seek && std::strcmp(CatchUp(c).why, "not linked") == 0);
}

HoldIn GuestIn() {
    HoldIn h;
    h.sync_on = h.hold_on = h.local_guest = h.host_save = h.session = h.in_world = h.link_up = true;
    h.partner_kind = kCutscene;
    return h;
}

void TestHold() {
    HoldIn h = GuestIn();
    CHECK(HoldGuest(h).what == Hold::hold);
    h.host_save = false;
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "host_save=0") == 0);
    h = GuestIn();
    h.hold_on = false;
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "cutscene_hold=0") == 0);
    h = GuestIn();
    h.session = false;
    CHECK(HoldGuest(h).what == Hold::banner);
    h = GuestIn();
    h.in_world = false;  // the guest at the title screen or in a load: never held
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "not in the world") == 0);
    h = GuestIn();
    h.local_guest = false;  // the host is never held
    CHECK(HoldGuest(h).what == Hold::banner);
    h = GuestIn();
    h.linked = true;
    CHECK(HoldGuest(h).what == Hold::none && std::strcmp(HoldGuest(h).why, "linked") == 0);
    h = GuestIn();
    h.partner_ms = kHoldCapMs;
    CHECK(HoldGuest(h).what == Hold::banner);
    h.partner_ms = kHoldCapMs - 1;
    CHECK(HoldGuest(h).what == Hold::hold);
    h = GuestIn();
    h.link_up = false;
    CHECK(HoldGuest(h).what == Hold::none);
    h = GuestIn();
    h.sync_on = false;
    CHECK(HoldGuest(h).what == Hold::none);
    h = GuestIn();
    h.partner_kind = kNone;
    CHECK(HoldGuest(h).what == Hold::none);
}

void TestEpisode() {
    Episode e;
    StepIn in;
    in.h = GuestIn();
    in.now = 1000;
    in.partner_cut = true;
    in.kind = kCutscene;
    in.partner_since = 900;
    in.guid[0] = 7;
    StepOut o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held && e.since == 900 && o.decision.what == Hold::hold);
    in.now = 2000;
    o = StepEpisode(e, in);
    CHECK(!o.begin && !o.hold_on && !o.hold_off && e.held);
    // the cap: released, banner kept
    in.now = 900 + kHoldCapMs;
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !e.held && e.on && o.decision.what == Hold::banner);
    // over
    in.partner_cut = false;
    in.now += 500;
    o = StepEpisode(e, in);
    CHECK(o.end && !o.hold_off && !e.on && o.lasted_ms == kHoldCapMs + 500);
    // a hold ended by the host's end
    in.partner_cut = true;
    in.now = 10000;
    in.partner_since = 0;  // unknown: now
    o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.since == 10000);
    in.partner_cut = false;  // the link went down / the partner's cutscene is over / stale
    in.now = 12500;
    o = StepEpisode(e, in);
    CHECK(o.end && o.hold_off && o.lasted_ms == 2500);
    // linked after the start: released at once, logged once
    in.partner_cut = true;
    in.now = 20000;
    o = StepEpisode(e, in);
    CHECK(o.hold_on);
    in.now = 21000;
    in.linked = true;
    o = StepEpisode(e, in);
    CHECK(o.linked && o.hold_off && !e.held && o.decision.what == Hold::none);
    in.now = 21500;
    o = StepEpisode(e, in);
    CHECK(!o.linked && !o.hold_off);
    // host_save=0: banner only, never a hold
    e = Episode{};
    in.linked = false;
    in.h.host_save = false;
    o = StepEpisode(e, in);
    CHECK(o.begin && !o.hold_on && o.decision.what == Hold::banner);
    // a new GUID inside the same episode
    in.guid[0] = 8;
    o = StepEpisode(e, in);
    CHECK(o.guid_changed && !o.begin);
    // the guest leaves the world (the title, a load) mid-hold: released, banner kept; back in the world: held again
    e = Episode{};
    in.h = GuestIn();
    in.now = 30000;
    in.partner_since = 0;
    o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held);
    in.h.in_world = false;
    in.now = 31000;
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !o.end && !e.held && e.on && o.decision.what == Hold::banner);
    in.h.in_world = true;
    in.now = 32000;
    o = StepEpisode(e, in);
    CHECK(o.hold_on && !o.begin && e.held);
}

void TestSkip() {
    CHECK(GuestMaySkip(GuestSkip::never, false, true));  // the host always may
    CHECK(!GuestMaySkip(GuestSkip::never, true, false));
    CHECK(GuestMaySkip(GuestSkip::solo, true, false));
    CHECK(!GuestMaySkip(GuestSkip::solo, true, true));
    // MaySkip: the reasons, host_save=0 (cosmetic only: never refused), linked before never
    CHECK(MaySkip(GuestSkip::never, false, true, true).act && std::strcmp(MaySkip(GuestSkip::never, false, true, true).why, "host") == 0);
    CHECK(MaySkip(GuestSkip::never, true, false, true).act);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, false, true).why, "host_save=0") == 0);
    CHECK(!MaySkip(GuestSkip::solo, true, true, true).act);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, true, true).why, "linked to the host's cutscene") == 0);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, true, false).why, "cutscene_guest_skip=never") == 0);
    CHECK(MaySkip(GuestSkip::solo, true, true, false).act && std::strcmp(MaySkip(GuestSkip::solo, true, true, false).why, "solo cutscene") == 0);
    // the ini value
    CHECK(ParseGuestSkip("never") == 0 && ParseGuestSkip("0") == 0 && ParseGuestSkip("solo") == 1 && ParseGuestSkip("1") == 1);
    CHECK(ParseGuestSkip("always") == -1 && ParseGuestSkip("") == -1 && ParseGuestSkip(nullptr) == -1);
    CHECK(std::strcmp(GuestSkipName(0), "never") == 0 && std::strcmp(GuestSkipName(1), "solo") == 0 && std::strcmp(GuestSkipName(7), "?") == 0);
    // the host's SKIP on the guest: the same non-zero root GUID only
    std::uint8_t g[16] = {};
    SkipMsg m;
    m.cut_no = 4;
    CHECK(!RemoteSkipApplies(true, true, true, g, m).act && std::strcmp(RemoteSkipApplies(true, true, true, g, m).why, "no root GUID here") == 0);
    g[0] = 0x21;
    m.guid[0] = 0x21;
    CHECK(RemoteSkipApplies(true, true, true, g, m).act);
    CHECK(std::strcmp(RemoteSkipApplies(true, true, false, g, m).why, "no cutscene here") == 0);
    CHECK(std::strcmp(RemoteSkipApplies(true, false, true, g, m).why, "host_save=0") == 0);
    CHECK(std::strcmp(RemoteSkipApplies(false, true, true, g, m).why, "not a guest") == 0);
    m.guid[15] = 1;
    CHECK(std::strcmp(RemoteSkipApplies(true, true, true, g, m).why, "a different cutscene") == 0);
    // did the skip land: the cutscene over, a new cut number, or another GUID
    std::uint8_t g2[16] = {};
    g2[0] = 0x21;
    CHECK(!SkipLanded(3, g, kCutscene, 3, g2));
    CHECK(SkipLanded(3, g, kNone, 3, g2));
    CHECK(SkipLanded(3, g, kCutscene, 4, g2));
    g2[1] = 9;  // the next scene (e3f62619 after the bed scene) under the same cut number
    CHECK(SkipLanded(3, g, kCutscene, 3, g2));
}

void TestPauseMirror() {
    MirrorIn in;
    in.pause_sync = true;
    in.host_save = true;
    in.partner = true;
    in.local_cut = true;
    in.local_cut_no = 7;
    // the gate
    {
        MirrorIn x = in;
        x.pause_sync = false;
        CHECK(!LocalOpenSends(x, false).act && std::strcmp(LocalOpenSends(x, false).why, "cutscene_pause_sync=0") == 0);
        x = in;
        x.host_save = false;
        CHECK(std::strcmp(LocalOpenSends(x, false).why, "host_save=0") == 0);
        CHECK(!RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).act);
        CHECK(HeldPress(x, false) == Press::none);
        x = in;
        x.partner = false;
        CHECK(std::strcmp(LocalOpenSends(x, false).why, "no partner with the pause mirror") == 0);
    }
    // the host in its cutscene, the guest held behind it
    MirrorIn host = in;
    host.partner_held = true;
    CHECK(LocalOpenSends(host, false).act);
    CHECK(!LocalOpenSends(host, true).act && std::strcmp(LocalOpenSends(host, true).why, "our echo of the partner's pause") == 0);
    host.partner_held = false;
    CHECK(!LocalOpenSends(host, false).act && std::strcmp(LocalOpenSends(host, false).why, "the partner is not in this cutscene") == 0);
    host.partner_held = true;
    // the held guest's PAUSE names our cut number
    CHECK(RemotePauseOpens(host, PauseMsg{7, 0, kPauseHeld}).act);
    CHECK(std::strcmp(RemotePauseOpens(host, PauseMsg{6, 0, kPauseHeld}).why, "a stale request (another cut number)") == 0);
    CHECK(std::strcmp(RemotePauseOpens(host, PauseMsg{7, 3, 0}).why, "not linked") == 0);  // not held, not linked
    {
        MirrorIn x = host;
        x.pause_open = true;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "the pause is already open") == 0);
        x.pause_open = false;
        x.menu_open = true;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "a menu is open") == 0);
        x.menu_open = false;
        x.local_cut = false;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "no cutscene here") == 0);
    }
    // RESUME closes only an open pause, of our cutscene
    CHECK(std::strcmp(RemoteResumeCloses(host, ResumeMsg{7, kPauseHeld}).why, "no pause open here") == 0);
    host.pause_open = true;
    CHECK(RemoteResumeCloses(host, ResumeMsg{7, kPauseHeld}).act);
    CHECK(!RemoteResumeCloses(host, ResumeMsg{8, kPauseHeld}).act);
    // our close: RESUME unless a skip or an echo
    CHECK(LocalCloseSends(host, false, false).act);
    CHECK(std::strcmp(LocalCloseSends(host, false, true).why, "a skip") == 0);
    CHECK(std::strcmp(LocalCloseSends(host, true, false).why, "our echo of the partner's resume") == 0);
    {
        MirrorIn x = host;
        x.partner_held = false;
        CHECK(std::strcmp(LocalCloseSends(x, false, false).why, "the partner is not in this cutscene") == 0);
        x.local_cut = false;
        CHECK(std::strcmp(LocalCloseSends(x, false, false).why, "no cutscene here") == 0);
    }
    // the held guest: no cutscene of its own; START toggles by the host's paused flag
    MirrorIn guest = in;
    guest.local_cut = false;
    guest.local_cut_no = 0;
    guest.held = true;
    guest.partner_cut = true;
    guest.partner_cut_no = 7;
    CHECK(HeldPress(guest, false) == Press::pause);
    CHECK(HeldPress(guest, true) == Press::resume);
    {
        MirrorIn x = guest;
        x.held = false;
        CHECK(HeldPress(x, false) == Press::none);
        x = guest;
        x.partner_cut = false;
        CHECK(HeldPress(x, false) == Press::none);
    }
    // the host's own PAUSE reaches a held guest: nothing to open there
    CHECK(std::strcmp(RemotePauseOpens(guest, PauseMsg{7, 3, 0}).why, "no cutscene here") == 0);
    CHECK(!LocalOpenSends(guest, false).act);
    // linked: both in cut #7 / #3; the PAUSE names the sender's own cut number
    MirrorIn a = in;
    a.linked = true;
    a.partner_cut = true;
    a.partner_cut_no = 3;
    CHECK(LocalOpenSends(a, false).act && std::strcmp(LocalOpenSends(a, false).why, "linked") == 0);
    CHECK(RemotePauseOpens(a, PauseMsg{3, 3, 0}).act);
    CHECK(std::strcmp(RemotePauseOpens(a, PauseMsg{2, 3, 0}).why, "a stale request (another cut number)") == 0);
    a.pause_open = true;
    CHECK(RemoteResumeCloses(a, ResumeMsg{3, 0}).act);
    CHECK(!RemoteResumeCloses(a, ResumeMsg{2, 0}).act);
    // no loop: our echo open / close never sends back
    CHECK(!LocalOpenSends(a, true).act && !LocalCloseSends(a, true, false).act);
}

void TestText() {
    std::uint8_t g[16] = {0x03, 0x02, 0x01, 0x00, 0x05, 0x04, 0x07, 0x06, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    char t[40];
    GuidText(g, t, sizeof(t));
    CHECK(std::strcmp(t, "00010203-0405-0607-0809-0a0b0c0d0e0f") == 0);
    char b[120];
    BannerText("Sam", 12.4, false, b, sizeof(b));
    CHECK(std::strcmp(b, "Sam is in a cutscene (12 s)") == 0);
    BannerText(nullptr, 3, true, b, sizeof(b));
    CHECK(std::strcmp(b, "Your partner is in a cutscene: you wait until it ends (3 s)") == 0);
    BannerText("", -5, false, b, sizeof(b));
    CHECK(std::strcmp(b, "Your partner is in a cutscene (0 s)") == 0);
    BannerText("Sam", 8, true, b, sizeof(b), true);
    CHECK(std::strcmp(b, "Sam is in a cutscene (paused): you wait until it ends (8 s)") == 0);
    BannerText("Sam", 8, false, b, sizeof(b), true);
    CHECK(std::strcmp(b, "Sam is in a cutscene (paused) (8 s)") == 0);
    PausedByText("Fragile", b, sizeof(b));
    CHECK(std::strcmp(b, "Paused by Fragile") == 0);
    PausedByText(nullptr, b, sizeof(b));
    CHECK(std::strcmp(b, "Paused by your partner") == 0);
}
}  // namespace

// Stage E: the host's area tracker (StepSection) and its timings.
SectionIn Rd(double now, std::uint16_t area, bool changing = false, std::uint16_t pending = kNoArea) {
    SectionIn in;
    in.now = now;
    in.ok = true;
    in.area = area;
    in.changing = changing;
    in.pending = pending;
    return in;
}
SectionIn Off(double now, bool changing = false, std::uint16_t pending = kNoArea) {
    SectionIn in;
    in.now = now;
    in.changing = changing;
    in.pending = pending;
    return in;
}
SectionIn Ld(double now) {
    SectionIn in;
    in.now = now;
    in.loading = true;
    return in;
}

void TestSection() {
    CHECK(LinearArea(500) && LinearArea(510) && LinearArea(520) && LinearArea(600) && LinearArea(700) && LinearArea(1100) && LinearArea(1200) &&
          LinearArea(1400));
    CHECK(!LinearArea(0) && !LinearArea(100) && !LinearArea(1300) && !LinearArea(kNoArea));
    CHECK(OpenArea(0) && OpenArea(100) && OpenArea(400) && !OpenArea(500) && !OpenArea(kNoArea));
    // the game's save refusal 0x40 (0x142630260): the three flashbacks only
    CHECK(NoSaveArea(500) && NoSaveArea(510) && NoSaveArea(520) && !NoSaveArea(600) && !NoSaveArea(700) && !NoSaveArea(1100) && !NoSaveArea(200));
    {  // an announced area change in and out (the area jump: AreaChanging with the pending area, a load, the arrival)
        SectionState s;
        SectionOut o = StepSection(s, Rd(0, 100));
        CHECK(o.edge == SectionEdge::none && o.first && s.have && s.phase == kSecOpen);
        o = StepSection(s, Off(100, true, 500));  // the area unreadable during the change: the announcement still counts
        CHECK(o.edge == SectionEdge::none && s.announced == 500);
        StepSection(s, Ld(200));
        o = StepSection(s, Rd(300, 500));
        CHECK(o.edge == SectionEdge::start && o.story && o.section == 500 && o.from == 100 && o.to == 500 && !o.first);
        CHECK(s.phase == kSecIn && s.section == 500 && s.no == 1 && s.announced == kNoArea && s.prev == 100);
        o = StepSection(s, Rd(400, 500));
        CHECK(o.edge == SectionEdge::none);
        o = StepSection(s, Rd(1000, 500, true, 100));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecLeaving);
        StepSection(s, Off(1050, true, 100));
        StepSection(s, Ld(1100));
        o = StepSection(s, Rd(1200, 100));
        CHECK(o.edge == SectionEdge::end && o.story && !o.cancelled && o.section == 500 && o.lasted_ms == 900);
        CHECK(s.phase == kSecOpen && s.section == 0);
        // a save load into a section: not announced, so not the section's (its own offer carries it)
        StepSection(s, Ld(2000));
        o = StepSection(s, Rd(2100, 510));
        CHECK(o.edge == SectionEdge::start && !o.story && o.section == 510 && s.no == 2);
        // another linear area without a load: moved
        o = StepSection(s, Rd(3000, 520));
        CHECK(o.edge == SectionEdge::moved && o.story && o.section == 520 && s.no == 3 && s.section == 520);
        // and out by a load (unannounced): an end, not followed
        StepSection(s, Ld(4000));
        o = StepSection(s, Rd(4100, 0));
        CHECK(o.edge == SectionEdge::end && !o.story && o.lasted_ms == 1100);
    }
    {  // entering: the change seen with the area still readable; it does not come within 3 s: cancelled
        SectionState s;
        StepSection(s, Rd(10, 100));
        SectionOut o = StepSection(s, Rd(20, 100, true, 500));
        CHECK(o.edge == SectionEdge::start && o.story && s.phase == kSecEntering && s.section == 500);
        o = StepSection(s, Rd(30, 100, true, 500));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecEntering);
        o = StepSection(s, Rd(40, 100));  // the change is no longer under way
        CHECK(o.edge == SectionEdge::none && s.odd_since == 40);
        o = StepSection(s, Rd(40 + kSectionSettleMs - 1, 100));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecEntering);
        o = StepSection(s, Rd(40 + kSectionSettleMs, 100));
        CHECK(o.edge == SectionEdge::end && o.cancelled && !o.story && o.section == 500 && s.phase == kSecOpen);
    }
    {  // entering, then the arrival: no second edge
        SectionState s;
        StepSection(s, Rd(10, 100));
        CHECK(StepSection(s, Rd(20, 100, true, 600)).edge == SectionEdge::start);
        StepSection(s, Off(30, true, 600));
        StepSection(s, Ld(40));
        const SectionOut o = StepSection(s, Rd(50, 600));
        CHECK(o.edge == SectionEdge::none && o.area_changed && s.phase == kSecIn && s.section == 600 && s.no == 1);
    }
    {  // a leave that does not come: back in after 3 s, no edge
        SectionState s;
        StepSection(s, Rd(1, 500));
        StepSection(s, Rd(100, 500, true, 100));
        CHECK(s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200, 500)).edge == SectionEdge::none && s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200 + kSectionSettleMs - 1, 500)).edge == SectionEdge::none && s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200 + kSectionSettleMs, 500)).edge == SectionEdge::none && s.phase == kSecIn);
    }
    {  // the first reading in a section: a start, never story follow (the session's own load carries it)
        SectionState s;
        const SectionOut o = StepSection(s, Rd(1, 500));
        CHECK(o.edge == SectionEdge::start && o.first && !o.story && o.section == 500 && o.from == kNoArea);
    }
    {  // the pending area unreadable (its byte check): AreaChanging alone makes the load's arrival count
        SectionState s;
        StepSection(s, Rd(1, 100));
        SectionIn c = Off(10, true, kNoArea);
        c.pending_ok = false;
        StepSection(s, c);
        CHECK(s.change_seen);
        StepSection(s, Ld(20));
        const SectionOut o = StepSection(s, Rd(30, 600));
        CHECK(o.edge == SectionEdge::start && o.story && !s.change_seen);
    }
    {  // a load and the area unreadable: nothing changes
        SectionState s;
        StepSection(s, Rd(1, 100));
        CHECK(StepSection(s, Ld(10)).edge == SectionEdge::none && s.load_gap);
        CHECK(StepSection(s, Off(20)).edge == SectionEdge::none && s.load_gap && s.area == 100);
        CHECK(StepSection(s, Rd(30, 100)).edge == SectionEdge::none && !s.load_gap);
    }
    {  // AreaOf
        SectionState s;
        StepSection(s, Rd(1, 100));
        StepSection(s, Rd(10, 500));
        AreaMsg m = AreaOf(s, 0x1234, kGsWW1 | (1ull << 3));
        CHECK(m.area == 500 && m.prev == 100 && m.pending == kNoArea && m.phase == kSecIn && m.section == 500 && m.section_no == 1 && m.gs == kGsWW1);
        CHECK(AreaMsgOk(m));
        m = AreaOf(s, 100, kGsAreaChanging);
        CHECK(m.pending == 100 && AreaMsgOk(m));
        const SectionState none;
        m = AreaOf(none, kNoArea, 0);
        CHECK(m.area == kNoArea && m.phase == kSecOpen && m.section == 0 && AreaMsgOk(m));
    }
}

SectionHoldIn HoldBase() {
    SectionHoldIn in;
    in.local_guest = true;
    in.host_save = true;
    in.session = true;
    in.in_world = true;
    in.link_up = true;
    in.fresh = true;
    in.partner.area = 500;
    in.partner.prev = 100;
    in.partner.phase = kSecIn;
    in.partner.section = 500;
    in.partner.section_no = 1;
    in.local_ok = true;
    in.local_area = 100;
    in.now = 50000;
    return in;
}

void TestSectionHold() {
    SectionHoldIn in = HoldBase();
    SectionHoldOut o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.section == 500 && std::strcmp(o.why, "held") == 0);
    in.local_area = 500;  // followed by the host's save there
    o = SectionHold(in);
    CHECK(o.what == Hold::none && std::strcmp(o.why, "this game is in the same section") == 0);
    in = HoldBase();
    in.local_ok = false;  // this game loading: still the section's
    CHECK(SectionHold(in).what == Hold::hold);
    in = HoldBase();
    in.host_save = false;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section && std::strcmp(o.why, "host_save=0") == 0);
    in = HoldBase();
    in.hold_on = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "section_hold=0") == 0);
    in = HoldBase();
    in.local_guest = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "host (never held)") == 0);
    in = HoldBase();
    in.session = false;
    CHECK(SectionHold(in).what == Hold::banner);
    in = HoldBase();
    in.in_world = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "not in the world") == 0);
    in = HoldBase();
    in.held_ms = kHoldCapMs - 1;
    CHECK(SectionHold(in).what == Hold::hold);
    in.held_ms = kHoldCapMs;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "the 10 min cap") == 0);
    in = HoldBase();
    in.fresh = false;
    CHECK(SectionHold(in).what == Hold::none && SectionHold(in).text == SecText::none);
    in = HoldBase();
    in.link_up = false;
    CHECK(SectionHold(in).what == Hold::none);
    in = HoldBase();
    in.follow_on = false;
    CHECK(SectionHold(in).what == Hold::none);
    in = HoldBase();
    in.partner.phase = kSecEntering;  // the host's change under way
    CHECK(SectionHold(in).what == Hold::hold);
    // the host back in the open world
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.area = 100;
    o = SectionHold(in);
    CHECK(o.what == Hold::none && o.text == SecText::none);
    in.local_area = 500;  // this game still in the section: held until the host's next save
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::left && o.section == 500);
    in.host_save = false;  // host_save=0: this game's own linear areas are its own
    CHECK(SectionHold(in).what == Hold::none);
    // held through the whole section (no save inside): a 10 s countdown after its end
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.held_at_end = true;
    in.end_ms = 40000;
    in.now = 40000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown && o.left_ms == kSectionCountdownMs);
    in.now = 46000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown && o.left_ms == 4000);
    in.now = 40000 + kSectionCountdownMs - 1;
    CHECK(SectionHold(in).text == SecText::countdown);
    in.now = 40000 + kSectionCountdownMs;
    CHECK(SectionHold(in).what == Hold::none);
    in.now = 46000;
    in.held_at_end = false;
    CHECK(SectionHold(in).what == Hold::none);
    // the moments: Game Over, Knot Space, the staff roll hold; Subspace and a boss battle are a banner
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.gs = kGsGameOver;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::moment && o.moment == kMomGameOver);
    in.partner.gs = kGsKnotSpace;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).moment == kMomKnotSpace);
    in.partner.gs = kGsStaffRoll;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).moment == kMomStaffRoll);
    in.partner.gs = kGsSubspace;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.moment == kMomSubspace && std::strcmp(o.why, "a banner only") == 0);
    in.partner.gs = kGsBossBattle;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).moment == kMomBoss);
    in.host_save = false;
    in.partner.gs = kGsGameOver;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).moment == kMomGameOver);
    in = HoldBase();
    in.partner.gs = kGsKnotSpace;  // a moment over a section
    CHECK(SectionHold(in).text == SecText::moment && SectionHold(in).what == Hold::hold);
    // review fix: a moment that does not hold never releases a section, left or countdown hold
    in = HoldBase();
    in.partner.gs = kGsBossBattle;  // Cliff inside WW1, the guest not there yet
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.section == 500 && o.moment == kMomBoss);
    in.partner.gs = kGsSubspace | kGsStaySubspace;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).text == SecText::in_section);
    in.local_area = 500;  // the guest is there: the boss banner
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.moment == kMomSubspace && std::strcmp(o.why, "a banner only") == 0);
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.gs = kGsBossBattle;
    in.local_area = 500;  // left: the guest still in the section
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::left && o.moment == kMomBoss);
    in.local_area = 100;
    in.held_at_end = true;  // the countdown
    in.end_ms = 45000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown);
    in.held_at_end = false;  // nothing else: the boss banner
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.section == 0);
    in.host_save = false;  // host_save=0, the host in a section: the section banner, not the moment's
    in.partner.phase = kSecIn;
    in.partner.section = 500;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section);
    CHECK(MomentOf(kGsGameOver | kGsKnotSpace) == kMomGameOver && MomentOf(kGsKnotSpace | kGsStaffRoll) == kMomKnotSpace);
    CHECK(MomentOf(kGsStaySubspace) == kMomSubspace && MomentOf(kGsBossBattle | kGsSubspace) == kMomSubspace);
    CHECK(MomentOf(kGsWW1 | kGsNight | kGsAreaChanging) == kMomNone);
    CHECK(MomentHolds(kMomGameOver) && MomentHolds(kMomStaffRoll) && !MomentHolds(kMomSubspace) && !MomentHolds(kMomBoss));
    // round 35: the boss battle's banner is dropped only while the guest is in the same synced fight; no other moment is
    CHECK(MomentBannerShows(kMomBoss, false) && !MomentBannerShows(kMomBoss, true));
    CHECK(MomentBannerShows(kMomGameOver, true) && MomentBannerShows(kMomSubspace, true) && MomentBannerShows(kMomKnotSpace, true));
    CHECK(!MomentBannerShows(kMomNone, false));
}

void TestSectionText() {
    char b[200];
    SectionHoldOut o;
    o.what = Hold::hold;
    o.text = SecText::in_section;
    o.section = 500;
    SectionText("Alice", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Alice is in a flashback (WW1): you follow them in") == 0);   // no save there: the area change
    o.section = 600;
    SectionText("Alice", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Alice is in the Beach: you join at their next save there") == 0);
    o.section = 500;
    o.what = Hold::banner;
    SectionText(nullptr, o, b, sizeof(b));
    CHECK(std::strcmp(b, "The host is in a flashback (WW1)") == 0);
    o.section = 600;
    SectionText("", o, b, sizeof(b));
    CHECK(std::strcmp(b, "The host is in the Beach") == 0);
    o.section = 1200;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in a nightmare") == 0);
    o.section = 700;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Frange (the firing range)") == 0);
    o.what = Hold::hold;
    o.text = SecText::left;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you follow at their next save") == 0);
    o.text = SecText::countdown;
    o.left_ms = 5500;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you go on in 6 s") == 0);
    o.left_ms = 10000;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you go on in 10 s") == 0);
    o.text = SecText::moment;
    o.moment = kMomGameOver;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo's game is over: you wait for the retry") == 0);
    o.moment = kMomStaffRoll;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo watches the staff roll: you wait until it ends") == 0);
    o.what = Hold::banner;
    o.moment = kMomSubspace;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Subspace") == 0);
    o.moment = kMomKnotSpace;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Knot Space") == 0);
    o.text = SecText::none;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(b[0] == 0);
    CHECK(std::strcmp(SectionName(510), "WW2") == 0 && std::strcmp(SectionName(1400), "nightmare 4") == 0 && std::strcmp(SectionName(100), "?") == 0);
    // round 33 S2: this game follows by its own area change
    o = SectionHoldOut{};
    o.what = Hold::banner;
    o.text = SecText::in_section;
    o.section = 600;
    o.follow = true;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in the Beach: you follow them in") == 0);
    o.what = Hold::hold;  // held while the follow waits: the same text
    o.section = 1100;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in a nightmare: you follow them in") == 0);
    o.text = SecText::left;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you follow them out") == 0);
    o.what = Hold::banner;
    o.text = SecText::region;
    o.region = 100;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in the East: you follow them there") == 0);
    o.region = 0;
    SectionText(nullptr, o, b, sizeof(b));
    CHECK(std::strcmp(b, "The host is in another region: you follow them there") == 0);
    CHECK(std::strcmp(AreaLabel(600), "the Beach") == 0 && std::strcmp(AreaLabel(200), "Central") == 0 && std::strcmp(AreaLabel(400), "West") == 0 &&
          std::strcmp(AreaLabel(7), "?") == 0);
}

// ---------------------------------------------------------------- round 33 S2: the guest follows the host's area
FollowIn FollowBase(std::uint16_t host_area, std::uint16_t local_area, double now) {
    FollowIn in;
    in.on = true;
    in.fresh = true;
    in.host.area = host_area;
    in.host.prev = 200;
    in.host.phase = LinearArea(host_area) ? kSecIn : kSecOpen;
    in.host.section = LinearArea(host_area) ? host_area : 0;
    in.host.section_no = 1;
    in.local_ok = true;
    in.local_area = local_area;
    in.now = now;
    return in;
}

void TestFollowDecide() {
    // the host into the Beach: 2 s to settle, then follow
    FollowState s;
    FollowOut o = FollowDecide(s, FollowBase(200, 200, 1000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::off && std::strcmp(o.why, "the same area") == 0);
    o = FollowDecide(s, FollowBase(600, 200, 100000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::settling && o.target == 600);
    o = FollowDecide(s, FollowBase(600, 200, 101999));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::settling);
    o = FollowDecide(s, FollowBase(600, 200, 102000));
    CHECK(o.act == FollowAct::follow && o.stage == FollowStage::running && o.target == 600);
    // refused (the world gate): waiting, again after 3 s
    FollowRefused(s, 102000);
    o = FollowDecide(s, FollowBase(600, 200, 104000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::waiting);
    o = FollowDecide(s, FollowBase(600, 200, 105000));
    CHECK(o.act == FollowAct::follow);
    // review fix: refused for this game's own Sam (on a bike, a menu): waiting_local (never held), again after 3 s
    FollowRefused(s, 105000, true);
    o = FollowDecide(s, FollowBase(600, 200, 107000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::waiting_local && RefusedStage(true) == FollowStage::waiting_local);
    o = FollowDecide(s, FollowBase(600, 200, 108000));
    CHECK(o.act == FollowAct::follow);
    FollowRequested(s, 105000, 600);
    CHECK(s.awaiting && s.first_ms == 100000);
    // the change runs: running, nothing new
    FollowIn in = FollowBase(600, 200, 106000);
    in.running = true;
    o = FollowDecide(s, in);
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::running && o.target == 600);
    in.local_ok = false;  // loading
    in.now = 110000;
    CHECK(FollowDecide(s, in).stage == FollowStage::running);
    // round 34: the area reads the target during the load and the Accept wait: not landed until this game is out of it
    in = FollowBase(600, 600, 111000);
    in.on = false;  // coop::WorldReady is not "the load is over" (run 211912: true 6.5 s before the Accept)
    in.running = true;
    in.local_loading = true;
    o = FollowDecide(s, in);
    CHECK(!o.landed && s.awaiting && o.stage == FollowStage::running);
    // landed: the line once, then the same area
    in = FollowBase(600, 600, 114000);
    o = FollowDecide(s, in);
    CHECK(o.landed && o.landed_after_ms == 14000 && o.act == FollowAct::none && o.stage == FollowStage::off);
    CHECK(!FollowDecide(s, in).landed);
    // the host moves on at once (600 -> 1100, a "moved"): no new request within 10 s of this game's landing
    o = FollowDecide(s, FollowBase(1100, 600, 115000));
    CHECK(o.stage == FollowStage::settling);
    o = FollowDecide(s, FollowBase(1100, 600, 120000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::settling && std::strcmp(o.why, "this game's area changed less than 10 s ago") == 0);
    o = FollowDecide(s, FollowBase(1100, 600, 124000));
    CHECK(o.act == FollowAct::follow && o.target == 1100);
    // the host's change under way: settling (the 2 s start again after it)
    s = FollowState{};
    in = FollowBase(500, 200, 1000);
    in.host.gs = kGsAreaChanging;
    o = FollowDecide(s, in);
    CHECK(o.stage == FollowStage::settling && std::strcmp(o.why, "the host's area change is under way") == 0);
    in = FollowBase(200, 200, 1000);
    in.host.phase = kSecEntering;
    in.host.section = 500;
    in.host.pending = 500;
    o = FollowDecide(s, in);  // entering from this game's area: the follow from the start (a banner, no hold)
    CHECK(o.stage == FollowStage::settling && o.target == 500 && o.act == FollowAct::none);
    in.local_area = 100;
    CHECK(FollowDecide(s, in).stage == FollowStage::settling);
    in.local_area = 500;  // the host comes to this game's area: nothing
    o = FollowDecide(s, in);
    CHECK(o.stage == FollowStage::off && std::strcmp(o.why, "the host comes to this game's area") == 0);
    in = FollowBase(200, 200, 1000);  // entering the Beach with section_follow_area=0: not followed (the old hold)
    in.host.phase = kSecEntering;
    in.host.section = 600;
    in.host.pending = 600;
    in.all = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    // back out to the open world, and an open region crossing
    s = FollowState{};
    FollowDecide(s, FollowBase(200, 500, 0));
    CHECK(FollowDecide(s, FollowBase(200, 500, 20000)).act == FollowAct::follow);
    s = FollowState{};
    FollowDecide(s, FollowBase(100, 200, 0));
    o = FollowDecide(s, FollowBase(100, 200, 20000));
    CHECK(o.act == FollowAct::follow && o.target == 100);
    // a host save on its way to this game: wait (logged), running (not held)
    s = FollowState{};
    in = FollowBase(600, 200, 0);
    in.incoming = true;
    o = FollowDecide(s, in);
    CHECK(o.act == FollowAct::wait && o.stage == FollowStage::running);
    // off: no session world, no AREA, the stub, unknown areas
    s = FollowState{};
    in = FollowBase(600, 200, 0);
    in.on = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    in = FollowBase(600, 200, 0);
    in.fresh = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    in = FollowBase(300, 200, 0);
    CHECK(FollowDecide(s, in).stage == FollowStage::off && std::strcmp(FollowDecide(s, in).why, "not an area this game can follow to") == 0);
    in = FollowBase(kNoArea, 200, 0);
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    in = FollowBase(600, 200, 0);
    in.local_ok = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    // section_follow_area=0: the flashbacks only (in, and out to the open world)
    s = FollowState{};
    in = FollowBase(600, 200, 0);
    in.all = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off && std::strcmp(FollowDecide(s, in).why, "section_follow_area=0: the flashbacks only") == 0);
    in = FollowBase(100, 200, 0);
    in.all = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    in = FollowBase(500, 200, 0);
    in.all = false;
    FollowDecide(s, in);
    in.now = 3000;
    CHECK(FollowDecide(s, in).act == FollowAct::follow);
    s = FollowState{};
    in = FollowBase(200, 510, 0);
    in.all = false;
    FollowDecide(s, in);
    in.now = 3000;
    CHECK(FollowDecide(s, in).act == FollowAct::follow);
    CHECK(FollowableArea(0) && FollowableArea(400) && FollowableArea(1400) && !FollowableArea(300) && !FollowableArea(1300));
    CHECK(std::strcmp(FollowStageName(FollowStage::waiting), "waiting") == 0);
    CHECK(std::strcmp(FollowStageName(FollowStage::waiting_local), "waiting for this game's Sam") == 0);
}

// ---------------------------------------------------------------- round 34: the section intro link
// Run 20261128-212618 on the guest's clock (ms): the host's AREA said in at 37282 (its CUT began 37266), her load was over and
// her intro began at 45157; the host's SKIP reached her at 42063, during her load.
IntroIn IntroBase() {
    IntroIn in;
    in.local_guest = true;
    in.host_save = true;
    in.host_section = 500;
    in.host_in_ms = 37282;
    in.host_cut_ms = 37266;
    in.local_area = 500;
    in.local_in_ms = 45157;
    in.local_cut_ms = 45157;
    return in;
}
IntroTrackIn TrackIn(double now, std::uint16_t host_area, std::uint8_t phase, std::uint32_t no, std::uint16_t local, bool loading) {
    IntroTrackIn in;
    in.now = now;
    in.fresh = true;
    in.host.area = host_area;
    in.host.phase = phase;
    in.host.section = phase == kSecOpen ? 0 : 500;
    in.host.section_no = no;
    in.local_ok = true;
    in.local_area = local;
    in.local_loading = loading;
    return in;
}

void TestSectionIntro() {
    // the anchors
    IntroTrack t;
    IntroTrackOut o = StepIntroTrack(t, TrackIn(30000, 100, kSecOpen, 0, 100, false));
    CHECK(!o.host_in && !t.live_no);
    o = StepIntroTrack(t, TrackIn(37282, 500, kSecIn, 1, 100, false));  // the host's start, seen live
    CHECK(o.host_in && t.live_no == 1 && t.section == 500 && t.host_in_ms == 37282 && t.moved && t.local_in_ms == 0);
    o = StepIntroTrack(t, TrackIn(39735, 500, kSecIn, 1, 500, true));  // her area reads 500 in the load
    CHECK(!o.local_in && t.local_in_ms == 0 && t.host_in_ms == 37282);
    o = StepIntroTrack(t, TrackIn(44016, 500, kSecIn, 1, 500, true));  // the Accept wait (Setup)
    CHECK(!o.local_in);
    o = StepIntroTrack(t, TrackIn(45157, 500, kSecIn, 1, 500, false));  // out of the load
    CHECK(o.local_in && t.local_in_ms == 45157);
    o = StepIntroTrack(t, TrackIn(46000, 500, kSecIn, 1, 500, true));  // a later load blip: the anchor stays
    o = StepIntroTrack(t, TrackIn(47000, 500, kSecIn, 1, 500, false));
    CHECK(!o.local_in && t.local_in_ms == 45157);
    IntroTrackIn st = TrackIn(48000, 500, kSecIn, 1, 500, false);  // a stale AREA: nothing changes
    st.fresh = false;
    StepIntroTrack(t, st);
    CHECK(!t.seen && t.live_no == 1 && t.local_in_ms == 45157);
    o = StepIntroTrack(t, TrackIn(60000, 100, kSecOpen, 0, 500, false));  // the host left: reset
    CHECK(!t.live_no && t.host_in_ms == 0 && t.local_in_ms == 0);
    // entering first, then in: the start at entering, host_in at kSecIn
    o = StepIntroTrack(t, TrackIn(70000, 100, kSecEntering, 2, 100, false));
    CHECK(t.live_no == 2 && t.host_in_ms == 0 && !o.host_in);
    o = StepIntroTrack(t, TrackIn(75000, 500, kSecIn, 2, 100, false));
    CHECK(o.host_in && t.host_in_ms == 75000);
    // the first AREA after a stale gap (a link that came up mid-section): not seen live, no anchors
    IntroTrack t2;
    o = StepIntroTrack(t2, TrackIn(1000, 500, kSecIn, 3, 100, false));
    CHECK(!t2.live_no && !o.host_in);
    o = StepIntroTrack(t2, TrackIn(2000, 500, kSecIn, 3, 100, false));
    CHECK(!t2.live_no);
    // already in the section at its start (no load nor another area since): no arrival
    IntroTrack t3;
    StepIntroTrack(t3, TrackIn(1000, 100, kSecOpen, 0, 500, false));
    StepIntroTrack(t3, TrackIn(2000, 500, kSecIn, 1, 500, false));
    o = StepIntroTrack(t3, TrackIn(3000, 500, kSecIn, 1, 500, false));
    CHECK(t3.live_no == 1 && !t3.moved && t3.local_in_ms == 0 && !o.local_in);

    // IntroLinked
    IntroIn in = IntroBase();
    CHECK(HostIntro(in) && IntroLinked(in));
    in.host_guid[0] = 0xD2;  // the host's GUID seen later (d28a86f5...), hers zero
    CHECK(IntroLinked(in));
    in.local_guid[0] = 0xD3;  // both non-zero, different
    CHECK(!IntroLinked(in));
    in.local_guid[0] = 0xD2;  // both non-zero, equal
    CHECK(IntroLinked(in));
    in = IntroBase();
    in.local_guid[0] = 0xD2;  // review fix: the host's GUID 0, hers bound (a story cutscene at her arrival): not the copy
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.local_guest = false;
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.host_save = false;
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.local_area = 100;
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.host_section = 100;  // the open world
    CHECK(!IntroLinked(in) && !HostIntro(in));
    in = IntroBase();
    in.host_in_ms = 20000;  // the host's cutscene 17 s into its section: a mid-section scene
    CHECK(!HostIntro(in) && !IntroLinked(in));
    in = IntroBase();
    in.local_in_ms = 30000;  // her cutscene 15 s after her arrival
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.local_in_ms = 0;  // her arrival not seen
    CHECK(!IntroLinked(in));
    CHECK(NearArrival(1016, 1000) && NearArrival(4000, 1000) && !NearArrival(4001, 1000) && NearArrival(1000, 11000) &&
          !NearArrival(1000, 11001) && !NearArrival(0, 1000) && !NearArrival(1000, 0));
    in = IntroBase();
    in.local_cut_ms = in.host_cut_ms + 60001;
    in.local_in_ms = in.local_cut_ms;
    CHECK(!IntroLinked(in));
    in.local_cut_ms = in.host_cut_ms + 60000;
    in.local_in_ms = in.local_cut_ms;
    CHECK(IntroLinked(in));
    in = IntroBase();  // run 211912: 13.9 s apart, her intro 1.1 s after her load's end
    in.local_in_ms = in.host_cut_ms + 12800;
    in.local_cut_ms = in.host_cut_ms + 13900;
    CHECK(IntroLinked(in));

    // IntroSkipKeep at the SKIP (rx 42063: her load runs, no arrival, no cutscene)
    in = IntroBase();
    in.local_in_ms = 0;
    in.local_cut_ms = 0;
    Decision d = IntroSkipKeep(in, true, 1, 1);
    CHECK(d.act && std::strcmp(d.why, "this game's arrival is not seen yet") == 0);
    in.local_area = 100;
    CHECK(IntroSkipKeep(in, true, 1, 1).act);
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(!d.act && std::strcmp(d.why, "this game does not follow into the section") == 0);
    in.local_area = 500;
    CHECK(IntroSkipKeep(in, false, 1, 1).act);  // in the section (her load): no follow needed
    CHECK(!IntroSkipKeep(in, true, 2, 1).act);
    in.host_section = 100;
    d = IntroSkipKeep(in, true, 1, 1);
    CHECK(!d.act && std::strcmp(d.why, "not the host's section intro") == 0);
    in = IntroBase();
    in.local_in_ms = 0;
    in.local_cut_ms = 0;
    in.local_guest = false;
    CHECK(!IntroSkipKeep(in, true, 1, 1).act);
    in.local_guest = true;
    in.host_save = false;
    CHECK(!IntroSkipKeep(in, true, 1, 1).act);
    // her copy already plays (the host skipped after her intro began)
    in = IntroBase();
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(d.act && std::strcmp(d.why, "this game's copy plays") == 0);
    in.local_cut_ms = 60000;  // a cutscene 15 s after her arrival: another one
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(!d.act && std::strcmp(d.why, "this game plays another cutscene") == 0);
    in = IntroBase();  // review fix (b): her cutscene began before her arrival's tick: kept, never dropped on that race
    in.local_in_ms = 0;
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(d.act);
    in = IntroBase();  // arrived, no cutscene yet
    in.local_cut_ms = 0;
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(d.act && std::strcmp(d.why, "this game's copy has not begun") == 0);

    // IntroSkipDue (kept at 42063)
    const char* why = "";
    in = IntroBase();
    in.local_in_ms = 0;
    in.local_cut_ms = 0;
    CHECK(IntroSkipDue(in, 42063, 45000, &why) == KeptSkip::wait && std::strcmp(why, "this game's arrival is not seen yet") == 0);
    in.local_cut_ms = 45157;  // the cutscene's tick before the arrival's: waits (review fix b)
    CHECK(IntroSkipDue(in, 42063, 45157, &why) == KeptSkip::wait);
    in = IntroBase();
    in.local_cut_ms = 0;
    CHECK(IntroSkipDue(in, 42063, 45157, &why) == KeptSkip::wait && std::strcmp(why, "this game's copy has not begun") == 0);
    in = IntroBase();
    CHECK(IntroSkipDue(in, 42063, 45157, &why) == KeptSkip::wait && std::strcmp(why, "3 s into the copy") == 0);
    CHECK(IntroSkipDue(in, 42063, 48156, &why) == KeptSkip::wait);
    CHECK(IntroSkipDue(in, 42063, 48157, &why) == KeptSkip::run && std::strcmp(why, "the host's section intro") == 0);
    // review fix: a copy that began but had not reached 3 s when the 60 s ran out is not "no copy"
    CHECK(IntroSkipDue(in, 42063, 102064, &why) == KeptSkip::drop &&
          std::strcmp(why, "60 s passed before it could run (this game's cutscene had begun)") == 0);
    in.local_cut_ms = 0;
    CHECK(IntroSkipDue(in, 42063, 102064, &why) == KeptSkip::drop && std::strcmp(why, "no copy began within 60 s") == 0);
    in = IntroBase();
    in.local_guid[0] = 0xD2;  // review fix: the kept host GUID 0, a bound cutscene here: dropped
    CHECK(IntroSkipDue(in, 42063, 48157, &why) == KeptSkip::drop && std::strcmp(why, "this game's cutscene is not the host's intro") == 0);
    in = IntroBase();
    in.local_area = 510;  // she is somewhere else when her cutscene plays
    CHECK(IntroSkipDue(in, 42063, 48157, &why) == KeptSkip::drop && std::strcmp(why, "this game's cutscene is not the host's intro") == 0);
    in = IntroBase();
    in.local_cut_ms = 41000;  // a cutscene from before her arrival (3 s lead passed)
    CHECK(IntroSkipDue(in, 42063, 46000, &why) == KeptSkip::drop);
    CHECK(std::strcmp(KeptSkipName(KeptSkip::run), "run") == 0 && std::strcmp(KeptSkipName(KeptSkip::drop), "drop") == 0);

    // unchanged: the linked guest's own skip is refused
    const Decision m = MaySkip(GuestSkip::solo, true, true, true);
    CHECK(!m.act && std::strcmp(m.why, "linked to the host's cutscene") == 0);
}

void TestFollowPose() {
    FollowPoseIn in;
    in.host_ok = true;
    in.host_age_ms = 200;
    in.host_in_area = true;
    in.arrival_ok = true;
    CHECK(ChooseFollowPose(in) == FollowPose::host);
    in.host_age_ms = kFollowPoseMaxMs + 1;  // stale
    CHECK(ChooseFollowPose(in) == FollowPose::arrival);
    in.host_age_ms = 200;
    in.host_in_area = false;  // the old area's pose
    CHECK(ChooseFollowPose(in) == FollowPose::arrival);
    in.host_in_area = true;
    in.host_riding = true;  // a seat is no floor
    CHECK(ChooseFollowPose(in) == FollowPose::arrival);
    in.arrival_ok = false;
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    in.origin_ok = true;
    CHECK(ChooseFollowPose(in) == FollowPose::origin);
    in = FollowPoseIn{};
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    CHECK(std::strcmp(FollowPoseText(FollowPose::host), "at the host's position") == 0 && std::strcmp(FollowPoseText(FollowPose::arrival), "at the arrival point") == 0);
    CHECK(!HostPoseInArea(5000, 0) && !HostPoseInArea(5499, 5000) && HostPoseInArea(5500, 5000));
    // the transform: 1 m behind (the forward row), 1 m up, the host's yaw
    const double pos[3] = {10, 20, 30};
    double out[3];
    float rot[9];
    FollowTransform(pos, 0.0f, out, rot);
    CHECK(std::fabs(out[0] - 10) < 1e-9 && std::fabs(out[1] - 19) < 1e-9 && std::fabs(out[2] - 31) < 1e-9);
    CHECK(rot[0] == 1.0f && rot[1] == 0.0f && rot[3] == -0.0f && rot[4] == 1.0f && rot[8] == 1.0f);
    const float yaw36 = 0.6283185f;  // 36 degrees: story_rules' kYaw36 rows
    FollowTransform(pos, yaw36, out, rot);
    CHECK(std::fabs(rot[0] - 0.809017f) < 1e-5f && std::fabs(rot[1] - 0.587785f) < 1e-5f && std::fabs(rot[3] + 0.587785f) < 1e-5f &&
          std::fabs(rot[4] - 0.809017f) < 1e-5f && rot[2] == 0.0f && rot[5] == 0.0f);
    CHECK(std::fabs(out[0] - (10 + 0.587785)) < 1e-5 && std::fabs(out[1] - (20 - 0.809017)) < 1e-5);
    const float rows[3][3] = {{rot[0], rot[1], rot[2]}, {rot[3], rot[4], rot[5]}, {rot[6], rot[7], rot[8]}};
    CHECK(std::fabs(YawOfRows(rows) - yaw36) < 1e-5f);
}

void TestSectionHoldFollow() {
    // the host in the Beach, this game follows: a banner while it runs, held only while it waits
    SectionHoldIn in = HoldBase();
    in.partner.area = 600;
    in.partner.section = 600;
    in.follow = FollowStage::running;
    SectionHoldOut o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section && o.follow && o.section == 600 && std::strcmp(o.why, "the follow runs") == 0);
    in.follow = FollowStage::settling;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).follow);
    in.follow = FollowStage::waiting;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.follow && std::strcmp(o.why, "held") == 0);
    in.held_ms = kHoldCapMs;  // the 10 min cap stays
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "the 10 min cap") == 0);
    in.held_ms = 0;
    in.hold_on = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "section_hold=0") == 0);
    // review fix: the guest on a bike (the follow refused for its own Sam): a banner only, its input free to get off
    in.hold_on = true;
    in.follow = FollowStage::waiting_local;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section && o.follow && std::strncmp(o.why, "the follow waits for this game's Sam", 36) == 0);
    in = HoldBase();
    in.partner.area = 600;
    in.partner.section = 600;
    in.follow = FollowStage::off;  // no follow: the round 32 hold
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && !o.follow);
    in.local_area = 600;  // there
    in.follow = FollowStage::running;
    CHECK(SectionHold(in).what == Hold::none);
    // the moments keep their rules
    in = HoldBase();
    in.partner.gs = kGsKnotSpace;
    in.follow = FollowStage::running;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).text == SecText::moment);
    // left: back out by the follow
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.area = 200;
    in.local_area = 600;
    in.follow = FollowStage::running;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::left && o.follow && o.section == 600);
    in.follow = FollowStage::waiting;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).text == SecText::left);
    in.follow = FollowStage::waiting_local;  // in a vehicle inside the section: never held
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).text == SecText::left);
    // another open region: a banner only, waiting too
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.area = 100;
    in.local_area = 200;
    in.follow = FollowStage::running;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::region && o.region == 100 && o.follow);
    in.follow = FollowStage::waiting;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).text == SecText::region);
    in.follow = FollowStage::waiting_local;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "a banner only (another region; the follow waits)") == 0);
    in.follow = FollowStage::off;
    CHECK(SectionHold(in).what == Hold::none && SectionHold(in).text == SecText::none);
}

int main() {
    TestKind();
    TestHello();
    TestCut();
    TestReserved();
    TestCutPlan();
    TestLinked();
    TestCutFollow();
    TestBossFightCut();
    TestHold();
    TestEpisode();
    TestSkip();
    TestPauseMirror();
    TestText();
    TestSection();
    TestSectionHold();
    TestSectionText();
    TestFollowDecide();
    TestSectionIntro();
    TestFollowPose();
    TestSectionHoldFollow();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
