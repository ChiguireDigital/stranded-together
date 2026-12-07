// Round 42 (M8 G64): the BB state, the pure part (native/mod/bb_rules.hpp): the gates, the state and its tiers (hysteresis),
// the pod look, the BBS1 codec (strict), the send rule, the text, the watch and the kAgitOnHost gate verdict. No game.
#include <cstdio>
#include <cstring>

#include "bb_rules.hpp"

using namespace st::bbrules;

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

void TestGates() {
    CHECK(Gate(1, 1) == nullptr && Gate(2, 1) == nullptr);
    CHECK(Gate(0, 1) != nullptr && Gate(1, 0) != nullptr && Gate(2, 0) != nullptr);
    CHECK(DevSetGate(2, true, true) == nullptr);
    CHECK(DevSetGate(1, true, true) != nullptr);   // never the host
    CHECK(DevSetGate(2, true, false) != nullptr);  // never a real save
    CHECK(DevSetGate(2, false, true) != nullptr);  // dev tools only
    CHECK(DevSetGate(0, true, true) != nullptr);
}

Raw R(float stress, float max = 100.f) {
    Raw r;
    r.ok = true, r.stress = stress, r.max = max, r.pod = true;
    return r;
}

void TestState() {
    CHECK(PctOf(0, 100) == 0 && PctOf(50, 100) == 50 && PctOf(100, 100) == 100 && PctOf(150, 100) == 100 && PctOf(-3, 100) == 0);
    CHECK(PctOf(1, 0) == kPctUnknown && PctOf(NAN, 100) == kPctUnknown && PctOf(1, INFINITY) == kPctUnknown);
    CHECK(PctOf(33.4f, 200) == 17);
    State s = StateOf(R(10), Tier::calm);
    CHECK(s.pct == 10 && s.tier == Tier::calm && (s.flags & kFValid) && (s.flags & kFPod) && (s.flags & kFWorking) && !(s.flags & kFPodBlack));
    // the tiers, up and down with hysteresis
    CHECK(StateOf(R(35), Tier::calm).tier == Tier::uneasy);
    CHECK(StateOf(R(34), Tier::calm).tier == Tier::calm);
    CHECK(StateOf(R(31), Tier::uneasy).tier == Tier::uneasy);
    CHECK(StateOf(R(29), Tier::uneasy).tier == Tier::calm);
    CHECK(StateOf(R(70), Tier::uneasy).tier == Tier::stressed);
    CHECK(StateOf(R(66), Tier::stressed).tier == Tier::stressed);
    CHECK(StateOf(R(64), Tier::stressed).tier == Tier::uneasy);
    CHECK(StateOf(R(20), Tier::stressed).tier == Tier::calm);
    Raw d = R(40);
    d.danger = true;
    CHECK(StateOf(d, Tier::calm).tier == Tier::stressed && (StateOf(d, Tier::calm).flags & kFDanger));
    Raw m = R(100);
    m.at_max = true, m.rising = true;
    const State sm = StateOf(m, Tier::calm);
    CHECK(sm.tier == Tier::stressed && (sm.flags & kFAtMax) && (sm.flags & kFRising));
    // the pod blacked out: not working, whatever the stress
    Raw b = R(10);
    b.pod_black = true;
    const State sb = StateOf(b, Tier::calm);
    CHECK(sb.tier == Tier::out && (sb.flags & kFPodBlack) && !(sb.flags & kFWorking));
    // no pod: never "blacked out", not working
    Raw np = R(10);
    np.pod = false, np.pod_black = true;
    const State sn = StateOf(np, Tier::calm);
    CHECK(!(sn.flags & (kFPod | kFPodBlack | kFWorking)) && sn.tier == Tier::out);
    // not read
    Raw u;
    u.pod = true;
    const State su = StateOf(u, Tier::stressed);
    CHECK(su.pct == kPctUnknown && !(su.flags & kFValid) && su.tier == Tier::calm);
    Raw ud = R(50, 0);  // a zero maximum: unknown, the flags of the read dropped
    ud.danger = true;
    const State sud = StateOf(ud, Tier::calm);
    CHECK(sud.pct == kPctUnknown && !(sud.flags & (kFValid | kFDanger)));
}

