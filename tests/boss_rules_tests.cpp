// Round 34 (native/mod/boss_rules.hpp): the boss classes, the presence model, the health buff, the watchdog's verdicts and
// fallbacks, and the BST1 status record. No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>

#include "boss_rules.hpp"

using namespace st;
using namespace st::boss;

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

void TestClassOf() {
    CHECK(ClassOf(0x142FBF080) == Class::cliff);
    CHECK(ClassOf(0x142FAE240) == Class::higgs);
    CHECK(ClassOf(0x1429EB3B0) == Class::titan);
    CHECK(ClassOf(0x1429EA190) == Class::quad);
    CHECK(ClassOf(0x142B80A00) == Class::warrior);
    CHECK(ClassOf(0x142A0C2C0) == Class::catcher_base);
    CHECK(ClassOf(0x142AFB290) == Class::none);  // DSMuleDamageComponent: not a boss class
    CHECK(ClassOf(0x142FBF0A0) == Class::none);  // DSCliffGameActor's vt[0] (an actor, not the component)
    CHECK(ClassOf(0x142FBF150) == Class::none);  // DSHiggsGameActor's
    CHECK(ClassOf(0) == Class::none && ClassOf(0x142FBF081) == Class::none);
    // a load slide
    const std::uint64_t slide = 0x7FF600000000ull - 0x140000000ull;
    CHECK(ClassOf(0x142FBF080 + slide, slide) == Class::cliff);
    CHECK(ClassOf(0x142FBF080, slide) == Class::none);
    CHECK(IsBoss(Class::cliff) && IsBoss(Class::higgs) && IsBoss(Class::titan) && IsBoss(Class::quad) && IsBoss(Class::catcher_base));
    CHECK(!IsBoss(Class::warrior) && !IsBoss(Class::none) && !IsBoss(static_cast<Class>(9)));
    CHECK(std::strcmp(ClassName(Class::cliff), "cliff") == 0 && std::strcmp(ClassName(Class::catcher_base), "catcher") == 0);
    CHECK(std::strcmp(ClassName(Class::none), "none") == 0 && std::strcmp(ClassName(static_cast<Class>(7)), "?") == 0);
}

void TestParseClasses() {
    unsigned bad = 99;
    CHECK(ParseClasses("cliff,higgs", &bad) == (Bit(Class::cliff) | Bit(Class::higgs)) && bad == 0);
    CHECK(ParseClasses(" Cliff ; HIGGS ,titan", &bad) == (Bit(Class::cliff) | Bit(Class::higgs) | Bit(Class::titan)) && bad == 0);
    CHECK(ParseClasses("", &bad) == 0 && bad == 0);
    CHECK(ParseClasses(nullptr, &bad) == 0 && bad == 0);
    CHECK(ParseClasses("none", &bad) == 0 && bad == 0);
    CHECK(ParseClasses(",,cliff,,", &bad) == Bit(Class::cliff) && bad == 0);
    CHECK(ParseClasses("catcher,catcher_base,quad,warrior", &bad) == (Bit(Class::catcher_base) | Bit(Class::quad) | Bit(Class::warrior)) && bad == 0);
    CHECK(ParseClasses("cliff,mule,sam", &bad) == Bit(Class::cliff) && bad == 2);
    CHECK(ParseClasses("cliffcliffcliffcliffcliff", &bad) == 0 && bad == 1);  // too long: not a prefix match
    CHECK(ParseClasses("cliff") == Bit(Class::cliff));
    char t[64];
    CHECK(ClassesText(Bit(Class::cliff) | Bit(Class::higgs), t, sizeof(t)) == 11 && std::strcmp(t, "cliff,higgs") == 0);
    CHECK(ClassesText(0, t, sizeof(t)) == 4 && std::strcmp(t, "none") == 0);
    CHECK(ClassesText(ParseClasses("titan,quad,catcher,warrior"), t, sizeof(t)) && std::strcmp(t, "titan,quad,catcher,warrior") == 0);
    char s[4];
    CHECK(ClassesText(Bit(Class::cliff), s, sizeof(s)) == 3 && std::strcmp(s, "cli") == 0);  // cut, terminated
    CHECK(ClassesText(Bit(Class::cliff), nullptr, 8) == 0);
}

void TestSyncedFight() {
    CHECK(SyncedFight(Mode::shared, true, false) && SyncedFight(Mode::shared, true, true));
    CHECK(!SyncedFight(Mode::shared, false, true));  // review fix: a pair by class in two areas is not one fight
    CHECK(SyncedFight(Mode::puppet, true, true) && SyncedFight(Mode::puppet, false, true));
    CHECK(!SyncedFight(Mode::puppet, true, false));  // a puppet not fed: she does not see his boss
    CHECK(!SyncedFight(Mode::local, true, true) && !SyncedFight(Mode::host_only, true, true) && !SyncedFight(Mode::none, true, true));
}

void TestDecide() {
    // (host_has, guest_has, same_identity, guest_count_of_class, class_allowed)
    CHECK(Decide(true, true, true, 1, true) == Mode::shared);
    CHECK(Decide(true, true, true, 2, true) == Mode::local);   // she has two of the class
    CHECK(Decide(true, true, true, 1, false) == Mode::local);  // class not in boss_shared_classes
    CHECK(Decide(true, true, false, 1, true) == Mode::local);  // identity differs
    CHECK(Decide(true, true, true, 0, true) == Mode::local);   // count unknown: never shared
    CHECK(Decide(true, false, false, 0, true) == Mode::host_only);
    CHECK(Decide(true, false, true, 1, true) == Mode::host_only);
    CHECK(Decide(false, true, true, 1, true) == Mode::none);
    CHECK(Decide(false, false, false, 0, false) == Mode::none);
    // the whole table: shared only on the one row
    unsigned shared = 0;
    for (int h = 0; h < 2; ++h)
        for (int g = 0; g < 2; ++g)
            for (int s = 0; s < 2; ++s)
                for (unsigned c = 0; c < 3; ++c)
                    for (int a = 0; a < 2; ++a) {
                        const Mode m = Decide(h != 0, g != 0, s != 0, c, a != 0);
                        shared += m == Mode::shared;
                        CHECK(m == (!h ? Mode::none : !g ? Mode::host_only : (s && c == 1 && a) ? Mode::shared : Mode::local));
                    }
    CHECK(shared == 1);
    CHECK(std::strcmp(ModeName(Mode::host_only), "host_only") == 0 && std::strcmp(ModeName(Mode::shared), "shared") == 0);
    CHECK(std::strcmp(ModeName(Mode::local), "local") == 0 && std::strcmp(ModeName(Mode::none), "none") == 0);
}

