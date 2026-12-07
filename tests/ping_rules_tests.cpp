// Pings, the pure part (native/mod/ping_rules.hpp; round 41 M7 G60). No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "ping_rules.hpp"

using namespace st::pingrules;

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

PingMsg Marker() {
    PingMsg m;
    m.kind = kKindMarker;
    m.letter = 2, m.number = 3;
    m.flags = kFlagGround;
    m.seq = 0x01020304u;
    m.pos[0] = -1103.25f, m.pos[1] = 282.5f, m.pos[2] = 352.75f;
    m.area = 200;
    m.id = 0xDEADBEEFu;
    return m;
}

void TestCodec() {
    std::uint8_t b[64];
    const PingMsg m = Marker();
    CHECK(Encode(m, b, sizeof(b)) == kSize);
    CHECK(std::memcmp(b, "PNG1", 4) == 0);
    CHECK(b[4] == kKindMarker && b[5] == 2 && b[6] == 3 && b[7] == kFlagGround);
    CHECK(b[8] == 0x04 && b[11] == 0x01);  // little-endian seq
    PingMsg d;
    CHECK(Decode(b, kSize, d));
    CHECK(d.kind == m.kind && d.letter == 2 && d.number == 3 && d.flags == kFlagGround && d.seq == m.seq);
    CHECK(d.pos[0] == m.pos[0] && d.pos[1] == m.pos[1] && d.pos[2] == m.pos[2]);
    CHECK(d.area == 200 && d.id == 0xDEADBEEFu);
    // too small a buffer / wrong sizes / magic
    CHECK(Encode(m, b, kSize - 1) == 0);
    CHECK(Encode(m, nullptr, 64) == 0);
    CHECK(!Decode(b, kSize - 1, d));
    CHECK(!Decode(b, kSize + 1, d));
    CHECK(!Decode(nullptr, kSize, d));
    std::uint8_t c[kSize];
    std::memcpy(c, b, kSize);
    c[3] = '2';
    CHECK(!Decode(c, kSize, d));
    // unknown kind, unknown flag, reserved field, slot out of range
    std::memcpy(c, b, kSize), c[4] = 2;
    CHECK(!Decode(c, kSize, d));
    std::memcpy(c, b, kSize), c[7] = 2;
    CHECK(!Decode(c, kSize, d));
    std::memcpy(c, b, kSize), c[26] = 1;
    CHECK(!Decode(c, kSize, d));
    std::memcpy(c, b, kSize), c[5] = 5;
    CHECK(!Decode(c, kSize, d));
    std::memcpy(c, b, kSize), c[6] = 10;
    CHECK(!Decode(c, kSize, d));
    // a test ping: no slot
    PingMsg t;
    t.kind = kKindTest;
    t.pos[0] = 1, t.pos[1] = 2, t.pos[2] = 3;
    CHECK(Encode(t, b, sizeof(b)) == kSize);
    CHECK(Decode(b, kSize, d) && d.kind == kKindTest && d.letter == kNoSlot && d.number == kNoSlot);
    std::memcpy(c, b, kSize), c[5] = 1;  // a test ping with a slot
    CHECK(!Decode(c, kSize, d));
    t.letter = 0;
    CHECK(Encode(t, b, sizeof(b)) == 0);
    PingMsg bad = Marker();
    bad.letter = kNoSlot;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    // coordinates: NaN, infinity, out of range never encode and never decode
    bad = Marker();
    bad.pos[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    bad = Marker();
    bad.pos[0] = 2.0e6f;
    CHECK(Encode(bad, b, sizeof(b)) == 0);
    CHECK(Encode(Marker(), b, sizeof(b)) == kSize);
    const float inf = std::numeric_limits<float>::infinity();
    std::memcpy(b + 16, &inf, 4);
    CHECK(!Decode(b, kSize, d));
    // the unknown flag bits are not sent
    PingMsg f = Marker();
    f.flags = 0xFF;
    CHECK(Encode(f, b, sizeof(b)) == kSize && b[7] == kFlagGround);
}

void TestGate() {
    CHECK(GateOf(0, true, true) == Gate::off_solo);
    CHECK(GateOf(1, true, false) == Gate::off_config);
    CHECK(GateOf(2, true, false) == Gate::off_config);
    CHECK(GateOf(1, true, true) == Gate::notice);   // the host: never a marker (his real save)
    CHECK(GateOf(1, false, true) == Gate::notice);
    CHECK(GateOf(2, true, true) == Gate::marker);   // the host_save=1 guest: her sandbox
    CHECK(GateOf(2, false, true) == Gate::notice);  // her own real save
    CHECK(std::strstr(GateText(Gate::notice), "info log") != nullptr);
    CHECK(std::strstr(GateText(Gate::marker), "15 s") != nullptr);
}

void TestDetect() {
    Detect d;
    const char* why = nullptr;
    Seen s[kSlots];
    // the save's own markers: the first read takes them as they are
    s[0] = {0, 10}, s[1] = {11, 11};
    CHECK(DetectStep(d, true, 1, 200, s, 2, 0, &why) == -1);
    CHECK(std::strstr(why, "first read") != nullptr);
    CHECK(DetectStep(d, true, 1, 200, s, 2, 0, &why) == -1);
    CHECK(std::strcmp(why, "no new marker") == 0);
    // a new one (E2) and its id
    s[2] = {42, 20};
    CHECK(DetectStep(d, true, 1, 200, s, 3, 0, &why) == 2);
    CHECK(std::strcmp(why, "a new map marker") == 0);
    CHECK(DetectStep(d, true, 1, 200, s, 3, 0, &why) == -1);  // only once
    // a slot replaced by a new id (the map screen's add into the same slot) counts
    s[0] = {0, 21};
    CHECK(DetectStep(d, true, 1, 200, s, 3, 0, &why) == 0);
    // two new at once: the newest (highest id)
    s[3] = {30, 25}, s[4] = {31, 24};
    CHECK(DetectStep(d, true, 1, 200, s, 5, 0, &why) == 3);
    // a removal is not a ping
    CHECK(DetectStep(d, true, 1, 200, s, 3, 0, &why) == -1);
    // excluded slots (the partner marker E0, a ping marker): never sent, even when their id changes
    s[3] = {40, 50};
    CHECK(DetectStep(d, true, 1, 200, s, 4, 1ull << 40, &why) == -1);
    s[3] = {40, 51};
    CHECK(DetectStep(d, true, 1, 200, s, 4, 1ull << 40, &why) == -1);
    // the same marker slot after the exclusion ends with the same id: not new
    CHECK(DetectStep(d, true, 1, 200, s, 4, 0, &why) == -1);
    // a step that could not read: the next read is a baseline (a load's markers are not pings)
    CHECK(DetectStep(d, false, 1, 200, s, -1, 0, &why) == -1);
    CHECK(std::strstr(why, "not read") != nullptr);
    s[4] = {44, 60};
    CHECK(DetectStep(d, true, 1, 200, s, 5, 0, &why) == -1);
    CHECK(std::strstr(why, "first read") != nullptr);
    // another world (a load) / another area: a baseline
    s[5] = {45, 61};
    CHECK(DetectStep(d, true, 2, 200, s, 6, 0, &why) == -1);
    CHECK(std::strstr(why, "a load") != nullptr);
    s[6] = {46, 62};
    CHECK(DetectStep(d, true, 2, 100, s, 7, 0, &why) == -1);
    CHECK(std::strstr(why, "another area") != nullptr);
    s[7] = {47, 63};
    CHECK(DetectStep(d, true, 2, 100, s, 8, 0, &why) == 7);
    // bad slots and id 0 are ignored
    s[8] = {-1, 70}, s[9] = {50, 71}, s[10] = {48, 0};
    CHECK(DetectStep(d, true, 2, 100, s, 11, 0, &why) == -1);
    // the send limiter
    CHECK(SendAllowed(-1e18, 0));
    CHECK(!SendAllowed(1000, 2999));
    CHECK(SendAllowed(1000, 3000));
}

ShowIn Played(double now, bool have = false) {
    ShowIn in;
    in.touch = true, in.session = true, in.same_map = true, in.have = have, in.now = now;
    return in;
}

void TestShow() {
    Show s;
    CHECK(ShowDecide(s, Played(0)).act == ShowAct::none);
    // a ping comes: added at once
    s.pending = true, s.msg = Marker(), s.rx_ms = 1000;
    ShowOut o = ShowDecide(s, Played(1200));
    CHECK(o.act == ShowAct::add);
    Placed(s, 4, 99, 1200);
    CHECK(s.active && !s.pending && s.letter == 4 && s.id == 99);
    CHECK(std::fabs(s.pos[0] - Marker().pos[0]) < 1e-3);
    // shown for 15 s, then removed
    CHECK(ShowDecide(s, Played(1200 + 14999, true)).act == ShowAct::none);
    o = ShowDecide(s, Played(1200 + kShowMs, true));
    CHECK(o.act == ShowAct::remove && std::strcmp(o.why, "shown 15 s") == 0);
    Removed(s);
    CHECK(!s.active && s.id == 0);
    CHECK(ShowDecide(s, Played(20000)).act == ShowAct::none);
    // gone before the 15 s (reached, or removed on her map)
    s.pending = true, s.rx_ms = 30000;
    CHECK(ShowDecide(s, Played(30000)).act == ShowAct::add);
    Placed(s, 4, 100, 30000);
    CHECK(ShowDecide(s, Played(35000, false)).act == ShowAct::gone);
    Removed(s);
    // queued while her world is not played, shown when it is (within 30 s)
    s.pending = true, s.rx_ms = 40000;
    ShowIn busy = Played(41000);
    busy.touch = false;
    o = ShowDecide(s, busy);
    CHECK(o.act == ShowAct::none && std::strstr(o.why, "queued") != nullptr);
    CHECK(ShowDecide(s, Played(40000 + kQueueMs)).act == ShowAct::add);
    // ... dropped after 30 s
    CHECK(ShowDecide(s, Played(40000 + kQueueMs + 1)).act == ShowAct::drop);
    Dropped(s);
    CHECK(!s.pending);
    // another map: dropped; no session: dropped; her game saves: waits
    s.pending = true, s.rx_ms = 50000;
    ShowIn other = Played(50100);
    other.same_map = false;
    CHECK(ShowDecide(s, other).act == ShowAct::drop);
    ShowIn nos = Played(50100);
    nos.session = false;
    CHECK(ShowDecide(s, nos).act == ShowAct::drop);
    ShowIn sav = Played(50100);
    sav.saving = true;
    CHECK(ShowDecide(s, sav).act == ShowAct::none);
    // a new ping while one is shown: replaced in the same slot (an add, never a second)
    CHECK(ShowDecide(s, Played(50100)).act == ShowAct::add);
    Placed(s, 3, 101, 50100);
    s.pending = true, s.rx_ms = 52000;
    o = ShowDecide(s, Played(52000, true));
    CHECK(o.act == ShowAct::add && std::strstr(o.why, "replaced") != nullptr);
    Placed(s, 3, 102, 52000);
    // shown, then the session ends / her game saves: removed at once
    ShowIn end = Played(53000, true);
    end.session = false;
    CHECK(ShowDecide(s, end).act == ShowAct::remove);
    ShowIn sv = Played(53000, true);
    sv.saving = true;
    CHECK(ShowDecide(s, sv).act == ShowAct::remove);
    // ours: the id, or the same spot after a reload; never another route or number
    CHECK(IsOurs(s, 3, 0, 102, 0, 0));
    CHECK(IsOurs(s, 3, 0, 555, s.pos[0] + 0.5, s.pos[1]));
    CHECK(!IsOurs(s, 3, 0, 555, s.pos[0] + 2.0, s.pos[1]));
    CHECK(!IsOurs(s, 2, 0, 102, 0, 0));
    CHECK(!IsOurs(s, 3, 1, 102, 0, 0));
    Show none;
    CHECK(!IsOurs(none, 0, 0, 0, 0, 0));
}

void TestTexts() {
    CHECK(std::strcmp(Compass8(0, 0, 0, 60), "north") == 0);
    CHECK(std::strcmp(Compass8(0, 0, 60, 60), "north-east") == 0);
    CHECK(std::strcmp(Compass8(0, 0, 60, 0), "east") == 0);
    CHECK(std::strcmp(Compass8(0, 0, 60, -60), "south-east") == 0);
    CHECK(std::strcmp(Compass8(0, 0, 0, -60), "south") == 0);
    CHECK(std::strcmp(Compass8(0, 0, -60, -60), "south-west") == 0);
    CHECK(std::strcmp(Compass8(0, 0, -60, 0), "west") == 0);
    CHECK(std::strcmp(Compass8(0, 0, -60, 60), "north-west") == 0);
    CHECK(std::strcmp(Compass8(0, 0, 10, 60), "north") == 0);  // 9.5 degrees
    CHECK(std::strcmp(Compass8(5, 5, 5.5, 5.5), "here") == 0);
    char t[160];
    PingText("Higgs", 60, "north", 3, false, t, sizeof(t));
    CHECK(std::strcmp(t, "Higgs marked a spot 60 m north of you: route D, 15 s") == 0);
    PingText("Higgs", 1700, "south-west", -1, false, t, sizeof(t));
    CHECK(std::strcmp(t, "Higgs marked a spot 1.7 km south-west of you") == 0);
    PingText("", 60, "east", -1, false, t, sizeof(t));
    CHECK(std::strcmp(t, "Your partner marked a spot 60 m east of you") == 0);
    PingText("A", 0.5, "here", -1, false, t, sizeof(t));
    CHECK(std::strcmp(t, "A marked a spot where you stand") == 0);
    PingText("A", -1, nullptr, -1, false, t, sizeof(t));
    CHECK(std::strcmp(t, "A marked a spot") == 0);
    PingText("A", 60, "east", 2, true, t, sizeof(t));
    CHECK(std::strcmp(t, "A marked a spot on another map") == 0);
    char small[8];
    PingText("Higgs", 60, "north", 3, false, small, sizeof(small));
    CHECK(std::strlen(small) == 7);
    PingText("A", 60, "east", 1, false, nullptr, 0);  // no crash
    char d[24];
    DistText(999.4, d, sizeof(d));
    CHECK(std::strcmp(d, "999 m") == 0);
    DistText(-1, d, sizeof(d));
    CHECK(std::strcmp(d, "?") == 0);
}

}  // namespace

int main() {
    TestCodec();
    TestGate();
    TestDetect();
    TestShow();
    TestTexts();
    std::printf("ping_rules_tests: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
