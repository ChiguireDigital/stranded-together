// The partner on the guest's map, the pure part (native/mod/partner_map_rules.hpp; round 41 M7 G59). No game.
#include <cstdio>
#include <cstring>

#include "partner_map_rules.hpp"

using namespace st::pmaprules;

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

In Far(double dist = 500, bool have = false) {
    In in;
    in.touch = true;
    in.session = true;
    in.pose_ok = true;
    in.pose_age_ms = 100;
    in.same_map = true;
    in.dist_m = dist;
    in.have = have;
    in.moved_m = 0;
    in.since_place_ms = 5000;
    in.now = 100000;
    return in;
}

void TestGate() {
    CHECK(GateOf(2, true, true) == Gate::on);
    CHECK(GateOf(1, true, true) == Gate::off_host);   // never on the host: his real save would keep it
    CHECK(GateOf(1, false, true) == Gate::off_host);
    CHECK(GateOf(2, false, true) == Gate::off_own_save);
    CHECK(GateOf(2, true, false) == Gate::off_config);
    CHECK(GateOf(0, true, true) == Gate::off_solo);
    CHECK(std::strstr(GateText(Gate::off_host), "real save") != nullptr);
}

void TestLetter() {
    bool none[5] = {};
    CHECK(PickLetter(none) == 4);  // E first
    bool e[5] = {false, false, false, false, true};
    CHECK(PickLetter(e) == 3);
    bool ae[5] = {true, true, true, true, false};
    CHECK(PickLetter(ae) == 4);
    bool all[5] = {true, true, true, true, true};
    CHECK(PickLetter(all) == -1);
    bool only_a[5] = {false, true, true, true, true};
    CHECK(PickLetter(only_a) == 0);
}

void TestDecide() {
    // far, none yet: add
    {
        State s;
        const Out o = Decide(s, Far());
        CHECK(o.act == Act::add);
    }
    // far, placed, he has not moved: nothing; moved 3 m a second later: move; moved but within the step: nothing
    {
        State s;
        In in = Far(500, true);
        CHECK(Decide(s, in).act == Act::none);
        in.moved_m = 3.0;
        CHECK(Decide(s, in).act == Act::move);
        in.since_place_ms = 400;
        CHECK(Decide(s, in).act == Act::none);
        in.moved_m = 2.9;
        in.since_place_ms = 5000;
        CHECK(Decide(s, in).act == Act::none);
    }
    // the world not played: never touched, whatever else
    {
        State s;
        In in = Far(500, true);
        in.touch = false;
        in.session = false;
        CHECK(Decide(s, in).act == Act::none);
    }
    // each reason to remove it
    {
        const char* kinds[] = {"session", "user", "saving", "stale", "nopose", "map", "me"};
        for (const char* k : kinds) {
            State s;
            In in = Far(500, true);
            if (!std::strcmp(k, "session")) in.session = false;
            if (!std::strcmp(k, "user")) in.paused_by_user = true;
            if (!std::strcmp(k, "saving")) in.saving = true;
            if (!std::strcmp(k, "stale")) in.pose_age_ms = kPoseFreshMs + 1;
            if (!std::strcmp(k, "nopose")) in.pose_ok = false;
            if (!std::strcmp(k, "map")) in.same_map = false;
            if (!std::strcmp(k, "me")) in.dist_m = -1;
            const Out o = Decide(s, in);
            CHECK(o.act == Act::remove);
            in.have = false;
            CHECK(Decide(s, in).act == Act::none);  // nothing to remove: nothing done
        }
    }
    // the distance hysteresis: hidden below 50, shown from 80
    {
        State s;
        In in = Far(60, false);
        CHECK(Decide(s, in).act == Act::none);  // 60 m: not shown yet (below 80)
        in.dist_m = 80;
        CHECK(Decide(s, in).act == Act::add);
        in.have = true;
        in.dist_m = 60;
        CHECK(Decide(s, in).act == Act::none);  // between: stays
        in.dist_m = 49;
        CHECK(Decide(s, in).act == Act::remove);
        in.have = false;
        in.dist_m = 70;
        CHECK(Decide(s, in).act == Act::none);  // between again: stays hidden
        in.dist_m = 81;
        CHECK(Decide(s, in).act == Act::add);
    }
    // a stale pose resets the hysteresis: shown again only from 80 m
    {
        State s;
        In in = Far(100, false);
        CHECK(Decide(s, in).act == Act::add);
        in.have = true;
        in.pose_ok = false;
        CHECK(Decide(s, in).act == Act::remove);
        in.have = false;
        in.pose_ok = true;
        in.dist_m = 60;
        CHECK(Decide(s, in).act == Act::none);
    }
    // negative pose age (clock) counts as not fresh
    {
        State s;
        In in = Far(500, false);
        in.pose_age_ms = -5;
        CHECK(Decide(s, in).act == Act::none);
    }
}

