// The garage and online vehicles, the pure part (native/mod/garage_rules.hpp; round 44 M10 G82 + G85). No game.
#include <cstdio>
#include <cstring>

#include "garage_rules.hpp"

using namespace st::garagerules;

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

Census Sample() {
    Census c;
    c.has_pm = true;
    c.facility = 0x2A;
    c.mode = 1;
    c.world = 3;
    c.alive[1] = 4, c.alive[2] = 12, c.alive[3] = 6;
    c.garaged[1] = 1, c.garaged[3] = 2;
    c.slots[0] = Slot{kStateParked, 3, kNoUnit};
    c.slots[1] = Slot{kStateParked, 2, 0x020005};
    c.slots[4] = Slot{3, 1, kNoUnit};
    return c;
}

void TestCensus() {
    const Census c = Sample();
    CHECK(c.Occupied() == 2 && c.Units() == 22);
    CHECK(!c.slots[0].Out() && c.slots[1].Out() && !Slot{}.Out());
    Census d = c;
    CHECK(CensusCrc(d) == CensusCrc(c));
    d.world = 9;  // the world counter is not part of the fingerprint
    CHECK(CensusCrc(d) == CensusCrc(c));
    d.slots[1].out_id = 0x020099;  // another id, still out: the same
    CHECK(CensusCrc(d) == CensusCrc(c));
    d.slots[1].out_id = kNoUnit;  // back in the slot: differs
    CHECK(CensusCrc(d) != CensusCrc(c));
    d = c;
    d.alive[2] = 11;
    CHECK(CensusCrc(d) != CensusCrc(c));
    d = c;
    d.garaged[3] = 1;
    CHECK(CensusCrc(d) != CensusCrc(c));
    d = c;
    d.facility = 0x2B;
    CHECK(CensusCrc(d) != CensusCrc(c));
    d = c;
    d.slots[8].kind = 2;
    CHECK(CensusCrc(d) != CensusCrc(c));
}

