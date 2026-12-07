// A shared vehicle's battery, the pure part (native/mod/vehicle_battery_rules.hpp; round 44 M10 G83). No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "vehicle_battery_rules.hpp"

using namespace st::vbat;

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

void TestValues() {
    CHECK(Plausible(20, 100) && Plausible(0, 100) && Plausible(100.5f, 100));
    CHECK(!Plausible(-1, 100) && !Plausible(50, 0) && !Plausible(102, 100) && !Plausible(std::nanf(""), 100));
    CHECK(std::fabs(Fraction(20, 100) - 0.2) < 1e-9 && Fraction(100.5f, 100) == 1.0 && Fraction(5, -1) < 0);
    CHECK(std::fabs(Tolerance(1000) - 5.0) < 1e-9 && Tolerance(1) == 0.01);
    for (int r = 0; r <= 2; ++r) CHECK(std::strcmp(ReasonText(static_cast<Reason>(r)), "?") != 0);
    for (int v = 0; v <= 7; ++v) CHECK(std::strcmp(VerdictText(static_cast<Verdict>(v)), "?") != 0);
}

void TestWire() {
    Msg m;
    m.from = kFromHost, m.reason = Reason::handoff, m.world = 4, m.sender_ms = 99, m.n = 2;
    m.e[0] = Entry{0x10040, 2, kOwnerGuest, 5, 200.0f, 1000.0f};
    m.e[1] = Entry{0x20011, 1, kOwnerGuest, 1, 0.0f, 500.0f};
    std::uint8_t buf[kMaxSize];
    const std::size_t n = Encode(m, buf, sizeof(buf));
    CHECK(n == kSvmHeaderSize + kBodyHead + 2 * kEntrySize);
    CHECK(std::memcmp(buf, "SVM1", 4) == 0 && buf[4] == kSvmType && buf[5] == 1);
    Msg d;
    CHECK(Decode(buf, n, d));
    CHECK(d.from == kFromHost && d.reason == Reason::handoff && d.world == 4 && d.sender_ms == 99 && d.n == 2);
    CHECK(d.e[0].host_id == 0x10040 && d.e[0].kind == 2 && d.e[0].owner == kOwnerGuest && d.e[0].epoch == 5 && d.e[0].cur == 200.0f && d.e[0].max == 1000.0f);
    CHECK(!Decode(buf, n + 1, d) && !Decode(buf, n - 1, d));
    buf[kSvmHeaderSize + 1] = 'X';
    CHECK(!Decode(buf, n, d));
    Msg bad = m;
    bad.e[0].cur = 2000;  // above its maximum
    CHECK(Encode(bad, buf, sizeof(buf)) == 0);
    bad = m;
    bad.n = kMaxEntries + 1;
    CHECK(Encode(bad, buf, sizeof(buf)) == 0);
    static_assert(kMaxSize <= 1024, "the link's cap");
}

Msg From(std::uint8_t from, Reason r) {
    Msg m;
    m.from = from, m.reason = r, m.n = 1;
    return m;
}

