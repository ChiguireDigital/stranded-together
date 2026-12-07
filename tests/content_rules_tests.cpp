// The story content beyond the follow and the DC rematches, the pure part (native/mod/content_rules.hpp; round 47 M13 G112 + G113).
// No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "content_rules.hpp"

using namespace st::contentrules;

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

void TestCatalogue() {
    volatile int count = kItemCount;  // (volatile: not a constant condition)
    CHECK(count == 18);
    CHECK(CountKind(Kind::story) == 6 && CountKind(Kind::rematch) == 12);
    for (int i = 0; i < kItemCount; ++i) {
        const Item& it = kItems[i];
        CHECK(Find(it.id) == &it);  // unique ids
        CHECK(it.name && it.name[0]);
        if (it.kind == Kind::story) {
            CHECK(it.boss == Boss::none && it.base == 0 && it.notice && it.host_only);
            CHECK(std::strstr(it.notice, "%s") != nullptr && std::strchr(std::strchr(it.notice, '%') + 1, '%') == nullptr);  // one %s
        } else {
            CHECK(it.boss != Boss::none && it.base > 0 && it.base < 1000 && !it.notice);
            CHECK(it.id % 1000 == it.base % 1000 || it.id == 25500);  // 20430 -> 430; 25500 -> 500
        }
    }
    CHECK(Find(510) && Find(510)->order == 55 && Find(510)->episode == 8 && Find(510)->area == 200);
    CHECK(Find(660) && Find(660)->order == 70 && Find(660)->episode == 14);
    CHECK(Find(810)->order == 78 && Find(820)->order == 79 && Find(800)->order == 0);
    CHECK(Find(590) && Find(590)->order == 0);
    CHECK(Find(20615)->boss == Boss::higgs && Find(20615)->area == 600 && Find(20615)->base == 615);
    CHECK(Find(20610)->boss == Boss::titan && Find(20610)->area == 1400);
    CHECK(Find(25500)->boss == Boss::cliff && Find(25500)->area == 510);
    CHECK(Find(25320)->boss == Boss::cliff && Find(25630)->boss == Boss::cliff);
    CHECK(Find(20130)->boss == Boss::octopus && Find(20430)->boss == Boss::quad && Find(20640)->boss == Boss::whale);
    CHECK(!Find(0) && !Find(615) && !Find(320) && !Find(60) && !Find(0x100000000ull + 510));
    char b[200];
    FormatItem(*Find(510), b, sizeof(b));
    CHECK(std::strcmp(b, "id 510 (Order 55, Episode 8, area 200): Heartman's lab (m510)") == 0);
    FormatItem(*Find(20615), b, sizeof(b));
    CHECK(std::strcmp(b, "id 20615 (Order 65, no episode, area 600): the Higgs rematch (20615), Higgs, base 615") == 0);
    FormatItem(*Find(590), b, sizeof(b));
    CHECK(std::strstr(b, "Order ?") && std::strstr(b, "Episode 8"));
    FormatItem(*Find(20130), b, sizeof(b));
    CHECK(std::strstr(b, "area ?") != nullptr);
    FormatItem(*Find(510), b, 8);  // truncated, terminated
    CHECK(std::strlen(b) == 7);
    CHECK(CatcherClass1(Boss::octopus) == 1 && CatcherClass1(Boss::quad) == 2 && CatcherClass1(Boss::whale) == 3 && CatcherClass1(Boss::titan) == 4);
    CHECK(CatcherClass1(Boss::cliff) == 0 && CatcherClass1(Boss::higgs) == 0 && CatcherClass1(Boss::none) == 0);
}

