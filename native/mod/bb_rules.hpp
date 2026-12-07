// Round 42 (M8 G64, docs/coop-session.md "The partner's BB"): the BB state, the pure part. No game memory, no Windows:
// unit-tested in tests/bb_rules_tests.cpp. The game side is bb_state.cpp.
//
// Each game reads its own BB (read only, byte-checked: DSPlayerParamComponent = [Sam + 0x54C0]: the stress +0x4334 against its
// maximum +0xFB0, the game's danger flag +0x433C, at max +0x7F71 0x10, rising this frame +0x45DD 0x20; the pod (inventory
// [Sam + 0x54C8] +0x4D48, an entity with a DSBBPodComponent) and its "black" bit (inventory +0x4C81 0x08, the game's
// SetBBPodBlackRequested)) and sends one small state frame of its own, BBS1 (channel 6, 32 B), only to a game whose SCN1 HELLO
// says kCapBb (an older build never gets it; one that got it would drop the unknown tag). The partner's game shows it ONLY as
// the partner body's pod look (the pod prop's light colour and intensity): no panel, no icon, no text on screen (the user's
// native-UI rule). Nothing is written to either game's BB.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace st::bbrules {

// ---------------------------------------------------------------- session.ini bb_state
// 1 (default): this game sends its BB state and shows the partner's on the partner body's pod; 0: off (no kCapBb in HELLO).
inline const char* Gate(int role, int key) noexcept {
    if (key == 0) return "bb_state=0";
    if (role != 1 && role != 2) return "not a co-op session";
    return nullptr;
}
// The debug action's stress set (the game's own SetBBStressByRate): a test tool, only on a sandboxed guest (her saves are
// redirected: the host's real save, and any real save, never sees it) with dev tools or in a hidden run.
inline const char* DevSetGate(int role, bool dev, bool sandboxed) noexcept {
    if (!dev) return "dev tools are off (dev_tools=1 or a hidden run)";
    if (role != 2) return "only on a host_save=1 guest (never the host's real save)";
    if (!sandboxed) return "her saves are not redirected (never on a real save)";
    return nullptr;
}

// ---------------------------------------------------------------- the state
inline constexpr std::uint8_t kPctUnknown = 0xFF;
inline constexpr std::uint8_t kFValid = 1;      // the stress read (the component checked out)
inline constexpr std::uint8_t kFAtMax = 2;      // +0x7F71 0x10: the stress at its maximum
inline constexpr std::uint8_t kFDanger = 4;     // +0x433C: the game's own danger flag (ratio at or above its threshold)
inline constexpr std::uint8_t kFRising = 8;     // +0x45DD 0x20: the stress rose this frame (never a reason to send)
inline constexpr std::uint8_t kFPod = 0x10;     // a pod on Sam (inventory +0x4D48 with a DSBBPodComponent)
inline constexpr std::uint8_t kFPodBlack = 0x20;  // inventory +0x4C81 0x08: the game blacked the pod out
inline constexpr std::uint8_t kFWorking = 0x40;   // the BB works: a pod, not blacked out
inline constexpr std::uint8_t kFlagsKnown = 0x7F;

enum class Tier : std::uint8_t { calm = 0, uneasy = 1, stressed = 2, out = 3 };
inline const char* TierName(Tier t) noexcept {
    switch (t) {
        case Tier::calm: return "calm";
        case Tier::uneasy: return "uneasy";
        case Tier::stressed: return "stressed";
        case Tier::out: return "not working";
    }
    return "?";
}
// Hysteresis (percent of the maximum): uneasy from 35, back to calm below 30; stressed from 70 (or the game's danger flag or
// at max), back to uneasy below 65 (and the flags clear).
inline constexpr int kUneasyOn = 35, kUneasyOff = 30, kStressedOn = 70, kStressedOff = 65;