// Round 35 puppet phase 2: Mode::puppet (Decide's puppet_ok, the names, Authoritative, Forced, PuppetMask, HostMode), BST1 byte
// 18 (the puppet mask) and the watchdog's B2 in puppet mode.
void TestPuppetMode() {
    // puppet only where she has none and puppet_ok; host_only without it; never where she has the class
    CHECK(Decide(true, false, false, 0, true, true) == Mode::puppet);
    CHECK(Decide(true, false, false, 0, false, true) == Mode::puppet);  // boss_shared_classes plays no part
    CHECK(Decide(true, false, false, 0, true, false) == Mode::host_only);
    CHECK(Decide(true, false, false, 0, true) == Mode::host_only);  // the default: puppet_ok false
    CHECK(Decide(true, true, true, 1, true, true) == Mode::shared);
    CHECK(Decide(true, true, false, 1, true, true) == Mode::local);
    CHECK(Decide(false, false, false, 0, true, true) == Mode::none);
    // names both ways
    CHECK(std::strcmp(ModeName(Mode::puppet), "puppet") == 0);
    for (Mode m : {Mode::none, Mode::shared, Mode::host_only, Mode::local, Mode::puppet}) CHECK(ModeFromName(ModeName(m)) == m);
    CHECK(ModeFromName(nullptr) == Mode::none && ModeFromName("") == Mode::none && ModeFromName("pup") == Mode::none);
    CHECK(ModeFromName("puppets") == Mode::none && ModeFromName("?") == Mode::none && ModeFromName("Puppet") == Mode::none);
    // the host's boss: authoritative on the host only; the watchdog's F2 pins it local
    CHECK(Authoritative(Mode::puppet, true) && !Authoritative(Mode::puppet, false));
    CHECK(Forced(Mode::puppet, true) == Mode::local && Forced(Mode::puppet, false) == Mode::puppet);
    // PuppetMask: config, own capability, the partner's byte 18, fresh
    const std::uint32_t higgs = Bit(Class::higgs), cliff = Bit(Class::cliff);
    CHECK(PuppetMask(higgs, higgs, higgs, true) == higgs);
    CHECK(PuppetMask(higgs, higgs, higgs, false) == 0);   // the partner's BST1 is stale
    CHECK(PuppetMask(0, higgs, higgs, true) == 0);        // not configured here
    CHECK(PuppetMask(higgs, 0, higgs, true) == 0);        // not capable here
    CHECK(PuppetMask(higgs, higgs, 0, true) == 0);        // the partner cannot (an old peer: byte 18 zero, or its BST1 dropped)
    CHECK(PuppetMask(higgs | cliff, higgs, higgs | cliff, true) == higgs);
    CHECK(PuppetMask(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, true) == kBstPuppetMaskKnown);
    // HostMode / GuestMode with the mask: the host's Higgs, her census empty
    {
        const Ref h[] = {{Class::higgs, 0x28000}};
        CHECK(HostMode(h, 1, 0, nullptr, 0, 0, higgs) == Mode::puppet);
        CHECK(HostMode(h, 1, 0, nullptr, 0, 0, cliff) == Mode::host_only);
        CHECK(HostMode(h, 1, 0, nullptr, 0, 0) == Mode::host_only);
        const Ref g[] = {{Class::higgs, 0x28000}};
        CHECK(HostMode(h, 1, 0, g, 1, 0, higgs) == Mode::local);  // her census gained a Higgs: never a puppet
        CHECK(GuestMode(g, 1, 0, h, 1, 0) == Mode::local);
    }
    // BST1 byte 18
    CHECK(PuppetMaskOk(0) && PuppetMaskOk(0x04) && PuppetMaskOk(0x3E) && !PuppetMaskOk(0x01) && !PuppetMaskOk(0x40) && !PuppetMaskOk(0x80));
    StatusMsg m;
    m.area = 600, m.puppet_mask = static_cast<std::uint8_t>(higgs);
    std::uint8_t buf[kBstMaxSize];
    const std::size_t n = EncodeStatus(m, buf, sizeof(buf));
    StatusMsg d;
    CHECK(n == kBstHeader && buf[18] == 0x04 && buf[19] == 0 && DecodeStatus(buf, n, d) && d.puppet_mask == 0x04 && d.area == 600);
    // no share flag needed (byte 7's rule is its own)
    CHECK(d.flags == 0 && d.share_mask == 0);
    m.puppet_mask = 0x41;  // a non-boss bit: not encoded
    CHECK(EncodeStatus(m, buf, sizeof(buf)) == 0);
    m.puppet_mask = 0;
    CHECK(EncodeStatus(m, buf, sizeof(buf)) == kBstHeader && buf[18] == 0 && DecodeStatus(buf, kBstHeader, d) && d.puppet_mask == 0);
    buf[18] = 0x80;
    CHECK(!DecodeStatus(buf, kBstHeader, d));
    buf[18] = 0x04, buf[19] = 0x04;  // byte 19 stays reserved
    CHECK(!DecodeStatus(buf, kBstHeader, d));
    // an older decoder (round 35 S2: bytes 18..19 strictly zero; its predicate copied here) drops a BST1 with the mask, keeps one
    // without it: the fallback is host_only
    auto old_rejects = [](const std::uint8_t* d) { return d[18] != 0 || d[19] != 0; };
    buf[19] = 0;
    CHECK(old_rejects(buf) && DecodeStatus(buf, kBstHeader, d));
    m.puppet_mask = 0;
    CHECK(EncodeStatus(m, buf, sizeof(buf)) == kBstHeader && !old_rejects(buf));
    // PuppetCap (byte 18 as sent): 0 unless configured; the forced classes left out; the guest's only what the host's fresh BST1 offers
    CHECK(PuppetCap(0, false, higgs, higgs, true, 0) == 0 && PuppetCap(0, true, higgs, higgs, true, 0) == 0);  // the default: never set
    CHECK(PuppetCap(higgs, false, higgs, 0, false, 0) == higgs);  // the host offers first, whatever her byte is
    CHECK(PuppetCap(higgs, false, 0, higgs, true, 0) == 0);        // he cannot feed
    CHECK(PuppetCap(higgs, false, higgs, higgs, true, higgs) == 0);  // his Higgs forced local (F2): the guest drops to host_only
    CHECK(PuppetCap(higgs, false, higgs | cliff, 0, true, cliff) == higgs);
    CHECK(PuppetCap(higgs, true, higgs, 0, true, 0) == 0);         // an older (or unconfigured) host: her byte stays 0
    CHECK(PuppetCap(higgs, true, higgs, higgs, false, 0) == 0);    // his BST1 stale
    CHECK(PuppetCap(higgs, true, higgs, higgs, true, 0) == higgs);
    CHECK(PuppetCap(higgs, true, higgs, higgs, true, higgs) == 0);  // her watchdog forced his Higgs local
    CHECK(PuppetCap(0xFFFFFFFFu, false, 0xFFu, 0, false, 0) == kBstPuppetMaskKnown);
    // B2 in puppet mode: her census has the class while the puppet is up: BROKEN (F2)
    CHECK(SeverityOf(Verdict::b2, Mode::puppet) == Severity::broken && SeverityOf(Verdict::b2, Mode::local) == Severity::note);
    Watch w;
    WatchIn in;
    in.both_ready = true, in.host_has = true, in.guest_has = true, in.mirrored = false, in.mode = Mode::puppet;
    WatchOut o;
    for (double t = 0; t <= 5000; t += 1000) in.now_ms = t, o = w.Step(in);
    CHECK(o.Fired(Verdict::b2) && o.sev[2] == Severity::broken && FallbackFor(Verdict::b2, o.sev[2]) == Fallback::f2);
    Watch w2;
    in.guest_has = false;  // the puppet alone: no B2
    for (double t = 0; t <= 10000; t += 1000) in.now_ms = t, o = w2.Step(in);
    CHECK(!o.Active(Verdict::b2));
}

