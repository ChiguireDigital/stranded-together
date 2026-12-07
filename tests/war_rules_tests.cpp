// The war sections' gimmicks, the pure part (native/mod/war_rules.hpp; round 47 M13 G111). No game.
#include <cstdio>
#include <cstring>

#include "war_rules.hpp"

using namespace st::warrules;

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

void TestAreas() {
    CHECK(WarArea(500) && WarArea(510) && WarArea(520));
    CHECK(!WarArea(600) && !WarArea(100) && !WarArea(0) && !WarArea(-1) && !WarArea(1400));
    CHECK(std::strcmp(WarName(500), "WW1") == 0 && std::strcmp(WarName(510), "WW2") == 0 && std::strcmp(WarName(520), "Vietnam") == 0);
}

FreezeIn Good() {
    FreezeIn f;
    f.on = true, f.role = 2, f.host_save = true, f.hooked = true, f.area = 500, f.host_known = true, f.host_area = 500;
    return f;
}

void TestFreeze() {
    CHECK(FreezeOf(Good()) == Freeze::frozen && Frozen(FreezeOf(Good())));
    FreezeIn f = Good();
    f.on = false;
    CHECK(FreezeOf(f) == Freeze::off_ini);
    f = Good(), f.role = 1;
    CHECK(FreezeOf(f) == Freeze::not_guest);  // the host's launchers are the real ones: never frozen
    f = Good(), f.role = 0;
    CHECK(FreezeOf(f) == Freeze::not_guest);
    f = Good(), f.host_save = false;
    CHECK(FreezeOf(f) == Freeze::real_save);  // only her sandbox
    f = Good(), f.hooked = false;
    CHECK(FreezeOf(f) == Freeze::not_hooked);
    f = Good(), f.area = 600, f.host_area = 600;
    CHECK(FreezeOf(f) == Freeze::not_war);
    f = Good(), f.area = -1;
    CHECK(FreezeOf(f) == Freeze::not_war);
    f = Good(), f.host_known = false;
    CHECK(FreezeOf(f) == Freeze::host_unknown);
    f = Good(), f.host_area = 100;
    CHECK(FreezeOf(f) == Freeze::host_elsewhere);
    f = Good(), f.area = 510, f.host_area = 500;  // two sections never match
    CHECK(FreezeOf(f) == Freeze::host_elsewhere);
    f = Good(), f.area = 520, f.host_area = 520;
    CHECK(FreezeOf(f) == Freeze::frozen);
    for (int i = 0; i <= static_cast<int>(Freeze::held); ++i) CHECK(FreezeText(static_cast<Freeze>(i)) != nullptr);
    CHECK(std::strstr(FreezeText(Freeze::frozen), "frozen") != nullptr && std::strstr(FreezeText(Freeze::held), "held") != nullptr);
    for (int i = 0; i < static_cast<int>(Freeze::frozen); ++i) CHECK(!Frozen(static_cast<Freeze>(i)));
    CHECK(Frozen(Freeze::frozen) && Frozen(Freeze::held));
    // held: once frozen in a section, the freeze stays while she is in it (the host left first: her follow comes a moment later)
    f = Good(), f.frozen_area = 500, f.host_area = 100;
    CHECK(FreezeOf(f) == Freeze::held);
    f = Good(), f.frozen_area = 500, f.host_known = false;
    CHECK(FreezeOf(f) == Freeze::held);
    f = Good(), f.frozen_area = 500, f.area = 100, f.host_area = 100;  // she left: released
    CHECK(FreezeOf(f) == Freeze::not_war);
    f = Good(), f.frozen_area = 510, f.area = 500, f.host_area = 100;  // frozen in another section: not held here
    CHECK(FreezeOf(f) == Freeze::host_elsewhere);
    f = Good(), f.frozen_area = 500, f.host_save = false;              // the gates before it still win
    CHECK(FreezeOf(f) == Freeze::real_save);
    f = Good(), f.frozen_area = 500, f.on = false;
    CHECK(FreezeOf(f) == Freeze::off_ini);
    f = Good(), f.frozen_area = 500;                                   // still with the host: frozen, not held
    CHECK(FreezeOf(f) == Freeze::frozen);
}

void TestFireLog() {
    CHECK(!FireLogged(0));
    for (unsigned n = 1; n <= kFireLogFirst; ++n) CHECK(FireLogged(n));
    CHECK(!FireLogged(kFireLogFirst + 1) && !FireLogged(9) && FireLogged(10) && !FireLogged(11) && FireLogged(20) && FireLogged(100));
}

void TestCensus() {
    Census c;
    Launcher a;
    a.enabled = true, a.target_us = true;
    Launcher b;
    b.burst = true;
    Count(c, a);
    Count(c, b);
    CHECK(c.launchers == 2 && c.enabled == 1 && c.bursting == 1 && c.aimed_us == 1);
    Census d = c;
    CHECK(d == c && !(d != c));
    d.airplanes = 13;
    CHECK(d != c);
    CHECK(CensusLogDue(true, false, 0));
    CHECK(!CensusLogDue(false, false, 1e9));
    CHECK(!CensusLogDue(false, true, kCensusLogMs - 1) && CensusLogDue(false, true, kCensusLogMs));
}

void TestBurst() {
    Launcher l[5];
    l[0].dist = 50, l[0].mode = 0, l[0].target_entity = false;  // no target: never (it would fire at the origin)
    l[1].dist = 120, l[1].mode = 0, l[1].target_entity = true;
    l[2].dist = 80, l[2].mode = 1;                               // its point
    l[3].dist = -1, l[3].mode = 1;                               // no place
    l[4].dist = 30, l[4].mode = 2;                               // an unknown mode
    CHECK(PickBurst(l, 5, 600) == 2);
    CHECK(PickBurst(l, 5, 100) == 2);
    CHECK(PickBurst(l, 5, 79) == -1);
    l[2].dist = 700;
    CHECK(PickBurst(l, 5, 600) == 1);
    CHECK(PickBurst(l, 0, 600) == -1);
    CHECK(BurstShots(0) == 3 && BurstShots(-2) == 3 && BurstShots(1) == 1 && BurstShots(4.7) == 4 && BurstShots(50) == kBurstMax);
    CHECK(BurstRadius(0) == 600.0 && BurstRadius(5) == 600.0 && BurstRadius(250) == 250.0 && BurstRadius(5000) == 600.0);
}
}  // namespace

int main() {
    TestAreas();
    TestFreeze();
    TestFireLog();
    TestCensus();
    TestBurst();
    std::printf("war_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
