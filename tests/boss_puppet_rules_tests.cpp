// Round 35 (native/mod/boss_puppet_rules.hpp): the puppet Higgs' probe-1 rules: the role gate, the joint-name comparison against
// Sam's layout and the model checks, the ground text, the boss-round diag's pacing and the zero amount's gate and decision; Build 1's
// loopback gate, spawn gate and cap, CheckBody, alive / forget / remove, the place guard and jump rule, hide / show / force, the pose
// mix and the four-pose pick (PickPose, PoseFresh), PoseAlloc kPuppet, the sideways offset and the status line. No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "boss_puppet_rules.hpp"
#include "config.hpp"
#include "config_values.hpp"

using namespace st;
using namespace st::bpup;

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

std::vector<std::string> SamNames() {
    std::vector<std::string> v;
    for (unsigned j = 0; j < kSamJoints; ++j) v.push_back("joint_" + std::to_string(j));
    return v;
}

void TestRole() {
    CHECK(RoleRefusal(1) == nullptr);  // host
    CHECK(RoleRefusal(4) == nullptr);  // solo
    CHECK(RoleRefusal(2) != nullptr && std::strstr(RoleRefusal(2), "guest"));
    CHECK(RoleRefusal(0) != nullptr);
    CHECK(RoleRefusal(3) != nullptr);
}

void TestCompare() {
    const std::vector<std::string> sam = SamNames();
    // the same names, the same order
    JointCompare c = CompareJoints(sam, sam);
    CHECK(c.compared == kSamJoints && c.differ == 0 && c.diff_order == 0 && c.first_differ == -1);
    CHECK(ModelRefusal(77, kSamLayout, true, c) == nullptr);
    // two joints swapped: both found elsewhere
    std::vector<std::string> b = sam;
    std::swap(b[3], b[4]);
    c = CompareJoints(b, sam);
    CHECK(c.differ == 0 && c.diff_order == 2);
    CHECK(ModelRefusal(77, kSamLayout, true, c) != nullptr && std::strstr(ModelRefusal(77, kSamLayout, true, c), "order"));
    // a renamed joint and an empty one
    b = sam;
    b[10] = "hgs_extra";
    b[11].clear();
    c = CompareJoints(b, sam);
    CHECK(c.differ == 2 && c.diff_order == 0 && c.first_differ == 10);
    CHECK(std::strstr(ModelRefusal(77, kSamLayout, true, c), "names"));
    // a smaller skeleton: the missing joints differ
    b.assign(sam.begin(), sam.begin() + 70);
    c = CompareJoints(b, sam);
    CHECK(c.compared == 70 && c.differ == 7 && c.diff_order == 0);
    // a bigger skeleton: the extra joints differ; compared up to kMaxNames
    b = sam;
    for (unsigned j = 0; j < 200; ++j) b.push_back("extra_" + std::to_string(j));
    c = CompareJoints(b, sam);
    CHECK(c.compared == kMaxNames && c.differ == kMaxNames - kSamJoints && c.first_differ == static_cast<int>(kSamJoints));
    // the checks' order: joints, layout, Sam, names, order
    JointCompare ok;
    CHECK(std::strstr(ModelRefusal(76, kSamLayout, true, ok), "77-joint"));
    CHECK(std::strstr(ModelRefusal(77, 0x12345678u, true, ok), "BE39C83F"));
    CHECK(std::strstr(ModelRefusal(77, kSamLayout, false, ok), "Sam's skeleton"));
    CHECK(ModelRefusal(77, kSamLayout, true, ok) == nullptr);
}

void TestGround() {
    char t[64];
    GroundGapText(1, 102.9, 101.4, kGroundDownM, t, sizeof(t));
    CHECK(std::strcmp(t, "1.50 m") == 0);
    GroundGapText(2, 100.0, 100.25, kGroundDownM, t, sizeof(t));
    CHECK(std::strcmp(t, "-0.25 m") == 0);
    GroundGapText(0, 100.0, NAN, kGroundDownM, t, sizeof(t));
    CHECK(std::strcmp(t, "n/a (no ground within 200 m below)") == 0);
    GroundGapText(-1, 100.0, NAN, kGroundDownM, t, sizeof(t));
    CHECK(std::strcmp(t, "n/a (the ray was not cast)") == 0);
    GroundGapText(1, 100.0, NAN, kGroundDownM, t, sizeof(t));  // a hit without a finite z is no ground
    CHECK(std::strncmp(t, "n/a", 3) == 0);
}

void TestBossRound() {
    CHECK(!BossRoundLogged(0));
    CHECK(BossRoundLogged(1));
    CHECK(BossRoundLogged(12));
    CHECK(!BossRoundLogged(13));
    CHECK(!BossRoundSummaryDue(0, 10000, 5000));
    CHECK(BossRoundSummaryDue(3, 10000, 5000));
    CHECK(!BossRoundSummaryDue(3, 4000, 5000));
    CHECK(std::fabs(Norm3(3, 4, 0) - 5.0) < 1e-9);
    CHECK(std::isnan(Norm3(NAN, 0, 0)));
}

void TestZero() {
    // the gate
    CHECK(std::strcmp(ZeroGateRefusal(false, true, 4, true), "off") == 0);
    CHECK(std::strstr(ZeroGateRefusal(true, false, 4, true), "boss_probe"));
    CHECK(std::strstr(ZeroGateRefusal(true, true, 4, false), "hidden"));  // dev_tools=1 alone never turns it on
    CHECK(std::strstr(ZeroGateRefusal(true, true, 2, true), "host or solo"));
    CHECK(ZeroGateRefusal(true, true, 0, true) != nullptr);
    CHECK(ZeroGateRefusal(true, true, 4, true) == nullptr);
    CHECK(ZeroGateRefusal(true, true, 1, true) == nullptr);
    // the decision
    CHECK(ZeroAmountFor(false, true, true, 0x58, true) == Zero::no);
    CHECK(ZeroAmountFor(true, false, true, 0x58, true) == Zero::no);  // another receiver (a MULE, a body)
    CHECK(ZeroAmountFor(true, true, true, 0x47, false) == Zero::by_attacker);
    CHECK(ZeroAmountFor(true, true, false, 0x58, true) == Zero::by_attack);
    CHECK(ZeroAmountFor(true, true, false, 0x58, false) == Zero::no);  // no Higgs: a 0x58 from someone else stays
    CHECK(ZeroAmountFor(true, true, false, 0x57, true) == Zero::no);   // a MULE round
    CHECK(std::strcmp(ZeroName(Zero::no), "no") == 0);
    CHECK(std::strstr(ZeroName(Zero::by_attacker), "entity"));
    // the receiver site (runtime return address against the runtime base)
    CHECK(IsSamReceiverSite(0x14271C0A1ull, 0x140000000ull));
    CHECK(IsSamReceiverSite(0x7FF61271C0A1ull, 0x7FF610000000ull));  // relocated
    CHECK(!IsSamReceiverSite(0x7FF61271C0A0ull, 0x7FF610000000ull));  // ret - 1
    CHECK(!IsSamReceiverSite(0x7FF61271C0A2ull, 0x7FF610000000ull));  // ret + 1
    CHECK(!IsSamReceiverSite(0x14271C0A1ull, 0x7FF610000000ull));     // the preferred-base VA under another base
    CHECK(!IsSamReceiverSite(0x14271C0A1ull, 0));                     // base unknown
    CHECK(!IsSamReceiverSite(0x1000ull, 0x140000000ull));             // below the base
    // the key
    bool on = false;
    CHECK(cfgval::SetBossZeroKey(on, "boss_probe_zero_amount", true) && on);
    CHECK(cfgval::SetBossZeroKey(on, "boss_probe_zero_amount", false) && !on);
    CHECK(!cfgval::SetBossZeroKey(on, "boss_probe_zero", true) && !on);
    static_assert(kSamReceiverSite == 0x14271C0A1ull && kHiggsRoundAttack == 0x58, "the probe's two constants");
}

