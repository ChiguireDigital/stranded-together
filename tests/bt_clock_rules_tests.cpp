// The host's clock of day, the pure part (native/mod/bt_clock_rules.hpp; round 48 M14 G115). No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bt_clock_rules.hpp"

using namespace st::btrules;
using namespace st::btrules::clock;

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

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

void TestArithmetic() {
    CHECK(Near(Wrap24(25.5f), 1.5f) && Near(Wrap24(-0.5f), 23.5f) && Near(Wrap24(0.0f), 0.0f) && Near(Wrap24(24.0f), 0.0f));
    CHECK(Wrap24(NAN) == 0.0f);
    CHECK(Near(SignedDiff(15.5f, 9.25f), 6.25f));
    CHECK(Near(SignedDiff(9.25f, 15.5f), -6.25f));
    CHECK(Near(SignedDiff(0.1f, 23.9f), 0.2f));    // across midnight forward
    CHECK(Near(SignedDiff(23.9f, 0.1f), -0.2f));   // across midnight back
    CHECK(Near(SignedDiff(3.25f, 15.5f), 11.75f)); // over 12 h back reads as forward
    CHECK(Near(SignedDiff(12.0f, 0.0f), -12.0f));  // exactly opposite: [-12, 12)
    CHECK(Near(Extrapolate(10.0f, 0.01f, 5000.0), 10.05f));
    CHECK(Near(Extrapolate(23.99f, 0.01f, 5000.0), 0.04f));
    CHECK(Near(Extrapolate(10.0f, 0.0f, 5000.0), 10.0f));
    CHECK(Near(Extrapolate(10.0f, 0.01f, 60000.0), 10.0f + 0.01f * 12.0f));  // the age clamps to 12 s
    CHECK(Near(Extrapolate(10.0f, 0.01f, -500.0), 10.0f));
    char t[8];
    ClockText(15.5f, t, sizeof(t));
    CHECK(std::strcmp(t, "15:30") == 0);
    ClockText(23.999f, t, sizeof(t));
    CHECK(std::strcmp(t, "00:00") == 0);
}

Clock Run(float h) {
    Clock c;
    c.ok = true, c.hours = h, c.cycle = true;
    return c;
}

void TestRateTrack() {
    RateTrack r;
    CHECK(!r.Feed(Run(10.0f), true, 0));  // the first read is never a jump
    CHECK(!r.Feed(Run(10.001f), true, 250));
    CHECK(r.samples == 1 && Near(r.rate, 0.004f, 1e-5f));
    for (int i = 2; i <= 20; ++i) CHECK(!r.Feed(Run(10.0f + 0.001f * i), true, 250.0 * i));
    CHECK(Near(r.rate, 0.004f, 1e-4f) && r.jumps == 0);
    // his own set: 10.02 -> 15.5 is a jump; the rate stays
    const float before = r.rate;
    CHECK(r.Feed(Run(15.5f), true, 5250));
    CHECK(r.jumps == 1 && Near(r.jump_from, 10.02f, 1e-3f) && Near(r.jump_to, 15.5f) && r.jump_ms == 5250 && r.rate == before);
    // a step back of 30 game minutes is a jump too
    CHECK(r.Feed(Run(15.0f), true, 5500));
    CHECK(r.jumps == 2);
    // a held clock (cycle off): any step over 2 game minutes is a jump; a tiny one is not
    RateTrack h;
    Clock c = Run(8.0f);
    c.cycle = false;
    h.Feed(c, true, 0);
    c.hours = 8.01f;
    CHECK(!h.Feed(c, true, 250));
    c.hours = 9.0f;
    CHECK(h.Feed(c, true, 500));
    // a scripted transition moves fast without being a jump (the transition flag)
    RateTrack tr;
    Clock d = Run(6.0f);
    tr.Feed(d, true, 0);
    d.transition = true, d.hours = 7.0f;
    CHECK(!tr.Feed(d, true, 250) && tr.jumps == 0);
    // not played (a menu): no rate sample, and the clock's own run is not expected
    RateTrack p;
    p.Feed(Run(12.0f), false, 0);
    CHECK(!p.Feed(Run(12.001f), false, 250) && p.samples == 0);
    // an unreadable clock changes nothing
    Clock bad;
    CHECK(!p.Feed(bad, true, 500) && p.last_ms == 250);
    // a rate faster than kRateMax is not taken
    RateTrack f;
    f.Feed(Run(1.0f), true, 0);
    CHECK(!f.Feed(Run(1.02f), true, 300) && f.samples == 0);  // 0.067 h/s
}

