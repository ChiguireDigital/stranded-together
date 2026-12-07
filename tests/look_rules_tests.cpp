// The partner's look, the pure part (native/mod/look_rules.hpp; round 48 M14 G120 / G128): LOOK (SCN1 type 13), the reading's
// message, the send pacing, the shader variables the receiver puts on the partner's skeleton pieces, the read-back match. No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "look_rules.hpp"

using namespace st::lookrules;
namespace S = st::scenerules;
namespace W = st::wire;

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

W::GearShaderVar Var(std::uint32_t h, std::uint16_t part, std::uint8_t count, float a, float b = 0, float c = 0) {
    W::GearShaderVar v;
    v.hash = h, v.part = part, v.count = count;
    v.v[0] = a, v.v[1] = b, v.v[2] = c;
    return v;
}

// The probe's full-battery entries (run 20261206-154536): parts 14 / 15 carry the pair too (not the skeleton) and must be left out.
W::GearShaderVar g_probe[] = {
    Var(kVarLightColour, 14, 3, 0.0f, 1.0f, 0.25f),   Var(kVarLightIntensity, 14, 1, 99.9999f),
    Var(kVarLightColour, 33, 3, 0.025f, 0.7f, 0.5f),  Var(kVarLightIntensity, 33, 1, 100.0f),
    Var(kVarLightColour, 39, 3, 0.025f, 0.7f, 0.5f),  Var(kVarLightIntensity, 39, 1, 100.0f),
    Var(kVarLightIntensity, 51, 1, 100.0f),           Var(kVarLightColour, 51, 3, 0.025f, 0.7f, 0.5f),
    Var(kVarLightColour, 15, 3, 0.0f, 1.0f, 0.25f),   Var(kVarLightIntensity, 15, 1, 100.0f),
};

Reading Full() {
    Reading r;
    r.battery_ok = true, r.battery = 1700.0f, r.battery_max = 1700.0f;
    r.gauge_ok = true, r.gauge = 170.0f;
    r.paint_ok = true, r.blood = 0.0f, r.mud = 0.25f, r.tar = 0.0f;
    r.wear_ok = true, r.wear = 0.0198f;
    r.porter = true;
    r.vars = g_probe, r.nvars = sizeof(g_probe) / sizeof(g_probe[0]);
    return r;
}

void TestQuant() {
    CHECK(Quant(0.025f, kRgbScale, kRgbMax) == 250);
    CHECK(Quant(-1.0f, kRgbScale, kRgbMax) == 0);
    CHECK(Quant(std::nanf(""), kRgbScale, kRgbMax) == 0);
    CHECK(Quant(100.0f, kIntensityScale, kIntensityMax) == 10000);
    CHECK(Quant(1e9f, kIntensityScale, kIntensityMax) == 65500);
    CHECK(Quant(1e9f, kGaugeScale, kGaugeMax) == 65530);
    CHECK(std::fabs(Dequant(250, kRgbScale) - 0.025f) < 1e-6f);
}

void TestBuild() {
    const S::LookMsg m = BuildLook(Full());
    CHECK(m.flags == (S::kLookBattery | S::kLookPaint | S::kLookWear | S::kLookLight));
    CHECK(m.battery == 1000 && m.gauge == 1700);
    CHECK(m.mud == 250 && m.blood == 0 && m.tar == 0);
    CHECK(m.wear == static_cast<std::uint16_t>(std::lround(0.0198 * 65535.0)));
    CHECK(m.lights == 3);
    CHECK(m.light[0].part == 33 && m.light[1].part == 39 && m.light[2].part == 51);  // kLightParts order, parts 14 / 15 left out
    CHECK(m.light[2].rgb[0] == 250 && m.light[2].rgb[1] == 7000 && m.light[2].rgb[2] == 5000 && m.light[2].intensity == 10000);
    CHECK(!LightsDark(m));
    // not the porter suit: no lights, no gauge
    Reading r = Full();
    r.porter = false;
    S::LookMsg n = BuildLook(r);
    CHECK(!(n.flags & S::kLookLight) && n.lights == 0 && n.gauge == 0 && (n.flags & S::kLookBattery) && n.battery == 1000);
    // a light part with only one of its pair is left out
    W::GearShaderVar half[] = {Var(kVarLightColour, 33, 3, 0.1f, 0.2f, 0.3f), Var(kVarLightIntensity, 39, 1, 5.0f)};
    r = Full();
    r.vars = half, r.nvars = 2;
    n = BuildLook(r);
    CHECK((n.flags & S::kLookLight) && n.lights == 0 && !LightsDark(n));
    // battery: clamped, a bad max is unknown
    r = Full();
    r.battery = 2000.0f;
    CHECK(BuildLook(r).battery == 1000);
    r.battery = 425.0f;
    CHECK(BuildLook(r).battery == 250);
    r.battery_max = 0.0f;
    n = BuildLook(r);
    CHECK(!(n.flags & S::kLookBattery) && n.battery == 0 && n.gauge == 0);
    // nothing read
    n = BuildLook(Reading{});
    CHECK(n.flags == 0 && n.lights == 0);
}

