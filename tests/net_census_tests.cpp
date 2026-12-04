// The Net census's pure part (native/mod/net_census_rules.hpp, milestone M1 gap G04): the classification of a construction
// point, the comparison key, the CRC (known vectors, order independence, sensitivity), the per-category buckets, the log
// line, the two-census diff and the schedule (join, link, every 10 minutes). No game.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "net_census_rules.hpp"

namespace nc = st::netcensus;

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

nc::Entry E(std::uint8_t type, std::uint8_t cat, const char* sid, double x = 0, double y = 0, double z = 0, std::uint32_t id = 100001) {
    nc::Entry e;
    e.type = type;
    e.category = cat;
    e.server_id = sid;
    e.pos[0] = x, e.pos[1] = y, e.pos[2] = z;
    e.local_id = id;
    return e;
}

void TestClassify() {
    CHECK(nc::Classify(0, false, false) == nc::Origin::stage);
    CHECK(nc::Classify(0, true, true) == nc::Origin::stage);
    CHECK(nc::Classify(1, false, false) == nc::Origin::own_local);
    CHECK(nc::Classify(1, false, true) == nc::Origin::own_uploaded);
    CHECK(nc::Classify(1, true, false) == nc::Origin::own_offline);  // the mod's structures
    CHECK(nc::Classify(1, true, true) == nc::Origin::own_offline);   // the guest's copy of a host-uploaded one keeps its id
    CHECK(nc::Classify(2, false, true) == nc::Origin::net);
    CHECK(nc::Classify(2, false, false) == nc::Origin::net);
    CHECK(nc::Classify(3, false, false) == nc::Origin::unknown);
    CHECK(std::strcmp(nc::OriginName(nc::Origin::net), "net") == 0);
    CHECK(std::strcmp(nc::CategoryName(12), "bridge 45 m") == 0);
    CHECK(std::strcmp(nc::CategoryName(17), "jump ramp") == 0);
    CHECK(std::strcmp(nc::CategoryName(18), "other") == 0);
    CHECK(std::strcmp(nc::CategoryName(-1), "other") == 0);
}

void TestKey() {
    CHECK(nc::Key(E(7, 3, "abc123")) == "s:abc123");
    // without a server id: the place on a 1 m grid, rounded
    CHECK(nc::Key(E(26, 10, "", 100.4, -200.6, 30.5)) == "p:100,-201,31");
    CHECK(nc::Key(E(26, 10, "", 100.04, -200.96, 30.6)) == nc::Key(E(26, 10, "", 99.97, -201.02, 30.55)));  // a few cm apart
    nc::Entry bad = E(26, 10, "");
    bad.pos[1] = std::nan("");
    CHECK(nc::Key(bad) == "p:?");
    bad.pos[1] = 2e9;
    CHECK(nc::Key(bad) == "p:?");
    // the local id is never part of the key
    CHECK(nc::Key(E(7, 3, "x", 1, 2, 3, 100001)) == nc::Key(E(7, 3, "x", 9, 9, 9, 100777)));
}

void TestCrc() {
    CHECK(nc::Crc32Update(0, "123456789", 9) == 0xCBF43926u);
    CHECK(nc::Crc32Update(0, "", 0) == 0u);
    // incremental == one go
    const std::uint32_t a = nc::Crc32Update(nc::Crc32Update(0, "1234", 4), "56789", 5);
    CHECK(a == 0xCBF43926u);
    // the summary's CRC: independent of the order the census saw them, of the local ids and of the places (with a server id)
    std::vector<nc::Entry> w1 = {E(7, 3, "id-b", 1, 1, 1, 100003), E(35, 12, "id-a", 5, 5, 5, 100001), E(26, 10, "id-c", 2, 2, 2, 100002)};
    std::vector<nc::Entry> w2 = {E(26, 10, "id-c", 2.03, 2, 2, 100010), E(7, 3, "id-b", 1, 1, 1, 100011), E(35, 12, "id-a", 5, 5, 5, 100012)};
    const nc::Summary s1 = nc::Summarize(w1), s2 = nc::Summarize(w2);
    CHECK(s1.crc == s2.crc);
    CHECK(s1.crc != 0);
    CHECK(s1.n == 3);
    // one more, one different id, one different type: different CRCs
    std::vector<nc::Entry> w3 = w1;
    w3.push_back(E(10, 4, "id-d"));
    CHECK(nc::Summarize(w3).crc != s1.crc);
    std::vector<nc::Entry> w4 = w1;
    w4[0].server_id = "id-B";
    CHECK(nc::Summarize(w4).crc != s1.crc);
    std::vector<nc::Entry> w5 = w1;
    w5[0].type = 6;
    CHECK(nc::Summarize(w5).crc != s1.crc);
    // the key / type boundary cannot be shifted ("ab"+type vs "a"+...): the 0 byte separates them
    std::vector<nc::Item> x = {{"s:ab", 7}}, y = {{"s:a", 98}};
    CHECK(nc::Crc(x) != nc::Crc(y));
    // empty: 0
    CHECK(nc::Summarize({}).crc == 0u);
    CHECK(nc::Crc({}) == 0u);
}