void TestCodec() {
    BtsClock m;
    m.hours = 15.5f, m.day = 12, m.flags = kClkCycle | kClkPlayed, m.state = kWxPlaying, m.area = 200, m.rate = 0.004f, m.jumps = 2,
    m.jump_age_ms = 800, m.sender_ms = 123456;
    std::uint8_t b[64];
    const std::size_t n = EncodeClock(7, m, b, sizeof(b));
    CHECK(n == kBtsClockSize && n == 40);
    BtsHeader h;
    CHECK(DecodeBtsHeader(b, n, h) && h.type == kBtsClock && h.n == 0 && h.seq == 7);
    BtsClock o;
    CHECK(DecodeClock(b, n, o));
    CHECK(o.hours == m.hours && o.day == 12 && o.flags == m.flags && o.state == kWxPlaying && o.area == 200 && o.rate == m.rate && o.jumps == 2 &&
          o.jump_age_ms == 800 && o.sender_ms == 123456);
    CHECK(!DecodeClock(b, n - 1, o));  // the exact size
    std::uint8_t c[64];
    std::memcpy(c, b, n);
    c[4] = kBtsHgz;  // another type
    CHECK(!DecodeClock(c, n, o));
    std::memcpy(c, b, n);
    c[12 + 8] = 0x40;  // an unknown flag
    CHECK(!DecodeClock(c, n, o));
    // invalid samples are never encoded
    BtsClock x = m;
    x.hours = 24.0f;
    CHECK(EncodeClock(1, x, b, sizeof(b)) == 0);
    x = m, x.hours = -0.1f;
    CHECK(EncodeClock(1, x, b, sizeof(b)) == 0);
    x = m, x.rate = 0.5f;
    CHECK(EncodeClock(1, x, b, sizeof(b)) == 0);
    x = m, x.state = 3;
    CHECK(EncodeClock(1, x, b, sizeof(b)) == 0);
    x = m, x.day = -1;
    CHECK(EncodeClock(1, x, b, sizeof(b)) == 0);
    CHECK(EncodeClock(1, m, b, 39) == 0);  // too small a buffer
    static_assert(kBtsClock == 18 && kBtsClock == kBtsHgz + 1, "WXCLK is BTS1 type 18");
    // the host's clock now as she sees it
    CHECK(Near(HostNow(m, 5000.0), 15.52f));
    BtsClock p = m;
    p.state = kWxPaused;
    CHECK(Near(HostNow(p, 5000.0), 15.5f));  // a paused host: where it was
    p = m, p.flags = kClkPlayed;              // cycle off
    CHECK(Near(HostNow(p, 5000.0), 15.5f));
    p = m, p.flags = kClkCycle | kClkPlayed | kClkHeld;
    CHECK(Near(HostNow(p, 5000.0), 15.5f));
    p = m, p.flags = kClkCycle;  // not played (his menu)
    CHECK(Near(HostNow(p, 5000.0), 15.5f));
}

StepIn Ready(float hers, float his) {
    StepIn in;
    in.on = true, in.link = true, in.have = true, in.age_ms = 0, in.played = true;
    in.host.hours = his, in.host.flags = kClkCycle | kClkPlayed, in.host.state = kWxPlaying, in.host.area = 200;
    in.here = Run(hers);
    in.area_here = 200;
    return in;
}

