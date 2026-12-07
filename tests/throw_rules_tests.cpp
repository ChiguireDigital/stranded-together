// Throwables on the other screen, the pure part (native/mod/throw_rules.hpp; round 46 M12 G101). No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "throw_rules.hpp"

using namespace st::throwrules;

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

bool Near(double a, double b, double eps = 1e-4) { return std::fabs(a - b) <= eps; }

Msg Sample(std::uint16_t id, std::uint16_t seq) {
    Msg m;
    m.type = Type::sample;
    m.kind = Kind::electric;
    m.flags = kFromHost | kTest;
    m.weapon = 9, m.ammo = 3;
    m.id = id, m.seq = seq, m.age_ms = 420;
    m.sender_ms = 0xA0B0C0D0u;
    m.pos[0] = 1521.25f, m.pos[1] = -992.5f, m.pos[2] = 140.75f;
    m.vel[0] = 8.5f, m.vel[1] = -3.25f, m.vel[2] = 6.0f;
    m.q[0] = 0.0f, m.q[1] = 0.0f, m.q[2] = 0.70710678f, m.q[3] = 0.70710678f;
    return m;
}

void TestKinds() {
    CHECK(KindOfWeapon(5) == Kind::lethal);
    for (int w : {6, 7, 8}) CHECK(KindOfWeapon(static_cast<std::uint8_t>(w)) == Kind::hematic);
    for (int w : {9, 10, 11}) CHECK(KindOfWeapon(static_cast<std::uint8_t>(w)) == Kind::electric);
    for (int w : {13, 14}) CHECK(KindOfWeapon(static_cast<std::uint8_t>(w)) == Kind::smoke);
    for (int w : {18, 19, 20, 21}) CHECK(KindOfWeapon(static_cast<std::uint8_t>(w)) == Kind::ex);
    for (int w : {39, 40, 62}) CHECK(KindOfWeapon(static_cast<std::uint8_t>(w)) == Kind::shell);
    for (int w : {66, 75, 83, 84, 85, 88}) CHECK(KindOfWeapon(static_cast<std::uint8_t>(w)) == Kind::enemy);
    for (int w : {15, 17}) CHECK(KindOfWeapon(static_cast<std::uint8_t>(w)) == Kind::other);
    for (int w : {0, 1, 4, 12, 16, 22, 23, 54, 90, 255}) CHECK(KindOfWeapon(static_cast<std::uint8_t>(w)) == Kind::none);
    CHECK(KindOf(0, true) == Kind::spear && KindOf(9, true) == Kind::spear && KindOf(9, false) == Kind::electric);
    CHECK(!Drawn(Kind::none) && Drawn(Kind::smoke));
    bool exact = false;
    CHECK(std::strcmp(PropKeyOf(Kind::lethal, &exact), "w_grenade") == 0 && exact);
    CHECK(std::strcmp(PropKeyOf(Kind::hematic, &exact), "w_blood_grenade") == 0 && exact);
    CHECK(std::strcmp(PropKeyOf(Kind::electric, &exact), "w_electric_grenade") == 0 && exact);
    CHECK(std::strcmp(PropKeyOf(Kind::smoke, &exact), "w_smoke_grenade") == 0 && exact);
    CHECK(std::strcmp(PropKeyOf(Kind::spear, &exact), "w_multi_rod") == 0 && exact);
    CHECK(std::strcmp(PropKeyOf(Kind::ex, &exact), "w_blood_grenade") == 0 && !exact);
    CHECK(std::strcmp(PropKeyOf(Kind::shell, &exact), "w_grenade") == 0 && !exact);
    CHECK(std::strcmp(PropKeyOf(Kind::enemy, &exact), "w_grenade") == 0 && !exact);
    CHECK(PropKeyOf(Kind::none, &exact) == nullptr && !exact);
    for (int k = 1; k <= kKindMax; ++k) CHECK(PropKeyOf(static_cast<Kind>(k)) != nullptr && std::strcmp(KindName(static_cast<Kind>(k)), "none") != 0);
}