void TestProfile() {
    ProfileIn d;  // this build's defaults: Cliff shared, Higgs puppet, catcher_link off, quad only
    CHECK(ProfileOf(Boss::cliff, d).path == Path::shared);
    CHECK(ProfileOf(Boss::higgs, d).path == Path::puppet);
    CHECK(ProfileOf(Boss::quad, d).path == Path::host_only && std::strstr(ProfileOf(Boss::quad, d).why, "catcher_link=0"));
    CHECK(ProfileOf(Boss::titan, d).path == Path::host_only);
    CHECK(ProfileOf(Boss::none, d).path == Path::off);
    ProfileIn c = d;
    c.catcher_link = true;
    CHECK(ProfileOf(Boss::quad, c).path == Path::catcher_pair_or_puppet);
    CHECK(ProfileOf(Boss::octopus, c).path == Path::host_only && std::strstr(ProfileOf(Boss::octopus, c).why, "catcher_link_types"));
    CHECK(ProfileOf(Boss::titan, c).path == Path::host_only && std::strstr(ProfileOf(Boss::titan, c).why, "opt-in"));
    c.catcher_types = (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4);  // octopus, quad, whale, titan
    CHECK(ProfileOf(Boss::octopus, c).path == Path::catcher_pair_or_puppet);
    CHECK(ProfileOf(Boss::whale, c).path == Path::catcher_pair);  // no Whale body
    CHECK(ProfileOf(Boss::titan, c).path == Path::titan_link);
    c.catcher_puppet = false;
    CHECK(ProfileOf(Boss::quad, c).path == Path::catcher_pair && ProfileOf(Boss::titan, c).path == Path::titan_link);
    ProfileIn h = d;
    h.higgs_puppet = false;
    CHECK(ProfileOf(Boss::higgs, h).path == Path::host_only);
    h.higgs_shared = true;
    CHECK(ProfileOf(Boss::higgs, h).path == Path::shared);
    h.boss_share = false;
    CHECK(ProfileOf(Boss::higgs, h).path == Path::host_only && ProfileOf(Boss::cliff, h).path == Path::host_only);
    CHECK(std::strstr(ProfileOf(Boss::cliff, h).why, "boss_share=0"));
    ProfileIn k = d;
    k.cliff_shared = false;
    CHECK(ProfileOf(Boss::cliff, k).path == Path::host_only && std::strstr(ProfileOf(Boss::cliff, k).why, "boss_shared_classes"));
    k.boss_puppet = false;
    CHECK(ProfileOf(Boss::higgs, k).path == Path::host_only);
    ProfileIn o = c;
    o.boss_sync = false;
    for (Boss b : {Boss::cliff, Boss::higgs, Boss::octopus, Boss::quad, Boss::whale, Boss::titan}) CHECK(ProfileOf(b, o).path == Path::off);
    for (Path p : {Path::host_only, Path::shared, Path::puppet, Path::catcher_pair, Path::catcher_pair_or_puppet, Path::titan_link, Path::off}) {
        CHECK(std::strcmp(PathName(p), "?") != 0);
        CHECK(PathWords(p)[0] != 0);
    }
}

void TestWatch() {
    Watch w;
    Edge e[16];
    // the first read: the baseline (its catalogued ones once, baseline set); others ignored
    const std::uint64_t a[] = {60, 65, 510};
    int k = WatchStep(w, a, 3, e, 16);
    CHECK(k == 1 && e[0].item == Find(510) && e[0].started && e[0].baseline);
    CHECK(w.have && w.n == 1);
    // the same again: nothing
    CHECK(WatchStep(w, a, 3, e, 16) == 0);
    // a rematch starts (order in the list does not matter)
    const std::uint64_t b[] = {20615, 510, 65};
    k = WatchStep(w, b, 3, e, 16);
    CHECK(k == 1 && e[0].item == Find(20615) && e[0].started && !e[0].baseline);
    // 510 ends, 660 starts
    const std::uint64_t c[] = {20615, 660};
    k = WatchStep(w, c, 2, e, 16);
    CHECK(k == 2);
    CHECK(e[0].item == Find(660) && e[0].started && !e[0].baseline);
    CHECK(e[1].item == Find(510) && !e[1].started);
    // everything ends; an empty list
    k = WatchStep(w, nullptr, 0, e, 16);
    CHECK(k == 2 && !e[0].started && !e[1].started);
    CHECK(w.n == 0 && w.starts == 3 && w.ends == 3);
    // duplicates count once; cap respected
    const std::uint64_t d[] = {20430, 20430, 25500, 800};
    k = WatchStep(w, d, 4, e, 2);
    CHECK(k == 2 && w.n == 3);
    // a reset: the next read is a baseline again
    WatchReset(w);
    k = WatchStep(w, d, 4, e, 16);
    CHECK(k == 3 && e[0].baseline && e[1].baseline && e[2].baseline);
    // out == nullptr writes nothing but keeps the state
    WatchReset(w);
    CHECK(WatchStep(w, d, 4, nullptr, 16) == 0 && w.n == 3);
}

