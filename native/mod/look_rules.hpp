// Round 48 (M14 G120 / G128, partner_look.cpp; docs/coop-session.md "The partner's look: dirt, wet, the skeleton's light"): the pure
// part of the look sync. No game memory, no Windows: unit-tested in tests/look_rules_tests.cpp.
//
// What the game keeps on Sam's porter suit (run 20261206-154536-look-probe-echo, the probe `look_sync 1`, 100 live entries of his
// ArtPartsShaderVariableComponent):
//   0x0978E0A1 (3 floats) / 0x2B11751D (1 float) on parts 33 (BatteryEmission), 39 (EmissionHeavy), 51 (EmissionSupport): the
//     skeleton's light, colour 0.025 0.700 0.500 and intensity 100 at a full battery (the same pair the vehicles' battery-gauge
//     lights use, gear_look.hpp VehicleState); parts 14 / 15 carry the pair too (colour 0 1 0.25, intensity 100: not the skeleton).
//   0x43FC0EA7 (1 float) on part 13: the suit's battery gauge, battery / 10 (170 at 1700 / 1700; 0 one probe after the battery
//     was set to 0).
//   0x32D5AE44 (1 float) on every part (part 511): the suit's timefall wear (0.0119 dry, 0.0198 after 45 s of heavy timefall; the
//     vehicles' corrosion variable).
// The paint amounts (DSPlayerPaintEffectComponent [Sam + 0x54F0], the game's GetBlood / GetMuds / GetTarAllPaintValue) are read and
// sent; the receiver logs them only: the game paints Sam's mud, blood and tar into his mesh-paint textures (MeshPaintTexture-
// Component, DSPlayerPaintEffect*Event), and no path that paints another entity from amounts was found.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "pose_wire.hpp"
#include "scene_rules.hpp"