void TestForce() {
    S::LookMsg m = BuildLook(Full());
    ForceLights(m, 0.0f);
    CHECK((m.flags & S::kLookTest) && m.lights == 3 && LightsDark(m));
    CHECK(m.light[1].rgb[1] == 7000);  // the colour kept
    S::LookMsg e;  // none read: the three parts in the default colour
    ForceLights(e, 50.0f);
    CHECK((e.flags & S::kLookLight) && (e.flags & S::kLookTest) && e.lights == 3 && e.light[0].part == 33 && e.light[2].part == 51);
    CHECK(e.light[0].intensity == 5000 && e.light[0].rgb[2] == 5000 && !LightsDark(e));
}

void TestWire() {
    std::uint8_t b[S::kScnMax] = {};
    const S::LookMsg m = BuildLook(Full());
    const std::size_t n = S::EncodeLook(5, m, b, sizeof(b));
    CHECK(n == S::kScnLookSize && n <= S::kScnMax);
    S::LookMsg d;
    CHECK(S::DecodeLook(b, n, d));
    CHECK(d.flags == m.flags && d.lights == 3 && d.battery == m.battery && d.gauge == m.gauge && d.mud == m.mud && d.wear == m.wear);
    for (unsigned i = 0; i < 3; ++i) CHECK(d.light[i] == m.light[i]);
    CHECK(!S::DecodeLook(b, n - 1, d));
    std::uint8_t c[S::kScnMax];
    // an unknown flag, a light count over 3, a battery over 1000, the reserved word, a used field without its flag, a stray unused light
    auto bad = [&](std::size_t at, std::uint8_t v) {
        std::memcpy(c, b, n);
        c[at] = v;
        S::LookMsg x;
        return !S::DecodeLook(c, n, x);
    };
    CHECK(bad(8, 0x20));
    CHECK(bad(9, 4));
    CHECK(bad(11, 0x04));  // battery 0x04E8 = 1256
    CHECK(bad(52, 1));
    CHECK(bad(23, 1));     // light 0's reserved byte
    S::LookMsg two = m;
    two.lights = 2;
    std::size_t n2 = S::EncodeLook(1, two, b, sizeof(b));
    CHECK(n2 == S::kScnLookSize);
    std::memcpy(c, b, n2);
    c[42] = 39;  // light 2's part in an unused entry
    CHECK(!S::DecodeLook(c, n2, d));
    S::LookMsg nob = m;
    nob.flags &= static_cast<std::uint8_t>(~S::kLookPaint);
    CHECK(S::EncodeLook(1, nob, b, sizeof(b)) == S::kScnLookSize);
    CHECK(!S::DecodeLook(b, S::kScnLookSize, d));  // mud without its flag
    nob.mud = 0;
    CHECK(S::EncodeLook(1, nob, b, sizeof(b)) == S::kScnLookSize && S::DecodeLook(b, S::kScnLookSize, d));
    S::LookMsg lightless = m;
    lightless.flags &= static_cast<std::uint8_t>(~S::kLookLight);
    CHECK(S::EncodeLook(1, lightless, b, sizeof(b)) == 0);  // lights without the light flag
    S::LookMsg over = m;
    over.battery = 1001;
    CHECK(S::EncodeLook(1, over, b, sizeof(b)) == 0);
    CHECK(S::EncodeLook(1, m, b, S::kScnLookSize - 1) == 0);
    // the header: another SCN1 type's size, the version
    S::LookMsg z;
    CHECK(S::EncodeLook(2, z, b, sizeof(b)) == S::kScnLookSize && S::DecodeLook(b, S::kScnLookSize, d) && d.flags == 0);
    b[4] = 2;
    CHECK(!S::DecodeLook(b, S::kScnLookSize, d));
    CHECK(S::ScnSizeOf(S::kScnLook) == S::kScnLookSize);
    volatile std::uint32_t known = S::kCap2Known, look = S::kCap2Look, like = S::kCap2Like;
    CHECK((known & look) != 0 && look == 0x10000000u && (look & like) == 0);
}