void TestWire() {
    const Census c = Sample();
    std::uint8_t buf[kMsgSize + 4];
    CHECK(Encode(c, buf, kMsgSize - 1) == 0);
    const std::size_t n = Encode(c, buf, sizeof(buf));
    CHECK(n == kMsgSize && kMsgSize == 112);
    CHECK(std::memcmp(buf, "SVM1", 4) == 0 && buf[4] == kSvmType && buf[5] == 1 && std::memcmp(buf + 8, "PARK", 4) == 0);
    Census d;
    CHECK(Decode(buf, n, d));
    CHECK(d.has_pm && d.facility == 0x2A && d.mode == 1 && d.world == 3);
    CHECK(d.alive[1] == 4 && d.alive[2] == 12 && d.alive[3] == 6 && d.garaged[1] == 1 && d.garaged[2] == 0 && d.garaged[3] == 2);
    CHECK(d.slots[1].state == kStateParked && d.slots[1].kind == 2 && d.slots[1].out_id == 0x020005 && d.slots[4].state == 3);
    CHECK(CensusCrc(d) == CensusCrc(c));
    // strict
    CHECK(!Decode(buf, n - 1, d));
    std::uint8_t bad[kMsgSize];
    std::memcpy(bad, buf, n);
    bad[4] = 54;
    CHECK(!Decode(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[8] = 'X';
    CHECK(!Decode(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[8 + 6] = 1;  // reserved
    CHECK(!Decode(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[8 + 16 + 12 + 1] = 7;  // slot 0's kind out of range
    CHECK(!Decode(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[8 + 16 + 12 + 8 + 2] = 1;  // slot 1's reserved byte
    CHECK(!Decode(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[8 + 16 + 12 + 8 * 1 + 0] = 0;  // slot 1's state changed: the CRC no longer matches
    CHECK(!Decode(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[8 + 16 + 2] = 9;  // more roadsters in a garage than alive (low byte of garaged[1])
    CHECK(!Decode(bad, n, d));
    // encode refuses a bad field
    Census e = c;
    e.slots[2].kind = 5;
    CHECK(Encode(e, buf, sizeof(buf)) == 0);
    e = c;
    e.slots[2].out_id = 0x200000;
    CHECK(Encode(e, buf, sizeof(buf)) == 0);
    // no manager: still a census (the unit counts)
    Census none;
    none.alive[2] = 3;
    CHECK(Encode(none, buf, sizeof(buf)) == kMsgSize && Decode(buf, kMsgSize, d) && !d.has_pm && d.facility == -1 && d.alive[2] == 3);
}

void TestCompare() {
    const Census h = Sample();
    Census g = h;
    g.world = 8;
    g.slots[1].out_id = 0x020077;  // her fallback mirror's id: still out
    Compare r = CompareCensus(h, g);
    CHECK(r.units_equal && r.slots_compared && r.slots_equal && r.slot_diff == 0 && r.Equal());
    g.slots[3] = Slot{kStateParked, 1, kNoUnit};  // a roadster parked in her slot 3 only
    r = CompareCensus(h, g);
    CHECK(r.units_equal && r.slots_compared && !r.slots_equal && r.slot_diff == (1u << 3) && !r.Equal());
    g = h;
    g.alive[3] = 7;
    r = CompareCensus(h, g);
    CHECK(!r.units_equal && r.first_kind_diff == 3 && !r.Equal());
    g = h;
    g.garaged[1] = 0;
    r = CompareCensus(h, g);
    CHECK(!r.units_equal && r.first_kind_diff == 1);
    // another facility: the slots are not compared, the counts are
    g = h;
    g.facility = 0x30;
    g.slots[0].state = 0;
    r = CompareCensus(h, g);
    CHECK(!r.slots_compared && r.units_equal && r.Equal());
    g.facility = h.facility;
    g.has_pm = false;
    r = CompareCensus(h, g);
    CHECK(!r.slots_compared && r.Equal());
    Census a, b;  // neither has a manager serving a facility (-1): counts only
    a.has_pm = b.has_pm = true;
    CHECK(!CompareCensus(a, b).slots_compared && CompareCensus(a, b).Equal());
}

void TestStore() {
    std::uint8_t cur[kSlots] = {2, 0, 0, 2, 0, 0, 0, 0, 0}, menu[kSlots] = {2, 0, 0, 2, 0, 0, 0, 0, 0}, flag[kSlots] = {};
    CHECK(!CommitStores(cur, menu, flag));
    menu[1] = kStateParked;  // a store into slot 1
    CHECK(CommitStores(cur, menu, flag));
    flag[1] = 1;  // the +0x4C flag set: not a store
    CHECK(!CommitStores(cur, menu, flag));
    flag[1] = 0;
    menu[1] = 0, menu[0] = 0;  // slot 0 leaves only
    CHECK(!CommitStores(cur, menu, flag));

    StoreIn in;
    in.on = in.guest = in.sharing = in.lift_unit = in.lift_bound = true;
    StoreVerdict v = DecideStore(in);
    CHECK(v.act == StoreAct::refuse && v.why == StoreWhy::shared);  // mode 0: the lift vehicle goes down
    in.commit_mode = true;
    v = DecideStore(in);
    CHECK(v.act == StoreAct::pass && v.why == StoreWhy::no_store);  // mode 1, a take-out only
    in.commit_stores = true;
    CHECK(DecideStore(in).act == StoreAct::refuse);
    StoreIn x = in;
    x.lift_bound = false;
    CHECK(DecideStore(x).act == StoreAct::pass && DecideStore(x).why == StoreWhy::her_own);
    x = in;
    x.lift_unit = false;
    CHECK(DecideStore(x).why == StoreWhy::no_lift_unit && DecideStore(x).act == StoreAct::pass);
    x = in;
    x.sharing = false;
    CHECK(DecideStore(x).why == StoreWhy::not_sharing && DecideStore(x).act == StoreAct::pass);
    x = in;
    x.guest = false;
    CHECK(DecideStore(x).why == StoreWhy::host && DecideStore(x).act == StoreAct::pass);
    x = in;
    x.on = false;
    CHECK(DecideStore(x).why == StoreWhy::off && DecideStore(x).act == StoreAct::pass);
    for (int w = 0; w <= 6; ++w) CHECK(std::strcmp(StoreWhyText(static_cast<StoreWhy>(w)), "?") != 0);
}

void TestOnline() {
    CHECK(AdmitOnline(true, true, false, false));   // no partner known yet: the game's own behaviour
    CHECK(AdmitOnline(true, true, true, true));     // the guest mirrors them
    CHECK(!AdmitOnline(true, true, true, false));   // an older guest: dropped as before
    CHECK(!AdmitOnline(true, false, false, true));  // vehicle_online_share=0
    CHECK(!AdmitOnline(false, true, true, true));   // the guest never admits her own
    std::uint8_t e[0x74] = {};
    CHECK(!EntryOnline(e, sizeof(e)) && !EntryOnline(nullptr, 0x74) && !EntryOnline(e, 0x3F));
    e[kEntryCategory] = 2;
    CHECK(EntryOnline(e, sizeof(e)));
    e[kEntryCategory] = 0;
    e[kEntryHandle + 1] = 0x10;
    CHECK(EntryOnline(e, sizeof(e)));
    // the admission line's state: a change from 1 (no partner yet) to 2 (the partner mirrors them) is logged again
    CHECK(AdmissionState(false, false) == 0 && AdmissionState(false, true) == 0);
    CHECK(AdmissionState(true, false) == 1 && AdmissionState(true, true) == 2);
    // the online producers' shape (round 45 dev request): a dev truck's flags (record 0x0002: no low bits) become 0xC0A
    CHECK(OnlineShapedFlags(0) == 0xC0Au);
    CHECK(OnlineShapedFlags(0x3F0u) == 0xFFAu);           // the record's bits 4-9 are kept
    CHECK(OnlineShapedFlags(0x4005u) == 0x4C0Eu);         // bit 0 cleared, bit 2 (p4) and bit 14 (p6) kept
    CHECK((OnlineShapedFlags(0x1234u) & kOnlineFlag) != 0);
    CHECK(EntryCategoryFromFlags(OnlineShapedFlags(0)) == 2);  // its entry is not LOCAL: EntryOnline holds
    std::uint8_t e2[0x74] = {};
    e2[kEntryCategory] = EntryCategoryFromFlags(OnlineShapedFlags(0x0002u));
    CHECK(EntryOnline(e2, sizeof(e2)));
    CHECK(EntryCategoryFromFlags(0x03F0u) == 0);
}
}  // namespace

int main() {
    TestCensus();
    TestWire();
    TestCompare();
    TestStore();
    TestOnline();
    std::printf("garage_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