// ---------------------------------------------------------------- Build 1 (the solo loopback puppet)
void TestLoopGate() {
    CHECK(LoopRefusal(4, true) == nullptr);
    CHECK(LoopRefusal(4, false) != nullptr && std::strstr(LoopRefusal(4, false), "hidden runs"));
    CHECK(LoopRefusal(1, true) != nullptr);  // the host: not in this build
    CHECK(LoopRefusal(2, true) != nullptr && std::strstr(LoopRefusal(2, true), "guest"));
    CHECK(LoopRefusal(0, true) != nullptr);
    CHECK(LoopRefusal(3, true) != nullptr);
    // the spawn-and-keep gate: each input in turn
    GateIn g;
    CHECK(GateWhy(g) == nullptr);
    bool GateIn::*fields[] = {&GateIn::same_area, &GateIn::area_unchanged, &GateIn::stop_none, &GateIn::local_active,
                              &GateIn::in_reach, &GateIn::not_held, &GateIn::census_clear};
    for (auto f : fields) {
        GateIn b;
        b.*f = false;
        CHECK(GateWhy(b) != nullptr);
    }
    // the 2 s hold
    HoldTimer h;
    CHECK(!h.Update(true, 1000));
    CHECK(!h.Update(true, 2999));
    CHECK(h.Update(true, 3000));
    CHECK(!h.Update(false, 3100));  // a break starts it again
    CHECK(!h.Update(true, 3200));
    CHECK(!h.Update(true, 5100));
    CHECK(h.Update(true, 5200));
}

void TestSpawnCap() {
    SpawnCap c;
    CHECK(c.Refusal(600, 0, true, false) == nullptr);
    c.Note(600, 0);
    c.Note(600, 1000);
    CHECK(c.Refusal(600, 1500, true, false) == nullptr);
    c.Note(600, 2000);
    CHECK(c.Refusal(600, 2500, true, false) != nullptr);              // 3 in this area: the backoff
    CHECK(c.Refusal(600, 2000 + kBackoffMs - 1, true, false) != nullptr);
    CHECK(c.Refusal(600, 2000 + kBackoffMs, true, false) == nullptr);  // 60 s after the last: again
    c.Note(600, 70000);
    CHECK(c.spawns == 1);
    // another area starts its own count
    c.Note(600, 71000), c.Note(600, 72000);
    CHECK(c.Refusal(600, 73000, true, false) != nullptr);
    CHECK(c.Refusal(601, 73000, true, false) == nullptr);
    // a refused body holds the area off until it changes
    c.HoldOff(601);
    CHECK(c.Refusal(601, 500000, true, false) != nullptr);
    CHECK(c.Refusal(602, 500000, true, false) == nullptr);
    // no retry after a holo Disable
    CHECK(c.Refusal(602, 500000, false, false) != nullptr);
    CHECK(c.Refusal(602, 500000, true, true) != nullptr);
    // a hold-off in an area already in its backoff; the next area starts clean
    SpawnCap d;
    d.Note(700, 0), d.Note(700, 100), d.Note(700, 200);
    CHECK(d.Refusal(700, 300, true, false) != nullptr);
    d.HoldOff(700);
    CHECK(d.Refusal(700, 200 + kBackoffMs, true, false) != nullptr);  // the hold-off outlasts the backoff
    CHECK(d.Refusal(701, 400, true, false) == nullptr);
    CHECK(d.spawns == 0 && !d.held_off);
}

void TestCheckBody() {
    BodyFacts f;
    f.rtti_known = true, f.guid_equal = true, f.model_ok = true, f.joints = 77, f.layout = kSamLayout, f.sam_ok = true;
    f.cmp = CompareJoints(SamNames(), SamNames());
    CHECK(CheckBody(f) == nullptr);
    BodyFacts b = f;
    b.rtti_known = false;
    CHECK(CheckBody(b) != nullptr);
    b = f, b.humanoid = true;
    CHECK(CheckBody(b) != nullptr);
    b = f, b.guid_equal = false;
    CHECK(CheckBody(b) != nullptr && std::strstr(CheckBody(b), "GUID"));
    b = f, b.ai_components = true;
    CHECK(CheckBody(b) != nullptr);
    b = f, b.model_ok = false;
    CHECK(CheckBody(b) != nullptr);
    b = f, b.joints = 78;
    CHECK(CheckBody(b) != nullptr);
    b = f, b.layout = 0x12345678u;
    CHECK(CheckBody(b) != nullptr);
    b = f, b.sam_ok = false;
    CHECK(CheckBody(b) != nullptr);
    // diff_order: two joints swapped (names all on Sam's skeleton) is refused
    std::vector<std::string> sw = SamNames();
    std::swap(sw[3], sw[4]);
    b = f, b.cmp = CompareJoints(sw, SamNames());
    CHECK(b.cmp.differ == 0 && b.cmp.diff_order == 2);
    CHECK(CheckBody(b) != nullptr && std::strstr(CheckBody(b), "order"));
}

