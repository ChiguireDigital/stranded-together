// The Hey relay, the pure part (native/mod/hey_rules.hpp; round 42 M7 G60 follow-up). No game.
#include <cstdio>
#include <cstring>

#include "hey_rules.hpp"

using namespace st::heyrules;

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

// The game's own situation hash (audio_probe.cpp SituationHash): CRC-32C, init 0, no final xor, & 0x7FFFFFFF.
std::uint32_t Crc(const char* s) {
    std::uint32_t c = 0;
    for (; *s; ++s) {
        c ^= static_cast<std::uint8_t>(*s);
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0x82F63B78u : c >> 1;
    }
    return c & 0x7FFFFFFFu;
}

HeyMsg Shout() {
    HeyMsg m;
    m.flags = kFromHost | kSam;
    m.seq = 0x01020304u;
    m.hash = kOnFoot[2];
    m.sender_ms = 0xA0B0C0D0u;
    return m;
}

void TestTables() {
    for (std::uint32_t h : kOnFoot) CHECK(PathOf(h) == Path::on_foot && HashOk(h));
    for (std::uint32_t h : kOnFootAlt) CHECK(PathOf(h) == Path::on_foot_alt && HashOk(h));
    for (std::uint32_t h : kGesture) CHECK(PathOf(h) == Path::gesture && HashOk(h));
    CHECK(PathOf(kZipline) == Path::zipline);
    CHECK(PathOf(0) == Path::none && !KnownShout(0x12345678u));
    CHECK(KnownShout(kOnFoot[0]) && KnownShout(kZipline));
    CHECK(IndexOf(kOnFoot[3]) == 3 && IndexOf(kOnFootAlt[1]) == 1 && IndexOf(kGesture[11]) == 11 && IndexOf(kZipline) == 0);
    CHECK(IndexOf(1) == -1);
    CHECK(std::strcmp(PathText(Path::zipline), "the call on a zipline") == 0);
    CHECK(std::strcmp(PathText(Path::none), "not a shout") == 0);
    // all 21 distinct
    std::uint32_t all[21];
    int n = 0;
    for (std::uint32_t h : kOnFoot) all[n++] = h;
    for (std::uint32_t h : kOnFootAlt) all[n++] = h;
    for (std::uint32_t h : kGesture) all[n++] = h;
    all[n++] = kZipline;
    bool distinct = true;
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) distinct = distinct && all[i] != all[j];
    CHECK(n == 21 && distinct);
    // the situation hash is the game's (a known name: audio_probe's kSituations)
    CHECK(Crc("") == 0);
    CHECK(Crc("a") != 0 && Crc("a") <= 0x7FFFFFFFu);
}

void TestCodec() {
    std::uint8_t b[64];
    const HeyMsg m = Shout();
    CHECK(Encode(m, b, sizeof(b)) == kSize);
    CHECK(std::memcmp(b, "HEY1", 4) == 0);
    CHECK(b[4] == (kFromHost | kSam) && b[5] == 0 && b[6] == 0 && b[7] == 0);
    CHECK(b[8] == 0x04 && b[11] == 0x01);  // little-endian seq
    CHECK(Get32(b + 12) == kOnFoot[2] && Get32(b + 16) == 0xA0B0C0D0u);
    HeyMsg r;
    CHECK(Decode(b, kSize, r));
    CHECK(r.flags == m.flags && r.seq == m.seq && r.hash == m.hash && r.sender_ms == m.sender_ms);
    // every flag combination round-trips
    for (unsigned f = 0; f <= kFlagMask; ++f) {
        HeyMsg x = m;
        x.flags = static_cast<std::uint8_t>(f);
        HeyMsg y;
        CHECK(Encode(x, b, sizeof(b)) == kSize && Decode(b, kSize, y) && y.flags == f);
    }
    // refused on encode
    CHECK(Encode(m, b, kSize - 1) == 0);
    CHECK(Encode(m, nullptr, 64) == 0);
    HeyMsg bad = m;
    bad.flags = 0x10;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    bad = m, bad.hash = 0;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    bad = m, bad.hash = 0x80000000u;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    // refused on decode
    Encode(m, b, sizeof(b));
    CHECK(!Decode(b, kSize - 1, r));
    CHECK(!Decode(b, kSize + 1, r));
    CHECK(!Decode(nullptr, kSize, r));
    std::uint8_t c[kSize];
    std::memcpy(c, b, kSize), c[3] = '2';
    CHECK(!Decode(c, kSize, r));
    std::memcpy(c, b, kSize), c[4] = 0x10;
    CHECK(!Decode(c, kSize, r));
    for (int i = 5; i < 8; ++i) {
        std::memcpy(c, b, kSize), c[i] = 1;
        CHECK(!Decode(c, kSize, r));
    }
    std::memcpy(c, b, kSize), Put32(c + 12, 0);
    CHECK(!Decode(c, kSize, r));
    std::memcpy(c, b, kSize), Put32(c + 12, 0x80000001u);
    CHECK(!Decode(c, kSize, r));
    // an unknown (in range) hash decodes: Decide refuses it
    std::memcpy(c, b, kSize), Put32(c + 12, 0x12345678u);
    CHECK(Decode(c, kSize, r) && r.hash == 0x12345678u);
    // the PNG1 / other tags are not HEY1
    std::memcpy(c, b, kSize), std::memcpy(c, "PNG1", 4);
    CHECK(!Decode(c, kSize, r));
}

