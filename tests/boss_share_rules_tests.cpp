// Round 35 S1 (native/mod/boss_share_rules.hpp): the shared Cliff's SBS1 / BHT1 codecs, the capability rule, the guest's verdicts,
// the re-freeze gate, the life clamp and the host's gates for a relayed hit. No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "boss_share_rules.hpp"

using namespace st;
using namespace st::bshare;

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

// A minimal JointFrame-shaped pose: STJ1, the layout hash at +12.
void FakePose(std::uint8_t* p, std::size_t n, std::uint32_t layout = kSbsLayout) {
    std::memset(p, 0x11, n);
    p[0] = 'S', p[1] = 'T', p[2] = 'J', p[3] = '1';
    detail::Put32(p + 12, layout);
}
Sbs OneSbs() {
    Sbs s;
    s.cls = boss::Class::cliff, s.actor_id = 0x2E000, s.seq = 7, s.sender_ms = 123456, s.phase = 2, s.state = 1;
    s.pos[0] = -13.25, s.pos[1] = 18.5, s.pos[2] = 87.4;
    s.yaw = 1.25f, s.vel[0] = 1.5f, s.vel[1] = -2.25f, s.vel[2] = 0;
    s.life = 12345.5f, s.max = 14000, s.stamina = 300, s.f1F8 = 0x4000;
    return s;
}

void TestYaw() {
    CHECK(YawToU16(0) == 0);
    CHECK(YawToU16(kPi / 2) == 16384);
    CHECK(YawToU16(-kPi / 2) == 49152);
    CHECK(YawToU16(std::numeric_limits<double>::quiet_NaN()) == 0);
    for (double a = -3.1; a < 3.1; a += 0.37) CHECK(std::fabs(U16ToYaw(YawToU16(a)) - a) < 1e-3);
    CHECK(std::fabs(U16ToYaw(32768) + static_cast<float>(kPi)) < 1e-5);  // half a turn: -pi
}

void TestSbs() {
    std::uint8_t buf[kSbsMaxSize + 8];
    Sbs s = OneSbs();
    // no pose
    std::size_t n = EncodeSbs(s, buf, sizeof(buf));
    CHECK(n == kSbsHeader && n == 60);
    Sbs d;
    CHECK(DecodeSbs(buf, n, d));
    CHECK(d.cls == boss::Class::cliff && d.actor_id == 0x2E000 && d.seq == 7 && d.sender_ms == 123456 && d.phase == 2 && d.state == 1);
    CHECK(std::fabs(d.pos[0] + 13.25) < 1e-4 && std::fabs(d.pos[2] - 87.4) < 1e-4);
    CHECK(std::fabs(d.yaw - 1.25f) < 1e-3 && std::fabs(d.vel[0] - 1.5f) < 0.011f && std::fabs(d.vel[1] + 2.25f) < 0.011f);
    CHECK(d.life == 12345.5f && d.max == 14000 && d.stamina == 300 && d.f1F8 == 0x4000 && d.pose_len == 0 && d.pose == nullptr);
    // with a pose
    std::uint8_t pose[521];
    FakePose(pose, sizeof(pose));
    s.flags = kSbsPose | kSbsDead, s.pose = pose, s.pose_len = sizeof(pose);
    n = EncodeSbs(s, buf, sizeof(buf));
    CHECK(n == kSbsHeader + sizeof(pose) && n <= 1024);
    CHECK(DecodeSbs(buf, n, d) && d.pose_len == sizeof(pose) && d.pose == buf + kSbsHeader && std::memcmp(d.pose, pose, sizeof(pose)) == 0 &&
          d.flags == (kSbsPose | kSbsDead));
    // every reject
    CHECK(!DecodeSbs(buf, n - 1, d));               // size != 60 + pose
    CHECK(!DecodeSbs(buf, kSbsHeader - 1, d));       // short
    CHECK(!DecodeSbs(nullptr, n, d));
    auto bad = [&](std::size_t at, std::uint8_t v) {
        std::uint8_t b2[kSbsMaxSize + 8];
        std::memcpy(b2, buf, n);
        b2[at] = v;
        Sbs x;
        return !DecodeSbs(b2, n, x);
    };
    CHECK(bad(0, 'X'));            // magic
    CHECK(bad(4, 2));              // version
    CHECK(bad(5, 6));              // the warrior is not a boss
    CHECK(bad(5, 0));
    CHECK(bad(6, 0x10));           // an unknown flag
    CHECK(bad(6, kSbsDead));       // a pose without its flag
    CHECK(bad(7, 4));              // phase 4
    CHECK(bad(56, 16));            // state
    CHECK(bad(57, 1));             // the spare byte
    CHECK(bad(kSbsHeader + 0, 'X'));        // the pose's magic
    CHECK(bad(kSbsHeader + 12, 0x40));      // the pose's layout hash
    CHECK(!bad(7, 0xFF));          // phase unknown is fine
    {
        std::uint8_t b2[kSbsMaxSize + 8];
        std::memcpy(b2, buf, n);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        std::memcpy(b2 + 40, &nan, 4);  // a NaN life
        Sbs x;
        CHECK(!DecodeSbs(b2, n, x));
        std::memcpy(b2, buf, n);
        const float zero = 0;
        std::memcpy(b2 + 44, &zero, 4);  // max 0
        CHECK(!DecodeSbs(b2, n, x));
        std::memcpy(b2, buf, n);
        detail::Put32(b2 + 8, 0);  // id 0
        CHECK(!DecodeSbs(b2, n, x));
        std::memcpy(b2, buf, n);
        const float big = 3.0e6f;
        std::memcpy(b2 + 20, &big, 4);
        CHECK(!DecodeSbs(b2, n, x));
    }
    // the encoder refuses what the decoder would
    Sbs e = OneSbs();
    e.flags = kSbsPose;  // the flag without bytes
    CHECK(EncodeSbs(e, buf, sizeof(buf)) == 0);
    e = OneSbs();
    std::uint8_t wrong[100];
    FakePose(wrong, sizeof(wrong), 0x12345678u);
    e.flags = kSbsPose, e.pose = wrong, e.pose_len = sizeof(wrong);
    CHECK(EncodeSbs(e, buf, sizeof(buf)) == 0);  // not the sam layout
    std::uint8_t big[kSbsPoseMax + 1];
    FakePose(big, sizeof(big));
    e.pose = big, e.pose_len = sizeof(big);
    CHECK(EncodeSbs(e, buf, sizeof(buf)) == 0);  // too big
    e = OneSbs();
    CHECK(EncodeSbs(e, buf, 59) == 0);  // cap short
    e.life = -1;
    CHECK(EncodeSbs(e, buf, sizeof(buf)) == 0);
    e = OneSbs();
    e.vel[0] = 1000.0f;  // clamped on the wire, never refused
    n = EncodeSbs(e, buf, sizeof(buf));
    CHECK(n == 60 && DecodeSbs(buf, n, d) && std::fabs(d.vel[0] - kSbsVelMax) < 0.02f);
}