void TestAlive() {
    AliveFacts a;
    a.spawn_alive = a.e_vt = a.e_model = a.sm_vt = a.sm_back = true;
    CHECK(AliveWhy(a) == nullptr);
    bool AliveFacts::*ok[] = {&AliveFacts::spawn_alive, &AliveFacts::e_vt, &AliveFacts::e_model, &AliveFacts::sm_vt, &AliveFacts::sm_back};
    for (auto f : ok) {
        AliveFacts b = a;
        b.*f = false;
        CHECK(AliveWhy(b) != nullptr);
    }
    AliveFacts r = a;
    r.removed = true;
    CHECK(AliveWhy(r) != nullptr && std::strstr(AliveWhy(r), "removing"));
    // forget / remove
    CHECK(ForgetWhy(0, 600, 600) == nullptr);
    CHECK(ForgetWhy(3, 600, 600) == nullptr);  // a cutscene hides only
    CHECK(ForgetWhy(1, 600, 600) != nullptr);
    CHECK(ForgetWhy(2, 600, 600) != nullptr);
    CHECK(ForgetWhy(0, 601, 600) != nullptr);
    CHECK(ForgetWhy(0, 0xFFFF, 600) == nullptr);  // unknown: no change seen
    CHECK(RemoveWhy(true, 500, 0) == nullptr);
    CHECK(RemoveWhy(false, 500, 0) != nullptr);
    CHECK(RemoveWhy(true, 9999, 0) == nullptr);
    CHECK(RemoveWhy(true, 10000, 0) != nullptr);
    CHECK(RemoveWhy(true, 500, 999) == nullptr);
    CHECK(RemoveWhy(true, 500, 1000) != nullptr);
}

void TestPlace() {
    const double sam[3] = {100, 200, 10};
    const double ok[3] = {110, 205, 12};
    CHECK(PlaceWhy(ok, 0, sam, true) == nullptr);
    CHECK(PlaceWhy(ok, 300, sam, true) == nullptr);
    CHECK(PlaceWhy(ok, 301, sam, true) != nullptr);
    CHECK(PlaceWhy(ok, 0, sam, false) != nullptr);
    const double nan3[3] = {NAN, 0, 0};
    CHECK(PlaceWhy(nan3, 0, sam, true) != nullptr);
    const double big[3] = {2.5e6, 0, 0};
    CHECK(PlaceWhy(big, 0, sam, true) != nullptr);
    const double big_y[3] = {0, 2.5e6, 0};
    CHECK(PlaceWhy(big_y, 0, sam, true) != nullptr);
    const double far[3] = {100 + 201, 200, 10};
    CHECK(PlaceWhy(far, 0, sam, true) != nullptr);
    const double edge[3] = {100 + 199.9, 200, 10};
    CHECK(PlaceWhy(edge, 0, sam, true) == nullptr);
    // the jump rule: 10 m hides until 2 frames agree
    JumpGuard j;
    const double a[3] = {0, 0, 0}, b[3] = {1, 0, 0}, c[3] = {20, 0, 0}, d[3] = {21, 0, 0}, e[3] = {22, 0, 0}, f[3] = {23, 0, 0};
    CHECK(!j.Note(a));
    CHECK(!j.Note(b));
    CHECK(j.Note(c) && j.jumps == 1);  // the jump
    CHECK(j.Note(d));                  // 1 agrees
    CHECK(!j.Note(e));                 // 2 agree: shown
    CHECK(!j.Note(f));
    JumpGuard k;
    k.Note(a);
    CHECK(k.Note(c));
    const double g2[3] = {26, 0, 0};    // 6 m: not a jump, does not agree
    CHECK(k.Note(g2) && k.agree == 0);
    const double g3[3] = {27, 0, 0}, g4[3] = {28, 0, 0};
    CHECK(k.Note(g3));
    CHECK(!k.Note(g4));
    // a second jump while held: held again, counted, the agreement starts over
    JumpGuard m;
    m.Note(a);
    CHECK(m.Note(c) && m.jumps == 1);
    CHECK(m.Note(d) && m.agree == 1);
    const double far2[3] = {40, 0, 0};
    CHECK(m.Note(far2) && m.held && m.jumps == 2 && m.agree == 0);
}

void TestHideShow() {
    HideIn h;
    h.sbs_age_ms = 100;
    CHECK(HideWhy(h) == nullptr);
    HideIn x = h;
    x.sbs_age_ms = 1000;
    CHECK(HideWhy(x) != nullptr && std::strstr(HideWhy(x), "1 s"));
    x = h, x.flags = bshare::kSbsHidden;
    CHECK(HideWhy(x) != nullptr);
    x = h, x.flags = bshare::kSbsAsleep;
    CHECK(HideWhy(x) != nullptr);
    x = h, x.flags = bshare::kSbsDead;
    CHECK(HideWhy(x) != nullptr);
    x = h, x.state = 2;
    CHECK(HideWhy(x) != nullptr);
    // round 47 (G109): no phase hides the puppet (3 is one update of his reset; 2 the tar phase; unknown is not a hide either)
    for (int p : {0, 1, 2, 3, 0xFF}) {
        x = h, x.phase = static_cast<std::uint8_t>(p);
        CHECK(HideWhy(x) == nullptr);
    }
    x = h, x.flags = bshare::kSbsPose;  // the pose flag is no hide
    CHECK(HideWhy(x) == nullptr);
    x = h, x.cutscene = true;
    CHECK(HideWhy(x) != nullptr);
    x = h, x.local_active = false;
    CHECK(HideWhy(x) != nullptr);
    x = h, x.jump_held = true;
    CHECK(HideWhy(x) != nullptr);
    x = h, x.place_why = "far";
    CHECK(HideWhy(x) != nullptr && std::strcmp(HideWhy(x), "far") == 0);
    x = h, x.gate_why = "gate";
    CHECK(HideWhy(x) != nullptr);
    x = h, x.have_pose = false;
    CHECK(HideWhy(x) != nullptr);
    // a pose older than 500 ms is no pose (his frames without his pose never keep it shown frozen)
    CHECK(PoseFresh(1, 0) && PoseFresh(4, 499.9));
    CHECK(!PoseFresh(1, kPoseStaleMs) && !PoseFresh(4, 10000) && !PoseFresh(0, 0));
    x = h, x.have_pose = PoseFresh(2, 600);
    CHECK(HideWhy(x) != nullptr && std::strcmp(HideWhy(x), "no pose in his SBS1") == 0);
    x = h, x.slot_ok = false;
    CHECK(HideWhy(x) != nullptr);
    CHECK(ShowOk(true, true, true, true));
    CHECK(!ShowOk(false, true, true, true));
    CHECK(!ShowOk(true, false, true, true));
    CHECK(!ShowOk(true, true, false, true));
    CHECK(!ShowOk(true, true, true, false));
    // the drive rule: shown, Sam up, stalled 100 ms
    CHECK(ForceDue(true, true, 100));
    CHECK(!ForceDue(true, true, 99));
    CHECK(!ForceDue(false, true, 1000));  // never while hidden
    CHECK(!ForceDue(true, false, 1000));  // never while Sam is inactive
}