void TestGate() {
    CHECK(GateOf(0, true) == Gate::off_solo);
    CHECK(GateOf(3, true) == Gate::off_solo);
    CHECK(GateOf(1, false) == Gate::off_ini);
    CHECK(GateOf(2, false) == Gate::off_ini);
    CHECK(GateOf(1, true) == Gate::on && GateOf(2, true) == Gate::on);
    CHECK(std::strncmp(GateText(Gate::on), "on:", 3) == 0);
    CHECK(std::strcmp(GateText(Gate::off_ini), "off (hey_relay=0)") == 0);
}

void TestSender() {
    CHECK(SendAllowed(-1e18, 0));
    CHECK(!SendAllowed(1000, 2999));
    CHECK(SendAllowed(1000, 3000));
    CHECK(FlagsOf(true, true, false, false) == (kFromHost | kSam));
    CHECK(FlagsOf(false, false, true, true) == (kVoiceSync | kDev));
    CHECK(FlagsOf(false, false, false, false) == 0);
}

void TestDecide() {
    Rx r;
    HeyMsg m = Shout();
    m.seq = 1;
    CHECK(Decide(r, m, 7, false, 10000) == Verdict::play);
    CHECK(r.last_play_ms == 10000);
    // the same seq again: a duplicate (never played twice)
    CHECK(Decide(r, m, 7, false, 20000) == Verdict::dup);
    // an older one: a duplicate
    m.seq = 0;
    CHECK(Decide(r, m, 7, false, 20000) == Verdict::dup);
    // a newer one within 1.5 s of the last played: the rate
    m.seq = 2;
    CHECK(Decide(r, m, 7, false, 11499) == Verdict::rate);
    CHECK(r.last_play_ms == 10000);
    m.seq = 3;
    CHECK(Decide(r, m, 7, false, 11500) == Verdict::play);
    // a new link session: its seq 1 plays (not a duplicate)
    m.seq = 1;
    CHECK(Decide(r, m, 8, false, 20000) == Verdict::play);
    // not Sam: never played (and the seq is consumed: a resend is a duplicate)
    m.seq = 2, m.flags = kFromHost;
    CHECK(Decide(r, m, 8, false, 30000) == Verdict::not_sam);
    CHECK(Decide(r, m, 8, false, 30000) == Verdict::dup);
    // voice_sync on both: the STS1 plays it, not this
    m.seq = 3, m.flags = kSam | kVoiceSync;
    CHECK(Decide(r, m, 8, true, 40000) == Verdict::voice_sync);
    // the sender has voice_sync=1 but this game does not: played here (no STS1 is played)
    m.seq = 4;
    CHECK(Decide(r, m, 8, false, 40000) == Verdict::play);
    // this game has voice_sync=1 but the sender does not (no STS1 sent): played here
    m.seq = 5, m.flags = kSam;
    CHECK(Decide(r, m, 8, true, 50000) == Verdict::play);
    // an unknown hash
    m.seq = 6, m.hash = 0x12345678u;
    CHECK(Decide(r, m, 8, false, 60000) == Verdict::unknown);
    // the zipline's
    m.seq = 7, m.hash = kZipline;
    CHECK(Decide(r, m, 8, false, 60000) == Verdict::play);
    // seq wraps
    Rx w;
    m.seq = 0xFFFFFFFFu, m.hash = kOnFoot[0];
    CHECK(Decide(w, m, 1, false, 0) == Verdict::play);
    m.seq = 0;
    CHECK(Decide(w, m, 1, false, 5000) == Verdict::play);
    const Verdict all[] = {Verdict::play, Verdict::dup, Verdict::unknown, Verdict::not_sam, Verdict::voice_sync, Verdict::rate};
    for (Verdict v : all) CHECK(VerdictText(v) && VerdictText(v)[0]);
}