void TestDecide() {
    // the host's parked truck at 20 %: the guest applies it (owner host in both views, same epoch)
    Msg m = From(kFromHost, Reason::periodic);
    Entry e{0x10040, 2, kOwnerHost, 2, 200.0f, 1000.0f};
    Decision d = Decide(m, e, kOwnerGuest, kOwnerHost, 2, 1000.0f, 1000.0f, false);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 200.0f) < 1e-3f);
    // her maximum differs: the same fraction of hers
    d = Decide(m, e, kOwnerGuest, kOwnerHost, 2, 900.0f, 900.0f, false);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 180.0f) < 1e-3f);
    // within the tolerance: nothing written
    d = Decide(m, e, kOwnerGuest, kOwnerHost, 2, 203.0f, 1000.0f, false);
    CHECK(d.v == Verdict::same);
    // the host's newer epoch while her view still says host: taken (her view lags)
    d = Decide(m, e, kOwnerGuest, kOwnerHost, 0, 1000.0f, 1000.0f, false);
    CHECK(d.v == Verdict::apply);
    // she owns it now (her driving is the truth): the host's periodic is not hers to take
    d = Decide(m, e, kOwnerGuest, kOwnerGuest, 2, 1000.0f, 1000.0f, false);
    CHECK(d.v == Verdict::not_owner);
    d = Decide(m, e, kOwnerGuest, kOwnerGuest, 1, 1000.0f, 1000.0f, false);
    CHECK(d.v == Verdict::newer_epoch);
    d = Decide(m, e, kOwnerGuest, kOwnerHost, 3, 1000.0f, 1000.0f, false);
    CHECK(d.v == Verdict::stale_epoch);
    // our own echo
    d = Decide(m, e, kOwnerHost, kOwnerHost, 2, 1000.0f, 1000.0f, false);
    CHECK(d.v == Verdict::not_owner);
    // a sender that names another owner in a periodic
    Entry wrong = e;
    wrong.owner = kOwnerGuest;
    d = Decide(m, wrong, kOwnerGuest, kOwnerHost, 2, 1000.0f, 1000.0f, false);
    CHECK(d.v == Verdict::not_owner);
    // implausible values
    d = Decide(m, e, kOwnerGuest, kOwnerHost, 2, 1000.0f, 0.0f, false);
    CHECK(d.v == Verdict::bad);

    // the grant: the host's handoff (owner guest, epoch 3) applies on the guest once her VOWN view is at epoch 3, hers
    Msg h = From(kFromHost, Reason::handoff);
    Entry he{0x10040, 2, kOwnerGuest, 3, 200.0f, 1000.0f};
    d = Decide(h, he, kOwnerGuest, kOwnerGuest, 3, 1000.0f, 1000.0f, false);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 200.0f) < 1e-3f);
    d = Decide(h, he, kOwnerGuest, kOwnerHost, 2, 1000.0f, 1000.0f, false);  // her VOWN has not caught up
    CHECK(d.v == Verdict::newer_epoch);
    d = Decide(h, he, kOwnerGuest, kOwnerHost, 3, 1000.0f, 1000.0f, false);  // same epoch, not hers
    CHECK(d.v == Verdict::not_owner);
    Entry to_host = he;
    to_host.owner = kOwnerHost;
    d = Decide(h, to_host, kOwnerGuest, kOwnerGuest, 3, 1000.0f, 1000.0f, false);  // a handoff that is not for us
    CHECK(d.v == Verdict::not_owner);

    // the guest drives (owner guest, epoch 3): her periodic drains the host's follower
    Msg g = From(kFromGuest, Reason::periodic);
    Entry ge{0x10040, 2, kOwnerGuest, 3, 150.0f, 1000.0f};
    d = Decide(g, ge, kOwnerHost, kOwnerGuest, 3, 200.0f, 1000.0f, false);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 150.0f) < 1e-3f);
    // her rise: applied by default (the user's decision 2026-12-05: charging is free); refused only with guest_charge=0
    ge.cur = 600.0f;
    d = Decide(g, ge, kOwnerHost, kOwnerGuest, 3, 200.0f, 1000.0f, false);
    CHECK(d.v == Verdict::charge_refused);
    d = Decide(g, ge, kOwnerHost, kOwnerGuest, 3, 200.0f, 1000.0f, true);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 600.0f) < 1e-3f);
    // the handback: her handoff (owner host, epoch 4) on the host at epoch 4
    Msg gb = From(kFromGuest, Reason::handoff);
    Entry gbe{0x10040, 2, kOwnerHost, 4, 120.0f, 1000.0f};
    d = Decide(gb, gbe, kOwnerHost, kOwnerHost, 4, 150.0f, 1000.0f, false);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 120.0f) < 1e-3f);
    // a guest periodic at a newer epoch than the host's view: waits
    Entry gn{0x10040, 2, kOwnerGuest, 9, 100.0f, 1000.0f};
    d = Decide(g, gn, kOwnerHost, kOwnerGuest, 3, 200.0f, 1000.0f, false);
    CHECK(d.v == Verdict::newer_epoch);
}