void TestSendVerdict() {
    CHECK(SendVerdict(Kind::lethal, Thrower::our_sam, false, true, 3.0, 0, kLiveMax) == SendWhy::send);
    CHECK(SendVerdict(Kind::none, Thrower::our_sam, false, true, 3.0, 0, kLiveMax) == SendWhy::no_kind);
    CHECK(SendVerdict(Kind::lethal, Thrower::unknown, false, true, 3.0, 0, kLiveMax) == SendWhy::not_ours);
    CHECK(SendVerdict(Kind::spear, Thrower::enemy, true, true, 3.0, 0, kLiveMax) == SendWhy::mirror);
    CHECK(SendVerdict(Kind::spear, Thrower::enemy, false, false, 3.0, 0, kLiveMax) == SendWhy::not_ours);
    CHECK(SendVerdict(Kind::spear, Thrower::enemy, false, true, 3.0, 0, kLiveMax) == SendWhy::send);
    CHECK(SendVerdict(Kind::lethal, Thrower::our_sam, false, true, 200.5, 0, kLiveMax) == SendWhy::too_far);
    CHECK(SendVerdict(Kind::lethal, Thrower::our_sam, false, true, -1.0, 0, kLiveMax) == SendWhy::too_far);
    CHECK(SendVerdict(Kind::lethal, Thrower::our_sam, false, true, 200.0, kLiveMax - 1, kLiveMax) == SendWhy::send);
    CHECK(SendVerdict(Kind::lethal, Thrower::our_sam, false, true, 2.0, kLiveMax, kLiveMax) == SendWhy::full);
    // our own Sam: a frozen-mirror flag or runs_here never matters
    CHECK(SendVerdict(Kind::smoke, Thrower::our_sam, true, false, 2.0, 0, kLiveMax) == SendWhy::send);
    for (int w = 0; w <= 5; ++w) CHECK(SendWhyText(static_cast<SendWhy>(w)) != nullptr);
}

void TestCodec() {
    const Msg m = Sample(0x1234, 0x0102);
    std::uint8_t b[kSize + 4] = {};
    CHECK(Encode(m, b, sizeof(b)) == kSize);
    CHECK(std::memcmp(b, "THR1", 4) == 0 && b[4] == 1 && b[5] == static_cast<std::uint8_t>(Kind::electric) && b[6] == (kFromHost | kTest) && b[7] == 9);
    CHECK(b[8] == 0x34 && b[9] == 0x12 && b[10] == 0x02 && b[11] == 0x01 && b[50] == 3 && b[51] == 0);
    Msg r;
    CHECK(Decode(b, kSize, r));
    CHECK(r.type == Type::sample && r.kind == Kind::electric && r.flags == (kFromHost | kTest) && r.weapon == 9 && r.ammo == 3);
    CHECK(r.id == 0x1234 && r.seq == 0x0102 && r.age_ms == 420 && r.sender_ms == 0xA0B0C0D0u);
    for (int k = 0; k < 3; ++k) CHECK(r.pos[k] == m.pos[k] && r.vel[k] == m.vel[k]);
    for (int k = 0; k < 4; ++k) CHECK(Near(r.q[k], m.q[k], 1e-4));
    // the end
    Msg e = m;
    e.type = Type::end, e.flags = kGone;
    CHECK(Encode(e, b, sizeof(b)) == kSize && Decode(b, kSize, r) && r.type == Type::end && r.flags == kGone);
    // refusals: encode
    CHECK(Encode(m, b, kSize - 1) == 0 && Encode(m, nullptr, kSize) == 0);
    Msg bad = m;
    bad.kind = Kind::none;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    bad = m, bad.flags = 0x10;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    bad = m, bad.pos[1] = NAN;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    bad = m, bad.pos[0] = 2.0e6f;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    bad = m, bad.vel[2] = 401.0f;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    bad = m, bad.type = static_cast<Type>(3);
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    // refusals: decode
    CHECK(Encode(m, b, sizeof(b)) == kSize);
    CHECK(!Decode(b, kSize - 1, r) && !Decode(b, kSize + 1, r) && !Decode(nullptr, kSize, r));
    std::uint8_t c[kSize];
    auto Mut = [&](int at, std::uint8_t v) {
        std::memcpy(c, b, kSize);
        c[at] = v;
        return Decode(c, kSize, r);
    };
    CHECK(!Mut(0, 'X'));             // magic
    CHECK(!Mut(4, 0) && !Mut(4, 3));  // type
    CHECK(!Mut(5, 0) && !Mut(5, kKindMax + 1));
    CHECK(!Mut(6, 0x10) && !Mut(6, 0x80));
    CHECK(!Mut(51, 1));  // reserved
    std::memcpy(c, b, kSize);
    PutF(c + 16, INFINITY);
    CHECK(!Decode(c, kSize, r));
    std::memcpy(c, b, kSize);
    PutF(c + 32, -500.0f);
    CHECK(!Decode(c, kSize, r));
    CHECK(Mut(5, kKindMax));  // the last kind is fine
}