namespace st::lookrules {
namespace S = scenerules;

inline constexpr std::uint32_t kVarLightColour = 0x0978E0A1u, kVarLightIntensity = 0x2B11751Du, kVarGauge = 0x43FC0EA7u,
                               kVarWear = 0x32D5AE44u;
inline constexpr std::uint8_t kGaugePart = 13;
// The porter suit's skeleton light parts (exo_parts.hpp: BatteryEmission 33, EmissionHeavy 39, EmissionSupport 51).
inline constexpr std::uint8_t kLightParts[S::kLookMaxLights] = {33, 39, 51};
inline constexpr bool IsLightPart(unsigned p) { return p == kLightParts[0] || p == kLightParts[1] || p == kLightParts[2]; }
inline constexpr float kRgbScale = 10000.0f, kRgbMax = 6.5f;       // u16 x 1/10000
inline constexpr float kIntensityScale = 100.0f, kIntensityMax = 655.0f;
inline constexpr float kPaintScale = 1000.0f, kPaintMax = 65.0f;
inline constexpr float kGaugeScale = 10.0f, kGaugeMax = 6553.0f;
inline constexpr double kMinGapMs = 250.0, kKeepaliveMs = 5000.0;
// Default skeleton light (the probe's full battery): a test look forces it with another intensity when the sender has none.
inline constexpr float kDefaultRgb[3] = {0.025f, 0.700f, 0.500f};

inline std::uint16_t Quant(float v, float scale, float max) {
    if (!(v > 0.0f)) return 0;  // NaN and negatives too
    if (v > max) v = max;
    const float q = std::round(v * scale);
    return q >= 65535.0f ? std::uint16_t{65535} : static_cast<std::uint16_t>(q);
}
inline float Dequant(std::uint16_t q, float scale) { return static_cast<float>(q) / scale; }

// What the sender read of its own Sam (partner_look.cpp ReadOwn).
struct Reading {
    bool battery_ok = false;
    float battery = 0, battery_max = 0;
    bool gauge_ok = false;
    float gauge = 0;
    bool paint_ok = false;
    float blood = 0, mud = 0, tar = 0;
    bool wear_ok = false;
    float wear = 0;
    bool porter = false;  // the sender wears the porter suit (the part indices are the porter suit's: lights and gauge mean them)
    const wire::GearShaderVar* vars = nullptr;  // his live shader-variable entries of the four hashes (any order)
    unsigned nvars = 0;
};

// The LOOK a reading gives. Lights only with the porter suit, each light part with both its colour and its intensity entry, in
// kLightParts order; the gauge only with the porter suit and the battery.
inline S::LookMsg BuildLook(const Reading& r) {
    S::LookMsg m;
    if (r.battery_ok && std::isfinite(r.battery) && std::isfinite(r.battery_max) && r.battery_max > 0.0f) {
        m.flags |= S::kLookBattery;
        float f = r.battery / r.battery_max;
        f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
        m.battery = static_cast<std::uint16_t>(std::lround(f * 1000.0f));
        if (r.porter && r.gauge_ok) m.gauge = Quant(r.gauge, kGaugeScale, kGaugeMax);
    }
    if (r.paint_ok) {
        m.flags |= S::kLookPaint;
        m.blood = Quant(r.blood, kPaintScale, kPaintMax);
        m.mud = Quant(r.mud, kPaintScale, kPaintMax);
        m.tar = Quant(r.tar, kPaintScale, kPaintMax);
    }
    if (r.wear_ok) {
        m.flags |= S::kLookWear;
        float w = r.wear < 0.0f || !std::isfinite(r.wear) ? 0.0f : r.wear > 1.0f ? 1.0f : r.wear;
        m.wear = static_cast<std::uint16_t>(std::lround(w * 65535.0f));
    }
    if (r.porter && r.vars) {
        m.flags |= S::kLookLight;
        for (unsigned k = 0; k < S::kLookMaxLights; ++k) {
            const wire::GearShaderVar* col = nullptr;
            const wire::GearShaderVar* in = nullptr;
            for (unsigned i = 0; i < r.nvars; ++i) {
                const wire::GearShaderVar& v = r.vars[i];
                if (v.part != kLightParts[k]) continue;
                if (v.hash == kVarLightColour && v.count >= 3) col = &v;
                if (v.hash == kVarLightIntensity && v.count >= 1) in = &v;
            }
            if (!col || !in) continue;
            S::LookLight& l = m.light[m.lights++];
            l.part = kLightParts[k];
            for (unsigned c = 0; c < 3; ++c) l.rgb[c] = Quant(col->v[c], kRgbScale, kRgbMax);
            l.intensity = Quant(in->v[0], kIntensityScale, kIntensityMax);
        }
    }
    return m;
}

// A test look (look_sync 4 <intensity>): every skeleton light at that intensity (the three parts in the default colour when the
// sender has none), flagged test.
inline void ForceLights(S::LookMsg& m, float intensity) {
    m.flags |= S::kLookLight | S::kLookTest;
    if (m.lights == 0) {
        for (unsigned k = 0; k < S::kLookMaxLights; ++k) {
            S::LookLight& l = m.light[k];
            l.part = kLightParts[k];
            for (unsigned c = 0; c < 3; ++c) l.rgb[c] = Quant(kDefaultRgb[c], kRgbScale, kRgbMax);
        }
        m.lights = S::kLookMaxLights;
    }
    for (unsigned k = 0; k < m.lights; ++k) m.light[k].intensity = Quant(intensity, kIntensityScale, kIntensityMax);
}

inline bool SameLights(const S::LookMsg& a, const S::LookMsg& b) {
    if ((a.flags & S::kLookLight) != (b.flags & S::kLookLight) || a.lights != b.lights) return false;
    for (unsigned i = 0; i < a.lights; ++i)
        if (!(a.light[i] == b.light[i])) return false;
    return true;
}
inline int Diff(std::uint16_t a, std::uint16_t b) { return a > b ? a - b : b - a; }
// A change worth sending at once: the flags, the lights (exactly), the battery by 2 %, the gauge by 2.0, a paint amount by 0.05, the
// wear by 1 %. Smaller drifts go with the 5 s keepalive.
inline bool Significant(const S::LookMsg& a, const S::LookMsg& b) {
    if (a.flags != b.flags || !SameLights(a, b)) return true;
    return Diff(a.battery, b.battery) >= 20 || Diff(a.gauge, b.gauge) >= 20 || Diff(a.blood, b.blood) >= 50 || Diff(a.mud, b.mud) >= 50 ||
           Diff(a.tar, b.tar) >= 50 || Diff(a.wear, b.wear) >= 655;
}
// The sender: a LOOK now? The first at once, then a significant change (at most every 250 ms), else every 5 s.
inline bool SendDue(bool sent_before, const S::LookMsg& last, const S::LookMsg& now, double now_ms, double last_ms) {
    if (!sent_before) return true;
    const double gap = now_ms - last_ms;
    if (gap < kMinGapMs && gap >= 0.0) return false;
    return Significant(last, now) || gap >= kKeepaliveMs || gap < 0.0;
}

// The receiver: the shader variables a LOOK puts on the partner's skeleton pieces (porter suit part indices): each light's colour
// (3 floats) and intensity on its part, the gauge on part 13 (with the battery flag and a light flag: the sender wore the porter
// suit), the wear on every part. Returns the count (cap >= 8 holds every one).
inline unsigned ToVars(const S::LookMsg& m, wire::GearShaderVar* out, unsigned cap) {
    unsigned n = 0;
    auto put = [&](std::uint32_t hash, std::uint16_t part, std::uint8_t count, const float* v) {
        if (n >= cap) return;
        wire::GearShaderVar& o = out[n++];
        o = wire::GearShaderVar{};
        o.hash = hash, o.part = part, o.count = count;
        for (unsigned c = 0; c < count && c < 4; ++c) o.v[c] = v[c];
    };
    if (m.flags & S::kLookLight) {
        for (unsigned i = 0; i < m.lights && i < S::kLookMaxLights; ++i) {
            const S::LookLight& l = m.light[i];
            if (!IsLightPart(l.part)) continue;
            const float rgb[3] = {Dequant(l.rgb[0], kRgbScale), Dequant(l.rgb[1], kRgbScale), Dequant(l.rgb[2], kRgbScale)};
            const float in[1] = {Dequant(l.intensity, kIntensityScale)};
            put(kVarLightColour, l.part, 3, rgb);
            put(kVarLightIntensity, l.part, 1, in);
        }
        if ((m.flags & S::kLookBattery) && !(m.flags & S::kLookTest)) {
            const float g[1] = {Dequant(m.gauge, kGaugeScale)};
            put(kVarGauge, kGaugePart, 1, g);
        }
    }
    if (m.flags & S::kLookWear) {
        const float w[1] = {static_cast<float>(m.wear) / 65535.0f};
        put(kVarWear, wire::kLookAllParts, 1, w);
    }
    return n;
}

// The skeleton is dark: every light the LOOK carries has intensity 0 (none carried: not dark, unknown).
inline bool LightsDark(const S::LookMsg& m) {
    if (!(m.flags & S::kLookLight) || m.lights == 0) return false;
    for (unsigned i = 0; i < m.lights; ++i)
        if (m.light[i].intensity != 0) return false;
    return true;
}

// The receiver: the look shown is the one wanted (read back: each wanted entry found with the same values within 1/500 of a
// value, 0.01 absolute).
inline bool VarsMatch(const wire::GearShaderVar* want, unsigned nw, const wire::GearShaderVar* have, unsigned nh) {
    for (unsigned i = 0; i < nw; ++i) {
        bool ok = false;
        for (unsigned j = 0; j < nh && !ok; ++j) {
            if (have[j].hash != want[i].hash || have[j].part != want[i].part || have[j].count < want[i].count) continue;
            bool same = true;
            for (unsigned c = 0; c < want[i].count && c < 4; ++c) {
                const float d = std::fabs(have[j].v[c] - want[i].v[c]);
                same = same && d <= 0.01f + 0.002f * std::fabs(want[i].v[c]);
            }
            ok = same;
        }
        if (!ok) return false;
    }
    return true;
}

}  // namespace st::lookrules
