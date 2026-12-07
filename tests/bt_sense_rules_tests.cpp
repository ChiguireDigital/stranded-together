// BTs that sense the partner, the pure part (native/mod/bt_sense_rules.hpp; round 46 M12 G103 / G104). No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bt_sense_rules.hpp"

using namespace st::btrules;
using namespace st::btrules::sense;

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

SenseIn Base() {
    SenseIn in;
    in.partner_ok = true, in.partner_fresh = true, in.pos_ok = true;
    in.dist_m = 9.3, in.trigger_m = 20.0, in.state = 0, in.flags = 0x00090200u, in.health = 1.0f;
    return in;
}

void TestSense() {
    // the round 28 P3 case, on her body: 9.3 m from 40AB1A93 (trigger about 20 m), state 0, its idle flags
    CHECK(Sense(Base()).on);
    SenseIn in = Base();
    in.state = 2;  // a realized copy senses too (the mirror needs state 2)
    CHECK(Sense(in).on);
    in.state = 1;
    CHECK(!Sense(in).on);
    in = Base(), in.loading = true;
    CHECK(!Sense(in).on && std::strcmp(Sense(in).why, "a load") == 0);
    in = Base(), in.not_playing = "a cutscene";
    CHECK(!Sense(in).on && std::strcmp(Sense(in).why, "a cutscene") == 0);
    in = Base(), in.partner_ok = false;
    CHECK(!Sense(in).on);
    in = Base(), in.partner_fresh = false;
    CHECK(!Sense(in).on && std::strstr(Sense(in).why, "1 s") != nullptr);
    in = Base(), in.pos_ok = false;
    CHECK(!Sense(in).on);
    in = Base(), in.flags |= kFlagDead;
    CHECK(!Sense(in).on && std::strcmp(Sense(in).why, "dead") == 0);
    in = Base(), in.health = 0.0f;
    CHECK(!Sense(in).on);
    in = Base(), in.health = std::nanf("");  // unknown health is not dead
    CHECK(Sense(in).on);
    in = Base(), in.flags |= kFlagSkipNear;  // the game's own near test skips it: so does ours
    CHECK(!Sense(in).on && std::strstr(Sense(in).why, "0x400000") != nullptr);
    in = Base(), in.trigger_m = -1;
    CHECK(!Sense(in).on);
    in = Base(), in.trigger_m = std::nan("");
    CHECK(!Sense(in).on);
    in = Base(), in.dist_m = -1;
    CHECK(!Sense(in).on);
    // the edge and the hysteresis: on at <= trigger, kept to trigger + 2 m, released beyond
    in = Base(), in.dist_m = 20.0;
    CHECK(Sense(in).on);
    in.dist_m = 20.5;
    CHECK(!Sense(in).on && std::strstr(Sense(in).why, "beyond its trigger radius") != nullptr);
    in.was = true;
    CHECK(Sense(in).on);
    in.dist_m = 22.0;
    CHECK(Sense(in).on);
    in.dist_m = 22.01;
    CHECK(!Sense(in).on && std::strstr(Sense(in).why, "+ 2 m") != nullptr);
}

void TestTrack() {
    TrackTable t;
    Track* a = t.Get(0x11, 0x40AB1A93, 0);
    CHECK(a && a->used && !a->on && t.Find(0x11, 0x40AB1A93) == a);
    CHECK(TrackStep(*a, true, 100) == 1 && a->on && a->since_ms == 100);
    CHECK(TrackStep(*a, true, 200) == 0 && a->seen_ms == 200);
    CHECK(t.OnCount() == 1);
    CHECK(TrackStep(*a, false, 300) == -1 && !a->on && t.OnCount() == 0);
    CHECK(t.Get(0x11, 0x40AB1A93, 400) == a);  // the same record
    // fill every slot sensing: no slot is taken from a sensing one
    TrackTable f;
    for (unsigned i = 0; i < kTrackMax; ++i) {
        Track* x = f.Get(1, 100 + i, i);
        CHECK(x != nullptr);
        if (x) TrackStep(*x, true, i);
    }
    CHECK(f.Get(1, 999, 50) == nullptr && f.OnCount() == kTrackMax);
    TrackStep(*f.Find(1, 105), false, 60);
    Track* y = f.Get(1, 999, 70);
    CHECK(y != nullptr && y->loc == 999 && f.Find(1, 105) == nullptr);
    f.Clear();
    CHECK(f.OnCount() == 0 && f.Find(1, 999) == nullptr);
}

