// The F9 Player tab's Heal and time rows in a co-op session, the pure part (native/mod/player_tab_rules.hpp; round 42 M8 G66).
#include <cstdio>
#include <cstring>

#include "player_tab_rules.hpp"

using namespace st::ptabrules;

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

Session S(int role, bool host_save, bool redirected, int wx = 0) {
    Session s;
    s.role = role, s.host_save = host_save, s.saves_redirected = redirected, s.wx_level = wx;
    return s;
}

void TestWeatherLevel() {
    CHECK(WeatherLevel(2, 2) == 2);  // the defaults: the host's forecast applied on a sandboxed guest
    CHECK(WeatherLevel(1, 2) == 1);
    CHECK(WeatherLevel(2, 1) == 1);
    CHECK(WeatherLevel(5, 9) == 2);  // a larger key is its most
    CHECK(WeatherLevel(0, 2) == 0);
    CHECK(WeatherLevel(2, 0) == 0);
    CHECK(WeatherLevel(-1, 2) == 0);
}

void TestHeal() {
    // the host on his real save in a host_save session: off, with the reason
    CHECK(Off(Row::heal, S(1, true, false)) == kHealRealReason);
    CHECK(std::strstr(Off(Row::heal, S(1, true, false)), "real save") != nullptr);
    // the guest's sandbox copy, the host on a sandboxed save (Local test / hidden run): available
    CHECK(Off(Row::heal, S(2, true, true)) == nullptr);
    CHECK(Off(Row::heal, S(1, true, true)) == nullptr);
    CHECK(Off(Row::heal, S(2, true, true, 2)) == nullptr);  // weather sync does not touch heal
    // a host_save guest never plays a real save (DllMain refuses the session); if she did, off as well
    CHECK(Off(Row::heal, S(2, true, false)) == kHealRealReason);
    // outside a host_save session: as before (solo, echo, the own-save co-op)
    CHECK(Off(Row::heal, S(0, false, false)) == nullptr);
    CHECK(Off(Row::heal, S(1, false, false)) == nullptr);
    CHECK(Off(Row::heal, S(2, false, false)) == nullptr);
    // host_save is only a session with a role (dev_tools.cpp: host_save && role 1 / 2)
    CHECK(Off(Row::heal, S(0, true, false)) == nullptr);
    CHECK(std::strcmp(Text(Row::heal, S(2, true, true)), "allowed") == 0);
    CHECK(Text(Row::heal, S(1, true, false)) == kHealRealReason);
}

void TestTime() {
    // never on a real save, any session (the round-30 rule)
    CHECK(Off(Row::time, S(0, false, false)) == kTimeRealReason);
    CHECK(Off(Row::time, S(1, true, false)) == kTimeRealReason);
    CHECK(Off(Row::time, S(1, false, false)) == kTimeRealReason);
    CHECK(Off(Row::time, S(2, false, false, 2)) == kTimeRealReason);  // a real-save guest: the real-save reason first
    CHECK(std::strstr(kTimeRealReason, "real save") != nullptr);
    // the guest's sandbox: available without weather sync, off while it applies the host's sky
    CHECK(Off(Row::time, S(2, true, true, 0)) == nullptr);
    CHECK(Off(Row::time, S(2, true, true, 1)) == nullptr);  // compared only: nothing written to her sky
    CHECK(Off(Row::time, S(2, true, true, 2)) == kTimeWeatherReason);
    CHECK(Off(Row::time, S(2, false, true, 2)) == kTimeWeatherReason);  // a sandboxed own-save guest applies it too
    CHECK(std::strstr(kTimeWeatherReason, "bt_weather=2") != nullptr);
    // the host (the forecast's source) and solo on a sandboxed save: available, weather sync or not
    CHECK(Off(Row::time, S(1, true, true, 2)) == nullptr);
    CHECK(Off(Row::time, S(0, false, true, 2)) == nullptr);
    CHECK(std::strcmp(Text(Row::time, S(1, true, true, 2)), "allowed") == 0);
    // round 48 (M14 G115): time sync on a guest: off with its own reason (after the real-save and the weather reasons)
    Session g = S(2, true, true, 1);
    g.time_level = 1;
    CHECK(Off(Row::time, g) == kTimeSyncReason);
    CHECK(std::strstr(kTimeSyncReason, "time_sync=1") != nullptr);
    g.wx_level = 2;
    CHECK(Off(Row::time, g) == kTimeWeatherReason);  // both on (the defaults): the weather reason, as round 42's run reads it
    g.wx_level = 0;
    g.saves_redirected = false;
    CHECK(Off(Row::time, g) == kTimeRealReason);  // a real save first
    Session h = S(1, true, true, 0);
    h.time_level = 1;
    CHECK(Off(Row::time, h) == nullptr);  // the host is the clock's source
    Session z = S(0, false, true, 0);
    z.time_level = 1;
    CHECK(Off(Row::time, z) == nullptr);  // solo: no partner clock
    CHECK(TimeLevel(1, 2) == 1 && TimeLevel(1, 1) == 1 && TimeLevel(0, 2) == 0 && TimeLevel(1, 0) == 0 && TimeLevel(-1, 2) == 0);
}

void TestTeleportToPartner() {
    // kept for both games in every session
    for (int role = 0; role <= 2; ++role)
        for (int hs = 0; hs <= 1; ++hs)
            for (int red = 0; red <= 1; ++red)
                for (int wx = 0; wx <= 2; ++wx) CHECK(Off(Row::teleport_to_partner, S(role, hs != 0, red != 0, wx)) == nullptr);
}

}  // namespace

int main() {
    TestWeatherLevel();
    TestHeal();
    TestTime();
    TestTeleportToPartner();
    std::printf("player_tab_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