void TestSummary() {
    std::vector<nc::Entry> w = {E(35, 12, "a"), E(35, 12, "b"), E(7, 3, "c"), E(26, 10, "", 1, 2, 3), E(99, 40, "z"), E(7, 3, "c")};
    const nc::Summary s = nc::Summarize(w);
    CHECK(s.n == 6);
    CHECK(s.by_category[12] == 2);
    CHECK(s.by_category[3] == 2);
    CHECK(s.by_category[10] == 1);
    CHECK(s.by_category[nc::kCategories] == 1);  // an unknown category
    CHECK(s.no_server_id == 1);
    CHECK(s.duplicate_keys == 1);
    CHECK(s.items.size() == 6);
    for (std::size_t i = 1; i < s.items.size(); ++i) CHECK(!(s.items[i] < s.items[i - 1]));  // sorted
    char line[512];
    const int n = nc::FormatLine(s, line, sizeof(line));
    CHECK(n > 0 && static_cast<std::size_t>(n) < sizeof(line));
    char want[512];
    std::snprintf(want, sizeof(want),
                  "net census: 6 net structures (by type: postbox 2, ladder 1, bridge 45 m 2, other 1), crc 0x%08X", static_cast<unsigned>(s.crc));
    CHECK(std::strcmp(line, want) == 0);
    if (std::strcmp(line, want) != 0) std::printf("  got  %s\n  want %s\n", line, want);
    // none
    const nc::Summary e = nc::Summarize({});
    nc::FormatLine(e, line, sizeof(line));
    CHECK(std::strcmp(line, "net census: 0 net structures (by type: none), crc 0x00000000") == 0);
    const nc::Summary one = nc::Summarize({E(7, 3, "q")});
    nc::FormatLine(one, line, sizeof(line));
    CHECK(std::strncmp(line, "net census: 1 net structure (by type: postbox 1), crc 0x", 56) == 0);
    // a short buffer is cut, never overrun
    char tiny[16];
    std::memset(tiny, 'x', sizeof(tiny));
    nc::FormatLine(s, tiny, 8);
    CHECK(tiny[7] == 0 && tiny[8] == 'x');
    CHECK(nc::FormatLine(s, nullptr, 10) == 0);
}

void TestDiff() {
    const nc::Summary h = nc::Summarize({E(35, 12, "a"), E(35, 12, "b"), E(7, 3, "c")});
    const nc::Summary g = nc::Summarize({E(35, 12, "b"), E(7, 3, "c"), E(10, 4, "d"), E(10, 4, "e")});
    std::size_t oa = 9, ob = 9;
    nc::Diff(h.items, g.items, &oa, &ob);
    CHECK(oa == 1 && ob == 2);
    nc::Diff(h.items, h.items, &oa, &ob);
    CHECK(oa == 0 && ob == 0);
    nc::Diff({}, g.items, &oa, &ob);
    CHECK(oa == 0 && ob == 4);
    nc::Diff(h.items, {}, &oa, nullptr);
    CHECK(oa == 3);
    // the same key with another type counts on both sides
    const nc::Summary t = nc::Summarize({E(34, 12, "a")});
    const nc::Summary u = nc::Summarize({E(35, 12, "a")});
    nc::Diff(t.items, u.items, &oa, &ob);
    CHECK(oa == 1 && ob == 1);
}

void TestSchedule() {
    nc::Schedule s;
    nc::Why w = nc::Why::asked;
    CHECK(!s.Take(0, &w));  // not armed (no world)
    s.World(1000);
    CHECK(!s.Take(5999, &w));
    CHECK(s.Take(6000, &w) && w == nc::Why::join);
    CHECK(!s.Take(6001, &w));
    CHECK(!s.Take(6000 + nc::Schedule::kPeriodMs - 1, &w));
    CHECK(s.Take(6000 + nc::Schedule::kPeriodMs, &w) && w == nc::Why::periodic);
    // the partner joins: a log 5 s later, then every 10 minutes from there
    s.Link(100000);
    CHECK(!s.Take(104999, &w));
    CHECK(s.Take(105000, &w) && w == nc::Why::link);
    CHECK(s.Take(105000 + nc::Schedule::kPeriodMs, &w) && w == nc::Why::periodic);
    // a link while the join log still waits: one log, "join"
    s.World(0);
    s.Link(1000);
    CHECK(s.Take(5000, &w) && w == nc::Why::join);
    CHECK(!s.Take(6000, &w));
    // a link never moves a due log later
    s.World(0);
    s.Take(5000, &w);
    s.Link(200000);
    CHECK(s.due == 205000);
    // off (back at the title): nothing; a link without a world arms nothing
    s.Off();
    CHECK(!s.Take(1e12, &w));
    s.Link(10);
    CHECK(!s.Take(1e12, &w));
    CHECK(std::strcmp(nc::WhyName(nc::Why::periodic), "10 min") == 0);
}

}  // namespace

int main() {
    TestClassify();
    TestKey();
    TestCrc();
    TestSummary();
    TestDiff();
    TestSchedule();
    if (g_fail) {
        std::printf("st_net_census_tests: %d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    std::printf("st_net_census_tests: all %d checks passed\n", g_checks);
    return 0;
}