void TestScale() {
    BuffCfg c;  // the defaults: on, 1.25, cliff + higgs, when 1
    CHECK(std::fabs(Scale(c, Class::cliff, true, true, Mode::shared) - 0.8) < 1e-6);
    CHECK(std::fabs(Scale(c, Class::higgs, true, true, Mode::shared) - 0.8) < 1e-6);
    // each condition false -> 1.0
    BuffCfg off = c;
    off.on = false;
    CHECK(Scale(off, Class::cliff, true, true, Mode::shared) == 1.0);
    CHECK(Scale(c, Class::titan, true, true, Mode::shared) == 1.0);  // not in the classes
    CHECK(Scale(c, Class::none, true, true, Mode::shared) == 1.0);
    CHECK(Scale(c, static_cast<Class>(12), true, true, Mode::shared) == 1.0);
    CHECK(Scale(c, Class::cliff, false, true, Mode::shared) == 1.0);  // not authoritative
    CHECK(Scale(c, Class::cliff, true, false, Mode::shared) == 1.0);  // no partner
    CHECK(Scale(c, Class::cliff, true, true, Mode::local) == 1.0);    // when 1: shared only
    CHECK(Scale(c, Class::cliff, true, true, Mode::host_only) == 1.0);
    CHECK(Scale(c, Class::cliff, true, true, Mode::none) == 1.0);
    BuffCfg w2 = c;
    w2.when = 2;
    CHECK(std::fabs(Scale(w2, Class::cliff, true, true, Mode::local) - 0.8) < 1e-6);
    CHECK(std::fabs(Scale(w2, Class::cliff, true, true, Mode::none) - 0.8) < 1e-6);
    CHECK(Scale(w2, Class::cliff, true, false, Mode::local) == 1.0);  // when 2 still needs a partner
    CHECK(Scale(w2, Class::cliff, false, true, Mode::local) == 1.0);
    BuffCfg t = c;
    t.classes = ParseClasses("titan");
    CHECK(std::fabs(Scale(t, Class::titan, true, true, Mode::shared) - 0.8) < 1e-6 && Scale(t, Class::cliff, true, true, Mode::shared) == 1.0);
    // boss_health_mult clamped 1.0..2.0
    CHECK(ClampMult(1.25) == 1.25 && ClampMult(0.5) == 1.0 && ClampMult(3.0) == 2.0 && ClampMult(1.0) == 1.0 && ClampMult(2.0) == 2.0);
    CHECK(ClampMult(std::numeric_limits<double>::quiet_NaN()) == 1.0 && ClampMult(std::numeric_limits<double>::infinity()) == 1.0);
    CHECK(ClampMult(-1.0) == 1.0);
    BuffCfg m = c;
    m.health_mult = 5.0;
    CHECK(std::fabs(Scale(m, Class::cliff, true, true, Mode::shared) - 0.5) < 1e-9);
    m.health_mult = 0.25;
    CHECK(Scale(m, Class::cliff, true, true, Mode::shared) == 1.0);
    m.health_mult = std::numeric_limits<double>::quiet_NaN();
    CHECK(Scale(m, Class::cliff, true, true, Mode::shared) == 1.0);
    m.health_mult = 1.6;
    CHECK(std::fabs(Scale(m, Class::cliff, true, true, Mode::shared) - 0.625) < 1e-9);
}

void TestScaleValue() {
    const double s = 0.8;
    CHECK(std::fabs(ScaleValue(100.0f, s) - 80.0f) < 1e-4f);
    CHECK(std::fabs(ScaleValue(12.5f, s) - 10.0f) < 1e-5f);
    CHECK(std::fabs(ScaleValue(9998.0f, s) - 7998.4f) < 1e-2f);
    // sentinels, NaN, negatives and zero untouched
    CHECK(ScaleValue(9999.0f, s) == 9999.0f);
    CHECK(ScaleValue(10000.0f, s) == 10000.0f);
    CHECK(ScaleValue(10050.0f, s) == 10050.0f);
    CHECK(ScaleValue(std::numeric_limits<float>::max(), s) == std::numeric_limits<float>::max());
    CHECK(ScaleValue(std::numeric_limits<float>::infinity(), s) == std::numeric_limits<float>::infinity());
    CHECK(std::isnan(ScaleValue(std::numeric_limits<float>::quiet_NaN(), s)));
    CHECK(ScaleValue(0.0f, s) == 0.0f);
    CHECK(ScaleValue(-5.0f, s) == -5.0f);
    CHECK(ScaleValue(-10000.0f, s) == -10000.0f);
    // a bad scale leaves it
    CHECK(ScaleValue(100.0f, 1.0) == 100.0f);
    CHECK(ScaleValue(100.0f, 1.5) == 100.0f);
    CHECK(ScaleValue(100.0f, 0.0) == 100.0f);
    CHECK(ScaleValue(100.0f, -0.8) == 100.0f);
    CHECK(ScaleValue(100.0f, std::numeric_limits<double>::quiet_NaN()) == 100.0f);
    // 1.25 -> 0.8 within 1e-6 end to end
    BuffCfg c;
    const double k = Scale(c, Class::higgs, true, true, Mode::shared);
    CHECK(std::fabs(k - 0.8) < 1e-6);
    CHECK(std::fabs(ScaleValue(50.0f, k) - 40.0f) < 1e-5f);
}

int g_scaled = 0;
bool& Flag() {
    static thread_local bool f = false;
    return f;
}
void Applier(int depth) {
    Reentry r(Flag());
    if (r.First()) ++g_scaled;
    if (depth > 0) Applier(depth - 1);
}

void TestReentry() {
    bool f = false;
    {
        Reentry a(f);
        CHECK(a.First() && f);
        {
            Reentry b(f);
            CHECK(!b.First() && f);
        }
        CHECK(f);  // the inner scope does not clear it
    }
    CHECK(!f);
    {
        Reentry c(f);
        CHECK(c.First());
    }
    CHECK(!f);
    g_scaled = 0;
    Applier(3);  // nested 4 deep: one scale
    CHECK(g_scaled == 1 && !Flag());
    Applier(0);
    CHECK(g_scaled == 2 && !Flag());
}

// ---------------------------------------------------------------- the watchdog
WatchIn Base(double now) {
    WatchIn w;
    w.now_ms = now;
    w.mode = Mode::shared;
    return w;
}

void TestWatchB1() {
    Watch w;
    w.Reset();
    WatchIn in = Base(0);
    in.mirrored = true;
    // frame age 3 s exactly: not over
    for (double t = 0; t <= 20000; t += 1000) {
        in.now_ms = t, in.frame_age_ms = 3000;
        CHECK(!w.Step(in).active);
    }
    // over 3 s from t = 21000: fires at 26000 (5 s), not at 25000
    WatchOut o;
    for (double t = 21000; t <= 25000; t += 1000) {
        in.now_ms = t, in.frame_age_ms = 3000 + (t - 20000);
        o = w.Step(in);
        CHECK(!o.Active(Verdict::b1));
    }
    in.now_ms = 26000, in.frame_age_ms = 9000;
    o = w.Step(in);
    CHECK(o.Fired(Verdict::b1) && o.sev[1] == Severity::broken && o.First() == Verdict::b1 && o.ev.for_ms == 5000 && o.ev.frame_age_ms == 9000);
    CHECK(FallbackFor(Verdict::b1, o.sev[1]) == Fallback::f1);
    in.now_ms = 27000, in.frame_age_ms = 10000;
    o = w.Step(in);
    CHECK(o.Active(Verdict::b1) && !o.Fired(Verdict::b1));  // once per episode
    // a fresh frame ends it; a new episode fires again after another 5 s
    in.now_ms = 28000, in.frame_age_ms = 100;
    CHECK(!w.Step(in).active);
    in.now_ms = 29000, in.frame_age_ms = 3500;
    CHECK(!w.Step(in).active);
    in.now_ms = 34000, in.frame_age_ms = 8500;
    CHECK(w.Step(in).Fired(Verdict::b1));
    // not mirrored: never
    Watch w2;
    WatchIn n = Base(0);
    n.frame_age_ms = 60000;
    for (double t = 0; t <= 20000; t += 1000) {
        n.now_ms = t;
        CHECK(!w2.Step(n).Active(Verdict::b1));
    }
}

