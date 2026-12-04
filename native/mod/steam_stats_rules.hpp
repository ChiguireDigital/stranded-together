// M1 G03 (docs/coop-session.md, D1-8): the pure rules of the guest's Steam achievements / stats guard (steam_stats.cpp). No
// windows.h, no game: unit-tested in tests/steam_stats_rules_tests.cpp (st_steam_stats_rules_tests); the hidden-test
// supervisor's counter (AchievementWrites) is shared with native/testenv.
//
//   Slots         ISteamUserStats012's vtable slots the guard hooks, proven from ds.exe's own calls (below).
//   Decide        who gets the guard and whether it blocks: a host-held save guest (role=guest, host_save=1) by guest_stats,
//                 every hidden run (automation=1, both games) always blocked.
//   NameOnce      the per-name once rule (SetStat spam: the first call of a name is logged, the rest counted).
//   SanitizeName  a Steam API name (achievement / stat API name) made printable for the log.
//   *Line         the "[stats] ..." log lines (the supervisor counts "[stats] SetAchievement " lines).
//   AchievementWrites  the supervisor's game_steam_stat_writes: every "[stats] SetAchievement <name> (<verdict>)" of a log.
//
// ds.exe (DS Director's Cut, the build of docs/coop-session.md) and ISteamUserStats:
//   0x141A1F7B0  the SteamUserStats() context's init callback: SteamAPI_GetHSteamUser() then
//                SteamInternal_FindOrCreateUserInterface(user, "STEAMUSERSTATS_INTERFACE_VERSION012" @0x143BA7220), stored in
//                the CSteamAPIContext slot at 0x14485F8B8 (the only xref of the string). The game never keeps the pointer:
//                every call goes through one of nine thunks that call SteamInternal_ContextInit(0x14485F8B8) and then
//                JMP [vtable + slot*8] with the arguments as they came (the only 9 xrefs of 0x14485F8B8):
//     0x141A1F900  +0x00  RequestCurrentStats()                   (no argument)
//     0x141A1F8C0  +0x08  GetStat(name, float*)                   caller 0x142614F10: the stat record's type 2 (float)
//     0x141A1F880  +0x10  GetStat(name, int32*)                   caller 0x1426155D0: the int read is compared with an int
//     0x141A1F9A0  +0x18  SetStat(name, float)                    value moved XMM1 -> XMM2: a float; caller 0x1426153B0 type 2
//     0x141A1F960  +0x20  SetStat(name, int32)                    value moved EDX -> R8D: an int; caller 0x1426153B0 type 1
//     0x141A1F810  +0x30  GetAchievement(name, bool*)
//     0x141A1F930  +0x38  SetAchievement(name)                    callers 0x1426159BC and 0x142615ED1, each right after the
//                                                                 name is formatted from "%03d" @0x143D59E68 (the trophy index)
//     0x141A1F9F0  +0x50  StoreStats()                            callers 0x142615236, 0x142615AB5, 0x142615ADC, 0x142615ED9
//     0x141A1F850  +0x70  GetNumAchievements()                    the bound of the GetAchievement loop 0x142615B00
//   So the overloads sit in reverse declaration order (MSVC): GetStat(float*) slot 1 before GetStat(int32*) slot 2,
//   SetStat(float) slot 3 before SetStat(int32) slot 4, as the SDK's 012 header declares int first. Slot 13 (+0x68,
//   IndicateAchievementProgress) is never called by ds.exe (no thunk uses it): its slot is the SDK's declaration order
//   (no overload before it: GetAchievementAndUnlockTime 9, StoreStats 10, GetAchievementIcon 11,
//   GetAchievementDisplayAttribute 12, IndicateAchievementProgress 13, GetNumAchievements 14 = +0x70, which ds.exe's
//   thunk 0x141A1F850 confirms). The trophy system: 0x142615830 (unlock now, or queue), 0x142615DC0 (the queue's worker,
//   profiled as "TrophySystem": SetAchievement then StoreStats at once), 0x1426153B0 / 0x142615A10 (the stats: one stat per
//   pass, StoreStats at most every 60 s), 0x142615200 (the shutdown flush).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace st::steamstats {

