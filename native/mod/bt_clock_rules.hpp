// Round 48 (M14 G115; docs/coop-session.md "The host's clock of day"): bt_clock's pure part (no game, no Windows), tested by
// tests/bt_clock_rules_tests.cpp. The module is bt_clock.cpp (a BT feature module on bt_sync's BTS1 relay, bt_feature.hpp).
//
// Each game's clock of day (GameWorldTimeState = [GameModule+0x58]: +0x20 f32 hours, +0x28 i32 day, +0x2C EnableDayNightCycle,
// +0x2D the script's own hold, +0x30 f32 seconds left of a scripted transition) runs from its own load, so the two skies drift
// apart, and a mission's time set reaches the guest only with the next save she follows. The host sends his clock as WXCLK (BTS1
// type 18) every 5 s with the WX beat, and at once when his clock jumps (his own set, a rest, a mission's set); a sandboxed guest
// (host_save=1; never a guest on her own real save) follows it when she is more than 2 game minutes off, only while her world is
// played (no cutscene, menu, pause or load), with no scripted transition running on either side and both games in the same area.
// A step forward goes through the game's own GameWorldTimeState::SetTimeOfDay (instant: the day counter rolls when it passes
// midnight); a step back writes the hours directly (SetTimeOfDay would read a step back as "forward to tomorrow" and add a day),
// taking one day off when the step back crosses midnight. Her day counter (+0x28) then follows his (SetTimeOfDay's own instant path
// adds a day to a set to an earlier hour, so a host's set or a mission's set moves his day on; a step back here does not), never within
// 6 game minutes of midnight on either clock (a day written there would roll once more). The cycle flag (+0x2C) follows his while she follows, and her own value
// goes back when the following stops (link lost, partner gone, the feature off, EmergencyStop; a load reads her save instead).
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "bt_rules.hpp"