BtsHgz Msg2() {
    BtsHgz m;
    m.sender_ms = 123456, m.flags = 0, m.near_n = 5;
    m.her[0] = -978.0f, m.her[1] = 58.0f, m.her[2] = 300.5f;
    m.n = 2;
    m.e[0].field = 0xDBE6C47Cu, m.e[0].loc = 0x40AB1A93u, m.e[0].pos[0] = -983.6f, m.e[0].pos[1] = 58.1f, m.e[0].pos[2] = 301.0f;
    m.e[0].bits = kHgSensesHer | kHgRealized, m.e[0].state = 2, m.e[0].dist_dm = 56;
    m.e[1].field = 0xDBE6C47Cu, m.e[1].loc = 0x12345678u, m.e[1].pos[0] = -1000.0f, m.e[1].pos[1] = 70.0f, m.e[1].pos[2] = 299.0f;
    m.e[1].bits = kHgNearHost, m.e[1].state = 0, m.e[1].dist_dm = 250;
    return m;
}

void TestCodec() {
    std::uint8_t b[kBtsMaxSize];
    BtsHgz m = Msg2();
    const std::size_t n = EncodeHgz(77, m, b, sizeof(b));
    CHECK(n == kBtsHgzBase + 2 * kBtsHgzEntry && n == 80);
    BtsHeader h;
    CHECK(DecodeBtsHeader(b, n, h) && h.type == kBtsHgz && h.n == 2 && h.seq == 77);
    BtsHgz r;
    CHECK(DecodeHgz(b, n, r));
    CHECK(r.sender_ms == 123456 && r.flags == 0 && r.near_n == 5 && r.n == 2 && r.her[0] == -978.0f && r.her[2] == 300.5f);
    CHECK(r.e[0].field == 0xDBE6C47Cu && r.e[0].loc == 0x40AB1A93u && r.e[0].bits == (kHgSensesHer | kHgRealized) && r.e[0].state == 2 &&
          r.e[0].dist_dm == 56 && r.e[0].pos[1] == 58.1f);
    CHECK(r.e[1].loc == 0x12345678u && r.e[1].bits == kHgNearHost && r.e[1].dist_dm == 250);
    // strict: a size off by one, another type, a bad bit, a bad flag, a non-zero pad, NaN, near_n below n
    CHECK(!DecodeHgz(b, n - 1, r));
    CHECK(!DecodeHgz(b, n + 1, r));
    std::uint8_t c[kBtsMaxSize];
    std::memcpy(c, b, n);
    c[4] = kBtsGzst2;
    CHECK(!DecodeHgz(c, n, r));
    std::memcpy(c, b, n);
    c[kBtsHgzBase + 20] = 0x10;  // entry 0's bits
    CHECK(!DecodeHgz(c, n, r));
    std::memcpy(c, b, n);
    c[16] = 8;  // flags (4 is kHfHunt since round 47 M13 D3)
    CHECK(!DecodeHgz(c, n, r));
    std::memcpy(c, b, n);
    c[17] = 1;  // pad
    CHECK(!DecodeHgz(c, n, r));
    std::memcpy(c, b, n);
    c[18] = 1, c[19] = 0;  // near_n 1 < n 2
    CHECK(!DecodeHgz(c, n, r));
    std::memcpy(c, b, n);
    const float nan = std::nanf("");
    std::memcpy(c + kBtsHgzBase + 8, &nan, 4);  // entry 0's x
    CHECK(!DecodeHgz(c, n, r));
    // the encoder refuses what the decoder would
    BtsHgz bad = Msg2();
    bad.e[1].bits = 0x20;
    CHECK(EncodeHgz(1, bad, b, sizeof(b)) == 0);
    bad = Msg2(), bad.flags = 8;
    CHECK(EncodeHgz(1, bad, b, sizeof(b)) == 0);
    bad = Msg2(), bad.her[1] = nan;
    CHECK(EncodeHgz(1, bad, b, sizeof(b)) == 0);
    bad = Msg2(), bad.n = kBtsHgzMax + 1;
    CHECK(EncodeHgz(1, bad, b, sizeof(b)) == 0);
    CHECK(EncodeHgz(1, Msg2(), b, kBtsHgzBase + kBtsHgzEntry) == 0);  // too small a buffer
    // the end message: n 0, flag end; a full one: 8 entries, 224 B, within the link's 256 B BTS1 slot
    BtsHgz end;
    end.flags = kHfEnd;
    const std::size_t en = EncodeHgz(2, end, b, sizeof(b));
    CHECK(en == kBtsHgzBase && DecodeHgz(b, en, r) && r.n == 0 && (r.flags & kHfEnd));
    BtsHgz full = Msg2();
    full.n = kBtsHgzMax, full.near_n = 30;
    for (unsigned i = 2; i < kBtsHgzMax; ++i) full.e[i] = full.e[1], full.e[i].loc = 0x1000 + i;
    const std::size_t fn = EncodeHgz(3, full, b, sizeof(b));
    CHECK(fn == 224 && fn <= kBtsMaxSize && DecodeHgz(b, fn, r) && r.n == kBtsHgzMax && r.e[7].loc == 0x1007);
    // an older build's header decoder knew 1..16 only: 17 is new (sent only to a kCap2BtSense guest)
    static_assert(kBtsHgz == 17 && kBtsHgz == kBtsRespawn + 1, "HGZ is BTS1 type 17");
}

