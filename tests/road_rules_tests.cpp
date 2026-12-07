// Roads and signs' pure part (native/mod/road_rules.hpp, milestone M10 gaps G80 + G81): the paver's completion, the
// summary and its CRC, the story key's mix, the host's road tracker (baseline, edges, a paver dropped for a moment), the
// sign key, the sign census and its log line. No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "road_rules.hpp"

namespace rr = st::roadrules;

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

rr::Paver P(std::uint32_t id, std::uint32_t level, std::uint32_t max_level = 1, std::uint8_t state = 1, bool removing = false) {
    rr::Paver p;
    p.id = id;
    p.road = static_cast<std::int32_t>(id % 100);
    p.level = level;
    p.max_level = max_level;
    p.state = state;
    p.removing = removing;
    return p;
}
rr::Sign S(double x, double y, double z, std::uint32_t kind, std::uint8_t type = 1) {
    rr::Sign s;
    s.pos[0] = x, s.pos[1] = y, s.pos[2] = z;
    s.kind = kind;
    s.type = type;
    return s;
}

void TestCrc() {
    CHECK(rr::Crc32Update(0, "123456789", 9) == 0xCBF43926u);
    CHECK(rr::IdsCrc({}) == 0);
    CHECK(rr::IdsCrc({1, 2}) != rr::IdsCrc({2, 1}));  // order matters: callers sort
    CHECK(rr::IdsCrc({1, 2}) != rr::IdsCrc({1, 3}));
}

void TestComplete() {
    CHECK(!rr::Complete(0, 1));
    CHECK(rr::Complete(1, 1));
    CHECK(!rr::Complete(1, 2));
    CHECK(rr::Complete(2, 2));
    CHECK(rr::Complete(1, 0));   // unreadable config: any level
    CHECK(!rr::Complete(0, 0));
    CHECK(!rr::Complete(P(5, 1, 1, 1, true)));  // removing: not counted
    CHECK(rr::Complete(P(5, 1, 1, 2)));         // worn is still built
}

void TestSummary() {
    std::vector<rr::Paver> a = {P(30, 1), P(10, 0), P(20, 1, 1, 2), P(40, 0, 1, 1, true)};
    const rr::Summary s = rr::Summarize(a);
    CHECK(s.n == 4);
    CHECK(s.complete == 2);
    CHECK(s.worn == 1);
    CHECK(s.removing == 1);
    CHECK(s.crc == rr::IdsCrc({20, 30}));
    std::vector<rr::Paver> b = {P(20, 1, 1, 2), P(40, 0, 1, 1, true), P(10, 0), P(30, 1)};
    CHECK(rr::Summarize(b).crc == s.crc);  // order independent
    b[2].level = 1;
    CHECK(rr::Summarize(b).crc != s.crc);  // a new completion changes it
    char line[200];
    rr::FormatLine(s, line, sizeof(line));
    CHECK(std::strstr(line, "roads: 4 auto-pavers, 2 complete, 1 worn (some removing), crc 0x") == line);
    rr::FormatLine(rr::Summarize({}), line, sizeof(line));
    CHECK(std::strcmp(line, "roads: 0 auto-pavers, 0 complete, 0 worn, crc 0x00000000") == 0);
    CHECK(rr::FormatLine(s, nullptr, 0) == 0);
}

void TestMix() {
    CHECK(rr::Mix(0) != 0);
    CHECK(rr::Mix(1) != rr::Mix(2));
    CHECK(rr::Mix(0x12345678u) != rr::Mix(0x12345679u));
    CHECK(rr::Mix(rr::IdsCrc({1})) != rr::Mix(rr::IdsCrc({2})));
}