// What the game side read (bb_state.cpp), one tick.
struct Raw {
    bool ok = false;            // the param component checked out and the stress read
    float stress = 0, max = 0;  // +0x4334, +0xFB0
    bool danger = false, at_max = false, rising = false;
    bool pod = false, pod_black = false;
};
struct State {
    std::uint8_t pct = kPctUnknown;  // 0..100, kPctUnknown when not read
    std::uint8_t flags = 0;
    Tier tier = Tier::calm;
    bool operator==(const State& o) const noexcept { return pct == o.pct && flags == o.flags && tier == o.tier; }
};
inline std::uint8_t PctOf(float stress, float max) noexcept {
    if (!std::isfinite(stress) || !std::isfinite(max) || max <= 0) return kPctUnknown;
    double r = static_cast<double>(stress) / max;
    if (r < 0) r = 0;
    if (r > 1) r = 1;
    return static_cast<std::uint8_t>(std::lround(r * 100.0));
}
inline Tier TierOf(std::uint8_t pct, std::uint8_t flags, Tier prev) noexcept {
    if ((flags & kFValid) == 0 || pct == kPctUnknown) return (flags & kFPod) && !(flags & kFWorking) ? Tier::out : Tier::calm;
    if (!(flags & kFWorking)) return Tier::out;
    if ((flags & (kFDanger | kFAtMax)) || pct >= kStressedOn) return Tier::stressed;
    if (prev == Tier::stressed && pct >= kStressedOff) return Tier::stressed;
    if (pct >= kUneasyOn) return Tier::uneasy;
    if ((prev == Tier::uneasy || prev == Tier::stressed) && pct >= kUneasyOff) return Tier::uneasy;
    return Tier::calm;
}
inline State StateOf(const Raw& r, Tier prev) noexcept {
    State s;
    if (r.pod) s.flags |= kFPod;
    if (r.pod && r.pod_black) s.flags |= kFPodBlack;
    if (r.pod && !r.pod_black) s.flags |= kFWorking;
    if (r.ok) {
        s.pct = PctOf(r.stress, r.max);
        if (s.pct != kPctUnknown) {
            s.flags |= kFValid;
            if (r.danger) s.flags |= kFDanger;
            if (r.at_max) s.flags |= kFAtMax;
            if (r.rising) s.flags |= kFRising;
        }
    }
    s.tier = TierOf(s.pct, s.flags, prev);
    return s;
}

// ---------------------------------------------------------------- the pod's light
// The two shader variables the game's own lights use (the vehicles' lights, Sam's visual update 0x14272A070): the emissive
// colour 0x0978E0A1 (3 floats) and the light intensity 0x2B11751D (1 float). The sender adds its real pod's own values when its
// pod carries them (read only); else the receiver takes the tier's default.
inline constexpr std::uint32_t kHashColour = 0x0978E0A1u, kHashIntensity = 0x2B11751Du;
struct Light {
    bool on = false;
    float rgb[3] = {};
    float intensity = 0;
};
inline bool LightOk(const Light& l) noexcept {
    if (!l.on) return true;
    for (float v : l.rgb)
        if (!std::isfinite(v) || v < 0 || v > 64) return false;
    return std::isfinite(l.intensity) && l.intensity >= 0 && l.intensity <= 64;
}
// The look the partner's pod gets: the sender's own light when it sent one, else the tier's (calm amber, uneasy orange,
// stressed red and brighter, not working dark). No pod on the partner: none.
inline Light PodLook(const State& s, const Light& sent) noexcept {
    Light l;
    if (!(s.flags & kFPod)) return l;
    if (sent.on && LightOk(sent)) return sent;
    l.on = true;
    switch (s.tier) {
        case Tier::calm: l.rgb[0] = 1.0f, l.rgb[1] = 0.55f, l.rgb[2] = 0.15f, l.intensity = 1.0f; break;
        case Tier::uneasy: l.rgb[0] = 1.0f, l.rgb[1] = 0.30f, l.rgb[2] = 0.05f, l.intensity = 1.5f; break;
        case Tier::stressed: l.rgb[0] = 1.0f, l.rgb[1] = 0.04f, l.rgb[2] = 0.02f, l.intensity = 2.5f; break;
        case Tier::out: l.intensity = 0.0f; break;
    }
    return l;
}
inline bool SameLight(const Light& a, const Light& b, float eps = 0.01f) noexcept {
    if (a.on != b.on) return false;
    if (!a.on) return true;
    for (int i = 0; i < 3; ++i)
        if (std::fabs(a.rgb[i] - b.rgb[i]) > eps) return false;
    return std::fabs(a.intensity - b.intensity) <= eps;
}