void TestHere() {
    CHECK(HereOf(false, false) == Here::unknown && HereOf(false, true) == Here::unknown);
    CHECK(HereOf(true, true) == Here::live && HereOf(true, false) == Here::host_only);
    CHECK(std::strstr(HereText(Here::host_only), "host only") != nullptr);
    // the line: a rise, her own copy not sensing her, 30 s since the last
    CHECK(SenseNoticeWant(true, false, 100000, -1e18));
    CHECK(!SenseNoticeWant(false, false, 100000, -1e18));
    CHECK(!SenseNoticeWant(true, true, 100000, -1e18));
    CHECK(!SenseNoticeWant(true, false, 100000, 80000));
    CHECK(SenseNoticeWant(true, false, 110000, 80000));
}

void TestEpisode() {
    Episode ep;
    CHECK(EpisodeStep(ep, false, 0) == 0 && !ep.on);
    CHECK(EpisodeStep(ep, true, 1000) == 1 && ep.on && ep.n == 1 && ep.start_ms == 1000);
    CHECK(EpisodeStep(ep, true, 2000) == 0);
    CHECK(EpisodeStep(ep, false, 6000) == 0 && ep.on);   // 4 s after the last: held
    CHECK(EpisodeStep(ep, true, 6500) == 0 && ep.on);    // back within the hold: the same episode
    CHECK(EpisodeStep(ep, false, 11400) == 0 && ep.on);
    CHECK(EpisodeStep(ep, false, 11500) == -1 && !ep.on);  // 5 s after the last
    CHECK(EpisodeStep(ep, true, 12000) == 1 && ep.n == 2);
}

MarkIn MBase() {
    MarkIn in;
    in.key = true, in.sandbox_guest = true, in.touch = true, in.session = true, in.episode = true, in.have_target = true;
    in.target[0] = -983.6, in.target[1] = 58.1, in.target[2] = 301.0;
    in.now_ms = 10000;
    return in;
}