void TestLook() {
    Light none;
    State s = StateOf(R(10), Tier::calm);
    Light l = PodLook(s, none);
    CHECK(l.on && l.intensity == 1.0f && l.rgb[0] == 1.0f);
    const Light calm = l;
    s = StateOf(R(80), Tier::calm);
    l = PodLook(s, none);
    CHECK(l.on && l.intensity > calm.intensity && l.rgb[1] < calm.rgb[1]);
    Raw b = R(10);
    b.pod_black = true;
    l = PodLook(StateOf(b, Tier::calm), none);
    CHECK(l.on && l.intensity == 0 && l.rgb[0] == 0);
    Raw np = R(10);
    np.pod = false;
    CHECK(!PodLook(StateOf(np, Tier::calm), none).on);
    // the sender's own light wins when it is sane
    Light sent;
    sent.on = true, sent.rgb[0] = 0.2f, sent.rgb[1] = 0.4f, sent.rgb[2] = 0.9f, sent.intensity = 3.f;
    l = PodLook(StateOf(R(10), Tier::calm), sent);
    CHECK(SameLight(l, sent));
    sent.intensity = NAN;
    CHECK(!LightOk(sent) && PodLook(StateOf(R(10), Tier::calm), sent).intensity == 1.0f);
    sent.intensity = 100.f;
    CHECK(!LightOk(sent));
    Light a = calm, c = calm;
    c.rgb[2] += 0.02f;
    CHECK(!SameLight(a, c) && SameLight(a, c, 0.05f));
    Light off1, off2;
    off2.rgb[0] = 5;  // values of an off light do not count
    CHECK(SameLight(off1, off2) && !SameLight(off1, calm));
}

void TestCodec() {
    Msg m;
    m.seq = 0x01020304u;
    m.s = StateOf(R(72), Tier::calm);
    std::uint8_t b[kSize + 8];
    CHECK(Encode(m, b, sizeof(b)) == kSize);
    CHECK(std::memcmp(b, "BBS1", 4) == 0 && b[4] == 1 && b[6] == 72 && b[7] == 2 && b[12] == 0);
    Msg d;
    CHECK(Decode(b, kSize, d) && d.seq == m.seq && d.s == m.s && !d.light.on);
    CHECK(!Decode(b, kSize - 1, d) && !Decode(b, kSize + 1, d) && !Decode(nullptr, kSize, d));
    m.light.on = true, m.light.rgb[0] = 1, m.light.rgb[1] = 0.5f, m.light.rgb[2] = 0.25f, m.light.intensity = 2;
    CHECK(Encode(m, b, sizeof(b)) == kSize && b[12] == 1);
    CHECK(Decode(b, kSize, d) && d.light.on && SameLight(d.light, m.light, 0.0f));
    CHECK(Encode(m, b, kSize - 1) == 0);
    // strict
    auto bad = [&](int at, std::uint8_t v) {
        std::uint8_t c[kSize];
        std::memcpy(c, b, kSize);
        c[at] = v;
        Msg x;
        return !Decode(c, kSize, x);
    };
    CHECK(bad(0, 'X'));     // magic
    CHECK(bad(4, 2));       // version
    CHECK(bad(5, 0x80));    // an unknown flag
    CHECK(bad(6, 101));     // pct
    CHECK(bad(7, 4));       // tier
    CHECK(bad(12, 2));      // light
    CHECK(bad(13, 1) && bad(14, 1) && bad(15, 1));  // reserved
    CHECK(!bad(6, kPctUnknown));
    // a light that is not on carries zeros only
    m.light = Light{};
    CHECK(Encode(m, b, sizeof(b)) == kSize);
    CHECK(bad(20, 1));
    // a bad light never encodes or decodes
    m.light.on = true, m.light.intensity = INFINITY;
    CHECK(Encode(m, b, sizeof(b)) == 0);
    m.light.intensity = 1;
    CHECK(Encode(m, b, sizeof(b)) == kSize);
    const float big = 1000.f;
    std::memcpy(b + 16, &big, 4);
    CHECK(!Decode(b, kSize, d));
    // an unknown pct or flag never encodes
    Msg e;
    e.s.pct = 150;
    CHECK(Encode(e, b, sizeof(b)) == 0);
    e.s.pct = 0, e.s.flags = 0x80;
    CHECK(Encode(e, b, sizeof(b)) == 0);
    // seq order (wraps)
    CHECK(Newer(1, 0, false) && Newer(5, 4, true) && !Newer(4, 4, true) && !Newer(3, 4, true) && Newer(0, 0xFFFFFFFFu, true));
}