namespace st::btrules::clock {

// ---------------------------------------------------------------- timers and limits
constexpr double kReadMs = 250.0;        // each game reads its clock at 4 Hz
constexpr double kSendMs = 5000.0;       // the host's WXCLK every 5 s ...
constexpr double kJumpSendGapMs = 1000.0;  // ... and at once on a jump, at most one a second
constexpr double kStaleMs = 12000.0;     // the guest follows a sample under 12 s old only
constexpr double kApplyGapMs = 3000.0;   // the guest's steps: at most one per 3 s
constexpr double kCheckMs = 1500.0;      // the guest's check line 1.5 s after a step
constexpr float kDriftH = 2.0f / 60.0f;  // the guest steps when more than 2 game minutes off
constexpr float kJumpH = 2.0f / 60.0f;   // a clock that moved more than 2 game minutes off its own rate jumped
constexpr float kProofH = 0.05f;         // the exit criterion: within 0.05 h ...
constexpr double kProofMs = 5000.0;      // ... within 5 s of the host's change
constexpr float kRateMax = 0.05f;        // h per real second: anything faster is not the clock's own run (180 game h per real h)
constexpr float kDayEdgeH = 0.1f;        // the day counters are compared only 6 game minutes or more from midnight on both clocks

// ---------------------------------------------------------------- clock arithmetic (hours in [0, 24))
inline float Wrap24(float h) {
    if (!std::isfinite(h)) return 0.0f;
    float r = std::fmod(h, 24.0f);
    if (r < 0.0f) r += 24.0f;
    return r >= 24.0f ? 0.0f : r;
}
// to - from on the 24 h circle, in [-12, 12): positive = `to` is ahead.
inline float SignedDiff(float to, float from) {
    float d = Wrap24(to) - Wrap24(from);
    if (d >= 12.0f) d -= 24.0f;
    if (d < -12.0f) d += 24.0f;
    return d;
}
// A clock's hours `age_ms` after it read `hours` at `rate` h/s (0 when it does not run); the age is clamped to 0..kStaleMs.
inline float Extrapolate(float hours, float rate, double age_ms) {
    if (!std::isfinite(rate) || rate <= 0.0f) return Wrap24(hours);
    const double a = age_ms < 0 ? 0.0 : age_ms > kStaleMs ? kStaleMs : age_ms;
    return Wrap24(hours + rate * static_cast<float>(a / 1000.0));
}
// "15:30" from hours.
inline void ClockText(float hours, char* out, std::size_t cap) {
    if (!out || !cap) return;
    const int m = static_cast<int>(Wrap24(hours) * 60.0f + 0.5f) % (24 * 60);
    std::snprintf(out, cap, "%02d:%02d", m / 60, m % 60);
}

// ---------------------------------------------------------------- one game's clock as read
struct Clock {
    bool ok = false;
    float hours = 0;
    std::int32_t day = 0;
    bool cycle = false;       // +0x2C EnableDayNightCycle
    bool held = false;        // +0x2D the script's own hold
    bool transition = false;  // +0x30 != 0: a scripted transition runs
};
// The clock runs by itself: the cycle on, no script hold, no transition (a transition moves it at its own rate).
inline bool Runs(const Clock& c) { return c.ok && c.cycle && !c.held && !c.transition; }

// The sender's rate and jumps: fed at kReadMs with each read. A step that differs from the clock's own run (rate * dt) by more
// than kJumpH is a jump (counted, the rate untouched); a smooth step while the clock runs and the world is played updates the rate
// (a running mean, 0.2 weight). A clock that does not run: any step over kJumpH is a jump.
struct RateTrack {
    bool have = false;
    float last = 0, rate = 0;
    double last_ms = 0;
    unsigned samples = 0, jumps = 0;
    double jump_ms = -1e18;  // the newest jump (the sender's clock)
    float jump_from = 0, jump_to = 0;
    // True when this read is a jump.
    bool Feed(const Clock& c, bool played, double now_ms) {
        if (!c.ok) return false;
        bool jump = false;
        if (have) {
            const double dt = (now_ms - last_ms) / 1000.0;
            const float d = SignedDiff(c.hours, last);
            const float expect = Runs(c) && played && rate > 0.0f && dt > 0 ? rate * static_cast<float>(dt) : 0.0f;
            if (std::fabs(d - expect) > kJumpH && !c.transition) {
                jump = true;
                ++jumps;
                jump_ms = now_ms, jump_from = last, jump_to = c.hours;
            } else if (Runs(c) && played && dt >= 0.2 && dt <= 5.0 && d >= 0.0f) {
                const float inst = d / static_cast<float>(dt);
                if (inst <= kRateMax) {
                    rate = samples ? rate * 0.8f + inst * 0.2f : inst;
                    ++samples;
                }
            }
        }
        have = true, last = c.hours, last_ms = now_ms;
        return jump;
    }
};

// ---------------------------------------------------------------- 18 WXCLK
// Body 28 B: f32 hours | i32 day | u8 flags (kClk*) | u8 state (kWxPlaying..) | u16 area (0xFFFF unknown) | f32 rate (h per real s,
// 0 = not running or not measured yet) | u32 jumps (the host's jump counter) | u32 ms since his newest jump (0xFFFFFFFF none) |
// u32 sender ms.
enum ClkFlag : std::uint8_t { kClkCycle = 1, kClkHeld = 2, kClkTransition = 4, kClkPlayed = 8, kClkTest = 0x10, kClkKnown = 0x1F };
constexpr std::uint32_t kNoJump = 0xFFFFFFFFu;
struct BtsClock {
    float hours = 0;
    std::int32_t day = 0;
    std::uint8_t flags = 0, state = 0;
    std::uint16_t area = 0xFFFF;
    float rate = 0;
    std::uint32_t jumps = 0, jump_age_ms = kNoJump, sender_ms = 0;
};
inline bool ClockValid(const BtsClock& m) {
    return std::isfinite(m.hours) && m.hours >= 0.0f && m.hours < 24.0f && std::isfinite(m.rate) && m.rate >= 0.0f && m.rate <= kRateMax &&
           (m.flags & ~static_cast<unsigned>(kClkKnown)) == 0 && m.state <= kWxLoading && m.day >= 0;
}
inline std::size_t EncodeClock(std::uint32_t seq, const BtsClock& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kBtsClockSize || !ClockValid(m)) return 0;
    std::size_t at = detail::Head(out, kBtsClock, 0, seq);
    detail::PF(out, at, m.hours);
    detail::P32(out, at, static_cast<std::uint32_t>(m.day));
    detail::P8(out, at, m.flags);
    detail::P8(out, at, m.state);
    detail::P16(out, at, m.area);
    detail::PF(out, at, m.rate);
    detail::P32(out, at, m.jumps);
    detail::P32(out, at, m.jump_age_ms);
    detail::P32(out, at, m.sender_ms);
    return at;
}
inline bool DecodeClock(const std::uint8_t* d, std::size_t size, BtsClock& m) {
    BtsHeader h;
    if (!DecodeBtsHeader(d, size, h) || h.type != kBtsClock) return false;
    std::size_t at = kBtsHeader;
    bool ok = detail::GF(d, at, m.hours);
    m.day = static_cast<std::int32_t>(detail::G32(d, at));
    m.flags = detail::G8(d, at);
    m.state = detail::G8(d, at);
    m.area = detail::G16(d, at);
    ok &= detail::GF(d, at, m.rate);
    m.jumps = detail::G32(d, at);
    m.jump_age_ms = detail::G32(d, at);
    m.sender_ms = detail::G32(d, at);
    return ok && at == kBtsClockSize && ClockValid(m);
}
// The host's clock now as the guest sees it: his sample moved on by his rate for the sample's age, when his clock ran and his
// world was played when he sent it (a paused, loading or held clock stays where it was).
inline float HostNow(const BtsClock& m, double age_ms) {
    const bool runs = (m.flags & kClkCycle) && !(m.flags & kClkHeld) && !(m.flags & kClkTransition) && (m.flags & kClkPlayed) && m.state == kWxPlaying;
    return Extrapolate(m.hours, runs ? m.rate : 0.0f, age_ms);
}