void TestSender() {
    CHECK(!SampleDue(1000, 1099, 1.0) && SampleDue(1000, 1100, 1.0));
    CHECK(!SampleDue(1000, 1499, 0.0) && SampleDue(1000, 1500, 0.0));
    CHECK(!SampleDue(1000, 1200, kMovedM - 0.001) && SampleDue(1000, 1200, kMovedM));
    const double p0[3] = {0, 0, 0}, p1[3] = {1, -2, 0.5};
    float v[3];
    VelFrom(p0, 1000, p1, 1500, v);
    CHECK(Near(v[0], 2.0) && Near(v[1], -4.0) && Near(v[2], 1.0));
    VelFrom(p0, 1000, p1, 1002, v);
    CHECK(v[0] == 0 && v[1] == 0 && v[2] == 0);
    CHECK(AgeOf(-5) == 0 && AgeOf(1234.9) == 1234 && AgeOf(70000) == 65535);
}

void TestArc() {
    const double from[3] = {100, 200, 50};
    double p[3], v[3];
    ArcAt(from, 1, 0, 14.0, 35.0, 0.0, p, v);
    CHECK(Near(p[0], 100) && Near(p[1], 200) && Near(p[2], 50));
    const double h = 14.0 * std::cos(35.0 * 3.14159265358979323846 / 180.0), vz = 14.0 * std::sin(35.0 * 3.14159265358979323846 / 180.0);
    CHECK(Near(v[0], h) && Near(v[1], 0) && Near(v[2], vz));
    ArcAt(from, 0, 1, 14.0, 35.0, 1.0, p, v);
    CHECK(Near(p[0], 100) && Near(p[1], 200 + h) && Near(p[2], 50 + vz - 0.5 * kGravity));
    CHECK(Near(v[2], vz - kGravity));
    // the apex is above the start, then it falls below and lands
    const double apex_t = vz / kGravity;
    ArcAt(from, 1, 0, 14.0, 35.0, apex_t, p, v);
    CHECK(p[2] > 50 + 3.0 && Near(v[2], 0, 1e-9));
    CHECK(!ArcLanded(from, p, apex_t, 1.6));
    ArcAt(from, 1, 0, 14.0, 35.0, 0.1, p, v);
    CHECK(!ArcLanded(from, p, 0.1, 1.6));
    double t = 0.2;
    for (; t < kTestLifeS; t += 0.016) {
        ArcAt(from, 1, 0, 14.0, 35.0, t, p, v);
        if (ArcLanded(from, p, t, 1.6)) break;
    }
    CHECK(t < kTestLifeS && p[2] <= 50 - 1.6 && p[0] > 100 + 15.0 && p[0] < 100 + 30.0);
    const double still[3] = {100, 200, 50};
    CHECK(ArcLanded(from, still, kTestLifeS, 1.6));
}

void TestPredict() {
    const float pos[3] = {10, 20, 30}, vel[3] = {5, 0, 2};
    double out[3];
    Predict(pos, vel, 0.1, out);
    CHECK(Near(out[0], 10.5) && Near(out[1], 20) && Near(out[2], 30 + 0.2 - 0.5 * kGravity * 0.01));
    Predict(pos, vel, 2.0, out);  // capped
    CHECK(Near(out[0], 10 + 5 * kPredictCapS) && Near(out[2], 30 + 2 * kPredictCapS - 0.5 * kGravity * kPredictCapS * kPredictCapS));
    Predict(pos, vel, -1.0, out);
    CHECK(Near(out[0], 10) && Near(out[2], 30));
    const float slow[3] = {0.3f, 0, 0};  // lying or rolling: no fall
    Predict(pos, slow, 0.1, out);
    CHECK(Near(out[0], 10.03) && Near(out[2], 30));
}