void TestNotice() {
    ProfileIn d;
    char t[200];
    Edge e{Find(20615), true, false};
    CHECK(NoticeText(e, ProfileOf(Boss::higgs, d), "Taylor", t, sizeof(t)));
    CHECK(std::strcmp(t, "Taylor started the Higgs rematch (20615): you see the boss there and your hits count") == 0);
    e = Edge{Find(25500), true, false};
    CHECK(NoticeText(e, ProfileOf(Boss::cliff, d), "", t, sizeof(t)));
    CHECK(std::strcmp(t, "The host started the ranked Cliff rematch, WW2 (25500): you fight the same boss together") == 0);
    e = Edge{Find(20130), true, false};
    CHECK(NoticeText(e, ProfileOf(Boss::octopus, d), "A", t, sizeof(t)) && std::strstr(t, "their world only"));
    e = Edge{Find(510), true, false};
    CHECK(NoticeText(e, ProfileOf(Boss::none, d), "A", t, sizeof(t)));
    CHECK(std::strcmp(t, "A is at Heartman's lab: its scenes play in their world, you see them after their next save") == 0);
    e = Edge{Find(660), true, false};
    CHECK(NoticeText(e, ProfileOf(Boss::none, d), "A", t, sizeof(t)) && std::strstr(t, "post-game"));
    // never for a baseline, an end or no item
    e = Edge{Find(510), true, true};
    CHECK(!NoticeText(e, ProfileOf(Boss::none, d), "A", t, sizeof(t)) && t[0] == 0);
    e = Edge{Find(510), false, false};
    CHECK(!NoticeText(e, ProfileOf(Boss::none, d), "A", t, sizeof(t)));
    e = Edge{nullptr, true, false};
    CHECK(!NoticeText(e, ProfileOf(Boss::none, d), "A", t, sizeof(t)));
    e = Edge{Find(20615), true, false};
    CHECK(!NoticeText(e, ProfileOf(Boss::higgs, d), "A", nullptr, 0));
    // the route after kNoticeDelayMs: posted; kept out in his synced fight (the HUD hides the info log there); log only for host_save=0
    CHECK(NoticeRouteOf(true, false) == NoticeRoute::post);
    CHECK(NoticeRouteOf(true, true) == NoticeRoute::in_fight);
    CHECK(NoticeRouteOf(false, false) == NoticeRoute::log_only);
    CHECK(NoticeRouteOf(false, true) == NoticeRoute::log_only);
    volatile double delay = kNoticeDelayMs;
    CHECK(delay >= 1000 && delay <= 10000);
}