// ---------------------------------------------------------------- the guest's step
enum class Act : std::uint8_t { none, forward, back, day };
struct StepIn {
    bool on = false;            // time_sync=1 on a guest (role 2) with a sandboxed save (never a guest on her own real save)
    bool emergency = false;
    bool link = false;          // the link is up and the partner's BTS1 hello came
    bool have = false;          // a host sample arrived on this link session
    double age_ms = 0;          // since it arrived
    BtsClock host;              // the sample
    bool loading = false;       // a load here (or no live player)
    bool played = false;        // her world is played: no cutscene, menu, pause
    Clock here;                 // her clock now
    int area_here = -1;         // her area (-1 unknown)
    double since_step_ms = 1e18;  // since her last step
};
struct Step {
    Act act = Act::none;
    const char* why = nullptr;  // why none (nullptr: in step)
    bool stop = false;          // a stop (the following ends: her own cycle flag goes back), not a hold
    bool follow = false;        // every gate passed: she follows the host's clock now (in step, stepped or a step too soon)
    float target = 0;           // the host's hours now (extrapolated)
    float drift = 0;            // target - hers, [-12, 12)
    int day_delta = 0;          // a step back across midnight: -1 (written with the hours)
    int day_target = -1;        // the host's day now (his sample's, plus one when his clock passed midnight since): Act::day writes it
};
// The host's day now: his sample's day, plus one when the extrapolated clock wrapped past midnight.
inline int DayTarget(const BtsClock& m, float host_now) {
    if (m.day < 0) return -1;
    return static_cast<int>(m.day) + (Wrap24(host_now) < Wrap24(m.hours) ? 1 : 0);
}
// Both clocks far enough from midnight to compare the day counters.
inline bool DayComparable(float a, float b) {
    auto ok = [](float h) {
        const float w = Wrap24(h);
        return w >= kDayEdgeH && w <= 24.0f - kDayEdgeH;
    };
    return ok(a) && ok(b);
}
inline Step Decide(const StepIn& in) {
    Step s;
    auto none = [&](const char* w, bool stop) {
        s.act = Act::none, s.why = w, s.stop = stop;
        return s;
    };
    if (!in.on) return none("off (time_sync=0, not a sandboxed guest)", true);
    if (in.emergency) return none("EmergencyStop", true);
    if (!in.link) return none("no link or no partner hello", true);
    if (!in.have) return none("no host clock yet", true);
    if (!(in.age_ms <= kStaleMs)) return none("the host's clock is stale (no WXCLK for 12 s)", true);
    if (in.loading) return none("loading here", false);
    if (in.host.state == kWxLoading) return none("the host is loading", false);
    if (!in.here.ok) return none("her clock is unreadable", false);
    if (!in.played) return none("her world is not played (a cutscene, menu or pause)", false);
    if (in.here.transition) return none("a scripted time transition runs here", false);
    if (in.host.flags & kClkTransition) return none("a scripted time transition runs on the host", false);
    if (in.area_here < 0 || in.host.area == 0xFFFF) return none("an area is unknown", false);
    if (in.area_here != static_cast<int>(in.host.area)) return none("another area", false);
    s.follow = true;
    s.target = HostNow(in.host, in.age_ms);
    s.drift = SignedDiff(s.target, in.here.hours);
    s.day_target = DayTarget(in.host, s.target);
    if (!(std::fabs(s.drift) > kDriftH)) {
        // in step: the day counter alone, away from midnight
        if (s.day_target < 0 || in.here.day == s.day_target || !DayComparable(in.here.hours, s.target)) return none(nullptr, false);
        if (in.since_step_ms < kApplyGapMs) return none("a step under 3 s ago", false);
        s.act = Act::day;
        return s;
    }
    if (in.since_step_ms < kApplyGapMs) return none("a step under 3 s ago", false);
    if (s.drift > 0.0f) {
        s.act = Act::forward;
    } else {
        s.act = Act::back;
        s.day_delta = Wrap24(s.target) > Wrap24(in.here.hours) ? -1 : 0;  // 00:01 back to 23:59: yesterday
    }
    return s;
}