void TestBht() {
    Bht h;
    h.actor_id = 0x2E000, h.hit_seq = 3, h.attack = 0x47, h.kind = 4, h.flags = kBhtLethal, h.amount = 12.5f, h.mult = 0.5f, h.a20 = 1;
    h.point[0] = 0, h.point[1] = 0.25f, h.point[2] = 1.2f, h.b12E = 1, h.b180 = 2, h.v130 = 9, h.v188 = 10, h.part = 4;
    std::uint8_t buf[96];
    const std::size_t n = EncodeBht(h, buf, sizeof(buf));
    CHECK(n == kBhtSize && n == 72);
    Bht d;
    CHECK(DecodeBht(buf, n, d));
    CHECK(d.type == kBhtHit && d.actor_id == 0x2E000 && d.hit_seq == 3 && d.attack == 0x47 && d.kind == 4 && d.flags == kBhtLethal && d.amount == 12.5f &&
          d.mult == 0.5f && d.point[2] == 1.2f && d.b12E == 1 && d.b180 == 2 && d.v130 == 9 && d.v188 == 10 && d.part == 4 && d.power_bits == 0x3F800000u);
    // a result
    Bht r = h;
    r.type = kBhtResult, r.result = HitR::rate, r.life_before = 14000, r.life_after = 13990;
    CHECK(EncodeBht(r, buf, sizeof(buf)) == 72 && DecodeBht(buf, 72, d) && d.type == kBhtResult && d.result == HitR::rate && d.life_after == 13990);
    // rejects
    CHECK(!DecodeBht(buf, 71, d));
    Bht x = h;
    x.result = HitR::rate;  // a hit carries no result
    CHECK(EncodeBht(x, buf, sizeof(buf)) == 0);
    x = h, x.hit_seq = 0;
    CHECK(EncodeBht(x, buf, sizeof(buf)) == 0);
    x = h, x.kind = 5;
    CHECK(EncodeBht(x, buf, sizeof(buf)) == 0);
    x = h, x.flags = 8;  // round 35 S2: 4 is kBhtMeasured now (BHT1 carries it; BhtKindGate decides)
    CHECK(EncodeBht(x, buf, sizeof(buf)) == 0);
    x = h, x.flags = kBhtMeasured;
    CHECK(EncodeBht(x, buf, sizeof(buf)) == 72 && DecodeBht(buf, 72, d) && d.flags == kBhtMeasured);
    x = h, x.point[0] = 25.0f;
    CHECK(EncodeBht(x, buf, sizeof(buf)) == 0);
    x = h, x.cls = boss::Class::warrior;
    CHECK(EncodeBht(x, buf, sizeof(buf)) == 0);
    x = h, x.type = 3;
    CHECK(EncodeBht(x, buf, sizeof(buf)) == 0);
    CHECK(EncodeBht(h, buf, 71) == 0);
    EncodeBht(h, buf, sizeof(buf));
    buf[62] = 1;
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    buf[7] = static_cast<std::uint8_t>(HitR::count);
    CHECK(!DecodeBht(buf, 72, d));
    // each of the decoder's own checks: the magic, the version, the reserved byte 63, and a field out of range in the buffer
    EncodeBht(h, buf, sizeof(buf));
    CHECK(DecodeBht(buf, 72, d));
    buf[0] ^= 1;
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    buf[3] = '2';
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    buf[4] = static_cast<std::uint8_t>(kBhtVersion + 1);
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    buf[63] = 1;
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    buf[19] = 5;  // kind
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    buf[18] = 8;  // an unknown flag (round 35 S2: 4 is kBhtMeasured)
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    detail::PutF(buf + 40, 25.0f);  // point[0] beyond 20 m
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    detail::PutF(buf + 20, std::numeric_limits<float>::quiet_NaN());  // amount
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    detail::Put32(buf + 12, 0);  // hit seq 0
    CHECK(!DecodeBht(buf, 72, d));
    EncodeBht(h, buf, sizeof(buf));
    buf[7] = static_cast<std::uint8_t>(HitR::rate);  // a hit with a result
    CHECK(!DecodeBht(buf, 72, d));
    CHECK(std::strcmp(HitRText(HitR::applied), "applied") == 0 && std::strcmp(HitRText(HitR::count), "?") == 0);
}

