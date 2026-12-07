// Actor census (milestone M3 gap G28; docs/debug-actions.md "Actor census"): the delivery bots (DSDeliveryBotGameActor), the
// floating carriers (DSCartGameActor) and the world cargo (the baggage manager's DSBaggage2 pieces) of one world, keyed so that
// the host's and the guest's logs compare. Actor ids are NOT a key: they are numbered in the order a world spawns its actors
// and differ between two loads of the same save (cargo actors 1571 vs 1576, carts 18 vs 17; docs/enemy-sync.md 3.4).
//   * a bot or a cart: its locator's GUID ("g:<32 hex>") when the level placed it (GameActor +0x18, the locator the spawn
//     request carried; the registry keys its own map by the same 16 bytes, 0x1422FB3E0), else its class and place on a 1 m
//     grid ("p:<class>@x,y,z").
//   * a cargo piece: its NameCode and either its slot while Sam holds it ("c:<code>:h<slot>": +0x80 == 1, the holder's byte +1)
//     or its place on a 1 m grid ("c:<code>@x,y,z"). A held piece's place is Sam's, which differs between the worlds. Run
//     20261203-231138: +0x80 is the holder's kind byte (holder +0) for every piece (0 none, 1 Sam, 6..9 the world's own holders).
// Each world logs a count and one CRC over its sorted keys per kind; the per-item lines carry the key, so
// tools/testenv/actor-census-compare.py matches the two logs offline (exact keys, then a place tolerance for the grid's edges).
// Pure: no game memory, no Windows. Unit-tested in tests/actor_census_tests.cpp (ctest st_actor_census_tests).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "net_census_rules.hpp"  // Crc32Update