// ---------------------------------------------------------------- the cycle flag (+0x2C) while she follows
// follow: she follows now (Decide's follow: every gate passed); stop: the following ended (Decide's stop). Hold (neither):
// nothing (a cutscene's own cycle set stays hers). `mirrored`: our write is in (her own value `own` kept).
enum class CycleAct : std::uint8_t { none, mirror, restore, forget };
inline CycleAct CycleDecide(bool follow, bool stop, bool host_cycle, bool her_cycle, bool mirrored, bool own) {
    if (follow) return her_cycle != host_cycle ? CycleAct::mirror : CycleAct::none;
    if (stop && mirrored) return her_cycle != own ? CycleAct::restore : CycleAct::forget;
    return CycleAct::none;
}

// ---------------------------------------------------------------- the check after a step (the proof line)
// within: |drift| <= kProofH; in time: the host's newest jump was at most kProofMs before the check (or no jump: a plain drift).
inline bool CheckWithin(float drift) { return std::fabs(drift) <= kProofH; }
inline bool CheckInTime(std::uint32_t jump_age_ms_then, double since_rx_ms) {
    if (jump_age_ms_then == kNoJump) return true;
    return static_cast<double>(jump_age_ms_then) + since_rx_ms <= kProofMs;
}

}  // namespace st::btrules::clock