void TestPoseMix() {
    CHECK(PoseAt(false, 0, false, 0, 100).use == 0);
    CHECK(PoseAt(false, 0, true, 1000, 500).use == 2);   // one frame: it
    CHECK(PoseAt(true, 1000, true, 1100, 1200).use == 2);  // past the newer: the newer
    CHECK(PoseAt(true, 1000, true, 1100, 900).use == 1);   // before the older: the older
    const PoseMix m = PoseAt(true, 1000, true, 1100, 1025);
    CHECK(m.use == 3 && std::fabs(m.t - 0.25f) < 1e-6f);
    CHECK(PoseAt(true, 1100, true, 1100, 1050).use == 2);  // equal times: the newer
    // the four newest, oldest first: the pair that brackets the render time
    const double ts[4] = {0, 100, 200, 300};
    PosePick p = PickPose(ts, 3, 50);  // frames at 0, 100, 200: r 50 blends 0 -> 100 at 0.5
    CHECK(p.a == 0 && p.b == 1 && std::fabs(p.t - 0.5f) < 1e-6f);
    p = PickPose(ts, 3, 150);
    CHECK(p.a == 1 && p.b == 2 && std::fabs(p.t - 0.5f) < 1e-6f);
    p = PickPose(ts, 4, 275);
    CHECK(p.a == 2 && p.b == 3 && std::fabs(p.t - 0.75f) < 1e-6f);
    p = PickPose(ts, 4, 100);  // on a frame: that frame (a blend at 0)
    CHECK(p.a == 1 && (p.b < 0 || p.t == 0.0f));
    p = PickPose(ts, 4, -20);  // before the oldest: the oldest alone
    CHECK(p.a == 0 && p.b < 0);
    p = PickPose(ts, 4, 300);  // at or past the newest: the newest alone
    CHECK(p.a == 3 && p.b < 0);
    p = PickPose(ts, 2, 900);
    CHECK(p.a == 1 && p.b < 0);
    p = PickPose(ts, 1, 50);  // one pose: it
    CHECK(p.a == 0 && p.b < 0);
    CHECK(PickPose(ts, 0, 50).a < 0);
    CHECK(PickPose(nullptr, 3, 50).a < 0);
    // 10 Hz frames rendered 150 ms behind: always a real blend between two kept frames, never a held older one
    const double ring[4] = {700, 800, 900, 1000};  // the newest came at 1000
    for (double now = 1005; now < 1100; now += 10) {  // (on a frame's own time the pick is that frame alone)
        const PosePick q = PickPose(ring, 4, now - kRenderDelayMs);
        CHECK(q.a >= 0 && q.b == q.a + 1 && q.t >= 0.0f && q.t < 1.0f);
    }
}

void TestPoseAllocPuppet() {
    erules::PoseAlloc a;
    using U = erules::PoseAlloc;
    // never slot 7, even when it is the only free one
    for (unsigned k = 0; k < 7; ++k) CHECK(a.Take(U::kApply, 8) == static_cast<int>(k));
    CHECK(a.Take(U::kPuppet, 1) == -1);
    a.Free(3);
    CHECK(a.Take(U::kPuppet, 1) == 3);
    CHECK(a.Take(U::kPuppet, 1) == -1);  // the limit: one puppet
    // it never yields: a MULE apply (with captures and boss slots to steal elsewhere) never takes it
    erules::PoseAlloc b;
    const int p = b.Take(U::kPuppet, 1);
    CHECK(p == 0);
    for (unsigned k = 1; k < 8; ++k) CHECK(b.Take(U::kCapture, 8) == static_cast<int>(k));
    bool stolen = false;
    for (int i = 0; i < 8; ++i) {
        const int k = b.Take(U::kApply, 8, &stolen);
        CHECK(k != p);
    }
    CHECK(b.At(p) == U::kPuppet);
    // a full allocator of puppet + MULE applies: no take lands on it
    erules::PoseAlloc c;
    CHECK(c.Take(U::kPuppet, 1) == 0);
    for (int i = 0; i < 10; ++i) {
        CHECK(c.Take(U::kApply, 8) != 0);
        CHECK(c.Take(U::kCapture, 8) != 0);
        CHECK(c.Take(U::kBoss, 1) != 0);
    }
    CHECK(c.At(0) == U::kPuppet);
    // with the probe running, a puppet still skips slot 7 and the probe's slot stays out of everyone's reach
    erules::PoseAlloc d;
    d.SetProbing(true);
    for (unsigned k = 0; k < 7; ++k) CHECK(d.Take(U::kCapture, 8) == static_cast<int>(k));
    CHECK(d.Take(U::kPuppet, 1) == -1);
    // the boss slot yields to a MULE; the puppet's does not
    erules::PoseAlloc e;
    for (unsigned k = 0; k < 6; ++k) e.Take(U::kApply, 8);
    CHECK(e.Take(U::kBoss, 1) == 6);
    CHECK(e.Take(U::kPuppet, 1) == -1);  // 7 is never the puppet's
    CHECK(e.Take(U::kApply, 8) == 7);    // 7 free for a MULE
    CHECK(e.Take(U::kApply, 8) == 6);    // the boss slot yields
    e.Free(2);
    CHECK(e.Take(U::kPuppet, 1) == 2);
    CHECK(e.Take(U::kApply, 8) == -1);   // nothing else to take: the puppet's slot is not one
    CHECK(e.At(2) == U::kPuppet);
}