void TestTracker() {
    rr::Tracker t;
    // the first read is the baseline: no edge even with complete pavers
    std::vector<std::uint32_t> e = t.Update({P(1, 1), P(2, 0), P(3, 1)});
    CHECK(t.have);
    CHECK(e.empty());
    CHECK(t.done == (std::vector<std::uint32_t>{1, 3}));
    const std::uint32_t base = t.crc;
    CHECK(base == rr::IdsCrc({1, 3}));
    // nothing new
    CHECK(t.Update({P(1, 1), P(2, 0), P(3, 1)}).empty());
    CHECK(t.crc == base);
    // paver 2 completes: one edge, the key changes
    e = t.Update({P(1, 1), P(2, 1), P(3, 1)});
    CHECK(e == (std::vector<std::uint32_t>{2}));
    CHECK(t.crc == rr::IdsCrc({1, 2, 3}));
    // a paver missing from the live list for a moment: no change, no edge
    CHECK(t.Update({P(2, 1)}).empty());
    CHECK(t.crc == rr::IdsCrc({1, 2, 3}));
    // it comes back: still no edge
    CHECK(t.Update({P(1, 1), P(2, 1), P(3, 1)}).empty());
    // two at once
    e = t.Update({P(1, 1), P(2, 1), P(3, 1), P(4, 2, 2), P(5, 1)});
    CHECK(e == (std::vector<std::uint32_t>{4, 5}));
    // a level below the last one is not complete
    CHECK(t.Update({P(6, 1, 2)}).empty());
    // a new world
    t.Reset();
    CHECK(!t.have && t.done.empty() && t.crc == 0);
    CHECK(t.Update({P(9, 1)}).empty());  // its baseline again
    CHECK(t.crc == rr::IdsCrc({9}));
    // a world with no complete paver: the baseline crc is 0, the first completion an edge
    rr::Tracker u;
    CHECK(u.Update({P(7, 0)}).empty());
    CHECK(u.crc == 0);
    CHECK(u.Update({P(7, 1)}) == (std::vector<std::uint32_t>{7}));
}

void TestSigns() {
    CHECK(rr::SignKey(S(1.4, 2.6, -3.5, 0, 7)) == "1,3,-4/7");
    CHECK(rr::SignKey(S(std::nan(""), 0, 0, 0, 2)).substr(0, 1) == "?");
    CHECK(std::strcmp(rr::SignKindName(0), "own") == 0 && std::strcmp(rr::SignKindName(1), "online") == 0 &&
          std::strcmp(rr::SignKindName(2), "saved") == 0 && std::strcmp(rr::SignKindName(9), "other") == 0);
    std::vector<rr::Sign> a = {S(10, 0, 10, 2), S(20, 0, 20, 1), S(30, 0, 30, 0), S(40, 0, 40, 5)};
    const rr::SignSummary s = rr::SummarizeSigns(a);
    CHECK(s.n == 4 && s.own == 1 && s.online == 1 && s.saved == 1 && s.other == 1);
    CHECK(s.keys.size() == 2);   // own + saved only
    CHECK(s.duplicate_keys == 0);
    // online signs do not change the crc; order does not
    std::vector<rr::Sign> b = {S(30, 0, 30, 0), S(10, 0, 10, 2), S(99, 0, 99, 1)};
    CHECK(rr::SummarizeSigns(b).crc == s.crc);
    // a new own sign changes it; the same place in the other world (own there, saved here) keys alike
    b.push_back(S(50, 0, 50, 0));
    CHECK(rr::SummarizeSigns(b).crc != s.crc);
    std::vector<rr::Sign> c = {S(30, 0, 30, 2), S(10, 0, 10, 2)};
    CHECK(rr::SummarizeSigns(c).crc == s.crc);
    // a different type at the same place differs
    std::vector<rr::Sign> d = {S(30, 0, 30, 0, 2), S(10, 0, 10, 2)};
    CHECK(rr::SummarizeSigns(d).crc != s.crc);
    // duplicates counted
    std::vector<rr::Sign> e = {S(1, 1, 1, 2), S(1.2, 1, 1, 2)};
    CHECK(rr::SummarizeSigns(e).duplicate_keys == 1);
    CHECK(rr::SummarizeSigns({}).crc == 0);
    char line[200];
    rr::FormatSignLine(s, line, sizeof(line));
    CHECK(std::strstr(line, "sign census: 4 signs (own 1, online 1, saved 1, other 1), crc 0x") == line);
    rr::FormatSignLine(rr::SummarizeSigns({S(0, 0, 0, 2)}), line, sizeof(line));
    CHECK(std::strstr(line, "sign census: 1 sign (own 0, online 0, saved 1), crc 0x") == line);
}
}  // namespace