// ---------------------------------------------------------------- the vtable slots (ISteamUserStats012)
inline constexpr char kInterfaceVersion[] = "STEAMUSERSTATS_INTERFACE_VERSION012";
inline constexpr unsigned kSlotRequestCurrentStats = 0;
inline constexpr unsigned kSlotGetStatFloat = 1;
inline constexpr unsigned kSlotGetStatInt = 2;
inline constexpr unsigned kSlotSetStatFloat = 3;
inline constexpr unsigned kSlotSetStatInt = 4;
inline constexpr unsigned kSlotGetAchievement = 6;
inline constexpr unsigned kSlotSetAchievement = 7;
inline constexpr unsigned kSlotStoreStats = 10;
inline constexpr unsigned kSlotIndicateProgress = 13;
inline constexpr unsigned kSlotGetNumAchievements = 14;
inline constexpr unsigned SlotOffset(unsigned slot) { return slot * 8u; }
static_assert(SlotOffset(kSlotSetStatFloat) == 0x18 && SlotOffset(kSlotSetStatInt) == 0x20, "ds.exe 0x141A1F9A0 / 0x141A1F960");
static_assert(SlotOffset(kSlotSetAchievement) == 0x38 && SlotOffset(kSlotStoreStats) == 0x50, "ds.exe 0x141A1F930 / 0x141A1F9F0");
static_assert(SlotOffset(kSlotIndicateProgress) == 0x68 && SlotOffset(kSlotGetNumAchievements) == 0x70, "SDK 012 / ds.exe 0x141A1F850");

// The hooked methods, in the order steam_stats.cpp installs them.
enum class Method : std::uint8_t { set_achievement, set_stat_int, set_stat_float, progress, store };
inline constexpr unsigned kMethods = 5;
inline constexpr unsigned MethodSlot(Method m) {
    return m == Method::set_achievement  ? kSlotSetAchievement
           : m == Method::set_stat_int   ? kSlotSetStatInt
           : m == Method::set_stat_float ? kSlotSetStatFloat
           : m == Method::progress       ? kSlotIndicateProgress
                                         : kSlotStoreStats;
}
inline constexpr const char* MethodName(Method m) {
    return m == Method::set_achievement  ? "SetAchievement"
           : m == Method::set_stat_int   ? "SetStat(int32)"
           : m == Method::set_stat_float ? "SetStat(float)"
           : m == Method::progress       ? "IndicateAchievementProgress"
                                         : "StoreStats";
}

// ---------------------------------------------------------------- who gets the guard
// role: Config's Role as an int (0 none, 1 host, 2 guest, 3 echo, 4 solo).
struct Decision {
    bool install = false;  // hook ISteamUserStats012 in this game
    bool block = false;    // the hooks return true without calling Steam (false: log and pass)
    const char* why = "";  // for the "[stats] ..." install line
};
inline Decision Decide(int role, bool host_save, bool automation, bool guest_stats) {
    Decision d;
    if (automation) {
        // every hidden run, both games, whatever guest_stats says: the runs play on the shared test account, whose
        // achievements and stats no automated run may touch (the measurement is the log lines)
        d.install = true;
        d.block = true;
        d.why = "hidden run (automation=1): always blocked, the test account's achievements are never touched";
        return d;
    }
    if (role == 2 && host_save) {
        d.install = true;
        d.block = !guest_stats;
        d.why = guest_stats ? "host-held save guest, guest_stats=1: logged and passed to Steam"
                            : "host-held save guest, guest_stats=0: blocked (the host's story never reaches her account)";
        return d;
    }
    d.why = role == 2 ? "guest with host_save=0 (her own world): vanilla" : "not a host-held save guest: vanilla";
    return d;
}

// ---------------------------------------------------------------- names
// A name read from the caller (n bytes, NUL or not), made printable: control and non-ASCII bytes -> '?', cut at cap-1;
// an empty or unread name -> "<unreadable>". Returns out.
inline const char* SanitizeName(const char* in, std::size_t n, char* out, std::size_t cap) {
    if (!out || cap == 0) return out;
    std::size_t k = 0;
    if (in)
        for (std::size_t i = 0; i < n && in[i] && k + 1 < cap; ++i) {
            const unsigned char c = static_cast<unsigned char>(in[i]);
            out[k++] = (c < 0x20 || c > 0x7E) ? '?' : static_cast<char>(c);
        }
    out[k] = 0;
    if (!k) std::snprintf(out, cap, "<unreadable>");
    return out;
}