void TestOffsetAndStatus() {
    // an SBS1 frame moved 3 m sideways of his facing: yaw 0 faces +x, sideways is -y
    bshare::Sbs s;
    s.cls = boss::Class::higgs;
    s.actor_id = 0x28000, s.seq = 7, s.sender_ms = 1234;
    s.pos[0] = 100, s.pos[1] = 200, s.pos[2] = 30;
    s.yaw = 0;
    s.life = 500, s.max = 1000;
    std::uint8_t buf[bshare::kSbsMaxSize];
    const std::size_t n = bshare::EncodeSbs(s, buf, sizeof(buf));
    CHECK(n == bshare::kSbsHeader);
    CHECK(OffsetSbsSideways(buf, n, 3.0));
    bshare::Sbs o;
    CHECK(bshare::DecodeSbs(buf, n, o));
    CHECK(std::fabs(o.pos[0] - 100) < 1e-3 && std::fabs(o.pos[1] - 197) < 1e-3 && std::fabs(o.pos[2] - 30) < 1e-3);
    CHECK(o.actor_id == 0x28000 && o.seq == 7 && o.life == 500.0f);
    // yaw 90 degrees faces +y: sideways is +x
    s.yaw = static_cast<float>(bshare::kPi / 2);
    std::size_t n2 = bshare::EncodeSbs(s, buf, sizeof(buf));
    CHECK(OffsetSbsSideways(buf, n2, 3.0) && bshare::DecodeSbs(buf, n2, o));
    CHECK(std::fabs(o.pos[0] - 103) < 1e-2 && std::fabs(o.pos[1] - 200) < 1e-2);
    // a broken frame stays untouched
    std::uint8_t bad[bshare::kSbsHeader] = {};
    CHECK(!OffsetSbsSideways(bad, sizeof(bad), 3.0));
    // a frame with his pose: the place moved, the pose bytes and length untouched
    std::uint8_t pose[64];
    std::memset(pose, 0x11, sizeof(pose));
    pose[0] = 'S', pose[1] = 'T', pose[2] = 'J', pose[3] = '1';
    bshare::detail::Put32(pose + 12, bshare::kSbsLayout);
    s.yaw = 0, s.flags = bshare::kSbsPose, s.pose = pose, s.pose_len = sizeof(pose);
    const std::size_t n3 = bshare::EncodeSbs(s, buf, sizeof(buf));
    CHECK(n3 == bshare::kSbsHeader + sizeof(pose));
    CHECK(OffsetSbsSideways(buf, n3, 3.0) && bshare::DecodeSbs(buf, n3, o));
    CHECK(o.pose_len == sizeof(pose) && o.pose == buf + bshare::kSbsHeader && std::memcmp(o.pose, pose, sizeof(pose)) == 0);
    CHECK(std::fabs(o.pos[0] - 100) < 1e-3 && std::fabs(o.pos[1] - 197) < 1e-3 && (o.flags & bshare::kSbsPose));
    // the status line, in the scenario's form
    PupStatus st;
    st.state = PupState::live, st.visible = true, st.applies = 42, st.place_err_m = 0.034, st.sets = 200, st.jumps = 0, st.slot = 1;
    st.pushes = 199, st.forced = 3, st.game_drove = 400, st.faults = 0, st.absorbed = 0;
    char line[300];
    StatusText(st, line, sizeof(line));
    CHECK(std::strcmp(line, "[bpup] status: state live visible 1 applies 42 place err 0.03 m (sets 200, jumps 0) pose slot 1 pushes 199 forced 3 "
                            "game-drove 400 faults 0 absorbed 0") == 0);
    PupStatus none;
    StatusText(none, line, sizeof(line));
    CHECK(std::strstr(line, "state idle visible 0 applies 0 place err n/a m") != nullptr);
    CHECK(std::strstr(line, "pose slot -1") != nullptr);
    // the pass line's 0.xx: 0.996 rounds to 1.00 (fails it), 0.004 to 0.00
    PupStatus edge = st;
    edge.place_err_m = 0.996;
    StatusText(edge, line, sizeof(line));
    CHECK(std::strstr(line, "place err 1.00 m") != nullptr);
    edge.place_err_m = 0.004;
    StatusText(edge, line, sizeof(line));
    CHECK(std::strstr(line, "place err 0.00 m") != nullptr);
}

}  // namespace