// Round 45 (the user's decision (d)): a Fragile-suit partner's call plays Fragile's "Hey Sam.", never the shout situation.
void TestFragile() {
    Rx r;
    HeyMsg m = Shout();
    m.flags = 0;  // the guest, not Sam (a Fragile guest's real shout)
    m.seq = 1;
    CHECK(Decide(r, m, 3, false, true, 10000) == Verdict::fragile);
    m.seq = 2;  // under 1.5 s after it: the rate gate holds for her line too
    CHECK(Decide(r, m, 3, false, true, 11000) == Verdict::rate);
    m.seq = 3;
    CHECK(Decide(r, m, 3, false, true, 11500) == Verdict::fragile);
    CHECK(Decide(r, m, 3, false, true, 20000) == Verdict::dup);  // the same seq again
    m.seq = 4;  // not a Fragile body: the old rule (her shout is Sam's voice, not played)
    CHECK(Decide(r, m, 3, false, false, 20000) == Verdict::not_sam);
    m.seq = 5, m.flags = kSam | kVoiceSync;  // flagged Sam (the hey 2 1 test) with voice_sync on both: her body still gets her line
    CHECK(Decide(r, m, 3, true, true, 30000) == Verdict::fragile);
    m.seq = 6;  // the same message without a Fragile body: the STS1 talk plays it
    CHECK(Decide(r, m, 3, true, false, 40000) == Verdict::voice_sync);
    m.seq = 7, m.hash = 0x12345678u;  // an unknown hash is refused before the body is looked at
    CHECK(Decide(r, m, 3, false, true, 50000) == Verdict::unknown);
    // the 5-argument form is the round-42 rule (no Fragile body)
    Rx w;
    m.seq = 1, m.hash = kOnFoot[0], m.flags = 0;
    CHECK(Decide(w, m, 1, false, 0) == Verdict::not_sam);
    CHECK(std::strstr(VerdictText(Verdict::fragile), "Hey Sam.") != nullptr);
    static_assert(kVerdicts == static_cast<int>(Verdict::fragile) + 1, "the verdict count");

    // the sentence: path and GUID (bytes_le of e2369193-9b86-eb43-9d75-4de548a3ce94: the wem name's 939136e2-869b-43eb-...)
    CHECK(std::strcmp(kFragileHeyCore, "localized/sentences/ds_lines_mission/lines_m00210/sentences") == 0);
    const std::uint8_t g[16] = {0x93, 0x91, 0x36, 0xE2, 0x86, 0x9B, 0x43, 0xEB, 0x9D, 0x75, 0x4D, 0xE5, 0x48, 0xA3, 0xCE, 0x94};
    CHECK(IsFragileHey(g));
    std::uint8_t h[16];
    std::memcpy(h, g, 16);
    h[15] ^= 1;
    CHECK(!IsFragileHey(h));
    CHECK(!IsFragileHey(nullptr));
}