// The per-name once rule: Note answers 1 the first time a name is seen (log it), 0 for a name seen before (count it), -1
// when the table is full and the name is new (count it: the log says how many names overflowed). Not thread-safe: the
// caller holds a lock.
template <unsigned Cap, unsigned Len>
struct NameOnce {
    char names[Cap][Len] = {};
    unsigned n = 0;
    unsigned overflow = 0;
    int Note(const char* name) {
        if (!name) name = "";
        for (unsigned i = 0; i < n; ++i)
            if (std::strncmp(names[i], name, Len - 1) == 0) return 0;
        if (n >= Cap) {
            ++overflow;
            return -1;
        }
        std::snprintf(names[n++], Len, "%s", name);
        return 1;
    }
};

// ---------------------------------------------------------------- the log lines
inline constexpr const char* Verdict(bool blocked) { return blocked ? "blocked" : "passed"; }
inline constexpr char kAchievementKey[] = "[stats] SetAchievement ";

// "[stats] SetAchievement 012 (blocked)"
inline void AchievementLine(char* out, std::size_t cap, const char* name, bool blocked) {
    std::snprintf(out, cap, "%s%s (%s)", kAchievementKey, name ? name : "<unreadable>", Verdict(blocked));
}
// "[stats] SetStat <name> int 5 (blocked) (first of this name; its later calls are counted)"
inline void StatIntLine(char* out, std::size_t cap, const char* name, std::int32_t value, bool blocked) {
    std::snprintf(out, cap, "[stats] SetStat %s int %d (%s) (first of this name; its later calls are counted)", name ? name : "<unreadable>",
                  static_cast<int>(value), Verdict(blocked));
}
inline void StatFloatLine(char* out, std::size_t cap, const char* name, float value, bool blocked) {
    std::snprintf(out, cap, "[stats] SetStat %s float %.3f (%s) (first of this name; its later calls are counted)",
                  name ? name : "<unreadable>", static_cast<double>(value), Verdict(blocked));
}
// "[stats] IndicateAchievementProgress 012 3/10 (blocked)"
inline void ProgressLine(char* out, std::size_t cap, const char* name, std::uint32_t cur, std::uint32_t max, bool blocked) {
    std::snprintf(out, cap, "[stats] IndicateAchievementProgress %s %u/%u (%s)", name ? name : "<unreadable>", cur, max, Verdict(blocked));
}
// StoreStats: the first kStoreLogged calls are logged one by one, the rest counted.
inline constexpr unsigned kStoreLogged = 8;
inline void StoreLine(char* out, std::size_t cap, unsigned nth, bool blocked) {
    std::snprintf(out, cap, "[stats] StoreStats #%u (%s)%s", nth, Verdict(blocked), nth == kStoreLogged ? " (later ones counted)" : "");
}

// ---------------------------------------------------------------- the supervisor's counter (game_steam_stat_writes)
// Every "[stats] SetAchievement <name> (<verdict>)" line of a game's log, as "<name> (<verdict>)" (blocked ones included:
// the count is what the guest's game asked of Steam).
inline std::vector<std::string> AchievementWrites(const std::string& log_text) {
    std::vector<std::string> out;
    const std::string key = kAchievementKey;
    std::size_t at = 0;
    while ((at = log_text.find(key, at)) != std::string::npos) {
        std::size_t end = log_text.find('\n', at);
        if (end == std::string::npos) end = log_text.size();
        std::string rest = log_text.substr(at + key.size(), end - at - key.size());
        while (!rest.empty() && (rest.back() == '\r' || rest.back() == ' ')) rest.pop_back();
        out.push_back(rest);
        at = end;
    }
    return out;
}
// Of those, the ones that reached Steam ("(passed)", a cap suffix after it or not).
inline unsigned PassedCount(const std::vector<std::string>& writes) {
    unsigned n = 0;
    for (const std::string& w : writes)
        if (w.find(" (passed)") != std::string::npos) ++n;
    return n;
}

}  // namespace st::steamstats