void TestMark() {
    MarkIn in = MBase();
    CHECK(MarkDecide(in).act == MarkAct::add);
    in.sandbox_guest = false;  // the host or a real-save guest: never
    CHECK(MarkDecide(in).act == MarkAct::none && std::strstr(MarkDecide(in).why, "saved") != nullptr);
    in = MBase(), in.touch = false;
    CHECK(MarkDecide(in).act == MarkAct::none);
    in = MBase(), in.key = false;
    CHECK(MarkDecide(in).act == MarkAct::none);
    in = MBase(), in.episode = false;
    CHECK(MarkDecide(in).act == MarkAct::none);
    in = MBase(), in.paused = true;
    CHECK(MarkDecide(in).act == MarkAct::none);
    // shown: kept, moved at 10 m (once a second at most), removed at the episode's end, a save, the session's end, the key off
    in = MBase(), in.shown = true, in.have = true;
    for (int k = 0; k < 3; ++k) in.shown_at[k] = in.target[k];
    in.last_ms = 9000;
    CHECK(MarkDecide(in).act == MarkAct::none && std::strcmp(MarkDecide(in).why, "shown") == 0);
    in.target[0] += 9.9;
    CHECK(MarkDecide(in).act == MarkAct::none);
    in.target[0] += 0.2;
    CHECK(MarkDecide(in).act == MarkAct::move);
    in.last_ms = 9500;
    CHECK(MarkDecide(in).act == MarkAct::none);
    in = MBase(), in.shown = true, in.have = true;
    in.episode = false;
    CHECK(MarkDecide(in).act == MarkAct::remove);
    in = MBase(), in.shown = true, in.have = true, in.saving = true;
    CHECK(MarkDecide(in).act == MarkAct::remove);
    in = MBase(), in.shown = true, in.have = true, in.session = false;
    CHECK(MarkDecide(in).act == MarkAct::remove);
    in = MBase(), in.shown = true, in.have = true, in.key = false;
    CHECK(MarkDecide(in).act == MarkAct::remove);
    // gone from her pool without a remove of ours: noted, never re-added this episode (the caller pauses)
    in = MBase(), in.shown = true, in.have = false;
    CHECK(MarkDecide(in).act == MarkAct::gone);
    in.touch = false;  // her world not played: nothing is read, nothing decided
    CHECK(MarkDecide(in).act == MarkAct::none);
    CHECK(std::fabs(FlatDist(MBase().target, MBase().target)) < 1e-12);
}

void TestTexts() {
    char t[160];
    SenseText("Alex", t, sizeof(t));
    CHECK(std::strcmp(t, "A BT in Alex's world senses you") == 0);
    SenseText("", t, sizeof(t));
    CHECK(std::strcmp(t, "A BT in the host's world senses you") == 0);
    HostOnlyText("Alex", 3, t, sizeof(t));
    CHECK(std::strcmp(t, "BTs in Alex's world near you, not in yours: route D") == 0);
    HostOnlyText("Alex", -1, t, sizeof(t));
    CHECK(std::strcmp(t, "BTs in Alex's world near you, not in yours") == 0);
    PartnerSensedText("Sam", t, sizeof(t));
    CHECK(std::strcmp(t, "A BT senses Sam") == 0);
    PartnerSensedText(nullptr, t, sizeof(t));
    CHECK(std::strcmp(t, "A BT senses your partner") == 0);
    // no live counters in a line (the native notice rule): no digits
    SenseText("Alex", t, sizeof(t));
    bool digit = false;
    for (const char* p = t; *p; ++p) digit = digit || (*p >= '0' && *p <= '9');
    CHECK(!digit);
}
// Round 47 (M13 D3): a real hunt in the host's world from her body.
sense::HuntIn HuntBase() {
    sense::HuntIn in;
    in.key = true, in.host = true, in.checks_ok = true, in.peer = true;
    in.gs_ok = true, in.gs = 0;
    in.my_area = 100, in.her_area = 100;
    in.hm_ready = true, in.partner_fresh = true;
    in.episode_on = true, in.now_ms = 100000.0;
    // the G103 case: 40AB1A93 realized, her body 9.1 m from it (trigger 20 m), the host 46.7 m from it, sensing her 5.2 s
    in.senses = true, in.state = 2, in.flags = 0x90A01u, in.sensed_ms = 5200.0, in.host_dist_m = 46.7, in.trigger_m = 20.0;
    return in;
}