void TestWatchSuppression() {
    // a cutscene and its 2 s tail suppress B1 and start its window again
    Watch w;
    WatchIn in = Base(0);
    in.mirrored = true, in.frame_age_ms = 4000;
    for (double t = 0; t <= 4000; t += 1000) {
        in.now_ms = t;
        CHECK(!w.Step(in).active);  // 4 s of 5
    }
    in.now_ms = 5000, in.cutscene = true;
    WatchOut o = w.Step(in);
    CHECK(o.quiet && !o.active && !o.fired);
    in.now_ms = 6000;
    CHECK(w.Step(in).quiet);
    in.cutscene = false;
    in.now_ms = 7000;
    CHECK(w.Step(in).quiet);  // the tail (cutscene last seen at 6000: quiet until 8000)
    in.now_ms = 7999;
    CHECK(w.Step(in).quiet);
    in.now_ms = 8000;
    o = w.Step(in);
    CHECK(!o.quiet && !o.active);  // the window starts again here
    in.now_ms = 12000;
    CHECK(!w.Step(in).active);
    in.now_ms = 13000;
    CHECK(w.Step(in).Fired(Verdict::b1));
    // a world not ready: quiet, no tail
    Watch r;
    WatchIn q = Base(0);
    q.mirrored = true, q.frame_age_ms = 4000;
    for (double t = 0; t <= 4000; t += 1000) {
        q.now_ms = t;
        r.Step(q);
    }
    q.now_ms = 4500, q.both_ready = false;
    CHECK(r.Step(q).quiet);
    q.both_ready = true, q.now_ms = 5000;
    CHECK(!r.Step(q).quiet && !r.Step(q).active);
    q.now_ms = 10000;
    CHECK(r.Step(q).Fired(Verdict::b1));
    // B3 hits and a bad refusal during the quiet time are not counted
    Watch h;
    WatchIn x = Base(0);
    x.cutscene = true;
    h.Step(x);
    h.OnHitSent(100), h.OnHitSent(200), h.OnHitSent(300), h.OnHitSent(400), h.OnHitSent(500), h.OnHitSent(600);
    h.OnHitResult(700, false, true);
    x.cutscene = false, x.now_ms = 3000;
    WatchOut ho = h.Step(x);
    CHECK(!ho.quiet && !ho.Active(Verdict::b3) && ho.ev.hits_sent == 0);
}

void TestWatchB2() {
    Watch w;
    WatchIn in = Base(0);
    in.host_has = true, in.guest_has = true, in.mirrored = false, in.mode = Mode::shared;
    for (double t = 0; t < 5000; t += 1000) {
        in.now_ms = t;
        CHECK(!w.Step(in).active);
    }
    in.now_ms = 5000;
    WatchOut o = w.Step(in);
    CHECK(o.Fired(Verdict::b2) && o.sev[2] == Severity::broken && FallbackFor(Verdict::b2, o.sev[2]) == Fallback::f2);
    // mirrored: no B2
    Watch m;
    in.mirrored = true;
    for (double t = 0; t <= 10000; t += 1000) {
        in.now_ms = t;
        CHECK(!m.Step(in).Active(Verdict::b2));
    }
    // local mode: only noted (no fallback)
    Watch l;
    in.mirrored = false, in.mode = Mode::local;
    for (double t = 0; t <= 5000; t += 1000) {
        in.now_ms = t;
        o = l.Step(in);
    }
    CHECK(o.Fired(Verdict::b2) && o.sev[2] == Severity::note && FallbackFor(Verdict::b2, o.sev[2]) == Fallback::none);
    // host_only (she has none) / only one world has it: never
    Watch n;
    in.mode = Mode::host_only, in.guest_has = false;
    for (double t = 0; t <= 10000; t += 1000) {
        in.now_ms = t;
        CHECK(!n.Step(in).Active(Verdict::b2));
    }
    // the condition broken at 4 s starts the 5 s again
    Watch b;
    WatchIn k = Base(0);
    k.host_has = k.guest_has = true;
    for (double t = 0; t <= 4000; t += 1000) {
        k.now_ms = t;
        b.Step(k);
    }
    k.guest_has = false, k.now_ms = 4500;
    b.Step(k);
    k.guest_has = true;
    k.now_ms = 5000;
    CHECK(!b.Step(k).active);
    k.now_ms = 9000;
    CHECK(!b.Step(k).active);
    k.now_ms = 10000;
    CHECK(b.Step(k).Fired(Verdict::b2));
}

void TestWatchB3() {
    // 5 HITs, none applied: after the 1 s grace of the 5th
    Watch w;
    WatchIn in = Base(0);
    w.Step(in);
    for (int i = 0; i < 5; ++i) w.OnHitSent(1000.0 + i * 200);  // 1000..1800
    in.now_ms = 2000;
    WatchOut o = w.Step(in);
    CHECK(!o.Active(Verdict::b3) && o.ev.hits_sent == 1);
    in.now_ms = 2799;
    CHECK(!w.Step(in).Active(Verdict::b3));
    in.now_ms = 2800;
    o = w.Step(in);
    CHECK(o.Fired(Verdict::b3) && o.sev[3] == Severity::broken && o.ev.hits_sent == 5 && !o.ev.applied_in_window);
    CHECK(FallbackFor(Verdict::b3, o.sev[3]) == Fallback::f2);
    // the window passes: the hits age out (1000 + 10000)
    in.now_ms = 11000;
    CHECK(!w.Step(in).Active(Verdict::b3));
    // 4 hits: never
    Watch f;
    f.Step(Base(0));
    for (int i = 0; i < 4; ++i) f.OnHitSent(100.0 * i);
    WatchIn x = Base(5000);
    CHECK(!f.Step(x).Active(Verdict::b3));
    // 5 hits with one applied: none
    Watch a;
    a.Step(Base(0));
    for (int i = 0; i < 6; ++i) a.OnHitSent(100.0 * i);
    a.OnHitResult(700, true, false);
    CHECK(!a.Step(x).Active(Verdict::b3));
    // ... until the applied one is 10 s old
    x.now_ms = 10600;  // the hits at 0..500 are out of the window (<= 600); the applied one (700) is still in it
    CHECK(!a.Step(x).Active(Verdict::b3));
    for (int i = 0; i < 5; ++i) a.OnHitSent(11000.0 + i);
    x.now_ms = 12100;
    CHECK(a.Step(x).Fired(Verdict::b3));  // the applied one (700) is outside 2100..12100
    // a refusal of lethal / values / world: at once, one hit
    Watch r;
    r.Step(Base(0));
    r.OnHitSent(100);
    r.OnHitResult(200, false, true);
    o = r.Step(Base(1000));
    CHECK(o.Fired(Verdict::b3) && o.ev.bad_refusal && o.First() == Verdict::b3);
    o = r.Step(Base(2000));
    CHECK(!o.Active(Verdict::b3));  // consumed
    r.OnHitResult(2500, false, true);
    CHECK(r.Step(Base(3000)).Fired(Verdict::b3));
    // a plain refusal (rate, far...) is not bad
    Watch p;
    p.Step(Base(0));
    p.OnHitSent(100);
    p.OnHitResult(200, false, false);
    CHECK(!p.Step(Base(1000)).active);
    // a plain refusal answers its HIT: 6 HITs at a corpse, all refused dead, are no loss (review: B3 counts only unanswered HITs)
    Watch d;
    d.Step(Base(0));
    for (int i = 0; i < 6; ++i) d.OnHitSent(100.0 * i), d.OnHitResult(100.0 * i + 50, false, false);
    o = d.Step(Base(3000));
    CHECK(!o.Active(Verdict::b3) && o.ev.hits_sent == 0);
    // 6 HITs, 1 answered: 5 still lost
    Watch u;
    u.Step(Base(0));
    for (int i = 0; i < 6; ++i) u.OnHitSent(100.0 * i);
    u.OnHitResult(700, false, false);
    o = u.Step(Base(3000));
    CHECK(o.Fired(Verdict::b3) && o.ev.hits_sent == 5);
    // a refusal of world: one is transient, a second within 10 s is BROKEN
    Watch wr;
    wr.Step(Base(0));
    wr.OnHitSent(100);
    wr.OnHitResult(200, false, false, true);
    CHECK(!wr.Step(Base(1000)).active);
    wr.OnHitSent(1100);
    wr.OnHitResult(1200, false, false, true);
    o = wr.Step(Base(2000));
    CHECK(o.Fired(Verdict::b3) && o.ev.bad_refusal);
    Watch w2;
    w2.Step(Base(0));
    w2.OnHitResult(200, false, false, true);
    w2.OnHitResult(10300, false, false, true);  // more than 10 s apart
    CHECK(!w2.Step(Base(11000)).active);
    // the ring keeps the newest 32
    Watch g;
    g.Step(Base(0));
    for (int i = 0; i < 100; ++i) g.OnHitSent(10.0 * i);
    o = g.Step(Base(3000));
    CHECK(o.ev.hits_sent == Watch::kRing && o.Fired(Verdict::b3));
}

