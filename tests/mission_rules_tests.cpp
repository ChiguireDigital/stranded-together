// Round 39 (M5 G45): the mission steps' pure part (native/mod/mission_rules.hpp): the node table, the log cadence, the
// guest's hold decision and the divergence test, the settle window, the banner and the mission text.
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "mission_rules.hpp"

using namespace st::missionrules;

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

void TestNodeSet() {
    static NodeSet s;
    CHECK(s.size == 0 && !s.Has(60, 1));
    CHECK(s.Add(60, 1) == 1 && s.Add(60, 1) == 2 && s.Add(60, 2) == 1 && s.Add(65, 1) == 1);
    CHECK(s.size == 3 && s.Has(60, 2) && !s.Has(65, 2) && s.MissionNodes(60) == 2 && s.MissionNodes(61) == 0);
    // the peer's count: the higher one stays; the Order No. kept when given
    CHECK(s.Put(60, 1, 1, 0, false) && s.n[s.Find(60, 1)].count == 2);
    CHECK(s.Put(60, 1, 9, 5, true) && s.n[s.Find(60, 1)].count == 9 && s.n[s.Find(60, 1)].order_no == 5 && s.n[s.Find(60, 1)].main);
    CHECK(s.Put(70, 3, 1, 0, false) && s.size == 4);
    s.Clear();
    CHECK(s.size == 0 && !s.Has(60, 1) && s.dropped == 0);
    for (int i = 0; i < NodeSet::kCap; ++i) CHECK(s.Add(100, static_cast<std::uint32_t>(i)) == 1);
    CHECK(s.Add(100, 9999) == 0 && s.dropped == 1 && s.size == NodeSet::kCap);  // full: counted, not kept
    CHECK(!s.Put(101, 1, 1, 0, false) && s.dropped == 2);
    CHECK(s.Add(100, 5) == 2);  // a known pair still counts
    // a full table on either side: the feed is incomplete (review, round 39)
    CHECK(WireTotal(s) == kTotalOverflow && !FeedComplete(WireTotal(s), 0));
    s.Clear();
    CHECK(s.Add(1, 1) == 1 && WireTotal(s) == 1 && FeedComplete(WireTotal(s), 0) && !FeedComplete(1, 3));
}

void TestLogRun() {
    CHECK(!LogRun(0));
    CHECK(LogRun(1) && LogRun(2) && !LogRun(3) && LogRun(4) && !LogRun(5) && LogRun(8) && LogRun(512) && !LogRun(1000));
    CHECK(LogRun(1024) && !LogRun(1025) && !LogRun(1536) && LogRun(2048) && LogRun(3072));
}

void TestHold() {
    HoldIn in;
    in.on = in.mission = in.settled = in.feed = in.led = in.here = true;
    CHECK(HoldDecide(in) == Hold::refuse && Ahead(in));
    HoldIn x = in;
    x.host_has = true;
    CHECK(HoldDecide(x) == Hold::run_follows && !Ahead(x));
    x = in, x.on = false;
    CHECK(HoldDecide(x) == Hold::run_off && Ahead(x));  // the hold off: still counted ahead
    x = in, x.mission = false;
    CHECK(HoldDecide(x) == Hold::run_global && !Ahead(x));
    x = in, x.has_ret = true;
    CHECK(HoldDecide(x) == Hold::run_ret && Ahead(x));  // a caller waiting for a value is never refused
    x = in, x.settled = false;
    CHECK(HoldDecide(x) == Hold::run_unsettled);
    x = in, x.feed = false;
    CHECK(HoldDecide(x) == Hold::run_no_feed && !Ahead(x));  // no feed: nothing to compare with
    x = in, x.led = false;
    CHECK(HoldDecide(x) == Hold::run_not_led && !Ahead(x));
    x = in, x.here = false;
    CHECK(HoldDecide(x) == Hold::run_not_here && Ahead(x));
    // the order of the tests: the switch first, the return value before the settle
    x = HoldIn{}, x.mission = true, x.has_ret = true;
    CHECK(HoldDecide(x) == Hold::run_off);
    x.on = true;
    CHECK(HoldDecide(x) == Hold::run_ret);
    for (int h = 0; h <= static_cast<int>(Hold::refuse); ++h) CHECK(std::strcmp(HoldName(static_cast<Hold>(h)), "?") != 0);
    CHECK(std::strncmp(HoldName(Hold::refuse), "REFUSED", 7) == 0);
}

void TestSettled() {
    CHECK(!Settled(100000, 0, 1));  // no world yet
    CHECK(!Settled(100000, 1, 0));  // no host world announced
    CHECK(!Settled(40000, 20000, 1000));
    CHECK(Settled(50000, 20000, 1000));
    CHECK(!Settled(50000, 20000, 45000));  // the host's world just announced
    CHECK(Settled(55000, 20000, 45000));
}

void TestText() {
    char b[160];
    CHECK(HoldBanner("Bo", 5, b, sizeof(b)) > 0 && std::strcmp(b, "Bo leads this order (Order 5): its next step waits for them") == 0);
    CHECK(HoldBanner(nullptr, 0, b, sizeof(b)) > 0 && std::strcmp(b, "the host leads this order: its next step waits for them") == 0);
    CHECK(HoldBanner("", 0, b, sizeof(b)) > 0 && std::strncmp(b, "the host leads", 14) == 0);
    CHECK(HoldBanner("Bo", 5, nullptr, 0) == 0);
    char s[8];
    CHECK(HoldBanner("Bo", 5, s, sizeof(s)) == 7);  // cut, terminated
    CHECK(MissionText(60, 5, true, b, sizeof(b)) && std::strcmp(b, "Order 5 (main, id 60)") == 0);
    CHECK(MissionText(65, 6, false, b, sizeof(b)) && std::strcmp(b, "Order 6 (sub, id 65)") == 0);
    CHECK(MissionText(1234, 0, false, b, sizeof(b)) && std::strcmp(b, "id 1234") == 0);
    CHECK(MissionText(0, 0, false, b, sizeof(b)) && std::strcmp(b, "no mission") == 0);
}

}  // namespace

int main() {
    TestNodeSet();
    TestLogRun();
    TestHold();
    TestSettled();
    TestText();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