// ---------------------------------------------------------------- BBS1 (channel 6; only to a game whose SCN1 HELLO says kCapBb)
// 0 "BBS1", 4 u8 version 1, 5 u8 flags, 6 u8 pct (0..100, 0xFF unknown), 7 u8 tier (0..3), 8 u32 seq, 12 u8 light (0 / 1),
// 13 u8 0, 14 u16 0, 16 f32 rgb[3], 28 f32 intensity (all 0 without a light)
inline constexpr std::size_t kSize = 32;
inline constexpr std::uint8_t kVersion = 1;
struct Msg {
    std::uint32_t seq = 0;
    State s;
    Light light;
};
inline std::size_t Encode(const Msg& m, std::uint8_t* b, std::size_t cap) noexcept {
    if (!b || cap < kSize || !LightOk(m.light) || static_cast<std::uint8_t>(m.s.tier) > 3 ||
        (m.s.pct > 100 && m.s.pct != kPctUnknown) || (m.s.flags & ~kFlagsKnown))
        return 0;
    std::memset(b, 0, kSize);
    std::memcpy(b, "BBS1", 4);
    b[4] = kVersion, b[5] = m.s.flags, b[6] = m.s.pct, b[7] = static_cast<std::uint8_t>(m.s.tier);
    std::memcpy(b + 8, &m.seq, 4);
    if (m.light.on) {
        b[12] = 1;
        std::memcpy(b + 16, m.light.rgb, 12);
        std::memcpy(b + 28, &m.light.intensity, 4);
    }
    return kSize;
}
inline bool Decode(const std::uint8_t* b, std::size_t n, Msg& m) noexcept {
    if (!b || n != kSize || std::memcmp(b, "BBS1", 4) != 0 || b[4] != kVersion) return false;
    if ((b[5] & ~kFlagsKnown) || (b[6] > 100 && b[6] != kPctUnknown) || b[7] > 3 || b[12] > 1 || b[13] || b[14] || b[15]) return false;
    Msg d;
    d.s.flags = b[5], d.s.pct = b[6], d.s.tier = static_cast<Tier>(b[7]);
    std::memcpy(&d.seq, b + 8, 4);
    d.light.on = b[12] == 1;
    std::memcpy(d.light.rgb, b + 16, 12);
    std::memcpy(&d.light.intensity, b + 28, 4);
    if (!d.light.on) {
        for (int i = 16; i < 32; ++i)
            if (b[i]) return false;
    }
    if (!LightOk(d.light)) return false;
    m = d;
    return true;
}
// A newer seq than `last` (wraps; the first one always counts).
inline bool Newer(std::uint32_t seq, std::uint32_t last, bool have_last) noexcept {
    return !have_last || static_cast<std::int32_t>(seq - last) > 0;
}

// ---------------------------------------------------------------- when to send
// A change of tier or flags (the per-frame "rising" bit aside) at once, at most twice a second; the percentage when it moved
// 5 points, at most once a second; else once every 5 s (a new partner, a lost frame).
inline constexpr double kStepMs = 250, kMinGapMs = 500, kPctGapMs = 1000, kKeepMs = 5000;
inline constexpr int kPctStep = 5;
struct Sender {
    bool have = false;
    State last;
    Light last_light;
    double last_ms = 0;
};
inline bool ShouldSend(const Sender& sd, const State& s, const Light& l, double now) noexcept {
    if (!sd.have) return true;
    const double gap = now - sd.last_ms;
    if (gap >= kKeepMs) return true;
    const std::uint8_t mask = static_cast<std::uint8_t>(~kFRising);
    if ((s.tier != sd.last.tier || (s.flags & mask) != (sd.last.flags & mask) || !SameLight(l, sd.last_light, 0.05f)) &&
        gap >= kMinGapMs)
        return true;
    if (gap >= kPctGapMs) {
        const bool ku = s.pct == kPctUnknown, lu = sd.last.pct == kPctUnknown;
        if (ku != lu) return true;
        if (!ku && std::abs(static_cast<int>(s.pct) - static_cast<int>(sd.last.pct)) >= kPctStep) return true;
    }
    return false;
}
inline void Sent(Sender& sd, const State& s, const Light& l, double now) noexcept {
    sd.have = true, sd.last = s, sd.last_light = l, sd.last_ms = now;
}
// The partner's state goes stale 15 s after its last frame (the pod look back to the stand-in's own).
inline constexpr double kStaleMs = 15000;

