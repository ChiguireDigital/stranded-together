// M1 G03 (native/mod/steam_stats_rules.hpp): the guest's Steam achievements / stats guard: the ISteamUserStats012 slots proven
// from ds.exe, who gets the guard and whether it blocks (Decide), the name sanitizer, the per-name once rule, the log lines and
// the supervisor's counter (AchievementWrites, PassedCount). No game, no Steam.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "steam_stats_rules.hpp"

using namespace st::steamstats;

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

void TestSlots() {
    // ds.exe's thunks: JMP [rax+0x38] SetAchievement, +0x20 SetStat(int32), +0x18 SetStat(float), +0x50 StoreStats
    CHECK(SlotOffset(MethodSlot(Method::set_achievement)) == 0x38);
    CHECK(SlotOffset(MethodSlot(Method::set_stat_int)) == 0x20);
    CHECK(SlotOffset(MethodSlot(Method::set_stat_float)) == 0x18);
    CHECK(SlotOffset(MethodSlot(Method::store)) == 0x50);
    CHECK(SlotOffset(MethodSlot(Method::progress)) == 0x68);
    // MSVC's reverse overload order: float before int, for GetStat and SetStat alike
    static_assert(kSlotGetStatFloat < kSlotGetStatInt && kSlotSetStatFloat < kSlotSetStatInt, "float overloads first");
    static_assert(kSlotGetNumAchievements == kSlotIndicateProgress + 1, "ds.exe 0x141A1F850 uses +0x70");
    CHECK(std::strcmp(kInterfaceVersion, "STEAMUSERSTATS_INTERFACE_VERSION012") == 0);
    // five distinct slots, five names
    for (unsigned i = 0; i < kMethods; ++i)
        for (unsigned j = i + 1; j < kMethods; ++j) {
            CHECK(MethodSlot(static_cast<Method>(i)) != MethodSlot(static_cast<Method>(j)));
            CHECK(std::strcmp(MethodName(static_cast<Method>(i)), MethodName(static_cast<Method>(j))) != 0);
        }
    CHECK(std::strcmp(MethodName(Method::set_achievement), "SetAchievement") == 0);
}

void TestDecide() {
    // a host-held save guest: guest_stats picks
    Decision d = Decide(2, true, false, true);
    CHECK(d.install && !d.block && std::strstr(d.why, "guest_stats=1"));
    d = Decide(2, true, false, false);
    CHECK(d.install && d.block && std::strstr(d.why, "guest_stats=0"));
    // a guest on her own world (host_save=0): vanilla
    d = Decide(2, false, false, false);
    CHECK(!d.install && !d.block && std::strstr(d.why, "host_save=0"));
    // a host, solo, echo, none: vanilla, whatever host_save / guest_stats say
    for (int role : {0, 1, 3, 4}) {
        d = Decide(role, true, false, false);
        CHECK(!d.install && !d.block);
        d = Decide(role, false, false, true);
        CHECK(!d.install);
    }
    // every hidden run, every role: installed and blocked, guest_stats=1 included
    for (int role : {0, 1, 2, 3, 4})
        for (bool hs : {false, true})
            for (bool gs : {false, true}) {
                d = Decide(role, hs, true, gs);
                CHECK(d.install && d.block && std::strstr(d.why, "hidden run"));
            }
}

void TestSanitize() {
    char out[16];
    CHECK(std::strcmp(SanitizeName("012", 3, out, sizeof(out)), "012") == 0);
    // stops at the NUL inside n
    CHECK(std::strcmp(SanitizeName("ab\0cd", 5, out, sizeof(out)), "ab") == 0);
    // control and non-ASCII bytes
    const char raw[] = {'a', '\n', static_cast<char>(0xC3), 'z'};
    CHECK(std::strcmp(SanitizeName(raw, 4, out, sizeof(out)), "a??z") == 0);
    // cut at cap - 1
    CHECK(std::strcmp(SanitizeName("0123456789abcdefXYZ", 19, out, sizeof(out)), "0123456789abcde") == 0);
    // empty / null
    CHECK(std::strcmp(SanitizeName("", 0, out, sizeof(out)), "<unreadable>") == 0);
    CHECK(std::strcmp(SanitizeName(nullptr, 8, out, sizeof(out)), "<unreadable>") == 0);
    CHECK(SanitizeName("x", 1, nullptr, 0) == nullptr);
}