void TestPacing() {
    const S::LookMsg a = BuildLook(Full());
    S::LookMsg b = a;
    CHECK(SendDue(false, a, a, 0.0, 0.0));
    CHECK(!SendDue(true, a, b, 1000.0, 0.0));
    CHECK(SendDue(true, a, b, 5000.0, 0.0));   // keepalive
    b.battery = 985;                            // 1.5 %: not yet
    CHECK(!Significant(a, b) && !SendDue(true, a, b, 1000.0, 0.0));
    b.battery = 980;                            // 2 %
    CHECK(Significant(a, b) && SendDue(true, a, b, 1000.0, 0.0));
    CHECK(!SendDue(true, a, b, 200.0, 0.0));    // 250 ms apart at most
    CHECK(SendDue(true, a, b, 100.0, 500.0));   // a clock going back: send
    b = a;
    b.light[0].intensity = 9999;                // the lights: exactly
    CHECK(Significant(a, b) && !SameLights(a, b));
    b = a;
    b.wear += 654;
    CHECK(!Significant(a, b));
    b.wear += 1;
    CHECK(Significant(a, b));
    b = a;
    b.mud += 50;
    CHECK(Significant(a, b));
    b = a;
    b.flags |= S::kLookTest;
    CHECK(Significant(a, b));
}

void TestToVars() {
    W::GearShaderVar v[16];
    const S::LookMsg m = BuildLook(Full());
    unsigned n = ToVars(m, v, 16);
    CHECK(n == 8);  // 3 x (colour + intensity), the gauge, the wear
    CHECK(v[0].hash == kVarLightColour && v[0].part == 33 && v[0].count == 3 && std::fabs(v[0].v[1] - 0.7f) < 1e-4f);
    CHECK(v[1].hash == kVarLightIntensity && v[1].part == 33 && v[1].count == 1 && std::fabs(v[1].v[0] - 100.0f) < 1e-3f);
    CHECK(v[6].hash == kVarGauge && v[6].part == kGaugePart && std::fabs(v[6].v[0] - 170.0f) < 0.05f);
    CHECK(v[7].hash == kVarWear && v[7].part == W::kLookAllParts && std::fabs(v[7].v[0] - 0.0198f) < 1e-4f);
    CHECK(ToVars(m, v, 3) == 3);  // the cap
    // a test look: no gauge (it would show a battery the test did not set)
    S::LookMsg t = m;
    ForceLights(t, 0.0f);
    n = ToVars(t, v, 16);
    CHECK(n == 7 && v[1].v[0] == 0.0f && v[6].hash == kVarWear);
    // no light flag: no lights and no gauge; a part that is not a light part is skipped
    S::LookMsg nl = m;
    nl.flags &= static_cast<std::uint8_t>(~S::kLookLight);
    nl.lights = 0;
    n = ToVars(nl, v, 16);
    CHECK(n == 1 && v[0].hash == kVarWear);
    S::LookMsg odd = m;
    odd.light[1].part = 14;
    CHECK(ToVars(odd, v, 16) == 6);
    CHECK(ToVars(S::LookMsg{}, v, 16) == 0);
}

void TestMatch() {
    W::GearShaderVar want[16], have[16];
    const unsigned nw = ToVars(BuildLook(Full()), want, 16);
    for (unsigned i = 0; i < nw; ++i) have[nw - 1 - i] = want[i];  // any order
    CHECK(VarsMatch(want, nw, have, nw));
    have[0].v[0] += 0.005f;  // the wear within 0.01
    CHECK(VarsMatch(want, nw, have, nw));
    have[0].v[0] += 0.05f;
    CHECK(!VarsMatch(want, nw, have, nw));
    have[0] = want[nw - 1];
    CHECK(!VarsMatch(want, nw, have, nw - 1));  // one missing
    have[nw - 1].part = 34;                      // the same hash on another part does not count
    CHECK(!VarsMatch(want, nw, have, nw));
    CHECK(VarsMatch(want, 0, have, 0));
}

}  // namespace

int main() {
    TestQuant();
    TestBuild();
    TestForce();
    TestWire();
    TestPacing();
    TestToVars();
    TestMatch();
    std::printf("look_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