// Round 45 (the user's decision 2026-12-05): her charge reaches the host's world, once per change, never above his maximum.
void TestGuestCharge() {
    Msg g = From(kFromGuest, Reason::periodic);
    Entry ge{0x10040, 2, kOwnerGuest, 3, 600.0f, 1000.0f};
    GuestMemo memo;
    CHECK(GuestValueNew(memo, 3, 0.6, 1000.0f));
    Decision d = Decide(g, ge, kOwnerHost, kOwnerGuest, 3, 200.0f, 1000.0f, true, &memo);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 600.0f) < 1e-3f);
    GuestNote(memo, 3, Fraction(ge.cur, ge.max));
    // the same value again (a resend) while his battery reads lower (no write took, or his world drained it): not written twice
    d = Decide(g, ge, kOwnerHost, kOwnerGuest, 3, 200.0f, 1000.0f, true, &memo);
    CHECK(d.v == Verdict::charge_done);
    // after the write his battery equals hers: same
    d = Decide(g, ge, kOwnerHost, kOwnerGuest, 3, 600.0f, 1000.0f, true, &memo);
    CHECK(d.v == Verdict::same);
    // a new value of hers (she charged more): applied once
    ge.cur = 700.0f;
    CHECK(GuestValueNew(memo, 3, 0.7, 1000.0f));
    d = Decide(g, ge, kOwnerHost, kOwnerGuest, 3, 600.0f, 1000.0f, true, &memo);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 700.0f) < 1e-3f);
    GuestNote(memo, 3, 0.7);
    // within the tolerance of the last applied value: not new
    CHECK(!GuestValueNew(memo, 3, 0.703, 1000.0f) && GuestValueNew(memo, 3, 0.71, 1000.0f));
    // another epoch (she gave it back and took it again): new
    CHECK(GuestValueNew(memo, 4, 0.7, 1000.0f));
    // her drain is never blocked by the memo
    ge.cur = 650.0f;
    d = Decide(g, ge, kOwnerHost, kOwnerGuest, 3, 700.0f, 1000.0f, true, &memo);
    CHECK(d.v == Verdict::apply && std::fabs(d.target - 650.0f) < 1e-3f);
    // only from the VOWN owner: her periodic while the host owns it is not taken, charge or not
    ge.cur = 900.0f;
    d = Decide(g, ge, kOwnerHost, kOwnerHost, 3, 200.0f, 1000.0f, true, &memo);
    CHECK(d.v == Verdict::not_owner);
    // never above his maximum: her full truck (her max larger than his) gives exactly his maximum
    Entry full{0x10040, 2, kOwnerGuest, 3, 1005.0f, 1000.0f};  // 100.5 % (Plausible up to 1.01 x)
    d = Decide(g, full, kOwnerHost, kOwnerGuest, 3, 200.0f, 900.0f, true, &memo);
    CHECK(d.v == Verdict::apply && d.target <= 900.0f && std::fabs(d.target - 900.0f) < 1e-3f);
    // the opt-out keeps the old refusal
    d = Decide(g, full, kOwnerHost, kOwnerGuest, 3, 200.0f, 900.0f, false, &memo);
    CHECK(d.v == Verdict::charge_refused);
    // the guest's side never uses the memo: the host's rise always applies on her copy
    Msg h = From(kFromHost, Reason::periodic);
    Entry he{0x10040, 2, kOwnerHost, 3, 600.0f, 1000.0f};
    d = Decide(h, he, kOwnerGuest, kOwnerHost, 3, 200.0f, 1000.0f, false, &memo);
    CHECK(d.v == Verdict::apply);
}

void TestHandoff() {
    CHECK(HandoffDue(kOwnerHost, kOwnerHost, 2, kOwnerGuest, 3));    // the host granted it
    CHECK(HandoffDue(kOwnerGuest, kOwnerGuest, 3, kOwnerHost, 4));   // her release handed back
    CHECK(!HandoffDue(kOwnerHost, kOwnerGuest, 3, kOwnerHost, 4));   // it came to us: the old owner sends
    CHECK(!HandoffDue(kOwnerHost, kOwnerHost, 2, kOwnerHost, 3));    // still ours
    CHECK(!HandoffDue(kOwnerHost, kOwnerHost, 3, kOwnerGuest, 3));   // no new epoch
}
}  // namespace

int main() {
    TestValues();
    TestWire();
    TestDecide();
    TestGuestCharge();
    TestHandoff();
    std::printf("vehicle_battery_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