void TestCapability() {
    CapIn c;
    c.share_on = c.class_in = c.checks_ok = c.peer_flag = true, c.peer_age_ms = 1200;
    CHECK(Capability(c) == CapWhy::on);
    CapIn x = c;
    x.share_on = false;
    CHECK(Capability(x) == CapWhy::config);
    x = c, x.class_in = false;
    CHECK(Capability(x) == CapWhy::cls);
    x = c, x.checks_ok = false;
    CHECK(Capability(x) == CapWhy::checks);
    x = c, x.peer_flag = false;
    CHECK(Capability(x) == CapWhy::peer_none);
    x = c, x.peer_age_ms = 5000;
    CHECK(Capability(x) == CapWhy::peer_stale);
    x = c, x.peer_age_ms = -1;
    CHECK(Capability(x) == CapWhy::peer_stale);
    CHECK(Advertise(true, true, true) && !Advertise(false, true, true) && !Advertise(true, false, true) && !Advertise(true, true, false));
    CHECK(std::strcmp(CapWhyText(CapWhy::on), "both games capable") == 0);
}

GuestIn Eligible() {
    GuestIn g;
    g.shared = g.paired = g.realized = true;
    g.frame_age_ms = 120, g.host_dist_m = 3;
    return g;
}
void TestGuest() {
    // entry
    GuestIn g = Eligible();
    CHECK(GuestStep(g).v == GuestV::freeze);
    GuestIn x = g;
    x.shared = false;
    CHECK(GuestStep(x).v == GuestV::none && GuestStep(x).why == GuestWhy::not_shared);
    x = g, x.paired = false;
    CHECK(GuestStep(x).why == GuestWhy::not_paired);
    x = g, x.realized = false;
    CHECK(GuestStep(x).why == GuestWhy::unrealized);
    x = g, x.dead = true;
    CHECK(GuestStep(x).why == GuestWhy::dead);
    x = g, x.cutscene = true;
    CHECK(GuestStep(x).v == GuestV::none && GuestStep(x).why == GuestWhy::cutscene);
    x = g, x.frame_age_ms = -1;
    CHECK(GuestStep(x).why == GuestWhy::no_frame);
    x = g, x.frame_age_ms = 500;
    CHECK(GuestStep(x).why == GuestWhy::stale);
    x = g, x.host_dist_m = 251;
    CHECK(GuestStep(x).why == GuestWhy::too_far);
    x = g, x.host_dist_m = 250;
    CHECK(GuestStep(x).v == GuestV::freeze);
    x = g, x.retry_wait = true;
    CHECK(GuestStep(x).why == GuestWhy::retry_wait);
    // hidden or asleep (hers or the host's): never frozen (Occupied{1} would show and wake hers); bit 14 already set: not ours
    x = g, x.hidden = true;
    CHECK(GuestStep(x).v == GuestV::none && GuestStep(x).why == GuestWhy::hidden);
    x = g, x.game_occupied = true;
    CHECK(GuestStep(x).v == GuestV::none && GuestStep(x).why == GuestWhy::occupied);
    x = g, x.game_occupied = true, x.cutscene = true;  // a cutscene names itself first
    CHECK(GuestStep(x).why == GuestWhy::cutscene);
    // frozen
    g.frozen = true;
    CHECK(GuestStep(g).v == GuestV::place);
    x = g, x.cutscene = true, x.shared = false;  // a cutscene defers even a release
    CHECK(GuestStep(x).v == GuestV::hold && GuestStep(x).why == GuestWhy::cutscene);
    x = g, x.shared = false;
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::not_shared);
    x = g, x.paired = false;
    CHECK(GuestStep(x).v == GuestV::release);
    x = g, x.realized = false;
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::unrealized);
    x = g, x.frame_age_ms = 800;
    CHECK(GuestStep(x).v == GuestV::hold && GuestStep(x).why == GuestWhy::stale);
    x = g, x.frame_age_ms = 3000;
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::stale);
    x = g, x.frame_age_ms = -1;
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::no_frame);
    x = g, x.not_holding = true;
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::not_holding);
    x = g, x.occupied = false;
    CHECK(GuestStep(x).v == GuestV::refreeze);
    x.refreeze_ok = false;
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::refreeze_given_up);
    x = g, x.host_dist_m = 900;  // the distance is an entry rule only
    CHECK(GuestStep(x).v == GuestV::place);
    x = g, x.dead = true;        // her copy at life 1 never dies; the host's dead keeps hers frozen
    CHECK(GuestStep(x).v == GuestV::place);
    x = g, x.hidden = true, x.game_occupied = true;  // entry rules only: a frozen copy is placed
    CHECK(GuestStep(x).v == GuestV::place);
    CHECK(std::strcmp(GuestWhyText(GuestWhy::hidden), "her Cliff or the host's is hidden or asleep") == 0);
    CHECK(std::strncmp(GuestWhyText(GuestWhy::occupied), "her Cliff is already Occupied", 29) == 0);
    CHECK(std::strcmp(GuestVText(GuestV::release), "release") == 0 && std::strcmp(GuestWhyText(GuestWhy::count), "?") == 0);
}