void TestWatchB4() {
    Watch w;
    WatchIn in = Base(0);
    in.mode = Mode::host_only;
    in.have_host = true, in.host_pos[0] = 100, in.host_pos[1] = 50, in.host_pos[2] = 10, in.host_health = 900, in.host_phase = 1, in.player_dist_m = 20;
    WatchOut o;
    for (double t = 0; t < 30000; t += 1000) {
        in.now_ms = t;
        in.host_pos[0] = 100 + (t / 1000) * 0.005;  // creeps 0.15 m in 30 s: still
        o = w.Step(in);
        CHECK(!o.Active(Verdict::b4));
    }
    in.now_ms = 30000;
    o = w.Step(in);
    CHECK(o.Fired(Verdict::b4) && o.sev[4] == Severity::warning && FallbackFor(Verdict::b4, o.sev[4]) == Fallback::none);
    CHECK(o.ev.moved_m < 0.2 && o.ev.for_ms == 30000);
    // a move of 0.2 m restarts it
    Watch m;
    in.host_pos[0] = 100;
    for (double t = 0; t <= 20000; t += 1000) {
        in.now_ms = t;
        m.Step(in);
    }
    in.host_pos[0] = 100.2, in.now_ms = 21000;
    CHECK(!m.Step(in).active);
    in.now_ms = 50000;
    CHECK(!m.Step(in).active);
    in.now_ms = 51000;
    CHECK(m.Step(in).Fired(Verdict::b4));
    // damage or a phase change restarts it
    Watch d;
    in.host_pos[0] = 100;
    for (double t = 0; t <= 29000; t += 1000) {
        in.now_ms = t;
        d.Step(in);
    }
    in.host_health = 880, in.now_ms = 29500;
    CHECK(!d.Step(in).active);
    in.now_ms = 59000;
    CHECK(!d.Step(in).active);
    in.host_phase = 2, in.now_ms = 59400;
    CHECK(!d.Step(in).active);
    in.now_ms = 89400;
    CHECK(d.Step(in).Fired(Verdict::b4));
    // no player within 40 m: never (and a player leaving restarts it)
    Watch f;
    in.player_dist_m = 41;
    for (double t = 0; t <= 60000; t += 1000) {
        in.now_ms = t;
        CHECK(!f.Step(in).active);
    }
    in.player_dist_m = -1, in.now_ms = 70000;
    CHECK(!f.Step(in).active);
    in.player_dist_m = 40;
    for (double t = 71000; t < 101000; t += 1000) {
        in.now_ms = t;
        CHECK(!f.Step(in).active);
    }
    in.now_ms = 101000;
    CHECK(f.Step(in).Fired(Verdict::b4));
    // no host copy: never
    Watch n;
    WatchIn z = Base(0);
    z.player_dist_m = 5;
    for (double t = 0; t <= 60000; t += 1000) {
        z.now_ms = t;
        CHECK(!n.Step(z).active);
    }
}

void TestWatchB5() {
    Watch w;
    WatchIn in = Base(0);
    in.mode = Mode::local, in.her_dist_m = 31;
    for (double t = 0; t < 10000; t += 1000) {
        in.now_ms = t;
        CHECK(!w.Step(in).Active(Verdict::b5));
    }
    in.now_ms = 10000;
    WatchOut o = w.Step(in);
    CHECK(o.Fired(Verdict::b5) && o.sev[5] == Severity::warning && o.ev.her_dist_m == 31 && FallbackFor(Verdict::b5, o.sev[5]) == Fallback::none);
    // 30 m exactly, unknown, or not local: never
    for (double d : {30.0, -1.0}) {
        Watch x;
        WatchIn k = Base(0);
        k.mode = Mode::local, k.her_dist_m = d;
        for (double t = 0; t <= 20000; t += 1000) {
            k.now_ms = t;
            CHECK(!x.Step(k).active);
        }
    }
    Watch s;
    WatchIn k = Base(0);
    k.mode = Mode::shared, k.her_dist_m = 100;
    for (double t = 0; t <= 20000; t += 1000) {
        k.now_ms = t;
        CHECK(!s.Step(k).Active(Verdict::b5));
    }
    // the cutscene tail suppresses it too
    Watch c;
    in.now_ms = 0;
    for (double t = 0; t <= 9000; t += 1000) {
        in.now_ms = t;
        c.Step(in);
    }
    in.cutscene = true, in.now_ms = 9500;
    CHECK(c.Step(in).quiet);
    in.cutscene = false, in.now_ms = 10000;
    CHECK(c.Step(in).quiet);
    in.now_ms = 11500;
    CHECK(!c.Step(in).active);
    in.now_ms = 21499;
    CHECK(!c.Step(in).active);
    in.now_ms = 21500;
    CHECK(c.Step(in).Fired(Verdict::b5));
}

void TestWatchFirst() {
    WatchOut o;
    o.fired = static_cast<std::uint8_t>((1u << 2) | (1u << 3) | (1u << 4));
    o.sev[2] = Severity::note, o.sev[3] = Severity::broken, o.sev[4] = Severity::warning;
    CHECK(o.First() == Verdict::b3);
    o.sev[3] = Severity::none, o.fired = static_cast<std::uint8_t>((1u << 2) | (1u << 4));
    CHECK(o.First() == Verdict::b2);
    o.fired = 0;
    CHECK(o.First() == Verdict::none);
    CHECK(std::strcmp(VerdictText(Verdict::b1), "B1 statue") == 0 && std::strcmp(VerdictText(Verdict::b5), "B5 divergence") == 0);
    CHECK(std::strcmp(SeverityText(Severity::broken), "BROKEN") == 0 && std::strcmp(SeverityText(Severity::warning), "warning") == 0);
    CHECK(SeverityOf(Verdict::b2, Mode::shared) == Severity::broken && SeverityOf(Verdict::b2, Mode::local) == Severity::note);
    CHECK(SeverityOf(Verdict::b1, Mode::local) == Severity::broken && SeverityOf(Verdict::b4, Mode::shared) == Severity::warning);
}

void TestEscalation() {
    Escalation e;
    CHECK(!e.Edge(7));  // the first call takes the counter
    CHECK(e.OnVerdict(0x2001, Verdict::b1, Severity::broken) == Fallback::f1);  // F1 never escalates
    CHECK(e.OnVerdict(0x2001, Verdict::b1, Severity::broken) == Fallback::f1);
    CHECK(e.F2Count() == 0 && !e.Off());
    CHECK(e.OnVerdict(0x2002, Verdict::b4, Severity::warning) == Fallback::none);
    CHECK(e.OnVerdict(0x2002, Verdict::b2, Severity::note) == Fallback::none);
    // F2, then F2: F3
    CHECK(e.OnVerdict(0x2003, Verdict::b3, Severity::broken) == Fallback::f2);
    CHECK(e.ForcedLocal(0x2003) && !e.ForcedLocal(0x2004) && !e.Off() && e.F2Count() == 1);
    CHECK(e.OnVerdict(0x2004, Verdict::b2, Severity::broken) == Fallback::f3);
    CHECK(e.Off() && e.ForcedLocal(0x2004));
    CHECK(e.OnVerdict(0x2005, Verdict::b3, Severity::broken) == Fallback::none);  // off: nothing more
    CHECK(e.OnVerdict(0x2005, Verdict::b1, Severity::broken) == Fallback::none);
    CHECK(e.OnFault() == Fallback::none);
    // the same edge count: nothing; a new one resets and says a fallback ended
    CHECK(!e.Edge(7) && e.Off());
    CHECK(e.Edge(8));
    CHECK(!e.Off() && e.F2Count() == 0 && !e.ForcedLocal(0x2003) && !e.ForcedLocal(0x2004));
    CHECK(!e.Edge(9));  // nothing was in force
    // a FAULT: F3 at once
    CHECK(e.OnFault() == Fallback::f3 && e.Off());
    CHECK(e.Edge(10) && !e.Off());
    // one F2 in a section, then a new section: one F2 again is only F2
    CHECK(e.OnVerdict(0x2010, Verdict::b3, Severity::broken) == Fallback::f2);
    CHECK(e.Edge(11));
    CHECK(e.OnVerdict(0x2011, Verdict::b3, Severity::broken) == Fallback::f2 && !e.Off());
    // the same id again: nothing (it is local already; review: one target never makes F3 alone); another id: F3
    CHECK(e.OnVerdict(0x2011, Verdict::b2, Severity::broken) == Fallback::none && e.F2Count() == 1 && !e.Off());
    CHECK(e.OnVerdict(0x2012, Verdict::b3, Severity::broken) == Fallback::f3);
    CHECK(std::strcmp(FallbackText(Fallback::f1), "release mirror") == 0 && std::strcmp(FallbackText(Fallback::f2), "section local AI") == 0);
    CHECK(std::strcmp(FallbackText(Fallback::f3), "sync off") == 0);
    // each section starts its forced-local list again
    Escalation c;
    c.Edge(0);
    for (std::uint32_t i = 0; i < 40; ++i) {
        c.Edge(i + 1);
        CHECK(c.OnVerdict(0x3000 + i, Verdict::b3, Severity::broken) == Fallback::f2);
    }
    CHECK(c.ForcedLocal(0x3000 + 39) && !c.ForcedLocal(0x3000 + 38) && c.F2Count() == 1 && !c.Off());
}