// Phase 2: the show capability's hysteresis, the SBS1 id filter, the link's remove reasons, host down, the life line, the key.
void TestPhase2() {
    // ShowCap: 2 s stable before the bit goes up; held (a puppet exists): up regardless; a break restarts the 2 s
    ShowCap c;
    CHECK(!c.Step(0, true, false) && !c.Step(1999, true, false) && c.Step(2000, true, false));
    CHECK(!c.Step(2100, false, false) && !c.Step(2200, true, false) && !c.Step(4100, true, false) && c.Step(4200, true, false));
    CHECK(c.Step(4300, false, true));   // the slot held: on even when the raw checks fail (no flicker while in use)
    CHECK(!c.Step(4400, false, false));  // the puppet gone and the checks fail: off at once
    ShowCap c2;
    CHECK(c2.Step(0, false, true));  // held without a stable raw: on (a puppet already exists)
    // review fix: a raw drop while held restarts the 2 s, so the bit does not come back at once once the puppet is gone
    ShowCap c3;
    CHECK(!c3.Step(0, true, false) && c3.Step(2000, true, false) && c3.Step(2100, true, true));
    CHECK(c3.Step(2200, false, true));                                     // the checks fail while the puppet exists: still on
    CHECK(!c3.Step(2300, true, false) && !c3.Step(4299, true, false) && c3.Step(4300, true, false));  // gone: 2 s stable again
    // the feed filter: puppet view, the host's id (21 bits), its class, higgs only
    CHECK(PuppetFeedOk(true, 0x28000, 2, 0x28000, 2));
    CHECK(PuppetFeedOk(true, 0x28000, 2, 0x28000 | 0x200000u, 2));  // the id compared on 21 bits
    CHECK(!PuppetFeedOk(false, 0x28000, 2, 0x28000, 2));             // not puppet mode
    CHECK(!PuppetFeedOk(true, 0x28000, 2, 0x28001, 2));              // another boss of his
    CHECK(!PuppetFeedOk(true, 0x28000, 2, 0x28000, 1));              // another class
    CHECK(!PuppetFeedOk(true, 0x2E000, 1, 0x2E000, 1));              // Cliff is never a puppet
    CHECK(!PuppetFeedOk(true, 0, 2, 0, 2));                          // no id in the view
    // the link's remove reasons
    CHECK(LinkRemoveWhy(false, true, 1e9) == nullptr);  // the loopback: none
    CHECK(LinkRemoveWhy(true, false, 0) == nullptr && LinkRemoveWhy(true, false, 1999) == nullptr);
    CHECK(std::strcmp(LinkRemoveWhy(true, true, 0), "her census gains a Higgs") == 0);  // at once
    CHECK(std::strcmp(LinkRemoveWhy(true, false, 2000), "the mode is not puppet for 2 s") == 0);
    // host down: the hide reason reads it only with kSbsHidden
    HideIn h;
    h.sbs_age_ms = 100, h.flags = bshare::kSbsHidden, h.host_down = true;
    CHECK(std::strcmp(HideWhy(h), "host down") == 0);
    h.host_down = false;
    CHECK(std::strcmp(HideWhy(h), "he is hidden") == 0);
    h.flags = 0, h.host_down = true;
    CHECK(HideWhy(h) == nullptr);
    CHECK(HostDownNow(true, 0) && HostDownNow(false, 1ull << 42) && !HostDownNow(false, 0) && !HostDownNow(false, (1ull << 13) | (1ull << 15)));
    CHECK(HiggsDownLatch(1.0f) && !HiggsDownLatch(0.0f) && !HiggsDownLatch(NAN) && !HiggsDownLatch(-1.0f));
    // the life line: the first value at once, then once a second on any 1 % change or the latch
    LifeLine l;
    CHECK(!l.Step(0, -1, false));  // unknown
    CHECK(l.Step(0, 100, false));
    CHECK(!l.Step(500, 99, false) && !l.Step(999, 99, false) && l.Step(1000, 99, false));
    CHECK(!l.Step(5000, 99, false));  // the same percent: never twice
    CHECK(l.Step(5000, 98, false));
    CHECK(!l.Step(5500, 98, true) && l.Step(6000, 98, true));  // the latch: "down"
    CHECK(!l.Step(9000, 50, true));                            // down stays down whatever the percent
    CHECK(l.Step(9000, 50, false));                            // the latch cleared: the percent again
    char t[96];
    LifeLineText("Ana", 87, false, t, sizeof(t));
    CHECK(std::strcmp(t, "Ana's Higgs: 87%") == 0);
    LifeLineText("Ana", 87, true, t, sizeof(t));
    CHECK(std::strcmp(t, "Ana's Higgs: down") == 0);
    LifeLineText(nullptr, 5, false, t, sizeof(t));
    CHECK(std::strcmp(t, "Host's Higgs: 5%") == 0);
    // the key: higgs only, none by default
    std::uint32_t m = 0x7;
    unsigned bad = 0;
    std::uint32_t dropped = 0;
    CHECK(!cfgval::SetBossPuppetClassesKey(m, "boss_shared_classes", "higgs", &bad, &dropped) && m == 0x7);
    CHECK(cfgval::SetBossPuppetClassesKey(m, "boss_puppet_classes", "higgs", &bad, &dropped) && m == 0x4 && bad == 0 && dropped == 0);
    CHECK(cfgval::SetBossPuppetClassesKey(m, "boss_puppet_classes", "none", &bad, &dropped) && m == 0 && bad == 0 && dropped == 0);
    CHECK(cfgval::SetBossPuppetClassesKey(m, "boss_puppet_classes", "", &bad, &dropped) && m == 0);
    CHECK(cfgval::SetBossPuppetClassesKey(m, "boss_puppet_classes", "cliff,HIGGS,bogus", &bad, &dropped) && m == 0x4 && bad == 1 && dropped == 0x2);
    CHECK(cfgval::SetBossPuppetClassesKey(m, "boss_puppet_classes", "cliff", &bad, &dropped) && m == 0 && dropped == 0x2);
    Config cfg;
    CHECK(cfg.boss_puppet_classes == 0x4);  // higgs by default (v0.50.0)
    CHECK(!cfg.boss_puppet_life_line);       // the guest's life line: off by default (logs only)
    bool life = true;
    CHECK(!cfgval::SetBossPuppetLifeLineKey(life, "boss_puppet_hits", false) && life);
    CHECK(cfgval::SetBossPuppetLifeLineKey(life, "boss_puppet_life_line", false) && !life);
    CHECK(cfgval::SetBossPuppetLifeLineKey(life, "boss_puppet_life_line", true) && life);
}