void TestRxTable() {
    RxTable t;
    int slot = -1;
    Msg m = Sample(7, 1);
    CHECK(t.Apply(m, 1, 1000, &slot) == RxEvent::started && slot == 0 && t.t[0].used && t.t[0].id == 7 && t.t[0].samples == 1);
    CHECK(t.t[0].start_ms == 1000 && t.t[0].first[2] == m.pos[2] && t.t[0].kind == Kind::electric);
    CHECK(t.Apply(m, 1, 1010, &slot) == RxEvent::dup && slot == 0);  // the same seq
    m.seq = 0, m.pos[2] = 999;
    CHECK(t.Apply(m, 1, 1020, &slot) == RxEvent::dup && t.t[0].pos[2] != 999);  // older
    m = Sample(7, 2);
    m.pos[2] = 142.0f;
    CHECK(t.Apply(m, 1, 1100, &slot) == RxEvent::updated && t.t[0].pos[2] == 142.0f && t.t[0].rx_ms == 1100 && t.t[0].samples == 2);
    // a second throw
    CHECK(t.Apply(Sample(8, 1), 1, 1100, &slot) == RxEvent::started && slot == 1);
    // the end of the first
    Msg e = Sample(7, 3);
    e.type = Type::end, e.flags = kGone;
    CHECK(t.Apply(e, 1, 1200, &slot) == RxEvent::ended && slot == 0 && t.t[0].ended && t.t[0].gone);
    CHECK(t.Apply(Sample(7, 4), 1, 1210, &slot) == RxEvent::dup);  // after its end
    t.Drop(0);
    CHECK(!t.t[0].used);
    // an end never seen: nothing
    Msg e2 = Sample(40, 9);
    e2.type = Type::end;
    CHECK(t.Apply(e2, 1, 1300, &slot) == RxEvent::dup && slot == -1);
    // seq wraps
    CHECK(t.Apply(Sample(9, 65535), 1, 1300, &slot) == RxEvent::started);
    CHECK(t.Apply(Sample(9, 0), 1, 1310, &slot) == RxEvent::updated);
    // stale ends as lost
    CHECK(t.Expire(1310 + kStaleMs - 1) == 1);  // throw 8 (rx 1100) is stale, 9 is not
    CHECK(t.t[1].ended && !t.t[1].gone);
    CHECK(t.Expire(1310 + kStaleMs + 1) == 1);
    // a new link session forgets them all
    CHECK(t.Apply(Sample(9, 1), 2, 5000, &slot) == RxEvent::started && slot == 0);
    unsigned used = 0;
    for (const RxThrow& x : t.t) used += x.used ? 1u : 0u;
    CHECK(used == 1);
    // full
    RxTable f;
    for (unsigned i = 0; i < kRxMax; ++i) CHECK(f.Apply(Sample(static_cast<std::uint16_t>(100 + i), 1), 3, 0, &slot) == RxEvent::started);
    CHECK(f.Apply(Sample(500, 1), 3, 0, &slot) == RxEvent::full && slot == -1);
}

void TestThrowOurs() {
    CHECK(PlayerThrowAttack(0x0D) && PlayerThrowAttack(0x11) && PlayerThrowAttack(0x12) && PlayerThrowAttack(0x13) && PlayerThrowAttack(0x1D));
    CHECK(!PlayerThrowAttack(0x14) && !PlayerThrowAttack(0x18) && !PlayerThrowAttack(0x0C) && !PlayerThrowAttack(0x1E));
    CHECK(PlayerThrowAttack(0x38) && PlayerThrowAttack(0x3D) && !PlayerThrowAttack(0x3E) && PlayerThrowAttack(0x101));
    CHECK(PlayerThrowAttack(0x155) && PlayerThrowAttack(0x156) && PlayerThrowAttack(0x168) && PlayerThrowAttack(0x16A) && !PlayerThrowAttack(0x16B));
    CHECK(!PlayerThrowAttack(0x15E) && !PlayerThrowAttack(kElectricZone) && !PlayerThrowAttack(0x104));  // a push, the zone, a case
    CHECK(ThrowOurs(0x11, 1200, 6.0, false));
    CHECK(ThrowOurs(0x11, kBlastOursMs, kBlastOursM, false));
    CHECK(!ThrowOurs(0x11, kBlastOursMs + 1, 6.0, false));
    CHECK(!ThrowOurs(0x11, 1200, kBlastOursM + 0.1, false));
    CHECK(!ThrowOurs(0x11, -1, 6.0, false) && !ThrowOurs(0x11, 1200, -1, false));
    CHECK(ThrowOurs(kElectricZone, 1200, 6.0, true) && !ThrowOurs(kElectricZone, 1200, 6.0, false));
    CHECK(!ThrowOurs(0x15E, 100, 1.0, true) && !ThrowOurs(0x104, 100, 1.0, true));
}