void TestSbsAccept() {
    CHECK(SbsAccept(false, 0, 1, -1));            // the first frame
    CHECK(SbsAccept(true, 41, 42, 100));          // newer
    CHECK(!SbsAccept(true, 42, 41, 100));         // a reorder: dropped (its life would jump back)
    CHECK(!SbsAccept(true, 42, 42, 100));         // a duplicate
    CHECK(SbsAccept(true, 0xFFFFFFFFu, 0, 100));  // the wrap
    CHECK(SbsAccept(true, 0xFFFFFFF0u, 5, 100));
    CHECK(!SbsAccept(true, 5, 0xFFFFFFF0u, 100)); // before the wrap: old
    CHECK(SbsAccept(true, 5000, 1, 100));         // far behind: the host's sender restarted
    CHECK(SbsAccept(true, 42, 41, 3000));         // nothing accepted for 3 s: taken
    CHECK(!SbsAccept(true, 42, 42 - (kSbsReorderSpan - 1), 2999));
    CHECK(SbsAccept(true, 42 + kSbsReorderSpan, 42, 10));
}

void TestRefreeze() {
    RefreezeGate r;
    CHECK(r.Ok(0));
    r.Note(0);
    CHECK(!r.Ok(999) && r.Ok(1000));
    r.Note(1000);
    r.Note(2000);
    CHECK(!r.Ok(3000) && !r.Ok(9999));  // 3 within 10 s
    CHECK(r.Ok(10000));                 // the first left the window
    r.Reset();
    CHECK(r.Ok(5));
}

void TestLife() {
    CHECK(ClampLife(5000, 14000) == 5000);
    CHECK(ClampLife(0, 14000) == 1);
    CHECK(ClampLife(-20, 14000) == 1);
    CHECK(ClampLife(0.5f, 14000) == 1);
    CHECK(ClampLife(20000, 14000) == 14000);
    CHECK(ClampLife(std::numeric_limits<float>::quiet_NaN(), 14000) == -1);
    CHECK(ClampLife(10, 0) == -1);
    CHECK(GaugeDue(-1, 13999.5f) && !GaugeDue(13999, 13999.9f) && GaugeDue(13999, 13998.9f) && !GaugeDue(5, -1));
    CHECK(LifeCoef(1, 1) == 1.0 && LifeCoef(2, 3) == 6.0 && LifeCoef(0.5f, 0.5f) == 1.0 && LifeCoef(150, 1) == 100.0);
    CHECK(LifeCoef(std::numeric_limits<float>::quiet_NaN(), 1) == 100.0);
    CHECK(LethalRoom(1, 1) == 0 && LethalRoom(0, 1) == 0 && LethalRoom(101, 2) == 50.0 && LethalRoom(101, 0) == 1.0);
}

HitIn GoodHit() {
    HitIn h;
    h.shared = h.id_ok = h.realized = true;
    h.state = 1, h.phase = 1, h.dist_m = 1.3, h.attack = 0x47, h.life = 14000;
    return h;
}
void TestHitGate() {
    HitIn h = GoodHit();
    CHECK(HitGate(h) == HitR::applied);
    HitIn x = h;
    x.shared = false;
    CHECK(HitGate(x) == HitR::not_shared);
    x = h, x.id_ok = false;
    CHECK(HitGate(x) == HitR::wrong_id);
    x = h, x.realized = false;
    CHECK(HitGate(x) == HitR::unrealized);
    x = h, x.state = 2;
    CHECK(HitGate(x) == HitR::dead);
    x = h, x.phase = 3;
    CHECK(HitGate(x) == HitR::phase3);
    x = h, x.asleep = true;
    CHECK(HitGate(x) == HitR::asleep);
    x = h, x.dist_m = 8.01;
    CHECK(HitGate(x) == HitR::too_far);
    x = h, x.dist_m = 8.0;
    CHECK(HitGate(x) == HitR::applied);
    x = h, x.dist_m = std::numeric_limits<double>::quiet_NaN();
    CHECK(HitGate(x) == HitR::too_far);
    x = h, x.attack = 0x180;
    CHECK(HitGate(x) == HitR::attack);
    x = h, x.attack = 0;
    CHECK(HitGate(x) == HitR::attack);
    x = h, x.mult = 9;
    CHECK(HitGate(x) == HitR::values);
    x = h, x.part = 40;
    CHECK(HitGate(x) == HitR::values);
    x = h, x.rate_ok = false;
    CHECK(HitGate(x) == HitR::rate);
    x = h, x.life = 1;
    CHECK(HitGate(x) == HitR::lethal);
    x.lethal_allowed = true;
    CHECK(HitGate(x) == HitR::applied);
    // the rate: 10 a second
    HitRate r;
    for (int i = 0; i < 10; ++i) {
        CHECK(r.Ok(i * 10.0));
        r.Note(i * 10.0);
    }
    CHECK(!r.Ok(500) && !r.Ok(999) && r.Ok(1000));
    r.Note(1000);
    CHECK(!r.Ok(1009) && r.Ok(1010));
    r.Reset();
    CHECK(r.Ok(0));
}
}  // namespace