// ---------------------------------------------------------------- text
inline void Describe(const State& s, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    char pct[16];
    if (s.pct == kPctUnknown) std::snprintf(pct, sizeof(pct), "?");
    else std::snprintf(pct, sizeof(pct), "%u %%", static_cast<unsigned>(s.pct));
    std::snprintf(out, cap, "stress %s (%s)%s%s%s, %s", pct, TierName(s.tier), (s.flags & kFDanger) ? ", danger" : "",
                  (s.flags & kFAtMax) ? ", at max" : "", (s.flags & kFRising) ? ", rising" : "",
                  !(s.flags & kFPod) ? "no pod" : (s.flags & kFWorking) ? "pod working" : "pod blacked out");
}

// ---------------------------------------------------------------- the watch (debug action bb_state 2) and the Stage-5 gate
struct Watch {
    unsigned n = 0, danger_n = 0, rising_n = 0;
    float first = 0, min = 0, max = 0, last = 0;  // percent
    void Add(std::uint8_t pct, std::uint8_t flags) noexcept {
        if (pct == kPctUnknown) return;
        const float p = pct;
        if (!n) first = min = max = p;
        if (p < min) min = p;
        if (p > max) max = p;
        last = p;
        ++n;
        if (flags & (kFDanger | kFAtMax)) ++danger_n;
        if (flags & kFRising) ++rising_n;
    }
    float Rise() const noexcept { return n ? max - first : 0; }
};
// kAgitOnHost (bt_mirror_rules.hpp): the host watches his own BB for the same time in two legs, the control (the guest far,
// nothing mirrored) and the mirror (his realized copy of the guest's gazer mirrored with the agitation pair). It stresses
// the host when the mirror leg's rise is 3 points above the control's, when only the mirror leg reached danger, or when the
// game counted rising samples in the mirror leg 3 more times than in the control. Each leg needs 5 samples.
enum class Verdict : std::uint8_t { no_mirror, too_short, stresses, no_effect };
inline const char* VerdictName(Verdict v) noexcept {
    switch (v) {
        case Verdict::no_mirror: return "no mirror on the host in the mirror leg (no verdict)";
        case Verdict::too_short: return "a leg has fewer than 5 samples (no verdict)";
        case Verdict::stresses: return "the mirror stresses the host's BB: kAgitOnHost=false";
        case Verdict::no_effect: return "no effect on the host's BB: kAgitOnHost may stay true";
    }
    return "?";
}
inline constexpr float kGateRise = 3.0f;
inline constexpr unsigned kGateSamples = 5, kGateRisingSlack = 3;
inline Verdict GateVerdict(bool mirror_on, const Watch& control, const Watch& mirror) noexcept {
    if (!mirror_on) return Verdict::no_mirror;
    if (control.n < kGateSamples || mirror.n < kGateSamples) return Verdict::too_short;
    if (mirror.Rise() - control.Rise() >= kGateRise) return Verdict::stresses;
    if (mirror.danger_n > 0 && control.danger_n == 0) return Verdict::stresses;
    if (mirror.rising_n >= control.rising_n + kGateRisingSlack) return Verdict::stresses;
    return Verdict::no_effect;
}

}  // namespace st::bbrules