// Round 45 (G80 phase B): her devote on his paver: the guards, the clamp, the refusal line, the verdict after her load.
void TestDevote() {
    rr::HisPaver h;
    h.found = true, h.road = 165989191, h.pos[0] = 100, h.pos[1] = 200, h.pos[2] = 30, h.level = 1, h.max_level = 2, h.status = 1;
    const double here[3] = {100.5, 199.0, 30.2};
    CHECK(rr::DecideDevote(true, h, 165989191, here) == rr::DevoteWhy::ok);
    CHECK(rr::DecideDevote(false, h, 165989191, here) == rr::DevoteWhy::off);
    rr::HisPaver none;
    CHECK(rr::DecideDevote(true, none, 165989191, here) == rr::DevoteWhy::no_paver);
    CHECK(rr::DecideDevote(true, h, 7, here) == rr::DevoteWhy::differs);
    const double far[3] = {110, 200, 30};
    CHECK(rr::DecideDevote(true, h, 165989191, far) == rr::DevoteWhy::differs);
    const double nan3[3] = {std::nan(""), 200, 30};
    CHECK(rr::DecideDevote(true, h, 165989191, nan3) == rr::DevoteWhy::differs);
    rr::HisPaver x = h;
    x.removing = true;
    CHECK(rr::DecideDevote(true, x, 165989191, here) == rr::DevoteWhy::removing);
    x = h, x.level = 2;
    CHECK(rr::DecideDevote(true, x, 165989191, here) == rr::DevoteWhy::complete);
    x = h, x.status = 2;
    CHECK(rr::DecideDevote(true, x, 165989191, here) == rr::DevoteWhy::complete);
    x = h, x.status = 4;
    CHECK(rr::DecideDevote(true, x, 165989191, here) == rr::DevoteWhy::running);
    x = h, x.status = 3;
    CHECK(rr::DecideDevote(true, x, 165989191, here) == rr::DevoteWhy::no_levels);
    x = h, x.status = 0;  // enough for the next level but not started: still takes more (the clamp decides)
    CHECK(rr::DecideDevote(true, x, 165989191, here) == rr::DevoteWhy::ok);

    const std::int32_t m[6] = {0, 0, 400, 100, 0, 0}, need[6] = {594, 0, 1760, 1320, 0, 0}, inv[6] = {594, 0, 1500, 1320, 0, 0};
    const rr::DevoteClamp c = rr::ClampDevote(m, need, inv);
    CHECK(c.applied[2] == 260 && c.excess[2] == 140 && c.applied[3] == 0 && c.excess[3] == 100 && c.any_applied && c.any_excess);
    const std::int32_t inv0[6] = {};
    const rr::DevoteClamp c0 = rr::ClampDevote(m, need, inv0);
    CHECK(c0.applied[2] == 400 && c0.applied[3] == 100 && !c0.any_excess);
    const std::int32_t full[6] = {594, 0, 1760, 1320, 0, 0};
    const rr::DevoteClamp cf = rr::ClampDevote(m, need, full);
    CHECK(!cf.any_applied && cf.excess[2] == 400);
    const std::int32_t neg[6] = {-5, 0, 0, 0, 0, 0};
    CHECK(!rr::ClampDevote(neg, need, inv0).any_applied && !rr::ClampDevote(neg, need, inv0).any_excess);

    char line[160];
    rr::FormatRefusal(rr::DevoteWhy::complete, "Robin", line, sizeof(line));
    CHECK(std::strcmp(line, "Road contribution not taken by Robin's world: the road is already built there") == 0);
    rr::FormatRefusal(rr::DevoteWhy::fault, nullptr, line, sizeof(line));
    CHECK(std::strcmp(line, "Road contribution not taken by the host's world: not possible now") == 0);
    CHECK(rr::WhyOk(10) && !rr::WhyOk(11) && rr::kDevoteWhyMax == 10);
    CHECK(std::strcmp(rr::DevoteWhyName(rr::DevoteWhy::dev_real), "a dev test devote and his saves are real") == 0);

    const std::int32_t his[6] = {594, 0, 1900, 0, 0, 0};
    std::int32_t hers[6] = {594, 0, 1900, 0, 0, 0};
    CHECK(std::strcmp(rr::PaverVerdict(hers, 1, his, 1), "equal (her paver follows his)") == 0);
    hers[2] = 1500;
    CHECK(std::strncmp(rr::PaverVerdict(hers, 1, his, 1), "DIFFER", 6) == 0);
    hers[2] = 2000;
    CHECK(std::strncmp(rr::PaverVerdict(hers, 1, his, 1), "equal or further", 16) == 0);
    CHECK(std::strncmp(rr::PaverVerdict(his, 0, his, 1), "DIFFER", 6) == 0);
    CHECK(std::strncmp(rr::PaverVerdict(his, 2, his, 1), "equal or further", 16) == 0);
}

int main() {
    TestCrc();
    TestComplete();
    TestSummary();
    TestMix();
    TestTracker();
    TestSigns();
    TestDevote();
    std::printf("road_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