void TestPostGame() {
    const std::uint64_t roll = kGsStaffRoll, room = 1ull << 3, cut = 0x40, movie = 1ull << 18, mem = kGsCliffMemories;
    CHECK(PostGameBlock(0, true, false) == nullptr);
    CHECK(std::strcmp(PostGameBlock(0, false, false), "no game state") == 0);
    CHECK(std::strcmp(PostGameBlock(roll, true, false), "EndingStaffRoll") == 0);
    CHECK(std::strcmp(PostGameBlock(mem, true, false), "MemoriesOfCliff") == 0);
    CHECK(std::strcmp(PostGameBlock(room, true, false), "PrivateRoom") == 0);
    CHECK(std::strcmp(PostGameBlock(room | cut | (1ull << 39), true, false), "PrivateRoom") == 0);  // the playable room is no cutscene
    CHECK(std::strcmp(PostGameBlock(cut, true, false), "Cutscene") == 0);
    CHECK(std::strcmp(PostGameBlock(movie, true, false), "Movie") == 0);
    CHECK(std::strcmp(PostGameBlock(1ull << 30, true, false), "DirectIntoPrivateRoom") == 0);
    CHECK(std::strcmp(PostGameBlock(1ull << 29, true, false), "AreaChanging") == 0);
    CHECK(std::strcmp(PostGameBlock(0, true, true), "Loading") == 0);

    PostGame p;
    const char* why = nullptr;
    // nothing before a roll; unreadable state changes nothing
    CHECK(PostGameTick(p, 0, 0, true, false) == PostGameStep::none);
    CHECK(PostGameTick(p, 10, roll, false, false) == PostGameStep::none && !p.roll);
    // the roll
    CHECK(PostGameTick(p, 1000, roll | movie, true, false) == PostGameStep::roll_start && p.roll && p.rolls == 1);
    CHECK(PostGameTick(p, 2000, roll | movie, true, false) == PostGameStep::none);
    CHECK(PostGameTick(p, 3000, roll, false, false) == PostGameStep::none && p.roll);  // a bad read mid-roll: still on
    CHECK(PostGameTick(p, 60000, movie, true, false) == PostGameStep::roll_end && p.waiting && p.end_ms == 60000);
    // the private room and a cutscene hold it
    CHECK(PostGameTick(p, 61000, room | cut, true, false, &why) == PostGameStep::wait && why && std::strcmp(why, "Cutscene") == 0);
    CHECK(PostGameTick(p, 62000, room | cut | (1ull << 39), true, false, &why) == PostGameStep::wait && std::strcmp(why, "PrivateRoom") == 0);
    // out of the room: clean for 5 s, a flicker restarts it
    CHECK(PostGameTick(p, 100000, 0, true, false, &why) == PostGameStep::wait && why == nullptr);
    CHECK(PostGameTick(p, 103000, 0, true, false) == PostGameStep::wait);
    CHECK(PostGameTick(p, 103500, 0, true, true, &why) == PostGameStep::wait && std::strcmp(why, "Loading") == 0);
    CHECK(PostGameTick(p, 104000, 0, true, false) == PostGameStep::wait);
    CHECK(PostGameTick(p, 108900, 0, true, false) == PostGameStep::wait);
    CHECK(PostGameTick(p, 109000, 0, true, false) == PostGameStep::fire && p.returns == 1 && !p.waiting);
    // once: nothing after
    CHECK(PostGameTick(p, 120000, 0, true, false) == PostGameStep::none);
    // a second roll, then the window runs out while in the room
    CHECK(PostGameTick(p, 200000, roll, true, false) == PostGameStep::roll_start && p.rolls == 2);
    CHECK(PostGameTick(p, 210000, room, true, false) == PostGameStep::roll_end);
    CHECK(PostGameTick(p, 210000 + kPostGameWindowMs, room, true, false) == PostGameStep::wait);
    CHECK(PostGameTick(p, 210001 + kPostGameWindowMs, room, true, false) == PostGameStep::expire && p.expired == 1 && !p.waiting);
    CHECK(PostGameTick(p, 220001 + kPostGameWindowMs, 0, true, false) == PostGameStep::none);
    // a reset (a new world) drops a roll and its wait
    CHECK(PostGameTick(p, 300000000, roll, true, false) == PostGameStep::roll_start);
    PostGameReset(p);
    CHECK(!p.roll && !p.waiting);
    CHECK(PostGameTick(p, 300001000, 0, true, false) == PostGameStep::none);
    for (PostGameStep s : {PostGameStep::none, PostGameStep::roll_start, PostGameStep::roll_end, PostGameStep::wait, PostGameStep::fire,
                           PostGameStep::expire})
        CHECK(std::strcmp(PostGameStepName(s), "?") != 0);
}
}  // namespace

int main() {
    TestCatalogue();
    TestProfile();
    TestWatch();
    TestNotice();
    TestPostGame();
    std::printf("content_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