void TestWatchToEscalation() {
    // B3 twice in one section: F2 then F3; a section edge ends it
    Escalation e;
    e.Edge(1);
    Watch a, b;
    a.Step(Base(0)), b.Step(Base(0));
    for (int i = 0; i < 5; ++i) a.OnHitSent(100.0 * i), b.OnHitSent(100.0 * i);
    WatchOut oa = a.Step(Base(2000));
    CHECK(oa.First() == Verdict::b3);
    CHECK(e.OnVerdict(0x2001, oa.First(), oa.sev[static_cast<unsigned>(oa.First())]) == Fallback::f2);
    WatchOut ob = b.Step(Base(2000));
    CHECK(e.OnVerdict(0x2002, ob.First(), ob.sev[static_cast<unsigned>(ob.First())]) == Fallback::f3);
    CHECK(e.Edge(2) && !e.Off());
}

// ---------------------------------------------------------------- BST1
Status MakeStatus(unsigned i) {
    Status s;
    s.cls = static_cast<Class>(1 + i % 6);
    s.phase = i == 2 ? 0xFF : static_cast<std::uint8_t>(i);
    s.gs = static_cast<std::uint8_t>(i % 2 ? kGsBossBattle | kGsWW1 : 0);
    s.actor_id = 0x2000u | (i + 5);
    for (int k = 0; k < 16; ++k) s.guid[k] = i == 1 ? 0 : static_cast<std::uint8_t>(0x10 * i + k);
    s.pos[0] = -1234.567 + i, s.pos[1] = 9876.543, s.pos[2] = 12.001 * i;
    s.health = i == 3 ? -1.0f : 1500.5f - i;
    s.max = i == 3 ? -1.0f : 2000.0f;
    return s;
}