void TestLine() {
    // idle: nothing to do until a call comes
    Line l;
    CHECK(LineStep(l, false, 0) == LineAct::none && l.phase == LinePhase::idle);
    // a call: load, wait for it, play on the tick it is there
    CHECK(LineWant(l, 1, 1000));
    CHECK(LineStep(l, false, 1000) == LineAct::load && l.phase == LinePhase::loading && l.loads == 1);
    CHECK(LineStep(l, false, 1200) == LineAct::none);
    CHECK(LineStep(l, true, 1400) == LineAct::play && l.phase == LinePhase::ready && !l.want);
    LinePlayed(l, true);
    CHECK(l.plays == 1);
    // held: a second call plays at once, no load
    CHECK(LineStep(l, false, 5000) == LineAct::none);
    CHECK(LineWant(l, 2, 6000));
    CHECK(LineStep(l, false, 6000) == LineAct::play && l.loads == 1);
    // released kHoldMs after the last play, not before
    CHECK(LineStep(l, false, 6000 + kHoldMs - 1) == LineAct::none);
    CHECK(LineStep(l, false, 6000 + kHoldMs) == LineAct::release && l.phase == LinePhase::idle && l.releases == 1);
    CHECK(LineStep(l, false, 6000 + kHoldMs + 1) == LineAct::none);
    // a call that waited too long for the load: not played (late), the line stays held for the hold time
    Line s;
    LineWant(s, 3, 0);
    CHECK(LineStep(s, false, 0) == LineAct::load);
    CHECK(LineStep(s, true, kPlayWaitMs + 1) == LineAct::late && s.late == 1 && s.phase == LinePhase::ready);
    CHECK(LineStep(s, false, kPlayWaitMs + 1 + kHoldMs) == LineAct::release);
    // a newer call replaces a waiting one
    Line n;
    LineWant(n, 4, 0);
    LineWant(n, 5, 100);
    CHECK(n.want_seq == 5 && n.want_ms == 100);
    // the load times out: released, the call dropped; kMaxLoadFails of them turn the line off
    Line t;
    for (unsigned i = 0; i < kMaxLoadFails; ++i) {
        const double t0 = i * 100000.0;
        CHECK(LineWant(t, i, t0));
        CHECK(LineStep(t, false, t0) == LineAct::load);
        CHECK(LineStep(t, false, t0 + kLoadTimeoutMs) == LineAct::none);
        CHECK(LineStep(t, false, t0 + kLoadTimeoutMs + 1) == LineAct::timeout && !t.want);
    }
    CHECK(t.phase == LinePhase::off && t.fails == kMaxLoadFails);
    CHECK(!LineWant(t, 9, 1e6));
    CHECK(LineStep(t, true, 1e6) == LineAct::none);
    // a failed ask (the manager refused, not the line): the call is dropped, a later call tries again
    Line f;
    LineWant(f, 1, 0);
    CHECK(LineStep(f, false, 0) == LineAct::load);
    LineFailed(f, false);
    CHECK(f.phase == LinePhase::idle && !f.want && f.fails == 1);
    CHECK(LineWant(f, 2, 10));
    CHECK(LineStep(f, false, 10) == LineAct::load);
    // a fault: off at once
    LineFailed(f, true);
    CHECK(f.phase == LinePhase::off && !LineWant(f, 3, 20));
    // a call that came while idle but is handled too late (a stall): not loaded, counted late
    Line g;
    LineWant(g, 1, 0);
    CHECK(LineStep(g, false, kPlayWaitMs + 1) == LineAct::late && g.phase == LinePhase::idle && g.loads == 0);
    CHECK(std::strcmp(LineActText(LineAct::release), "release") == 0);
}

void TestPickAndClock() {
    CHECK(PickOf(5, 4) == 1);
    CHECK(PickOf(0, 3) == 0);
    CHECK(PickOf(7, 0) == 0);
    CHECK(PickOf(0xFFFFFFFFu, 2) == 1);
    CHECK(SameClockDelayMs(1000, 1250) == 250.0);
    CHECK(SameClockDelayMs(1000, 1000) == 0.0);
    CHECK(SameClockDelayMs(1000, 999) == -1.0);           // the receiver's clock is behind: another machine
    CHECK(SameClockDelayMs(1000, 1000 + 60000) == -1.0);  // a minute: another machine
    CHECK(SameClockDelayMs(0xFFFFFF00u, 0x40u) == 320.0);  // across the wrap
}
}  // namespace

int main() {
    TestTables();
    TestCodec();
    TestGate();
    TestSender();
    TestDecide();
    TestFragile();
    TestLine();
    TestPickAndClock();
    std::printf("hey_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