void TestOnce() {
    NameOnce<3, 8> t;
    CHECK(t.Note("STAT_A") == 1);
    CHECK(t.Note("STAT_A") == 0);
    CHECK(t.Note("STAT_B") == 1);
    CHECK(t.Note("STAT_C") == 1);
    CHECK(t.Note("STAT_D") == -1 && t.overflow == 1);  // full: counted, never logged
    CHECK(t.Note("STAT_D") == -1 && t.overflow == 2);
    CHECK(t.Note("STAT_B") == 0 && t.n == 3);
    // names longer than Len - 1 compare on the kept prefix
    NameOnce<2, 4> s;
    CHECK(s.Note("ABCDEF") == 1);
    CHECK(s.Note("ABCxyz") == 0);
    CHECK(s.Note(nullptr) == 1);  // "" is a name of its own
}

void TestLines() {
    char b[256];
    AchievementLine(b, sizeof(b), "012", true);
    CHECK(std::strcmp(b, "[stats] SetAchievement 012 (blocked)") == 0);
    AchievementLine(b, sizeof(b), "007", false);
    CHECK(std::strcmp(b, "[stats] SetAchievement 007 (passed)") == 0);
    StatIntLine(b, sizeof(b), "DIST", -5, true);
    CHECK(std::strstr(b, "[stats] SetStat DIST int -5 (blocked)") == b);
    StatFloatLine(b, sizeof(b), "KM", 1.5f, false);
    CHECK(std::strstr(b, "[stats] SetStat KM float 1.500 (passed)") == b);
    ProgressLine(b, sizeof(b), "003", 3, 10, true);
    CHECK(std::strcmp(b, "[stats] IndicateAchievementProgress 003 3/10 (blocked)") == 0);
    StoreLine(b, sizeof(b), 1, false);
    CHECK(std::strcmp(b, "[stats] StoreStats #1 (passed)") == 0);
    StoreLine(b, sizeof(b), kStoreLogged, true);
    CHECK(std::strstr(b, "later ones counted") != nullptr);
    // a short buffer never overflows
    char s[12];
    AchievementLine(s, sizeof(s), "012", true);
    CHECK(std::strlen(s) == sizeof(s) - 1);
}

void TestWrites() {
    char l1[128], l2[128];
    AchievementLine(l1, sizeof(l1), "012", true);
    AchievementLine(l2, sizeof(l2), "040", false);
    const std::string log = std::string("[  1.000][ 10] [stats] guard ON: ...\r\n") + "[  2.000][ 11] " + l1 + "\r\n" +
                            "[  3.000][ 11] [stats] SetStat DIST int 5 (blocked) (first of this name; its later calls are counted)\n" +
                            "[  4.000][ 12] " + l2 + " (later ones counted)\n" + "[  5.000][ 12] " + l1;
    const std::vector<std::string> w = AchievementWrites(log);
    CHECK(w.size() == 3);
    CHECK(w.size() == 3 && w[0] == "012 (blocked)" && w[1] == "040 (passed) (later ones counted)" && w[2] == "012 (blocked)");
    CHECK(PassedCount(w) == 1);  // the cap's suffix after the verdict still counts
    CHECK(PassedCount({"040 (passed)", "012 (blocked)", "001 (passed)"}) == 2);
    CHECK(AchievementWrites("").empty());
    CHECK(AchievementWrites("[stats] SetStat x int 1 (passed)\n[stats] StoreStats #1 (passed)\n").empty());
}

}  // namespace

int main() {
    TestSlots();
    TestDecide();
    TestSanitize();
    TestOnce();
    TestLines();
    TestWrites();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