void TestBst() {
    StatusMsg m;
    m.flags = kBstFromGuest, m.seq = 77, m.sender_ms = 123456, m.n = kBstMax, m.area = 500;
    for (unsigned i = 0; i < kBstMax; ++i) m.s[i] = MakeStatus(i);
    std::uint8_t buf[kBstMaxSize + 8];
    const std::size_t size = EncodeStatus(m, buf, sizeof(buf));
    CHECK(size == kBstMaxSize && size == 404 && std::memcmp(buf, "BST1", 4) == 0 && buf[4] == 2 && buf[5] == kBstMax);
    StatusMsg d;
    CHECK(DecodeStatus(buf, size, d));
    CHECK(d.n == kBstMax && d.flags == kBstFromGuest && d.seq == 77 && d.sender_ms == 123456 && d.area == 500);
    bool same = true;
    for (unsigned i = 0; i < kBstMax; ++i) {
        const Status& a = m.s[i];
        const Status& b = d.s[i];
        same = same && a.cls == b.cls && a.phase == b.phase && a.gs == b.gs && a.actor_id == b.actor_id && std::memcmp(a.guid, b.guid, 16) == 0 &&
               a.health == b.health && a.max == b.max;
        for (int k = 0; k < 3; ++k) same = same && std::fabs(a.pos[k] - b.pos[k]) < 0.0011;
    }
    CHECK(same);
    CHECK(d.s[3].health == -1.0f && d.s[3].max == -1.0f && d.s[2].phase == 0xFF);
    // one entry
    StatusMsg one;
    one.n = 1, one.s[0] = MakeStatus(0);
    const std::size_t s1 = EncodeStatus(one, buf, sizeof(buf));
    CHECK(s1 == kBstHeader + kBstEntry && DecodeStatus(buf, s1, d) && d.n == 1 && d.flags == 0 && d.s[0].cls == Class::cliff);
    CHECK(d.area == kBstAreaUnknown);  // the default
    // n 0: "no boss here", the header alone with the area
    StatusMsg none;
    none.area = 100, none.seq = 9, none.flags = kBstFromGuest;
    const std::size_t s0 = EncodeStatus(none, buf, sizeof(buf));
    CHECK(s0 == kBstHeader && s0 == 20 && DecodeStatus(buf, s0, d) && d.n == 0 && d.area == 100 && d.seq == 9 && d.flags == kBstFromGuest);
    CHECK(!DecodeStatus(buf, s0 + kBstEntry, d));  // n 0 with an entry's bytes
    buf[18] = 1;
    CHECK(!DecodeStatus(buf, s0, d));  // the reserved u16
    buf[18] = 0, buf[19] = 1;
    CHECK(!DecodeStatus(buf, s0, d));
    buf[19] = 0;
    CHECK(DecodeStatus(buf, s0, d));
    CHECK(EncodeStatus(none, buf, kBstHeader - 1) == 0);
    // truncation and padding refused
    CHECK(EncodeStatus(m, buf, sizeof(buf)) == size);
    for (std::size_t n : {std::size_t{0}, std::size_t{4}, kBstHeader - 1, kBstHeader, size - 1})
        CHECK(!DecodeStatus(buf, n, d));
    CHECK(!DecodeStatus(buf, size + 1, d));
    CHECK(!DecodeStatus(nullptr, size, d));
    CHECK(EncodeStatus(m, buf, size - 1) == 0);  // cap short
    CHECK(EncodeStatus(m, nullptr, sizeof(buf)) == 0);
    // count over 8 refused
    StatusMsg bad = m;
    bad.n = kBstMax + 1;
    CHECK(EncodeStatus(bad, buf, sizeof(buf)) == 0);
    auto mut = [&](std::size_t at, std::uint8_t v) {
        std::uint8_t b[kBstMaxSize];
        EncodeStatus(m, b, sizeof(b));
        b[at] = v;
        StatusMsg o;
        return DecodeStatus(b, size, o);
    };
    CHECK(mut(0, 'X') == false);
    CHECK(mut(4, 1) == false);                  // version 1 (16 B header, never released)
    CHECK(mut(4, 3) == false);
    CHECK(mut(5, 9) == false);                  // n over (and the size)
    CHECK(mut(5, 7) == false);                  // n under the size
    CHECK(mut(6, 8) == false);                  // unknown flag (round 35: 2 and 4 are the share flags)
    CHECK(mut(6, 2) == true && mut(6, 4) == true && mut(6, 7) == true);
    CHECK(mut(7, 1) == false);                  // reserved
    CHECK(mut(18, 1) == false);                 // reserved
    CHECK(mut(16, 0x58) == true);               // any area
    CHECK(mut(kBstHeader + 0, 0) == false);     // class none
    CHECK(mut(kBstHeader + 0, 7) == false);     // class unknown
    CHECK(mut(kBstHeader + 2, 0x20) == false);  // an unknown gs bit
    CHECK(mut(kBstHeader + 3, 1) == false);     // reserved
    CHECK(mut(kBstHeader + 44, 1) == false);    // reserved
    CHECK(mut(kBstHeader + 1, 0x42) == true);   // any phase
    CHECK(mut(kBstHeader + 8, 0) == true);      // a GUID byte
    // the entry rules on the encoder: each refused
    auto enc = [&](void (*f)(Status&)) {
        StatusMsg x;
        x.n = 1, x.s[0] = MakeStatus(0);
        f(x.s[0]);
        std::uint8_t b[kBstMaxSize];
        return EncodeStatus(x, b, sizeof(b)) != 0;
    };
    CHECK(!enc([](Status& s) { s.cls = Class::none; }));
    CHECK(!enc([](Status& s) { s.actor_id = 0; }));
    CHECK(!enc([](Status& s) { s.actor_id = 0x1FFFFF; }));
    CHECK(enc([](Status& s) { s.actor_id = 0x1FFFFE; }));
    CHECK(!enc([](Status& s) { s.gs = 0x80; }));
    CHECK(!enc([](Status& s) { s.pos[1] = std::numeric_limits<double>::quiet_NaN(); }));
    CHECK(!enc([](Status& s) { s.pos[2] = 2.0e6; }));
    CHECK(!enc([](Status& s) { s.health = std::numeric_limits<float>::quiet_NaN(); }));
    CHECK(!enc([](Status& s) { s.health = -2.0f; }));
    CHECK(!enc([](Status& s) { s.health = 2.0e7f; }));
    CHECK(enc([](Status& s) { s.health = 0.0f; }));  // dead: health 0
    CHECK(!enc([](Status& s) { s.max = 0.0f; }));
    CHECK(!enc([](Status& s) { s.max = std::numeric_limits<float>::infinity(); }));
    CHECK(enc([](Status& s) { s.max = -1.0f, s.health = -1.0f; }));
    StatusMsg fl = one;
    fl.flags = 8;
    CHECK(EncodeStatus(fl, buf, sizeof(buf)) == 0);
    fl.flags = kBstFromGuest | kBstShareReady | kBstShareHost;  // round 35 S1: the share capability bits encode and decode
    {
        const std::size_t sf = EncodeStatus(fl, buf, sizeof(buf));
        StatusMsg df;
        CHECK(sf == s1 && DecodeStatus(buf, sf, df) && df.flags == 7);
        buf[6] = 0x0F;
        CHECK(!DecodeStatus(buf, sf, df));
    }
    // round 35 S2: byte 7, the share mask (bit n = boss::Class n), only with a share flag, only the known classes
    CHECK(ShareMaskOk(0, 0) && ShareMaskOk(kBstShareHost, 0x06) && ShareMaskOk(kBstShareReady, 0x02) && ShareMaskOk(kBstShareHost, 0x3E));
    CHECK(!ShareMaskOk(kBstFromGuest, 0x02) && !ShareMaskOk(0, 0x04));         // a mask without a share flag
    CHECK(!ShareMaskOk(kBstShareHost, 0x01) && !ShareMaskOk(kBstShareHost, 0x40) && !ShareMaskOk(kBstShareHost, 0x80));  // none, warrior, beyond
    {
        StatusMsg sm = one;
        sm.flags = kBstFromGuest | kBstShareReady, sm.share_mask = 0x06;
        const std::size_t sz = EncodeStatus(sm, buf, sizeof(buf));
        StatusMsg dm;
        CHECK(sz == s1 && buf[7] == 0x06 && DecodeStatus(buf, sz, dm) && dm.share_mask == 0x06 && dm.flags == (kBstFromGuest | kBstShareReady));
        buf[7] = 0x41;
        CHECK(!DecodeStatus(buf, sz, dm));
        buf[7] = 0x02, buf[6] = kBstFromGuest;  // the flag gone, the mask left
        CHECK(!DecodeStatus(buf, sz, dm));
        sm.flags = kBstFromGuest;  // the encoder refuses the same
        CHECK(EncodeStatus(sm, buf, sizeof(buf)) == 0);
        sm.flags = kBstShareHost, sm.share_mask = 0x40;
        CHECK(EncodeStatus(sm, buf, sizeof(buf)) == 0);
        sm.share_mask = 0;
        CHECK(EncodeStatus(sm, buf, sizeof(buf)) == s1 && DecodeStatus(buf, s1, dm) && dm.share_mask == 0);
    }
    // a NaN health on the wire refused by the decoder
    EncodeStatus(one, buf, sizeof(buf));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::memcpy(buf + kBstHeader + 36, &nan, 4);
    CHECK(!DecodeStatus(buf, s1, d));
    // the game state bits
    CHECK(GsBitsOf(0) == 0);
    CHECK(GsBitsOf(1ull << 15) == kGsBossBattle && GsBitsOf(1ull << 16) == kGsBeatBoss && GsBitsOf(1ull << 32) == kGsWW1);
    CHECK(GsBitsOf(1ull << 34) == kGsHiggsFight && GsBitsOf(1ull << 42) == kGsPlayerDied);
    CHECK(GsBitsOf(~0ull) == kGsKnown);
    CHECK(GsBitsOf(~((1ull << 15) | (1ull << 16) | (1ull << 32) | (1ull << 34) | (1ull << 42))) == 0);
}
// ---------------------------------------------------------------- boss_sync's rules
void TestPairing() {
    const Ref cliff{Class::cliff, 0x2E000}, cliff_other{Class::cliff, 0x2E001}, higgs{Class::higgs, 0x2E100}, titan{Class::titan, 0x2E200};
    const std::uint32_t none_shared = 0, cliff_shared = Bit(Class::cliff);
    // run 20261128-212618: each world its own Cliff 2E000: paired by id; boss_shared_classes empty -> local on both sides
    {
        const Ref h[] = {cliff}, g[] = {cliff};
        CHECK(PairOf(h, 1, 0, g, 1) == 0);
        CHECK(HostMode(h, 1, 0, g, 1, none_shared) == Mode::local && GuestMode(g, 1, 0, h, 1, none_shared) == Mode::local);
        CHECK(HostMode(h, 1, 0, g, 1, cliff_shared) == Mode::shared && GuestMode(g, 1, 0, h, 1, cliff_shared) == Mode::shared);
    }
    // the only one of its class on both sides, other ids: still the same boss
    {
        const Ref h[] = {cliff}, g[] = {cliff_other};
        CHECK(PairOf(h, 1, 0, g, 1) == 0 && HostMode(h, 1, 0, g, 1, cliff_shared) == Mode::shared);
    }
    // she has none: host_only; she has none of the class: host_only too
    {
        const Ref h[] = {cliff};
        CHECK(HostMode(h, 1, 0, nullptr, 0, cliff_shared) == Mode::host_only);
        const Ref g[] = {higgs};
        CHECK(HostMode(h, 1, 0, g, 1, cliff_shared) == Mode::host_only);
        CHECK(GuestMode(g, 1, 0, h, 1, cliff_shared) == Mode::none);  // the host has no Higgs
    }
    // she has two of the class: local (never shared), each unpaired one of hers local
    {
        const Ref h[] = {cliff}, g[] = {cliff_other, Ref{Class::cliff, 0x2E002}};
        CHECK(PairOf(h, 1, 0, g, 2) == -1 && HostMode(h, 1, 0, g, 2, cliff_shared) == Mode::local);
        CHECK(GuestMode(g, 2, 0, h, 1, cliff_shared) == Mode::local && GuestMode(g, 2, 1, h, 1, cliff_shared) == Mode::local);
        const Ref g2[] = {cliff, cliff_other};  // the same id among two: paired, but she has two -> local
        CHECK(PairOf(h, 1, 0, g2, 2) == 0 && HostMode(h, 1, 0, g2, 2, cliff_shared) == Mode::local);
        CHECK(GuestMode(g2, 2, 0, h, 1, cliff_shared) == Mode::local && GuestMode(g2, 2, 1, h, 1, cliff_shared) == Mode::local);
    }
    // the host has two, she has one with another id: unpaired, local
    {
        const Ref h[] = {cliff, Ref{Class::cliff, 0x2E003}}, g[] = {cliff_other};
        CHECK(PairOf(h, 2, 0, g, 1) == -1 && HostMode(h, 2, 0, g, 1, cliff_shared) == Mode::local);
        CHECK(GuestMode(g, 1, 0, h, 2, cliff_shared) == Mode::local);
    }
    // classes do not mix; out of range
    {
        const Ref h[] = {cliff, titan}, g[] = {titan};
        CHECK(HostMode(h, 2, 0, g, 1, cliff_shared) == Mode::host_only && HostMode(h, 2, 1, g, 1, cliff_shared) == Mode::local);
        CHECK(HostMode(h, 2, 1, g, 1, Bit(Class::titan)) == Mode::shared);
        CHECK(HostMode(h, 2, 2, g, 1, cliff_shared) == Mode::none && GuestMode(g, 1, 1, h, 2, cliff_shared) == Mode::none);
        CHECK(PairOf(nullptr, 0, 0, g, 1) == -1 && CountOf(nullptr, 3, Class::cliff) == 0);
    }
    // forced local (until the next section edge)
    CHECK(Forced(Mode::shared, true) == Mode::local && Forced(Mode::host_only, true) == Mode::local && Forced(Mode::none, true) == Mode::none);
    CHECK(Forced(Mode::shared, false) == Mode::shared);
    // authority
    CHECK(Authoritative(Mode::shared, true) && !Authoritative(Mode::shared, false));
    CHECK(Authoritative(Mode::host_only, true) && !Authoritative(Mode::host_only, false));
    CHECK(Authoritative(Mode::local, true) && Authoritative(Mode::local, false) && Authoritative(Mode::none, false));
}