void TestHunt() {
    CHECK(HuntDecide(HuntBase()).go);
    CHECK(std::strstr(HuntDecide(HuntBase()).why, "5 s") != nullptr);
    sense::HuntIn in = HuntBase();
    in.sensed_ms = 4900.0;  // the dwell
    CHECK(!HuntDecide(in).go && std::strstr(HuntDecide(in).why, "less than 5 s") != nullptr);
    in.found = true;  // its own FOUND (dropped by the mirror): at once
    CHECK(HuntDecide(in).go && std::strstr(HuntDecide(in).why, "FOUND") != nullptr);
    in = HuntBase(), in.sensed_ms = kHuntDwellMs;
    CHECK(HuntDecide(in).go);
    // every guard
    auto refused = [](sense::HuntIn x, const char* part) {
        const sense::HuntOut o = HuntDecide(x);
        return !o.go && o.why && std::strstr(o.why, part) != nullptr;
    };
    in = HuntBase(), in.key = false;
    CHECK(refused(in, "bt_sense_hunt is 0"));
    in = HuntBase(), in.host = false;  // a guest never starts one
    CHECK(refused(in, "not the host"));
    in = HuntBase(), in.checks_ok = false;
    CHECK(refused(in, "byte checks"));
    in = HuntBase(), in.peer = false;
    CHECK(refused(in, "no partner hello"));
    in = HuntBase(), in.peer_real_save = true;  // never for a real-save guest
    CHECK(refused(in, "real save"));
    in = HuntBase(), in.loading = true;
    CHECK(refused(in, "a load"));
    in = HuntBase(), in.not_playing = "a cutscene";
    CHECK(refused(in, "a cutscene"));
    in = HuntBase(), in.carried = true;
    CHECK(refused(in, "carried"));
    in = HuntBase(), in.gs_ok = false;
    CHECK(refused(in, "unreadable"));
    const int hold_bits[] = {9, 12, 13, 14, 15, 22, 26, 29, 34, 42};  // Knot Space .. PlayerDied (a boss fight: 15 BossBattle, 34 HiggsFight)
    for (int b : hold_bits) {
        in = HuntBase(), in.gs = 1ull << b;
        CHECK(refused(in, "game state holds it"));
    }
    in = HuntBase(), in.gs = (1ull << 31) | (1ull << 2);  // Night, the pause menu bit: not a hold here (not_playing says the menu)
    CHECK(HuntDecide(in).go);
    const int open[] = {0, 100, 200, 300, 400};
    for (int a : open) {
        in = HuntBase(), in.my_area = a, in.her_area = a;
        CHECK(HuntDecide(in).go);
    }
    const int closed[] = {500, 510, 520, 600, 700, 1100, 1200, 1400, -1};  // the sections, Frange, the nightmares, unknown
    for (int a : closed) {
        in = HuntBase(), in.my_area = a, in.her_area = a;
        CHECK(refused(in, "not in the open world"));
    }
    in = HuntBase(), in.her_area = -1;
    CHECK(refused(in, "her area is unknown"));
    in = HuntBase(), in.her_area = 200;  // lesson 10: places compared only in the same area
    CHECK(refused(in, "another area"));
    in = HuntBase(), in.partner_down = true;
    CHECK(refused(in, "she is down"));
    in = HuntBase(), in.partner_fresh = false;  // her load: no pose frames
    CHECK(refused(in, "over 1 s old"));
    in = HuntBase(), in.partner_travelling = true;
    CHECK(refused(in, "fast travelling"));
    for (std::uint8_t k = 1; k <= 4; ++k) {
        in = HuntBase(), in.partner_trouble = k;
        CHECK(refused(in, "her own world hunts her"));
    }
    in = HuntBase(), in.partner_trouble = 5;  // kTrClear
    CHECK(HuntDecide(in).go);
    in = HuntBase(), in.hunted_here = true;  // the game's own start would MOVE his hunt to her
    CHECK(refused(in, "a hunt is up in his world"));
    in = HuntBase(), in.hm_ready = false;
    CHECK(refused(in, "+0x138"));
    in = HuntBase(), in.episode_on = false;
    CHECK(refused(in, "no sensing episode"));
    in = HuntBase(), in.episode_started = true;  // one per episode
    CHECK(refused(in, "had its hunt"));
    in = HuntBase(), in.last_start_ms = in.now_ms - kHuntGapMs + 1.0;
    CHECK(refused(in, "60 s"));
    in.last_start_ms = in.now_ms - kHuntGapMs;
    CHECK(HuntDecide(in).go);
    in = HuntBase(), in.senses = false;
    CHECK(refused(in, "no gazer senses her"));
    in = HuntBase(), in.state = 0;  // unrealized here: no AI to find anyone
    CHECK(refused(in, "not realized"));
    in = HuntBase(), in.flags |= kFlagNear;  // it senses the host's own Sam: his game decides
    CHECK(refused(in, "host's own Sam"));
    in = HuntBase(), in.host_dist_m = 24.9;  // within trigger + 5 m
    CHECK(refused(in, "host's own Sam"));
    in.host_dist_m = 25.1;
    CHECK(HuntDecide(in).go);
    in.host_dist_m = -1;  // unknown: the NEAR bit decides
    CHECK(HuntDecide(in).go);
    in = HuntBase(), in.found = true, in.peer_real_save = true;  // FOUND never overrides a guard
    CHECK(refused(in, "real save"));

    // the episode: one start each, ends 10 s after the last sensing
    HuntEpisode ep;
    CHECK(HuntEpisodeStep(ep, false, 0) == 0 && !ep.on);
    CHECK(HuntEpisodeStep(ep, true, 1000) == 1 && ep.on && ep.n == 1 && !ep.started);
    ep.started = true;
    CHECK(HuntEpisodeStep(ep, true, 2000) == 0 && ep.started);
    CHECK(HuntEpisodeStep(ep, false, 2000 + kHuntEpisodeEndMs - 1) == 0 && ep.on);
    CHECK(HuntEpisodeStep(ep, true, 5000) == 0 && ep.started);  // a gap under 10 s stays one episode (no second hunt)
    CHECK(HuntEpisodeStep(ep, false, 5000 + kHuntEpisodeEndMs) == -1 && !ep.on && !ep.started);
    CHECK(HuntEpisodeStep(ep, true, 20000) == 1 && ep.n == 2 && !ep.started);

    // HGZ's kHfHunt: encoded and decoded; an unknown flag is still refused
    BtsHgz m;
    m.sender_ms = 7, m.flags = kHfHunt, m.near_n = 1, m.her[0] = -978.f, m.her[1] = 58.f, m.her[2] = 0.f, m.n = 1;
    m.e[0].field = 0x390B7DE4u, m.e[0].loc = 0x40AB1A93u, m.e[0].pos[0] = -983.6f, m.e[0].pos[1] = 58.1f, m.e[0].bits = kHgSensesHer | kHgRealized;
    m.e[0].state = 2, m.e[0].dist_dm = 91;
    std::uint8_t b[kBtsMaxSize];
    const std::size_t n = EncodeHgz(3, m, b, sizeof(b));
    BtsHgz got;
    CHECK(n > 0 && DecodeHgz(b, n, got) && got.flags == kHfHunt && got.n == 1 && got.e[0].loc == 0x40AB1A93u);
    m.flags = static_cast<std::uint8_t>(kHfHunt | sense::kHfTest);
    CHECK(EncodeHgz(3, m, b, sizeof(b)) > 0);
    m.flags = 8;
    CHECK(EncodeHgz(3, m, b, sizeof(b)) == 0);
    m.flags = kHfHunt;
    const std::size_t n2 = EncodeHgz(3, m, b, sizeof(b));
    b[kBtsHeader + 4] = 8;  // the flags byte: an unknown flag
    CHECK(n2 > 0 && !DecodeHgz(b, n2, got));

    // the texts (no counters)
    char t[128];
    HuntHostText("Fragile", t, sizeof(t));
    CHECK(std::strcmp(t, "BTs found Fragile") == 0);
    HuntHostText("", t, sizeof(t));
    CHECK(std::strcmp(t, "BTs found your partner") == 0);
    HuntHerText("Alex", t, sizeof(t));
    CHECK(std::strcmp(t, "BTs in Alex's world found you") == 0);
    HuntHerText(nullptr, t, sizeof(t));
    CHECK(std::strcmp(t, "BTs in the host's world found you") == 0);
}