// ---------------------------------------------------------------- round 35 S2: the profiles (design35b 1.1-1.8), Higgs, X18
void TestProfiles() {
    const Profile* c = ProfileOf(boss::Class::cliff);
    const Profile* h = ProfileOf(boss::Class::higgs);
    CHECK(c && h && c != h);
    CHECK(!ProfileOf(boss::Class::titan) && !ProfileOf(boss::Class::quad) && !ProfileOf(boss::Class::warrior) && !ProfileOf(boss::Class::none));
    CHECK(Shareable(boss::Class::cliff) && Shareable(boss::Class::higgs) && !Shareable(boss::Class::warrior));
    CHECK(ProfileMask() == (boss::Bit(boss::Class::cliff) | boss::Bit(boss::Class::higgs)) && ProfileMask() == 0x06);
    // Cliff's profile is S1's behaviour
    CHECK(std::strcmp(c->name, "cliff") == 0 && std::strcmp(c->title, "Cliff") == 0 && c->kind == ShareKind::mirror);
    // round 47 (M13 G110): Cliff's hidden follow on (the freeze-hide fix) and his defeat held; Higgs' defeat not held here
    CHECK(c->gauge && c->lethal_guard && c->hidden_follow && !c->show_after_release && c->max_phase == 3 && c->test_attack == 0x47);
    CHECK(c->defeat_hold && !h->defeat_hold);
    CHECK(ReleaseUndoBits(*c, true, true) == 3u && ReleaseUndoBits(*c, false, false) == 3u);  // a release's own hide is always undone for Cliff
    CHECK(c->lethal == LethalRule::floor1 && c->attacks == AttackRule::sam);
    CHECK(std::strcmp(h->name, "higgs") == 0 && std::strcmp(h->title, "Higgs") == 0 && h->kind == ShareKind::mirror);
    CHECK(!h->gauge && !h->lethal_guard && h->hidden_follow && h->show_after_release && h->max_phase == 2 && h->test_attack == 0x104);
    CHECK(h->lethal == LethalRule::by_phase && h->attacks == AttackRule::higgs);
    // Higgs' attack allow-list
    for (int a : {0x104, 0x105, 0x106, 0x10B, 0x117, 0x118, 0x119, 0x11D, 0x11F, 0x124, 0x129, 0x15C}) CHECK(HiggsAttackOk(static_cast<std::uint16_t>(a)));
    for (int a : {0x47, 0x103, 0x107, 0x10A, 0x10C, 0x116, 0x11A, 0x11C, 0x120, 0x123, 0x12A, 0x15B, 0x15D, 0}) CHECK(!HiggsAttackOk(static_cast<std::uint16_t>(a)));
    CHECK(ProfileAttackOk(*h, 0x104) && !ProfileAttackOk(*h, 0x47));
    CHECK(ProfileAttackOk(*c, 0x47) == erules::AttackOk(0x47) && ProfileAttackOk(*c, 0x104) == erules::AttackOk(0x104));
    CHECK(ProfileAttackOk(*h, 0x104) == erules::AttackOk(0x104));  // the allow-list never widens AttackOk
    // phases: Cliff any, Higgs 0..2 (3 and unknown not held)
    for (int p : {-1, 0, 1, 2, 3}) CHECK(PhaseOk(*c, p));
    CHECK(PhaseOk(*h, 0) && PhaseOk(*h, 1) && PhaseOk(*h, 2) && !PhaseOk(*h, 3) && !PhaseOk(*h, -1) && !PhaseOk(*h, 0xFF));
    // X18: the amount cap; a measured amount capped, a non-damage -1
    CHECK(AmountCap(*c, 14000) == erules::kHitAmountMax && AmountCap(*h, -1) == erules::kHitAmountMax);
    Profile lk = *c;
    lk.kind = ShareKind::link, lk.amount_cap = 500.0f, lk.amount_cap_frac = 0.1f;
    CHECK(AmountCap(lk, 2000.0f) == 200.0f && AmountCap(lk, 10000.0f) == 500.0f && AmountCap(lk, -1.0f) == 500.0f && AmountCap(lk, 0.0f) == 500.0f);
    CHECK(AmountCap(lk, std::numeric_limits<float>::quiet_NaN()) == 500.0f);
    CHECK(CapMeasured(lk, 50.0f, 2000.0f) == 50.0f && CapMeasured(lk, 900.0f, 2000.0f) == 200.0f && CapMeasured(lk, 900.0f, -1.0f) == 500.0f);
    CHECK(CapMeasured(lk, 0.0f, 2000.0f) == -1.0f && CapMeasured(lk, -3.0f, 2000.0f) == -1.0f);
    CHECK(CapMeasured(lk, std::numeric_limits<float>::infinity(), 2000.0f) == -1.0f && CapMeasured(lk, std::numeric_limits<float>::quiet_NaN(), 2000.0f) == -1.0f);
    // the lethal rule: Cliff floor1 (S1's), Higgs by phase (0 / 1: only at 0; 2: as Cliff's)
    CHECK(LethalRefused(*c, false, 1.0f, 1) && !LethalRefused(*c, false, 1.5f, 1) && !LethalRefused(*c, true, 1.0f, 1) && !LethalRefused(*c, true, 0.5f, 2));
    CHECK(!LethalRefused(*h, false, 1.0f, 0) && !LethalRefused(*h, false, 0.5f, 1) && LethalRefused(*h, false, 0.0f, 0) && LethalRefused(*h, true, 0.0f, 1));
    CHECK(LethalRefused(*h, false, 1.0f, 2) && !LethalRefused(*h, false, 2.0f, 2) && !LethalRefused(*h, true, 1.0f, 2));
    CHECK(LethalRefused(*h, false, std::numeric_limits<float>::quiet_NaN(), 0) && LethalRefused(*c, false, std::numeric_limits<float>::quiet_NaN(), 1));
    // X18: BHT1's kind and flags before HitGate
    CHECK(BhtKindGate(boss::Class::cliff, 4, 0, true) == HitR::applied);
    CHECK(BhtKindGate(boss::Class::cliff, 4, 0, false) == HitR::test_off);  // a test hit needs the host's tools
    CHECK(BhtKindGate(boss::Class::cliff, 1, 0, false) == HitR::applied && BhtKindGate(boss::Class::higgs, 3, kBhtLethal, false) == HitR::applied);
    CHECK(BhtKindGate(boss::Class::higgs, 1, kBhtMeasured, true) == HitR::kind);  // a measured amount on a mirror class
    CHECK(BhtKindGate(boss::Class::warrior, 1, 0, true) == HitR::not_shared && BhtKindGate(boss::Class::none, 4, 0, false) == HitR::not_shared);
    // BST1 byte 7: what this game advertises, what the partner's carries
    CHECK(AdvertiseMask(true, 0x06, 0x06) == 0x06 && AdvertiseMask(true, 0x02, 0x06) == 0x02 && AdvertiseMask(true, 0x06, 0x02) == 0x02);
    CHECK(AdvertiseMask(false, 0x06, 0x06) == 0 && AdvertiseMask(true, 0x7F, 0x7F) == 0x06 && AdvertiseMask(true, 0, 0x06) == 0);
    CHECK(boss::ShareMaskOk(boss::kBstShareHost, AdvertiseMask(true, 0x7F, 0x7F)));
    CHECK(PeerCapable(true, boss::kBstShareReady, 0x06, boss::Class::higgs) && PeerCapable(false, boss::kBstShareHost, 0x02, boss::Class::cliff));
    CHECK(!PeerCapable(true, boss::kBstShareHost, 0x06, boss::Class::cliff));   // the host needs the guest's ready flag
    CHECK(!PeerCapable(false, boss::kBstShareReady, 0x06, boss::Class::cliff)); // the guest needs the host's
    CHECK(!PeerCapable(true, boss::kBstShareReady, 0x02, boss::Class::higgs) && !PeerCapable(true, boss::kBstShareReady, 0, boss::Class::cliff));
    // the texts: Cliff's unchanged, Higgs' own words
    CHECK(std::strcmp(HitRTextFor(HitR::wrong_id, boss::Class::cliff), "not the paired Cliff") == 0);
    CHECK(std::strcmp(HitRTextFor(HitR::wrong_id, boss::Class::higgs), "not the paired Higgs") == 0);
    CHECK(std::strcmp(HitRTextFor(HitR::lethal, boss::Class::cliff), HitRText(HitR::lethal)) == 0);
    CHECK(std::strstr(HitRTextFor(HitR::lethal, boss::Class::higgs), "phase 2") != nullptr);
    CHECK(std::strcmp(HitRTextFor(HitR::immune, boss::Class::higgs), HitRText(HitR::immune)) == 0 && std::strstr(HitRText(HitR::immune), "bit 8"));
    CHECK(std::strcmp(HitRText(HitR::count), "?") == 0 && std::strcmp(HitRText(HitR::kind), "?") != 0);
    for (unsigned w = 0; w < static_cast<unsigned>(GuestWhy::count); ++w)
        CHECK(std::strcmp(GuestWhyTextFor(static_cast<GuestWhy>(w), boss::Class::cliff), GuestWhyText(static_cast<GuestWhy>(w))) == 0);
    CHECK(std::strcmp(GuestWhyTextFor(GuestWhy::unrealized, boss::Class::higgs), "her copy is not realized") == 0);
    CHECK(std::strcmp(GuestWhyTextFor(GuestWhy::cutscene, boss::Class::higgs), "a cutscene") == 0);
    CHECK(std::strcmp(GuestWhyText(GuestWhy::phase), "a phase the share does not hold") == 0);
}
void TestHiggsGuest() {
    // entry: a phase the share does not hold (after hidden; before the frame checks)
    GuestIn g = Eligible();
    g.phase_ok = false;
    CHECK(GuestStep(g).v == GuestV::none && GuestStep(g).why == GuestWhy::phase);
    g.hidden = true;
    CHECK(GuestStep(g).why == GuestWhy::hidden);
    g = Eligible(), g.phase_ok = false, g.frame_age_ms = -1;
    CHECK(GuestStep(g).why == GuestWhy::phase);
    // frozen: held (no place, no life) while the phase is not held; the lost frame still releases
    GuestIn f = Eligible();
    f.frozen = true, f.occupied = true;
    CHECK(GuestStep(f).v == GuestV::place);
    f.phase_ok = false;
    CHECK(GuestStep(f).v == GuestV::hold && GuestStep(f).why == GuestWhy::phase);
    f.frame_age_ms = 3500;
    CHECK(GuestStep(f).v == GuestV::release && GuestStep(f).why == GuestWhy::stale);
    f.frame_age_ms = 120, f.not_holding = true;
    CHECK(GuestStep(f).v == GuestV::hold);  // the phase hold comes first
    f.cutscene = true;
    CHECK(GuestStep(f).why == GuestWhy::cutscene);
    // review fix: the phase hold ends after kPhaseHoldMs (released, not held for the rest of the fight)
    f.cutscene = false, f.not_holding = false, f.phase_bad_ms = kPhaseHoldMs - 1;
    CHECK(GuestStep(f).v == GuestV::hold && GuestStep(f).why == GuestWhy::phase);
    f.phase_bad_ms = kPhaseHoldMs;
    CHECK(GuestStep(f).v == GuestV::release && GuestStep(f).why == GuestWhy::phase);
    f.cutscene = true;
    CHECK(GuestStep(f).v == GuestV::hold && GuestStep(f).why == GuestWhy::cutscene);  // a cutscene still defers it
    // the hidden follow
    CHECK(HiddenFollow(true, false, false) == HideV::hide);
    CHECK(HiddenFollow(true, true, true) == HideV::none && HiddenFollow(true, true, false) == HideV::none);
    CHECK(HiddenFollow(false, true, true) == HideV::show);
    CHECK(HiddenFollow(false, true, false) == HideV::none);  // her game's own hide stays
    CHECK(HiddenFollow(false, false, true) == HideV::none && HiddenFollow(false, false, false) == HideV::none);
    // X7: shown after the release only for Higgs, only when hers is hidden and the host's is known visible
    const Profile& h = *ProfileOf(boss::Class::higgs);
    const Profile& c = *ProfileOf(boss::Class::cliff);
    CHECK(ShowAfterRelease(h, true, true, false));
    CHECK(!ShowAfterRelease(h, false, true, false) && !ShowAfterRelease(h, true, false, false) && !ShowAfterRelease(h, true, true, true));
    CHECK(!ShowAfterRelease(c, true, true, false));
    // review fix: the release's own restore keeps the hide it set while the host's Higgs is hidden (bit 0 left), so X7 can
    // see it; Cliff, an unknown host and a visible host undo both bits
    CHECK(ReleaseUndoBits(h, true, true) == 2u);
    CHECK(ReleaseUndoBits(h, true, false) == 3u && ReleaseUndoBits(h, false, true) == 3u && ReleaseUndoBits(c, true, true) == 3u);
    CHECK(h.amount_from_entry && !c.amount_from_entry);
    CHECK(std::strstr(HitRText(HitR::no_change), "no change") == HitRText(HitR::no_change));
}
void TestHiggsHitGate() {
    HitIn h = GoodHit();
    h.cls = boss::Class::higgs, h.attack = 0x104, h.state = 0, h.phase = 1, h.life = 900;
    CHECK(HitGate(h) == HitR::applied);
    HitIn x = h;
    x.attack = 0x47;  // Cliff's test attack: not one Higgs takes
    CHECK(HitGate(x) == HitR::attack);
    x = h, x.immune = true;
    CHECK(HitGate(x) == HitR::immune);
    x.asleep = true;
    CHECK(HitGate(x) == HitR::asleep);  // asleep before immune
    x = h, x.phase = 3;
    CHECK(HitGate(x) == HitR::phase3);
    x.phase = -1;
    CHECK(HitGate(x) == HitR::phase3);  // unknown: not held
    x = h, x.phase = 0, x.life = 0.5f;
    CHECK(HitGate(x) == HitR::applied);  // phases 0 / 1: his applier floors at 0 (the phase ends on the host)
    x.life = 0;
    CHECK(HitGate(x) == HitR::lethal);
    x = h, x.phase = 2, x.life = 1.0f;
    CHECK(HitGate(x) == HitR::lethal);
    x.lethal_allowed = true;
    CHECK(HitGate(x) == HitR::applied);
    x = h, x.amount = erules::kHitAmountMax * 2.0f;
    CHECK(HitGate(x) == HitR::values);
    // Cliff: the same gate as S1 with the new inputs at their defaults; immune never set for him
    HitIn k = GoodHit();
    CHECK(k.cls == boss::Class::cliff && HitGate(k) == HitR::applied);
    k.immune = true;
    CHECK(HitGate(k) == HitR::immune);
    k = GoodHit(), k.phase = -1;
    CHECK(HitGate(k) == HitR::applied);  // Cliff: any phase but 3
    // a class without a profile
    k = GoodHit(), k.cls = boss::Class::warrior;
    CHECK(HitGate(k) == HitR::not_shared);
}