void TestPhase3() {
    using phrules::V3;
    // the gaps of another body size: the default size gives the old gaps
    const V3 feet{1, 2, 3};
    const V3 c1{1.5, 2, 4}, c2{1, 2, 9}, q2{1.2, 2, 5};
    CHECK(std::fabs(phrules::SphereGapR(c1, 0.2, feet, phrules::kBodyRadius, phrules::kBodyHeight) - phrules::SphereGap(c1, 0.2, feet)) < 1e-9);
    CHECK(std::fabs(phrules::SphereGapR(c2, 0.2, feet, phrules::kBodyRadius, phrules::kBodyHeight) - phrules::SphereGap(c2, 0.2, feet)) < 1e-9);
    CHECK(std::fabs(phrules::CapsuleGapR(c1, q2, 0.1, feet, phrules::kBodyRadius, phrules::kBodyHeight) -
                    phrules::CapsuleGap(c1, q2, 0.1, feet)) < 1e-9);
    CHECK(!std::isfinite(phrules::SphereGapR(c1, 0.2, feet, -1, 2)));
    // the puppet's capsule: 0.45 x 1.90, her punch a 0.20 sphere
    const V3 root{10, 20, 0};
    CHECK(std::fabs(PuppetGap(false, {10.6, 20, 1.2}, {}, 0.2, root) - (0.6 - 0.45 - 0.2)) < 1e-9);  // 0.60 m off his axis: a hit
    CHECK(phrules::Overlaps(PuppetGap(false, {10.6, 20, 1.2}, {}, 0.2, root)));
    CHECK(!phrules::Overlaps(PuppetGap(false, {10.66, 20, 1.2}, {}, 0.2, root)));  // just out of reach
    CHECK(std::fabs(PuppetGap(false, {10, 20, 1.45 + 0.45 + 0.5}, {}, 0.2, root) - (0.5 - 0.2)) < 1e-9);  // over his head
    CHECK(std::fabs(PuppetGap(true, {11, 19, 1}, {11, 21, 1}, 0.1, root) - (1.0 - 0.45 - 0.1)) < 1e-9);  // a capsule across him
    const V3 cp = PuppetContact(true, {11, 19, 1}, {11, 21, 1}, root);
    CHECK(std::fabs(cp.x - 11) < 1e-9 && std::fabs(cp.y - 20) < 1e-9 && std::fabs(cp.z - 1) < 1e-9);
    const V3 sp = PuppetContact(false, {1, 2, 3}, {7, 7, 7}, root);
    CHECK(sp.x == 1 && sp.y == 2 && sp.z == 3);
    // the start-up gate
    CHECK(HitsKeyRefusal(2, 0x4, true, true) == nullptr);
    CHECK(HitsKeyRefusal(1, 0x4, true, true) != nullptr && HitsKeyRefusal(4, 0x4, true, true) != nullptr);
    CHECK(HitsKeyRefusal(2, 0, true, true) != nullptr);
    CHECK(HitsKeyRefusal(2, 0x4, false, true) != nullptr);
    CHECK(HitsKeyRefusal(2, 0x4, true, false) != nullptr);
    // the detour's filter: her Sam, 0x117 (her punch), not the mod's call, an attack Higgs takes
    CHECK(CandidateOk(false, true, 0x117));
    CHECK(!CandidateOk(true, true, 0x117));
    CHECK(!CandidateOk(false, false, 0x117));
    CHECK(!CandidateOk(false, true, 0x58));   // not on his allow-list
    CHECK(!CandidateOk(false, true, 0x180));  // AimTarget
    CHECK(!CandidateOk(false, true, 0));
    // arming, with the 2 m hysteresis
    ArmIn a;
    a.key = a.hooks = a.puppet_mode = a.live = a.visible = a.sam_ok = true;
    a.dist_m = 10;
    CHECK(ArmWhy(a, false) == nullptr);
    a.dist_m = 31;
    CHECK(ArmWhy(a, false) != nullptr && ArmWhy(a, true) == nullptr);
    a.dist_m = 32.5;
    CHECK(ArmWhy(a, true) != nullptr);
    a.dist_m = std::nan("");
    CHECK(ArmWhy(a, true) != nullptr);
    a.dist_m = 5;
    ArmIn b = a;
    b.visible = false;
    CHECK(ArmWhy(b, true) != nullptr);
    b = a, b.live = false;
    CHECK(ArmWhy(b, true) != nullptr);
    b = a, b.stopped = true;
    CHECK(ArmWhy(b, true) != nullptr);
    b = a, b.key = false;
    CHECK(ArmWhy(b, true) != nullptr);
    b = a, b.hooks = false;
    CHECK(ArmWhy(b, true) != nullptr);
    b = a, b.puppet_mode = false;
    CHECK(ArmWhy(b, true) != nullptr);
    b = a, b.sam_ok = false;
    CHECK(ArmWhy(b, true) != nullptr);
    // the drain's verdict: a swing's air queries log one miss, its first contact is one hit, the rest repeat; 300 ms later a new one
    phrules::PhitDedupe hits, misses;
    const std::uint32_t id = 0x28000;
    CHECK(HitVerdict(5, 0.3, id, 0x117, 1000, hits, misses) == HitV::miss);
    CHECK(HitVerdict(5, 0.2, id, 0x117, 1030, hits, misses) == HitV::repeat);
    CHECK(HitVerdict(5, -0.05, id, 0x117, 1060, hits, misses) == HitV::hit);
    CHECK(HitVerdict(5, -0.1, id, 0x117, 1090, hits, misses) == HitV::repeat);
    CHECK(HitVerdict(5, 0.1, id, 0x117, 1120, hits, misses) == HitV::repeat);
    CHECK(HitVerdict(5, -0.1, id, 0x118, 1130, hits, misses) == HitV::hit);  // another attack
    CHECK(HitVerdict(5, -0.1, id, 0x117, 1500, hits, misses) == HitV::hit);  // the next punch
    CHECK(HitVerdict(1500, -0.1, id, 0x117, 2500, hits, misses) == HitV::stale);
    CHECK(HitVerdict(-1, -0.1, id, 0x117, 2500, hits, misses) == HitV::stale);
    CHECK(HitVerdict(5, std::nan(""), id, 0x11D, 3000, hits, misses) == HitV::miss);
    // the test op
    CHECK(HitTestRefusal(2, true, true, 0x117, true, true, true) == nullptr);
    CHECK(HitTestRefusal(1, true, true, 0x117, true, true, true) != nullptr);
    CHECK(HitTestRefusal(2, false, true, 0x117, true, true, true) != nullptr);
    CHECK(HitTestRefusal(2, true, false, 0x117, true, true, true) != nullptr);
    CHECK(HitTestRefusal(2, true, true, 0x58, true, true, true) != nullptr);
    CHECK(HitTestRefusal(2, true, true, 0x117, false, true, true) != nullptr);
    CHECK(HitTestRefusal(2, true, true, 0x117, true, false, true) != nullptr);
    CHECK(HitTestRefusal(2, true, true, 0x117, true, true, false) != nullptr);
    CHECK(HitTestCount(0) == 1 && HitTestCount(3) == 3 && HitTestCount(3.7) == 3 && HitTestCount(99) == kHitTestMax);
    CHECK(HitTestCount(std::nan("")) == 1 && HitTestCount(-4) == 1);
    // the marker and the life line
    HitMarker m;
    CHECK(!m.On(0));
    m.Note(1000);
    CHECK(m.On(1000) && m.On(2499) && !m.On(2500));
    LifeLine l;
    CHECK(l.Step(0, 97, false));
    CHECK(!l.Step(100, 97, false));
    CHECK(l.Step(200, 97, false, true));    // a new hit shows at once
    CHECK(!l.Step(300, 96, false, true));   // the rate still holds a change while it stays on
    CHECK(l.Step(1300, 96, false, true));
    CHECK(!l.Step(1400, 96, false, false));  // its end waits for the 1 s
    CHECK(l.Step(2300, 96, false, false));
    CHECK(!l.Step(2400, 96, false, false));
    char t[96];
    LifeLineText("Ana", 97, false, t, sizeof(t), true);
    CHECK(std::strcmp(t, "Ana's Higgs: 97% - hit") == 0);
    LifeLineText(nullptr, 0, true, t, sizeof(t), true);
    CHECK(std::strcmp(t, "Host's Higgs: down - hit") == 0);
    LifeLineText("Ana", 97, false, t, sizeof(t));
    CHECK(std::strcmp(t, "Ana's Higgs: 97%") == 0);
    // the key: on by default
    bool on = false;
    CHECK(!cfgval::SetBossPuppetHitsKey(on, "boss_puppet_classes", true) && !on);
    CHECK(cfgval::SetBossPuppetHitsKey(on, "boss_puppet_hits", true) && on);
    CHECK(cfgval::SetBossPuppetHitsKey(on, "boss_puppet_hits", false) && !on);
    Config cfg;
    CHECK(cfg.boss_puppet_hits);
}