// round 48 (M13 D3 carry-over): the hold that makes the hunt from her body last
sense::HoldIn HoldBase() {
    sense::HoldIn in;
    in.key = true, in.checks_ok = true, in.crowd = true, in.kind = 0;
    in.target = 0x00000005u, in.orig = 0x00000005u;  // a type-0 id (the player)
    in.link = true, in.partner_age_ms = 100, in.same_area = true;
    in.her_dist_m = 1.0, in.radius_m = 3.0;
    return in;
}
void TestHold() {
    static_assert(kCrowdNoTarget == kActorNone, "the crowd's no-actor id is the registry's");
    CHECK(HoldTargetIsPlayer(0x5u) && HoldTargetIsPlayer(0x1FFFu));
    CHECK(!HoldTargetIsPlayer(kCrowdNoTarget) && !HoldTargetIsPlayer((8u << 13) | 5u) && !HoldTargetIsPlayer((0x10u << 13) | 1u));
    CHECK(std::fabs(HoldReachM(3.0) - 25.0) < 1e-9 && std::fabs(HoldReachM(40.0) - 45.0) < 1e-9 && std::fabs(HoldReachM(NAN) - 25.0) < 1e-9);
    // the start
    CHECK(HoldStep(HoldBase()).act == HoldAct::hold);
    sense::HoldIn in = HoldBase();
    in.kind = 2;  // gold
    CHECK(HoldStep(in).act == HoldAct::hold);
    auto none = [](sense::HoldIn x, const char* part) {
        const sense::HoldOut o = HoldStep(x);
        return o.act == HoldAct::none && std::strstr(o.why, part) != nullptr;
    };
    in = HoldBase(), in.key = false;
    CHECK(none(in, "bt_sense_hunt_hold is 0"));
    in = HoldBase(), in.checks_ok = false;
    CHECK(none(in, "byte checks"));
    in = HoldBase(), in.crowd = false;
    CHECK(none(in, "not listed yet"));
    in = HoldBase(), in.kind = 3;
    CHECK(none(in, "kind 3 / 4"));
    in = HoldBase(), in.kind = 4;
    CHECK(none(in, "kind 3 / 4"));
    in = HoldBase(), in.kind = -1;
    CHECK(none(in, "kind 3 / 4"));
    in = HoldBase(), in.target = kCrowdNoTarget;  // already "no actor": not the game's player id
    CHECK(none(in, "not the player id"));
    in = HoldBase(), in.target = 0x7u;  // another id than the one read at the start
    CHECK(none(in, "not the player id"));
    in = HoldBase(), in.target = in.orig = (0x10u << 13) | 1u;  // his vehicle's id: not a type-0 id
    CHECK(none(in, "not the player id"));
    in = HoldBase(), in.released = true;
    CHECK(none(in, "let go already"));
    in = HoldBase(), in.partner_down = true;
    CHECK(none(in, "not here now"));
    in = HoldBase(), in.partner_age_ms = kHoldStaleMs + 1;
    CHECK(none(in, "not here now"));
    in = HoldBase(), in.same_area = false;
    CHECK(none(in, "not here now"));
    in = HoldBase(), in.link = false;
    CHECK(none(in, "not here now"));
    in = HoldBase(), in.loading = true;
    CHECK(none(in, "not here now"));
    in = HoldBase(), in.her_dist_m = -1;
    CHECK(none(in, "outside the crowd's reach"));
    in = HoldBase(), in.her_dist_m = 25.1;  // radius 3: the 20 m floor + 5
    CHECK(none(in, "outside the crowd's reach"));
    in = HoldBase(), in.her_dist_m = 24.9;
    CHECK(HoldStep(in).act == HoldAct::hold);
    in = HoldBase(), in.radius_m = 40, in.her_dist_m = 44.9;
    CHECK(HoldStep(in).act == HoldAct::hold);
    // held
    auto held = [] {
        sense::HoldIn x = HoldBase();
        x.held = true, x.target = kCrowdNoTarget, x.held_ms = 1000;
        return x;
    };
    CHECK(HoldStep(held()).act == HoldAct::none && std::strcmp(HoldStep(held()).why, "held") == 0);
    auto act = [](sense::HoldIn x, HoldAct a, const char* part) {
        const sense::HoldOut o = HoldStep(x);
        return o.act == a && std::strstr(o.why, part) != nullptr;
    };
    in = held(), in.crowd = false;  // the game ended it: no write
    CHECK(act(in, HoldAct::drop, "crowd is gone"));
    in = held(), in.target = 0x5u;  // the game wrote it: its value stays
    CHECK(act(in, HoldAct::drop, "another target"));
    in = held(), in.loading = true;
    CHECK(act(in, HoldAct::drop, "a load"));
    in = held(), in.crowd = false, in.loading = true;  // gone wins
    CHECK(act(in, HoldAct::drop, "crowd is gone"));
    in = held(), in.key = false;
    CHECK(act(in, HoldAct::release, "hold is off"));
    in = held(), in.checks_ok = false;
    CHECK(act(in, HoldAct::release, "hold is off"));
    in = held(), in.link = false;
    CHECK(act(in, HoldAct::release, "no link"));
    in = held(), in.partner_down = true;
    CHECK(act(in, HoldAct::release, "she is down"));
    in = held(), in.partner_age_ms = kHoldStaleMs + 1;
    CHECK(act(in, HoldAct::release, "over 3 s old"));
    in = held(), in.partner_age_ms = kHoldStaleMs;
    CHECK(HoldStep(in).act == HoldAct::none);
    in = held(), in.same_area = false;
    CHECK(act(in, HoldAct::release, "another area"));
    in = held(), in.her_dist_m = -1;
    CHECK(act(in, HoldAct::release, "unknown"));
    in = held(), in.her_dist_m = 25.5;
    CHECK(act(in, HoldAct::release, "left the crowd's reach"));
    in = held(), in.radius_m = 60, in.her_dist_m = 50;  // a grown crowd keeps her
    CHECK(HoldStep(in).act == HoldAct::none);
    in = held(), in.held_ms = kHoldMaxMs;
    CHECK(act(in, HoldAct::release, "2 min"));
    in = held(), in.held_ms = kHoldMaxMs - 1;
    CHECK(HoldStep(in).act == HoldAct::none);
    // the 3 s rule for the info-log lines and kHfHunt
    CHECK(!HuntLasted(0) && !HuntLasted(300) && !HuntLasted(kHuntLastsMs - 1) && HuntLasted(kHuntLastsMs) && HuntLasted(60000));
}
}  // namespace

int main() {
    TestSense();
    TestTrack();
    TestCodec();
    TestHere();
    TestEpisode();
    TestMark();
    TestTexts();
    TestHunt();
    TestHold();
    std::printf("bt_sense_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