void TestPuppetHits() {
    // the host: ours, sending a puppet, a puppet view (not shared), boss_puppet_hits on -> a puppet hit, taken
    PuppetHitTake r = PuppetHitTaken(true, true, true, true, false, true);
    CHECK(r.puppet && r.shared);
    r = PuppetHitTaken(true, true, true, true, false, false);  // boss_puppet_hits=0: seen, refused
    CHECK(r.puppet && !r.shared);
    r = PuppetHitTaken(false, true, true, true, false, true);  // not our sending boss
    CHECK(!r.puppet && !r.shared);
    r = PuppetHitTaken(true, false, true, true, false, true);  // we are not sending a puppet
    CHECK(!r.puppet && !r.shared);
    r = PuppetHitTaken(true, true, false, true, false, true);  // no view
    CHECK(!r.puppet && !r.shared);
    r = PuppetHitTaken(true, true, true, false, false, true);  // the view is not a puppet
    CHECK(!r.puppet && !r.shared);
    r = PuppetHitTaken(true, true, true, true, true, false);  // a shared copy: the shared path, not the puppet one
    CHECK(!r.puppet && r.shared);
    r = PuppetHitTaken(true, false, true, false, true, false);
    CHECK(!r.puppet && r.shared);
    // the guest
    CHECK(PuppetSendOk(true, true, false, 0x12345u, 0x12345u));
    CHECK(PuppetSendOk(true, true, false, 0xE12345u, 0x12345u));  // the 21-bit id
    CHECK(!PuppetSendOk(true, true, false, 0x12345u, 0x12346u));  // another host
    CHECK(!PuppetSendOk(true, true, false, 0, 0));               // no host id
    CHECK(!PuppetSendOk(false, true, false, 0x12345u, 0x12345u));
    CHECK(!PuppetSendOk(true, false, false, 0x12345u, 0x12345u));
    CHECK(!PuppetSendOk(true, true, true, 0x12345u, 0x12345u));  // a shared copy
}

