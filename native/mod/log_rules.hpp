// Round 49 (M15 G132 + M2 G13): crash evidence, the pure parts. Header-only (no Windows), shared by the mod (log.cpp rotation,
// the session header, crash_dump.cpp) and the launcher's Collect logs (core_install.cpp: which files to pack). Unit tests in
// tests/log_rules_tests.cpp.
//
//   * Log rotation: a game start never truncates the last run's log. stranded_together.log becomes stranded_together.prev.log,
//     the older ones .prev2.log and .prev3.log (kKeepPrevious), the oldest is deleted. A log that reaches kMaxLogBytes in one
//     run is rotated the same way mid-run (the run goes on in a fresh stranded_together.log).
//   * The session header: session.ini's keys in the log, with secrets, the player's name, user names in paths, SteamIDs,
//     public addresses and DST1 codes masked (MaskIniValue; redact_rules.hpp does the last three).
//   * Minidumps: the exception codes ds.exe's crash reporter reports (its first vectored handler 0x141A19B30 decides on exactly
//     these: GameReportsCode), the file names crash-<yyyyMMdd-HHmmss>-<pid>[-test].dmp and the cap (kKeepDumps newest kept).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "redact_rules.hpp"

namespace st::logrules {

inline constexpr int kKeepPrevious = 3;                       // stranded_together.prev.log .. .prev3.log
inline constexpr std::uint64_t kMaxLogBytes = 64ull << 20;   // one run's log is rotated mid-run past this
inline constexpr int kKeepDumps = 3;                          // crash-*.dmp kept per mod folder (the newest)
inline constexpr char kLogBase[] = "stranded_together";
inline constexpr char kCrashDir[] = "crash";

// k = 0: "stranded_together.log"; 1: "stranded_together.prev.log"; k >= 2: "stranded_together.prev<k>.log".
inline std::string LogName(int k) {
    if (k <= 0) return std::string(kLogBase) + ".log";
    if (k == 1) return std::string(kLogBase) + ".prev.log";
    return std::string(kLogBase) + ".prev" + std::to_string(k) + ".log";
}
inline std::wstring LogNameW(int k) {
    const std::string n = LogName(k);
    return std::wstring(n.begin(), n.end());
}

// The rotation as moves, in the order they must run: {from, to}; to == -1 deletes `from`. Index 0 is the current log.
// keep = 3: {3,-1} {2,3} {1,2} {0,1}.
inline std::vector<std::pair<int, int>> RotationPlan(int keep) {
    std::vector<std::pair<int, int>> plan;
    if (keep < 1) return {{0, -1}};
    plan.push_back({keep, -1});
    for (int k = keep - 1; k >= 0; --k) plan.push_back({k, k + 1});
    return plan;
}

// ---- the session header: session.ini keys -------------------------------------------------------------------------------
inline char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
inline bool Contains(const std::string& hay, const char* needle) {
    const std::size_t n = std::strlen(needle);
    if (n > hay.size()) return false;
    for (std::size_t i = 0; i + n <= hay.size(); ++i) {
        std::size_t k = 0;
        while (k < n && Lower(hay[i + k]) == needle[k]) ++k;
        if (k == n) return true;
    }
    return false;
}
// Keys whose value is never written to a log: the link secret, a join code, anything named like a password or token.
inline bool SecretKey(const std::string& key) {
    return Contains(key, "secret") || Contains(key, "password") || Contains(key, "token") || Contains(key, "join_code") || key == "code" ||
           Contains(key, "invite");
}
// "X:\Users\<name>\..." (either slash) -> "X:\Users\<user>\...", every occurrence.
inline std::string MaskUserPaths(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    std::size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (letter && i + 2 < s.size() && s[i + 1] == ':' && (s[i + 2] == '\\' || s[i + 2] == '/')) {
            std::size_t p = i + 3;
            while (p < s.size() && (s[p] == '\\' || s[p] == '/')) ++p;
            if (p + 5 <= s.size() && Lower(s[p]) == 'u' && Lower(s[p + 1]) == 's' && Lower(s[p + 2]) == 'e' && Lower(s[p + 3]) == 'r' &&
                Lower(s[p + 4]) == 's' && p + 5 < s.size() && (s[p + 5] == '\\' || s[p + 5] == '/')) {
                std::size_t q = p + 6;
                std::size_t name = q;
                while (name < s.size() && s[name] != '\\' && s[name] != '/' && s[name] != '"' && s[name] != ';' && s[name] != '\r' &&
                       s[name] != '\n')
                    ++name;
                if (name > q) {
                    out.append(s, i, q - i);
                    out += "<user>";
                    i = name;
                    continue;
                }
            }
        }
        out.push_back(s[i++]);
    }
    return out;
}
// What the log shows for `key`=`value`: "<redacted>" for a secret key, "<name, n chars>" for the player's name, otherwise the
// value with user names in paths masked and redact::RedactLine applied (SteamIDs, public addresses, DST1 codes).
inline std::string MaskIniValue(const std::string& key, const std::string& value) {
    if (value.empty()) return value;
    if (SecretKey(key)) return "<redacted>";
    if (key == "player_name" || key == "name") return "<name, " + std::to_string(value.size()) + " chars>";
    std::string v = MaskUserPaths(value);
    std::vector<char> buf(v.begin(), v.end());
    buf.push_back('\0');
    const std::size_t n = redact::RedactLine(buf.data(), v.size());
    return std::string(buf.data(), n);
}
// "k=v" items joined with blanks into lines of at most `max_chars` characters (an item longer than that is its own line).
inline std::vector<std::string> PackIniLines(const std::vector<std::pair<std::string, std::string>>& kv, std::size_t max_chars) {
    std::vector<std::string> lines;
    std::string cur;
    for (const auto& p : kv) {
        const std::string item = p.first + "=" + MaskIniValue(p.first, p.second);
        if (!cur.empty() && cur.size() + 1 + item.size() > max_chars) {
            lines.push_back(cur);
            cur.clear();
        }
        cur += (cur.empty() ? "" : " ") + item;
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

// ---- minidumps ------------------------------------------------------------------------------------------------------------
// ds.exe's crash reporter (0x141A19B30) reports exactly these codes (decompiled: (code - 0xC0000005) < 0x22 with bit mask
// 0x301000003, plus 0x80000002, 0xC000008C, 0xC0000096, 0xC00000FD); every other code passes through it.
inline bool GameReportsCode(std::uint32_t code) {
    const std::uint32_t d = code - 0xC0000005u;
    if (d < 0x22u && ((0x301000003ull >> d) & 1ull)) return true;
    return code == 0x80000002u || code == 0xC000008Cu || code == 0xC0000096u || code == 0xC00000FDu;
}
inline const char* CodeName(std::uint32_t code) {
    switch (code) {
        case 0xC0000005u: return "access violation";
        case 0xC0000006u: return "in-page error";
        case 0xC000001Du: return "illegal instruction";
        case 0xC0000025u: return "non-continuable exception";
        case 0xC0000026u: return "invalid disposition";
        case 0x80000002u: return "misalignment";
        case 0xC000008Cu: return "array bounds";
        case 0xC0000096u: return "privileged instruction";
        case 0xC00000FDu: return "stack overflow";
        default: return "exception";
    }
}
// "crash-20261206-143005-1234.dmp" ("-test" before ".dmp" for a dev op's dump). Fixed-width stamps sort by time.
inline std::string DumpName(int y, int mo, int d, int h, int mi, int s, unsigned long pid, bool test) {
    char b[80];
    std::snprintf(b, sizeof(b), "crash-%04d%02d%02d-%02d%02d%02d-%lu%s.dmp", y, mo, d, h, mi, s, pid, test ? "-test" : "");
    return b;
}
// crash-<8 digits>-<6 digits>-<digits>[-test].dmp (case-insensitive extension).
inline bool IsDumpName(const std::string& n) {
    if (n.size() < 27 || n.compare(0, 6, "crash-") != 0) return false;
    for (int i = 6; i < 14; ++i)
        if (!redact::IsDigit(n[i])) return false;
    if (n[14] != '-') return false;
    for (int i = 15; i < 21; ++i)
        if (!redact::IsDigit(n[i])) return false;
    if (n[21] != '-') return false;
    std::size_t p = 22, digits = 0;
    while (p < n.size() && redact::IsDigit(n[p])) ++p, ++digits;
    if (!digits) return false;
    std::string rest = n.substr(p);
    for (char& c : rest) c = Lower(c);
    return rest == ".dmp" || rest == "-test.dmp";
}
inline bool IsTestDumpName(const std::string& n) {
    if (!IsDumpName(n)) return false;
    std::string tail = n.substr(n.size() - 9);
    for (char& c : tail) c = Lower(c);
    return tail == "-test.dmp";
}
// The dump names in `names` to delete so that `keep` of them (the newest by name) remain; others are ignored.
inline std::vector<std::string> DumpsToDelete(std::vector<std::string> names, int keep) {
    std::vector<std::string> dumps;
    for (const std::string& n : names)
        if (IsDumpName(n)) dumps.push_back(n);
    // sort by the stamp part (characters 6..20), then the whole name
    for (std::size_t i = 1; i < dumps.size(); ++i)
        for (std::size_t j = i; j > 0 && dumps[j - 1].compare(6, 15, dumps[j], 6, 15) > 0; --j) std::swap(dumps[j - 1], dumps[j]);
    std::vector<std::string> del;
    if (keep < 0) keep = 0;
    if (dumps.size() > static_cast<std::size_t>(keep)) del.assign(dumps.begin(), dumps.end() - keep);
    return del;
}

}  // namespace st::logrules