namespace st::actorcensus {

enum class Kind : std::uint8_t { bot = 0, cart = 1, cargo = 2 };
inline constexpr int kKinds = 3;
inline constexpr unsigned kAllKinds = 7u;
constexpr unsigned KindBit(Kind k) noexcept { return 1u << static_cast<unsigned>(k); }
inline const char* KindName(Kind k) noexcept {
    switch (k) {
        case Kind::bot: return "bot";
        case Kind::cart: return "cart";
        default: return "cargo";
    }
}
inline const char* KindPlural(Kind k) noexcept {
    switch (k) {
        case Kind::bot: return "bots";
        case Kind::cart: return "carts";
        default: return "cargo";
    }
}
// The action's kinds argument: bits 1 bots, 2 carts, 4 cargo; 0 (or nothing, or a value with no known bit) = all three.
inline unsigned KindsFromArg(double v) noexcept {
    if (!std::isfinite(v) || v < 1 || v > 255) return kAllKinds;
    const unsigned m = static_cast<unsigned>(v) & kAllKinds;
    return m ? m : kAllKinds;
}

// ---------------------------------------------------------------- one item
struct Item {
    Kind kind = Kind::bot;
    std::string cls;              // bots / carts: the actor's class ("DSCartGameActor"); the position key carries it
    bool has_guid = false;        // bots / carts: the locator's GUID was read
    std::uint8_t guid[16] = {};
    std::uint32_t code = 0;       // cargo: the list item's NameCode (0 unknown)
    bool held = false;            // cargo: +0x80 == 1 (on Sam's holder, kind 1)
    std::uint8_t holder_slot = 0; // cargo: the holder's byte +1 (on Sam's holder: the slot, 1..17 in run 20261203-231138)
    bool has_pos = false;
    double pos[3] = {};
};

inline bool PosOk(const double (&p)[3]) noexcept {
    for (double v : p)
        if (!std::isfinite(v) || std::fabs(v) > 1e7) return false;
    return true;
}
// "x,y,z" on a 1 m grid (llround), or "?" for no place / a non-finite place.
inline std::string GridText(bool has_pos, const double (&p)[3]) {
    if (!has_pos || !PosOk(p)) return "?";
    char b[80];
    std::snprintf(b, sizeof(b), "%lld,%lld,%lld", static_cast<long long>(std::llround(p[0])), static_cast<long long>(std::llround(p[1])),
                  static_cast<long long>(std::llround(p[2])));
    return b;
}
inline void GuidHex(const std::uint8_t (&g)[16], char (&out)[33]) noexcept {
    static const char* const kHex = "0123456789ABCDEF";
    for (int i = 0; i < 16; ++i) {
        out[2 * i] = kHex[g[i] >> 4];
        out[2 * i + 1] = kHex[g[i] & 15];
    }
    out[32] = 0;
}
inline bool GuidZero(const std::uint8_t (&g)[16]) noexcept {
    for (std::uint8_t c : g)
        if (c) return false;
    return true;
}

// The comparison key (see the file comment). An all-zero GUID counts as none. Never contains a space.
inline std::string Key(const Item& it) {
    if (it.kind == Kind::cargo) {
        if (it.held) return "c:" + std::to_string(it.code) + ":h" + std::to_string(static_cast<unsigned>(it.holder_slot));
        return "c:" + std::to_string(it.code) + "@" + GridText(it.has_pos, it.pos);
    }
    if (it.has_guid && !GuidZero(it.guid)) {
        char h[33];
        GuidHex(it.guid, h);
        return std::string("g:") + h;
    }
    std::string c = it.cls.empty() ? "?" : it.cls;
    for (char& ch : c)
        if (ch == ' ' || ch == '@') ch = '_';
    return "p:" + c + "@" + GridText(it.has_pos, it.pos);
}

// ---------------------------------------------------------------- one kind's summary
struct Summary {
    Kind kind = Kind::bot;
    std::size_t n = 0;
    std::size_t with_guid = 0;       // bots / carts keyed by GUID
    std::size_t held = 0;            // cargo on a holder
    std::size_t no_pos = 0;          // no readable place (and not held)
    std::size_t duplicate_keys = 0;  // a key seen before (cargo: the same code on one spot or slot is normal)
    std::uint32_t crc = 0;           // CRC-32 over the sorted keys, each followed by a 0 byte; 0 when empty
    std::vector<std::string> keys;   // sorted
};

inline std::uint32_t KeysCrc(const std::vector<std::string>& sorted) noexcept {
    std::uint32_t c = 0;
    for (const std::string& k : sorted) {
        c = netcensus::Crc32Update(c, k.data(), k.size());
        const std::uint8_t z = 0;
        c = netcensus::Crc32Update(c, &z, 1);
    }
    return c;
}

// The items of `kind` (others are skipped).
inline Summary Summarize(const std::vector<Item>& items, Kind kind) {
    Summary s;
    s.kind = kind;
    for (const Item& it : items) {
        if (it.kind != kind) continue;
        ++s.n;
        if (kind != Kind::cargo && it.has_guid && !GuidZero(it.guid)) ++s.with_guid;
        if (kind == Kind::cargo && it.held) ++s.held;
        else if (!it.has_pos || !PosOk(it.pos)) ++s.no_pos;
        s.keys.push_back(Key(it));
    }
    std::sort(s.keys.begin(), s.keys.end());
    for (std::size_t i = 1; i < s.keys.size(); ++i)
        if (s.keys[i] == s.keys[i - 1]) ++s.duplicate_keys;
    s.crc = KeysCrc(s.keys);
    return s;
}

// "bots 2 (GUID 2, no place 0), crc 0x1234ABCD, duplicate keys 0" / "cargo 1580 (held 12, no place 0), crc ..., duplicate keys 40".
inline int FormatSummary(const Summary& s, char* buf, std::size_t cap) {
    if (!buf || !cap) return 0;
    if (s.kind == Kind::cargo)
        return std::snprintf(buf, cap, "%s %zu (held %zu, no place %zu), crc 0x%08X, duplicate keys %zu", KindPlural(s.kind), s.n, s.held, s.no_pos,
                             static_cast<unsigned>(s.crc), s.duplicate_keys);
    return std::snprintf(buf, cap, "%s %zu (GUID %zu, no place %zu), crc 0x%08X, duplicate keys %zu", KindPlural(s.kind), s.n, s.with_guid, s.no_pos,
                         static_cast<unsigned>(s.crc), s.duplicate_keys);
}

// The heading (degrees) from a Decima 3x3 rotation's floats 3 and 4 (the census's convention, enemy_census.cpp); 0 if non-finite.
inline float HeadingDeg(float r3, float r4) noexcept {
    if (!std::isfinite(r3) || !std::isfinite(r4)) return 0.0f;
    return static_cast<float>(std::atan2(r3, r4) * 57.29577951308232);
}

}  // namespace st::actorcensus