// Round 47 (M13 G110): the host's defeat holds her copy to the section's end.
void TestDefeat() {
    const Profile& c = *ProfileOf(boss::Class::cliff);
    const Profile& h = *ProfileOf(boss::Class::higgs);
    // the host's defeat: the dead flag or state 2; a life of 0 alone is not one
    CHECK(HostDefeated(kSbsDead, 0) && HostDefeated(0, 2) && HostDefeated(kSbsDead | kSbsHidden, 2));
    CHECK(!HostDefeated(0, 0) && !HostDefeated(kSbsHidden | kSbsAsleep | kSbsPose, 1) && !HostDefeated(0, 3));
    // the latch: once, frozen, the frame of the pair, a profile that holds a defeat
    CHECK(DefeatLatch(c, true, false, true, kSbsDead, 2));
    CHECK(!DefeatLatch(c, true, true, true, kSbsDead, 2));    // latched already
    CHECK(!DefeatLatch(c, false, false, true, kSbsDead, 2));  // not frozen
    CHECK(!DefeatLatch(c, true, false, false, kSbsDead, 2));  // another boss' frame
    CHECK(!DefeatLatch(c, true, false, true, 0, 0));          // alive
    CHECK(!DefeatLatch(h, true, false, true, kSbsDead, 2));   // Higgs: not held here
    // the gauge: 0 once defeated (her copy's life stays ClampLife's 1)
    CHECK(GaugeValue(true, 1.0f) == 0.0f && GaugeValue(false, 1234.0f) == 1234.0f);
    CHECK(GaugeDue(1, GaugeValue(true, 1.0f)) && !GaugeDue(0, GaugeValue(true, 1.0f)));
    CHECK(ClampLife(0.0f, 14000.0f) == 1.0f);
    // the hide: only once his frames stop (or none), never twice
    CHECK(!DefeatHide(true, 100.0, false) && !DefeatHide(true, 2999.0, false));
    CHECK(DefeatHide(true, 3000.0, false) && DefeatHide(true, -1.0, false));
    CHECK(!DefeatHide(true, 5000.0, true) && !DefeatHide(false, 5000.0, false));
    // GuestStep in the defeat hold
    GuestIn g;
    g.frozen = true, g.shared = true, g.paired = true, g.realized = true, g.frame_age_ms = 50, g.host_dist_m = 3, g.occupied = true;
    g.connected = true, g.defeated = true, g.defeat_ms = 1000;
    CHECK(GuestStep(g).v == GuestV::place && GuestStep(g).why == GuestWhy::defeated);  // his death as he plays it
    GuestIn x = g;
    x.frame_age_ms = 3000;  // his frames stopped: held, never released for it
    CHECK(GuestStep(x).v == GuestV::hold && GuestStep(x).why == GuestWhy::defeated);
    x = g, x.frame_age_ms = -1;
    CHECK(GuestStep(x).v == GuestV::hold);
    x = g, x.frame_age_ms = 600;  // a late frame: held where it is
    CHECK(GuestStep(x).v == GuestV::hold);
    x = g, x.shared = false;  // his Cliff gone from the pair: held
    CHECK(GuestStep(x).v == GuestV::hold && GuestStep(x).why == GuestWhy::defeated);
    x = g, x.paired = false;
    CHECK(GuestStep(x).v == GuestV::hold);
    x = g, x.phase_ok = false, x.phase_bad_ms = 10000;  // the phase rule does not release a defeat hold
    CHECK(GuestStep(x).v != GuestV::release);
    x = g, x.not_holding = true;  // never released for not holding (his body may fall or be moved by the end)
    CHECK(GuestStep(x).v == GuestV::hold);
    x = g, x.occupied = false;  // Occupied dropped: frozen again, never given up
    CHECK(GuestStep(x).v == GuestV::refreeze);
    x.refreeze_ok = false;
    CHECK(GuestStep(x).v == GuestV::hold && GuestStep(x).why == GuestWhy::defeated);
    x = g, x.cutscene = true, x.connected = false;  // a cutscene still defers everything
    CHECK(GuestStep(x).v == GuestV::hold && GuestStep(x).why == GuestWhy::cutscene);
    x = g, x.connected = false, x.shared = false;  // the link's loss releases it
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::link_lost);
    x = g, x.realized = false;  // her copy unloaded
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::unrealized);
    x = g, x.defeat_ms = kDefeatHoldMaxMs;
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::defeat_max);
    x = g, x.defeat_ms = kDefeatHoldMaxMs - 1, x.frame_age_ms = 60000;
    CHECK(GuestStep(x).v == GuestV::hold);
    // not frozen: the defeat flag changes nothing (entry rules only)
    x = g, x.frozen = false, x.defeated = true;
    CHECK(GuestStep(x).v == GuestV::freeze);
    // without the hold, a frozen copy whose frames stop is released as before
    x = g, x.defeated = false, x.frame_age_ms = 3000;
    CHECK(GuestStep(x).v == GuestV::release && GuestStep(x).why == GuestWhy::stale);
    // the texts
    CHECK(std::strcmp(GuestWhyText(GuestWhy::defeated), "the host's Cliff is defeated (held to the section's end)") == 0);
    CHECK(std::strcmp(GuestWhyText(GuestWhy::link_lost), "the link is down") == 0);
    CHECK(std::strcmp(GuestWhyText(GuestWhy::defeat_max), "the defeat hold ran 5 min") == 0);
    CHECK(std::strcmp(GuestWhyTextFor(GuestWhy::defeated, boss::Class::higgs), "the host's boss is defeated (held to the section's end)") == 0);
    CHECK(std::strcmp(GuestWhyText(GuestWhy::count), "?") == 0);
}

int main() {
    TestYaw();
    TestSbs();
    TestBht();
    TestCapability();
    TestGuest();
    TestSbsAccept();
    TestRefreeze();
    TestLife();
    TestHitGate();
    TestProfiles();
    TestHiggsGuest();
    TestHiggsHitGate();
    TestPuppetHits();
    TestDefeat();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