void TestDecide() {
    // the host's set to 15:30 with her at 09:15: forward
    Step s = Decide(Ready(9.25f, 15.5f));
    CHECK(s.act == Act::forward && s.follow && !s.stop && Near(s.drift, 6.25f) && Near(s.target, 15.5f) && s.day_delta == 0);
    // in step (under 2 game minutes): nothing
    s = Decide(Ready(15.5f, 15.52f));
    CHECK(s.act == Act::none && s.why == nullptr && s.follow);
    s = Decide(Ready(15.5f, 15.5f + kDriftH * 0.99f));
    CHECK(s.act == Act::none && s.why == nullptr);
    // back by 30 minutes: a back step, the same day
    s = Decide(Ready(15.5f, 15.0f));
    CHECK(s.act == Act::back && Near(s.drift, -0.5f) && s.day_delta == 0);
    // back across midnight: 00:06 -> 23:54 is one day less
    s = Decide(Ready(0.1f, 23.9f));
    CHECK(s.act == Act::back && Near(s.drift, -0.2f) && s.day_delta == -1);
    // forward across midnight: SetTimeOfDay rolls the day itself
    s = Decide(Ready(23.9f, 0.1f));
    CHECK(s.act == Act::forward && Near(s.drift, 0.2f) && s.day_delta == 0);
    // the sample's age moves the target on at his rate
    StepIn in = Ready(10.0f, 10.0f);
    in.host.rate = 0.01f, in.age_ms = 5000;
    s = Decide(in);
    CHECK(s.act == Act::forward && Near(s.target, 10.05f));
    // stops: the following ends (her own cycle back)
    in = Ready(9.0f, 15.0f), in.on = false;
    CHECK(Decide(in).stop && Decide(in).act == Act::none && !Decide(in).follow);
    in = Ready(9.0f, 15.0f), in.emergency = true;
    CHECK(Decide(in).stop);
    in = Ready(9.0f, 15.0f), in.link = false;
    CHECK(Decide(in).stop);
    in = Ready(9.0f, 15.0f), in.have = false;
    CHECK(Decide(in).stop);
    in = Ready(9.0f, 15.0f), in.age_ms = kStaleMs + 1;
    CHECK(Decide(in).stop && std::strstr(Decide(in).why, "stale") != nullptr);
    // holds: nothing now, nothing taken back
    auto hold = [](const StepIn& i, const char* part) {
        const Step h = Decide(i);
        return h.act == Act::none && !h.stop && !h.follow && h.why && std::strstr(h.why, part) != nullptr;
    };
    in = Ready(9.0f, 15.0f), in.loading = true;
    CHECK(hold(in, "loading here"));
    in = Ready(9.0f, 15.0f), in.host.state = kWxLoading;
    CHECK(hold(in, "the host is loading"));
    in = Ready(9.0f, 15.0f), in.here.ok = false;
    CHECK(hold(in, "unreadable"));
    in = Ready(9.0f, 15.0f), in.played = false;
    CHECK(hold(in, "not played"));  // a cutscene, menu or pause
    in = Ready(9.0f, 15.0f), in.here.transition = true;
    CHECK(hold(in, "transition runs here"));
    in = Ready(9.0f, 15.0f), in.host.flags |= kClkTransition;
    CHECK(hold(in, "transition runs on the host"));
    in = Ready(9.0f, 15.0f), in.area_here = 100;
    CHECK(hold(in, "another area"));
    in = Ready(9.0f, 15.0f), in.area_here = -1;
    CHECK(hold(in, "unknown"));
    in = Ready(9.0f, 15.0f), in.host.area = 0xFFFF;
    CHECK(hold(in, "unknown"));
    // a step under 3 s ago: wait (but she follows)
    in = Ready(9.0f, 15.0f), in.since_step_ms = kApplyGapMs - 1;
    s = Decide(in);
    CHECK(s.act == Act::none && s.follow && !s.stop && std::strstr(s.why, "3 s") != nullptr);
    in.since_step_ms = kApplyGapMs;
    CHECK(Decide(in).act == Act::forward);
    // the day counter: in step on the hours but a day apart (his set to an earlier hour added a day there): Act::day
    in = Ready(4.75f, 4.75f), in.host.day = 2, in.here.day = 0;
    s = Decide(in);
    CHECK(s.act == Act::day && s.day_target == 2 && s.follow);
    in.here.day = 2;
    CHECK(Decide(in).act == Act::none && Decide(in).why == nullptr);
    in.here.day = 0, in.since_step_ms = 100;
    CHECK(Decide(in).act == Act::none && std::strstr(Decide(in).why, "3 s") != nullptr);
    // never near midnight on either clock
    in = Ready(23.95f, 23.96f), in.host.day = 3, in.here.day = 2;
    CHECK(Decide(in).act == Act::none);
    in = Ready(0.05f, 0.05f), in.host.day = 3, in.here.day = 2;
    CHECK(Decide(in).act == Act::none);
    in = Ready(0.2f, 0.2f), in.host.day = 3, in.here.day = 2;
    CHECK(Decide(in).act == Act::day && Decide(in).day_target == 3);
    // an unknown host day (a negative one never decodes; DayTarget's guard)
    BtsClock u;
    u.day = -1;
    CHECK(DayTarget(u, 5.0f) == -1);
    // his clock passed midnight since the sample: one day more
    u.day = 4, u.hours = 23.99f;
    CHECK(DayTarget(u, 0.01f) == 5 && DayTarget(u, 23.995f) == 4);
    CHECK(DayComparable(12.0f, 0.1f) && !DayComparable(12.0f, 0.09f) && !DayComparable(23.95f, 12.0f));
    // the hours first: a step, the day after it
    in = Ready(9.0f, 15.0f), in.host.day = 2, in.here.day = 0;
    CHECK(Decide(in).act == Act::forward && Decide(in).day_target == 2);
}

void TestCycle() {
    // following: her flag takes the host's
    CHECK(CycleDecide(true, false, false, true, false, true) == CycleAct::mirror);
    CHECK(CycleDecide(true, false, true, true, false, true) == CycleAct::none);
    CHECK(CycleDecide(true, false, true, false, true, false) == CycleAct::mirror);
    // a hold: nothing (a cutscene's own set stays hers)
    CHECK(CycleDecide(false, false, false, true, true, true) == CycleAct::none);
    // a stop: her own value back, or only forgotten when it is hers already
    CHECK(CycleDecide(false, true, false, false, true, true) == CycleAct::restore);
    CHECK(CycleDecide(false, true, false, true, true, true) == CycleAct::forget);
    CHECK(CycleDecide(false, true, false, false, false, true) == CycleAct::none);  // nothing of ours in
}

void TestCheck() {
    CHECK(CheckWithin(0.0f) && CheckWithin(0.05f) && CheckWithin(-0.049f) && !CheckWithin(0.051f) && !CheckWithin(-1.0f));
    CHECK(CheckInTime(kNoJump, 99999.0));
    CHECK(CheckInTime(800, 1500.0) && CheckInTime(3000, 2000.0) && !CheckInTime(3000, 2001.0));
}
}  // namespace

int main() {
    TestArithmetic();
    TestRateTrack();
    TestCodec();
    TestDecide();
    TestCycle();
    TestCheck();
    std::printf("bt_clock_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