// Round 47 (M13 G109): the story fight's phases, the tar mirror, the fistfight pair and boss_puppet 5.
void TestStoryFight() {
    // the phase names and the track
    CHECK(std::strstr(PhaseName(2), "tar") != nullptr);
    CHECK(std::strstr(PhaseName(3), "resets") != nullptr);
    CHECK(std::strcmp(PhaseName(0xFF), "unknown") == 0 && std::strcmp(PhaseName(7), "unknown") == 0);
    PhaseTrack pt;
    CHECK(pt.Note(0) == 1 && pt.Note(0) == 0 && pt.Note(1) == 2 && pt.Note(2) == 2 && pt.Note(3) == 2 && pt.Note(3) == 0);
    CHECK(pt.changes == 3 && pt.last == 3);
    pt.Reset();
    CHECK(!pt.have && pt.changes == 0 && pt.Note(2) == 1);
    // the tar rule
    TarIn t;
    t.key = t.linked = t.place_ok = true;
    t.sbs_age_ms = 100, t.phase = 2;
    CHECK(TarWhy(t) == nullptr);
    TarIn u = t;
    for (int p : {0, 1, 0xFF}) {
        u = t, u.phase = static_cast<std::uint8_t>(p);
        CHECK(TarWhy(u) != nullptr);
        u.was_up = true;
        CHECK(TarWhy(u) != nullptr);  // only the reset frame keeps it
    }
    u = t, u.phase = 3;
    CHECK(TarWhy(u) != nullptr);  // a reset frame never starts it
    u.was_up = true;
    CHECK(TarWhy(u) == nullptr);  // ... and keeps one that is up
    u = t, u.key = false;
    CHECK(TarWhy(u) != nullptr && std::strstr(TarWhy(u), "boss_puppet_tar=0"));
    u = t, u.linked = false;
    CHECK(TarWhy(u) != nullptr);
    u = t, u.sbs_age_ms = 1000;
    CHECK(TarWhy(u) != nullptr);
    u = t, u.flags = bshare::kSbsDead;
    CHECK(TarWhy(u) != nullptr);
    u = t, u.state = 2;
    CHECK(TarWhy(u) != nullptr);
    u = t, u.fight = true, u.was_up = true;
    CHECK(TarWhy(u) != nullptr && std::strstr(TarWhy(u), "fistfight"));
    u = t, u.place_ok = false;
    CHECK(TarWhy(u) != nullptr);
    u = t, u.flags = bshare::kSbsHidden;  // he teleports by hiding: the tar stays
    CHECK(TarWhy(u) == nullptr);
    CHECK(TarRadius(30) == 30.0f && TarRadius(2) == kTarRadiusMinM && TarRadius(500) == kTarRadiusMaxM);
    CHECK(TarRadius(std::nan("")) == kTarRadiusDefM && TarRadius(0) == kTarRadiusDefM && TarRadius(-5) == kTarRadiusDefM);
    // the fistfight: his BST1 bit, only in puppet mode
    CHECK(FightOn(true, true, boss::kGsHiggsFight));
    CHECK(FightOn(true, true, boss::kGsHiggsFight | boss::kGsBossBattle));
    CHECK(!FightOn(true, true, boss::kGsBossBattle));
    CHECK(!FightOn(false, true, boss::kGsHiggsFight));
    CHECK(!FightOn(true, false, boss::kGsHiggsFight));
    // ... her hold behind his cutscene does not hide the pair; the rest of the gate stands
    GateIn g;
    g.not_held = false;
    CHECK(GateWhy(g) != nullptr && std::strstr(GateWhy(g), "cutscene"));
    g.fight = true;
    CHECK(GateWhy(g) == nullptr);
    g.same_area = false;
    CHECK(GateWhy(g) != nullptr);
    g = GateIn{}, g.fight = true, g.census_clear = false;
    CHECK(GateWhy(g) != nullptr);
    g = GateIn{}, g.fight = true, g.local_active = false;
    CHECK(GateWhy(g) != nullptr);
    // ... her hits: show only unless boss_puppet_fight_hits=1
    ArmIn a;
    a.key = a.hooks = a.puppet_mode = a.live = a.visible = a.sam_ok = true;
    a.dist_m = 5;
    a.fight = true;
    CHECK(ArmWhy(a, false) != nullptr && std::strstr(ArmWhy(a, false), "fistfight"));
    a.fight_hits = true;
    CHECK(ArmWhy(a, false) == nullptr);
    a.fight = false, a.fight_hits = false;
    CHECK(ArmWhy(a, false) == nullptr);
    // boss_puppet 5
    TestOverride o;
    CHECK(!o.On());
    CHECK(OverrideArgs(2, 9, &o) && o.phase == 2 && o.fight == -1 && o.On());
    CHECK(OverrideArgs(9, 1, &o) && o.phase == -1 && o.fight == 1 && o.On());
    CHECK(OverrideArgs(3, 0, &o) && o.phase == 3 && o.fight == 0);
    CHECK(OverrideArgs(9, 9, &o) && !o.On());
    CHECK(!OverrideArgs(4, 9, &o) && !OverrideArgs(1.5, 9, &o) && !OverrideArgs(-1, 9, &o) && !OverrideArgs(0, 2, &o));
    CHECK(!OverrideArgs(std::nan(""), 0, &o) && !OverrideArgs(0, 0, nullptr));
    // the keys
    bool tar = false, fh = true;
    float tm = 0;
    CHECK(!cfgval::SetBossPuppetStoryKey(tar, tm, fh, "boss_puppet_hits", "1", true));
    CHECK(cfgval::SetBossPuppetStoryKey(tar, tm, fh, "boss_puppet_tar", "1", true) && tar);
    CHECK(cfgval::SetBossPuppetStoryKey(tar, tm, fh, "boss_puppet_fight_hits", "0", false) && !fh);
    CHECK(cfgval::SetBossPuppetStoryKey(tar, tm, fh, "boss_puppet_tar_m", "45", false) && tm == 45.0f);
    CHECK(cfgval::SetBossPuppetStoryKey(tar, tm, fh, "boss_puppet_tar_m", "1", false) && tm == 5.0f);
    CHECK(cfgval::SetBossPuppetStoryKey(tar, tm, fh, "boss_puppet_tar_m", "900", false) && tm == 100.0f);
    CHECK(cfgval::SetBossPuppetStoryKey(tar, tm, fh, "boss_puppet_tar_m", "x", false) && tm == 30.0f);
    CHECK(cfgval::SetBossPuppetStoryKey(tar, tm, fh, "boss_puppet_tar_m", "-3", false) && tm == 30.0f);
    Config cfg;
    CHECK(cfg.boss_puppet_tar && cfg.boss_puppet_tar_m == 30.0f && !cfg.boss_puppet_fight_hits);
}

int main() {
    TestRole();
    TestCompare();
    TestGround();
    TestBossRound();
    TestZero();
    TestLoopGate();
    TestSpawnCap();
    TestCheckBody();
    TestAlive();
    TestPlace();
    TestHideShow();
    TestPoseMix();
    TestPoseAllocPuppet();
    TestOffsetAndStatus();
    TestPhase2();
    TestPhase3();
    TestStoryFight();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