void TestPartner() {
    CHECK(PartnerPresent(true, true, 500, 500, 100));
    CHECK(!PartnerPresent(false, true, 500, 500, 100));
    CHECK(!PartnerPresent(true, false, 500, 500, 100));
    CHECK(!PartnerPresent(true, true, 500, 100, 100));    // another area
    CHECK(!PartnerPresent(true, true, -1, -1, 100));      // unknown
    CHECK(!PartnerPresent(true, true, 0xFFFF, 0xFFFF, 100));
    CHECK(!PartnerPresent(true, true, 500, 500, -1));     // no beacon
    CHECK(PartnerPresent(true, true, 500, 500, 19999));
    CHECK(!PartnerPresent(true, true, 500, 500, 20000));  // 20 s
    // the test partner: only with when 2
    CHECK(PartnerForBuff(true, 1, false) && PartnerForBuff(false, 2, true));
    CHECK(!PartnerForBuff(false, 1, true) && !PartnerForBuff(false, 2, false));
    // end to end: solo, when 2, the test partner, the host's own Cliff (host_only): 0.8
    BuffCfg c;
    c.when = 2;
    const Ref h[] = {Ref{Class::cliff, 0x2E000}};
    const Mode m = HostMode(h, 1, 0, nullptr, 0, 0);
    CHECK(m == Mode::host_only && std::fabs(Scale(c, Class::cliff, Authoritative(m, true), PartnerForBuff(false, c.when, true), m) - 0.8) < 1e-9);
    c.when = 1;  // the default: no shared mode, no buff
    CHECK(Scale(c, Class::cliff, Authoritative(m, true), PartnerForBuff(false, c.when, true), m) == 1.0);
    // two games in WW1 (local, both present): 1.0 under when 1, 0.8 on each game's own copy under when 2
    const Ref g[] = {Ref{Class::cliff, 0x2E000}};
    const Mode lm = HostMode(h, 1, 0, g, 1, 0);
    CHECK(lm == Mode::local && Scale(c, Class::cliff, Authoritative(lm, true), true, lm) == 1.0);
    c.when = 2;
    CHECK(std::fabs(Scale(c, Class::cliff, Authoritative(lm, false), true, lm) - 0.8) < 1e-9);
    // shared: the host's copy only
    const Mode sm = HostMode(h, 1, 0, g, 1, Bit(Class::cliff));
    c.when = 1;
    CHECK(std::fabs(Scale(c, Class::cliff, Authoritative(sm, true), true, sm) - 0.8) < 1e-9 && Scale(c, Class::cliff, Authoritative(sm, false), true, sm) == 1.0);
}

void TestBanner() {
    CHECK(HealthPct(1000, 1000) == 100 && HealthPct(500, 1000) == 50 && HealthPct(0, 1000) == 0 && HealthPct(1, 1000) == 1);
    CHECK(HealthPct(4.9f, 1000) == 1 && HealthPct(1200, 1000) == 100 && HealthPct(-1, 1000) == -1 && HealthPct(500, -1) == -1);
    CHECK(HealthPct(500, 0) == -1 && HealthPct(std::numeric_limits<float>::quiet_NaN(), 1000) == -1);
    BannerGate b;
    CHECK(!b.Step(0, -1));
    CHECK(b.Step(0, 100));        // the first at once
    CHECK(!b.Step(1000, 100));    // the same
    CHECK(!b.Step(2000, 95));     // a small change: 20 s
    CHECK(!b.Step(19999, 95));
    CHECK(b.Step(20000, 95));
    CHECK(!b.Step(21000, 70));    // big, but 3 s
    CHECK(b.Step(23000, 70));
    CHECK(!b.Step(24000, 69));
    CHECK(!b.Step(25000, 0));     // 0: big, 3 s after the last
    CHECK(b.Step(26000, 0));
    CHECK(!b.Step(90000, 0));     // never the same twice
    b.Reset();
    CHECK(b.Step(90001, 0));
}

void TestLife() {
    float seen = -1.0f;
    Life l = LifeOf(14000.0f, true, 14000.0f, seen);  // Cliff, config read
    CHECK(l.health == 14000.0f && l.max == 14000.0f && seen == 14000.0f);
    l = LifeOf(9000.0f, true, 14000.0f, seen);
    CHECK(l.health == 9000.0f && l.max == 14000.0f && seen == 14000.0f);
    CHECK(HealthPct(l.health, l.max) == 64);
    float s2 = -1.0f;  // no config (Higgs, or Cliff's unreadable): the highest seen
    l = LifeOf(800.0f, true, -1.0f, s2);
    CHECK(l.health == 800.0f && l.max == 800.0f && s2 == 800.0f);
    l = LifeOf(400.0f, true, 0.0f, s2);
    CHECK(l.health == 400.0f && l.max == 800.0f && s2 == 800.0f);
    l = LifeOf(900.0f, true, -1.0f, s2);
    CHECK(l.max == 900.0f && s2 == 900.0f);
    l = LifeOf(15000.0f, true, 14000.0f, seen);  // never below the life
    CHECK(l.max == 15000.0f);
    float s3 = -1.0f;
    l = LifeOf(500.0f, false, 14000.0f, s3);  // unreadable
    CHECK(l.health < 0.0f && l.max < 0.0f && s3 < 0.0f);
    l = LifeOf(-1.0f, true, 14000.0f, s3);
    CHECK(l.health < 0.0f && l.max < 0.0f);
    l = LifeOf(std::numeric_limits<float>::quiet_NaN(), true, 14000.0f, s3);
    CHECK(l.health < 0.0f);
    l = LifeOf(0.0f, true, -1.0f, s3);  // dead with nothing seen: max unknown
    CHECK(l.health == 0.0f && l.max < 0.0f && HealthPct(l.health, l.max) == -1);
    static_assert(kLifeMeter == 0, "the life is the first meter");
}
}  // namespace

int main() {
    TestClassOf();
    TestParseClasses();
    TestDecide();
    TestSyncedFight();
    TestPuppetMode();
    TestScale();
    TestScaleValue();
    TestReentry();
    TestWatchB1();
    TestWatchSuppression();
    TestWatchB2();
    TestWatchB3();
    TestWatchB4();
    TestWatchB5();
    TestWatchFirst();
    TestEscalation();
    TestWatchToEscalation();
    TestBst();
    TestPairing();
    TestPartner();
    TestBanner();
    TestLife();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