void TestVanish() {
    // reached 30 m away: hidden below 50 (30 + 20 is lower than the 50 default), shown from 80
    {
        State s;
        CHECK(NoteVanished(s, 30, 1000));
        CHECK(s.reach_m == kHideM);
        CHECK(ShowM(s) == kShowM);
    }
    // reached 90 m away (the game's distance is larger than ours): hidden below 110, shown from 140
    {
        State s;
        CHECK(NoteVanished(s, 90, 1000));
        CHECK(s.reach_m == 110.0);
        CHECK(ShowM(s) == 140.0);
        In in = Far(120, false);
        CHECK(Decide(s, in).act == Act::none);
        in.dist_m = 140;
        CHECK(Decide(s, in).act == Act::add);
        in.have = true;
        in.dist_m = 105;
        CHECK(Decide(s, in).act == Act::remove);
    }
    // capped
    {
        State s;
        CHECK(NoteVanished(s, 240, 1000));
        CHECK(s.reach_m == kReachMaxM);
    }
    // far away: removed on her map; the third within 2 min pauses it for 2 min
    {
        State s;
        CHECK(!NoteVanished(s, 800, 1000));
        CHECK(s.paused_until == 0);
        CHECK(!NoteVanished(s, 800, 2000));
        CHECK(!NoteVanished(s, 800, 3000));
        CHECK(s.paused_until == 3000 + kPauseMs);
        In in = Far(800, false);
        in.now = 4000;
        CHECK(Decide(s, in).act == Act::none);
        in.now = 3000 + kPauseMs;
        CHECK(Decide(s, in).act == Act::add);
    }
    // removals far apart never pause it
    {
        State s;
        CHECK(!NoteVanished(s, 800, 1000));
        CHECK(!NoteVanished(s, 800, 1000 + kVanishWindowMs + 1));
        CHECK(!NoteVanished(s, 800, 1000 + 2 * kVanishWindowMs + 2));
        CHECK(s.paused_until == 0);
    }
}

void TestSpotAndText() {
    CHECK(SameSpot(10.0, 10.0, 10.5, 10.5));
    CHECK(!SameSpot(10.0, 10.0, 11.0, 11.0));
    char t[96];
    MarkedText("Porter", 4, t, sizeof(t));
    CHECK(std::strcmp(t, "Porter is on your map: route E") == 0);
    MarkedText("", 0, t, sizeof(t));
    CHECK(std::strcmp(t, "The host is on your map: route A") == 0);
    MarkedText(nullptr, 9, t, sizeof(t));
    CHECK(std::strcmp(t, "The host is on your map: route ?") == 0);
    CHECK(std::strcmp(ActName(Act::move), "move") == 0);
}

}  // namespace

int main() {
    TestGate();
    TestLetter();
    TestDecide();
    TestVanish();
    TestSpotAndText();
    std::printf("partner_map_rules: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