void TestGate() {
    CHECK(GateOf(0, true) == Gate::off_solo && GateOf(1, false) == Gate::off_ini && GateOf(2, true) == Gate::on && GateOf(1, true) == Gate::on);
    CHECK(std::strstr(GateText(Gate::on), "props") != nullptr);
}
}  // namespace

// Round 47 (M13 G111): the war sections' shells (DSShell): their kind, their prop, the host-only verdict, THR1 with the new kind.
void TestWarShell() {
    static_assert(static_cast<int>(Kind::war_shell) == 10 && kKindMax == 10, "round 47 (M13 G111): the war shell kind");
    CHECK(std::strcmp(KindName(Kind::war_shell), "war shell") == 0 && Drawn(Kind::war_shell));
    bool exact = true;
    CHECK(std::strcmp(PropKeyOf(Kind::war_shell, &exact), "w_grenade") == 0 && !exact);
    // only the host sends; the partner must take them; within 400 m; the tracker's room
    CHECK(ShellVerdict(1, true, 120.0, 0, kLiveMax) == ShellWhy::send);
    CHECK(ShellVerdict(2, true, 10.0, 0, kLiveMax) == ShellWhy::not_host);
    CHECK(ShellVerdict(0, true, 10.0, 0, kLiveMax) == ShellWhy::not_host);
    CHECK(ShellVerdict(1, false, 10.0, 0, kLiveMax) == ShellWhy::no_peer);
    CHECK(ShellVerdict(1, true, kShellSendM, 0, kLiveMax) == ShellWhy::send);
    CHECK(ShellVerdict(1, true, kShellSendM + 0.5, 0, kLiveMax) == ShellWhy::too_far);
    CHECK(ShellVerdict(1, true, -1.0, 0, kLiveMax) == ShellWhy::too_far);
    CHECK(ShellVerdict(1, true, 5.0, kLiveMax, kLiveMax) == ShellWhy::full);
    CHECK(ShellVerdict(1, true, 5.0, kLiveMax - 1, kLiveMax) == ShellWhy::send);
    for (int w = 0; w <= 4; ++w) CHECK(ShellWhyText(static_cast<ShellWhy>(w)) != nullptr);
    CHECK(std::strstr(ShellSrcText(ShellSrc::launcher), "launcher") != nullptr && ShellSrcText(ShellSrc::thrower) && ShellSrcText(ShellSrc::unknown));
    static_assert(kLiveMax == 16 && kRxMax == 16, "round 47 (M13 G111): room for the war shells");
    // THR1 carries the kind both ways; a shell flies fast (an artillery arc), within kMaxSpeed
    Msg m = Sample(41, 1);
    m.kind = Kind::war_shell, m.flags = kFromHost | kEnemy, m.weapon = 0, m.ammo = 0;
    m.vel[0] = 60.0f, m.vel[1] = -20.0f, m.vel[2] = 35.0f;
    std::uint8_t b[kSize];
    Msg r;
    CHECK(Encode(m, b, sizeof(b)) == kSize && b[5] == 10 && Decode(b, kSize, r) && r.kind == Kind::war_shell && r.flags == (kFromHost | kEnemy));
    CHECK(r.vel[0] == 60.0f && r.vel[2] == 35.0f);
    b[5] = 11;
    CHECK(!Decode(b, kSize, r));
    // the receiver keeps it as any throw
    RxTable t;
    int slot = -1;
    CHECK(t.Apply(m, 3, 500, &slot) == RxEvent::started && slot == 0 && t.t[0].kind == Kind::war_shell);
}

int main() {
    TestKinds();
    TestWarShell();
    TestSendVerdict();
    TestCodec();
    TestSender();
    TestArc();
    TestPredict();
    TestRxTable();
    TestThrowOurs();
    TestGate();
    std::printf("throw_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
