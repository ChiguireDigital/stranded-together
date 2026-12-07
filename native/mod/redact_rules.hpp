// Round 48 (M14 G24): what the mod's raw log (stranded_together.log) never shows: a SteamID64, a public IPv4 address or
// a DST1 join code. Pure, header-only, allocation-free (log.cpp runs it on every line under its lock; unit tests in
// tests/link_security_tests.cpp). The same policy as the launcher's core_text Redact (launcher.log, Collect logs):
//   * a 17-digit run starting 7656119 or any individual SteamID64 (765612... too) keeps its first 7 and last 4 digits: 7656119XXXXXX1234;
//   * a dotted IPv4 address keeps its first two parts when it is public: 81.2.x.x; loopback, private (10/8, 172.16/12,
//     192.168/16), carrier-grade NAT / Tailscale (100.64/10) and Radmin VPN (26/8) addresses are shown as they are
//     (a LAN test needs them, and they name no one);
//   * "DST1" followed by a code becomes "DST1-<redacted>" (the code carries the link secret).
// Every replacement is as long as the text it replaces or shorter, so a line is redacted in place.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::redact {

inline bool IsDigit(char c) noexcept { return c >= '0' && c <= '9'; }
inline bool IsCodeChar(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

inline bool InRange(std::uint32_t v, std::uint32_t net, int bits) noexcept {
    const std::uint32_t mask = bits == 0 ? 0u : 0xFFFFFFFFu << (32 - bits);
    return (v & mask) == (net & mask);
}

// Shown as it is (the launcher's ShownAddress).
inline bool ShownIpv4(std::uint32_t v) noexcept {
    return InRange(v, 0x7F000000u, 8) || InRange(v, 0x0A000000u, 8) || InRange(v, 0xAC100000u, 12) || InRange(v, 0xC0A80000u, 16) ||
           InRange(v, 0x64400000u, 10) || InRange(v, 0x1A000000u, 8) || v == 0;
}

// "a.b.c.d:port" for a shown address, "a.b.x.x:port" otherwise (port 0: no ":port").
inline void FormatIpv4(std::uint32_t v, std::uint16_t port, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const unsigned a = (v >> 24) & 255, b = (v >> 16) & 255, c = (v >> 8) & 255, d = v & 255;
    char host[24];
    if (ShownIpv4(v)) std::snprintf(host, sizeof(host), "%u.%u.%u.%u", a, b, c, d);
    else std::snprintf(host, sizeof(host), "%u.%u.x.x", a, b);
    if (port) std::snprintf(out, cap, "%s:%u", host, static_cast<unsigned>(port));
    else std::snprintf(out, cap, "%s", host);
}

// "steam:...1234" (the last four digits; stcoop::steam_code::FormatPeer's form), "steam:none" for 0.
inline void FormatSteam(std::uint64_t id, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    if (!id) {
        std::snprintf(out, cap, "steam:none");
        return;
    }
    std::snprintf(out, cap, "steam:...%04u", static_cast<unsigned>(id % 10000u));
}

// A dotted quad at s[i] (1-3 digits per part, each <= 255), not preceded by a digit or '.' and not followed by a digit
// or '.'. len = its length, value its address.
inline bool MatchIpv4(const char* s, std::size_t n, std::size_t i, std::size_t& len, std::uint32_t& value) noexcept {
    if (i > 0 && (IsDigit(s[i - 1]) || s[i - 1] == '.')) return false;
    std::size_t p = i;
    std::uint32_t v = 0;
    for (int part = 0; part < 4; ++part) {
        const std::size_t start = p;
        unsigned octet = 0;
        while (p < n && IsDigit(s[p]) && p - start < 3) octet = octet * 10 + static_cast<unsigned>(s[p++] - '0');
        if (p == start || octet > 255) return false;
        v = (v << 8) | octet;
        if (part < 3) {
            if (p >= n || s[p] != '.') return false;
            ++p;
        }
    }
    if (p < n && (IsDigit(s[p]) || s[p] == '.')) return false;
    len = p - i;
    value = v;
    return true;
}

// A 17-digit run that is a SteamID64: it starts 7656119, or it is an individual SteamID64 of any account id
// ((id >> 32) == 0x01100001, low half nonzero: 76561197960265729..76561202255233023, so 765612... too). The launcher's
// RedactSensitive takes the same two cases.
inline bool IsSteamRun(const char* d) noexcept {
    if (std::memcmp(d, "7656119", 7) == 0) return true;
    if (d[0] == '0') return false;
    std::uint64_t id = 0;
    for (int k = 0; k < 17; ++k) id = id * 10u + static_cast<std::uint64_t>(d[k] - '0');
    return (id >> 32) == 0x01100001ull && (id & 0xFFFFFFFFull) != 0;
}

// Redacts s[0..n) in place (see the top of this file); s has room for n + 1 characters (a C string of length n).
// Returns the new length (<= n) and terminates the string there.
inline std::size_t RedactLine(char* s, std::size_t n) noexcept {
    if (!s) return 0;
    std::size_t w = 0;  // write index (<= read index)
    std::size_t i = 0;
    while (i < n) {
        // DST1 codes: "DST1" + a token of code characters, dashes and '@' with at least 5 code characters, to its end.
        if ((i == 0 || !IsCodeChar(s[i - 1])) && i + 4 <= n && (s[i] == 'D' || s[i] == 'd') && (s[i + 1] == 'S' || s[i + 1] == 's') &&
            (s[i + 2] == 'T' || s[i + 2] == 't') && s[i + 3] == '1') {
            std::size_t p = i + 4, chars = 0;
            while (p < n && (IsCodeChar(s[p]) || s[p] == '-' || s[p] == '@')) {
                if (IsCodeChar(s[p])) ++chars;
                ++p;
            }
            if (chars >= 5) {
                static const char kRep[] = "DST1-<redacted>";
                const std::size_t rn = sizeof(kRep) - 1;
                if (p - i >= rn) {
                    std::memmove(s + w, kRep, rn);
                    w += rn;
                    i = p;
                    continue;
                }
            }
        }
        if (IsDigit(s[i]) && (i == 0 || !IsDigit(s[i - 1]))) {
            std::size_t j = i;
            while (j < n && IsDigit(s[j])) ++j;
            if (j - i == 17 && IsSteamRun(s + i)) {
                std::memmove(s + w, s + i, 7);
                std::memcpy(s + w + 7, "XXXXXX", 6);
                std::memmove(s + w + 13, s + i + 13, 4);
                w += 17;
                i = j;
                continue;
            }
            std::size_t len = 0;
            std::uint32_t v = 0;
            if (MatchIpv4(s, n, i, len, v) && !ShownIpv4(v)) {
                char masked[16];
                std::snprintf(masked, sizeof(masked), "%u.%u.x.x", (v >> 24) & 255u, (v >> 16) & 255u);
                const std::size_t mn = std::strlen(masked);
                if (mn <= len) {
                    std::memmove(s + w, masked, mn);
                    w += mn;
                    i += len;
                    continue;
                }
            }
            // A plain number: copied as it is (a SteamID-like run longer than 17 digits included).
            std::memmove(s + w, s + i, j - i);
            w += j - i;
            i = j;
            continue;
        }
        s[w++] = s[i++];
    }
    s[w] = 0;
    return w;
}

}  // namespace st::redact