void TestSend() {
    Sender sd;
    Light l;
    State s = StateOf(R(10), Tier::calm);
    CHECK(ShouldSend(sd, s, l, 0));
    Sent(sd, s, l, 0);
    CHECK(!ShouldSend(sd, s, l, 100));
    // the rising bit alone never sends
    Raw rr = R(10);
    rr.rising = true;
    CHECK(!ShouldSend(sd, StateOf(rr, Tier::calm), l, 600));
    // a tier change: at once but not within 500 ms
    const State s2 = StateOf(R(40), Tier::calm);
    CHECK(!ShouldSend(sd, s2, l, 400));
    CHECK(ShouldSend(sd, s2, l, 500));
    // a pct move inside the tier: 5 points, after 1 s
    const State s3 = StateOf(R(14), Tier::calm);
    const State s4 = StateOf(R(15), Tier::calm);
    CHECK(!ShouldSend(sd, s3, l, 1500));
    CHECK(!ShouldSend(sd, s4, l, 900) && ShouldSend(sd, s4, l, 1000));
    // a light change counts like a tier change
    Light l2;
    l2.on = true, l2.intensity = 1;
    CHECK(ShouldSend(sd, s, l2, 600) && !ShouldSend(sd, s, l2, 300));
    // keepalive
    CHECK(ShouldSend(sd, s, l, 5000) && !ShouldSend(sd, s, l, 4999));
    // unknown <-> known
    State su;
    su.pct = kPctUnknown;
    CHECK(ShouldSend(sd, su, l, 1000));
}

void TestText() {
    char t[160];
    Describe(StateOf(R(72), Tier::calm), t, sizeof(t));
    CHECK(std::strcmp(t, "stress 72 % (stressed), pod working") == 0);
    Raw d = R(100);
    d.danger = true, d.at_max = true;
    Describe(StateOf(d, Tier::calm), t, sizeof(t));
    CHECK(std::strcmp(t, "stress 100 % (stressed), danger, at max, pod working") == 0);
    Raw b = R(5);
    b.pod_black = true;
    Describe(StateOf(b, Tier::calm), t, sizeof(t));
    CHECK(std::strcmp(t, "stress 5 % (not working), pod blacked out") == 0);
    State u;
    Describe(u, t, sizeof(t));
    CHECK(std::strcmp(t, "stress ? (calm), no pod") == 0);
    Describe(u, t, 4);
    CHECK(std::strlen(t) == 3);
    CHECK(std::strcmp(TierName(Tier::out), "not working") == 0);
}

void TestWatchAndVerdict() {
    Watch c, m;
    for (int i = 0; i < 10; ++i) c.Add(static_cast<std::uint8_t>(20 + (i % 2)), 0);
    CHECK(c.n == 10 && c.first == 20 && c.min == 20 && c.max == 21 && c.Rise() == 1);
    c.Add(kPctUnknown, 0);
    CHECK(c.n == 10);
    for (int i = 0; i < 10; ++i) m.Add(static_cast<std::uint8_t>(20 + i), kFRising);
    CHECK(m.Rise() == 9 && m.rising_n == 10);
    CHECK(GateVerdict(false, c, m) == Verdict::no_mirror);
    CHECK(GateVerdict(true, c, m) == Verdict::stresses);
    Watch flat;
    for (int i = 0; i < 10; ++i) flat.Add(20, 0);
    CHECK(GateVerdict(true, c, flat) == Verdict::no_effect);
    CHECK(GateVerdict(true, flat, flat) == Verdict::no_effect);
    // the same rise in both legs (the place stresses, not the mirror)
    CHECK(GateVerdict(true, m, m) == Verdict::no_effect);
    // danger only in the mirror leg
    Watch dz;
    for (int i = 0; i < 6; ++i) dz.Add(20, i == 5 ? kFDanger : 0);
    CHECK(GateVerdict(true, flat, dz) == Verdict::stresses);
    // rising samples only in the mirror leg
    Watch rs;
    for (int i = 0; i < 6; ++i) rs.Add(20, i < 3 ? kFRising : 0);
    CHECK(GateVerdict(true, flat, rs) == Verdict::stresses);
    Watch shortw;
    for (int i = 0; i < 4; ++i) shortw.Add(20, 0);
    CHECK(GateVerdict(true, shortw, flat) == Verdict::too_short && GateVerdict(true, flat, shortw) == Verdict::too_short);
    Watch empty;
    CHECK(empty.Rise() == 0);
    CHECK(std::strstr(VerdictName(Verdict::stresses), "kAgitOnHost=false") != nullptr);
}
}  // namespace

int main() {
    TestGates();
    TestState();
    TestLook();
    TestCodec();
    TestSend();
    TestText();
    TestWatchAndVerdict();
    std::printf("bb_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
