// Net census (milestone M1 gap G04; docs/world-sync.md "Net census (G04)"): the other players' online structures ("Net",
// cp+0xB2 == 2) this game pulled from the game server under its own account, summarised so the host's and the guest's logs
// compare by eye or by a script: the count, the count per category and one CRC over the sorted keys. The key is the
// structure's server id (cp+0xB8, the online object's id: the same object has the same id in both worlds); the local id
// is NOT a key (Net ids are 100000 + the manager's own counter +0x572D38, numbered in the order this world created them).
// Pure: no game memory, no Windows. Unit-tested in tests/net_census_tests.cpp (ctest st_net_census_tests).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace st::netcensus {

// ---------------------------------------------------------------- what a construction point is
// From its fields (decompiled, ds.exe DC): the net type cp+0xB2 (TypeToNetType 0x142CCF1D0: 0 Stage, 1 Player, 2 Net),
// the offline bit cp+0xAB bit 7 (record +0x62E; the mod's structures carry it, the createObject builders skip it), the
// server id cp+0xB8 (record +0x68, a Decima string: the game fills it when its own upload is answered, and from the online
// object's id when it creates a Net structure in 0x142C47D80).
enum class Origin : std::uint8_t { stage, own_local, own_uploaded, own_offline, net, unknown };
inline Origin Classify(std::uint8_t net_type, bool offline_bit, bool server_id_set) noexcept {
    switch (net_type) {
        case 0: return Origin::stage;
        case 1: return offline_bit ? Origin::own_offline : server_id_set ? Origin::own_uploaded : Origin::own_local;
        case 2: return Origin::net;
        default: return Origin::unknown;
    }
}
inline const char* OriginName(Origin o) noexcept {
    switch (o) {
        case Origin::stage: return "stage";
        case Origin::own_local: return "own (not uploaded)";
        case Origin::own_uploaded: return "own (uploaded)";
        case Origin::own_offline: return "own (offline bit)";
        case Origin::net: return "net";
        default: return "?";
    }
}

// ---------------------------------------------------------------- categories (cp+0x35, TypeToCategory 0x142CCF0F0)
inline constexpr int kCategories = 18;
inline const char* CategoryName(int c) noexcept {
    static const char* const kNames[kCategories] = {
        "delivery base", "safe house", "prepper shelter", "postbox", "watchtower", "catapult", "generator", "timefall shelter", "MULE post",
        "zipline",       "ladder",     "climbing rope",   "bridge 45 m", "bridge 30 m", "auto-paver", "cargo pod", "chiral bridge", "jump ramp"};
    return c >= 0 && c < kCategories ? kNames[c] : "other";
}

// ---------------------------------------------------------------- one Net structure
struct Entry {
    std::uint8_t type = 0;       // cp+0x34
    std::uint8_t category = 0;   // cp+0x35
    std::string server_id;       // cp+0xB8 ("" = none)
    double pos[3] = {};          // cp+0x40
    std::uint32_t local_id = 0;  // cp+0x30 (this world's own number: never part of the key)
};

// The comparison key: "s:<server id>"; without a server id the place on a 1 m grid ("p:x,y,z", metres): the game places a
// Net structure where the online object says (integer cm / 100), but a ladder re-attaches to the ground by a few cm in
// each world, so the fallback is coarse. A non-finite place is "p:?".
inline std::string Key(const Entry& e) {
    if (!e.server_id.empty()) return "s:" + e.server_id;
    for (double v : e.pos)
        if (!std::isfinite(v) || std::fabs(v) > 1e9) return "p:?";
    char b[96];
    std::snprintf(b, sizeof(b), "p:%lld,%lld,%lld", static_cast<long long>(std::llround(e.pos[0])), static_cast<long long>(std::llround(e.pos[1])),
                  static_cast<long long>(std::llround(e.pos[2])));
    return b;
}

// ---------------------------------------------------------------- CRC-32 (IEEE 802.3, reflected 0xEDB88320; "123456789" -> 0xCBF43926)
inline std::uint32_t Crc32Update(std::uint32_t crc, const void* data, std::size_t n) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    crc = ~crc;
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// ---------------------------------------------------------------- the summary
struct Item {
    std::string key;
    std::uint8_t type = 0;
    bool operator<(const Item& o) const noexcept { return key != o.key ? key < o.key : type < o.type; }
    bool operator==(const Item& o) const noexcept { return key == o.key && type == o.type; }
};
struct Summary {
    std::size_t n = 0;                        // Net structures
    std::size_t by_category[kCategories + 1] = {};  // the last: an unknown category
    std::size_t no_server_id = 0;             // keyed by place
    std::size_t duplicate_keys = 0;           // the same key twice (should be 0: one online object, one structure)
    std::uint32_t crc = 0;                    // over the sorted (key, type): see Crc
    std::vector<Item> items;                  // sorted
};

// The CRC of a sorted item list: for each item its key's bytes, a 0 byte, the type byte. Empty list: 0.
inline std::uint32_t Crc(const std::vector<Item>& sorted) noexcept {
    std::uint32_t c = 0;
    for (const Item& it : sorted) {
        c = Crc32Update(c, it.key.data(), it.key.size());
        const std::uint8_t tail[2] = {0, it.type};
        c = Crc32Update(c, tail, 2);
    }
    return c;
}

inline Summary Summarize(const std::vector<Entry>& net) {
    Summary s;
    s.n = net.size();
    s.items.reserve(net.size());
    for (const Entry& e : net) {
        ++s.by_category[e.category < kCategories ? e.category : kCategories];
        if (e.server_id.empty()) ++s.no_server_id;
        Item it;
        it.key = Key(e);
        it.type = e.type;
        s.items.push_back(std::move(it));
    }
    std::sort(s.items.begin(), s.items.end());
    for (std::size_t i = 1; i < s.items.size(); ++i)
        if (s.items[i].key == s.items[i - 1].key) ++s.duplicate_keys;
    s.crc = Crc(s.items);
    return s;
}

// "net census: N net structures (by type: postbox 3, bridge 45 m 2), crc 0x%08X" (the caller adds "[world] " and its own tail).
// Categories in their number order, zeros left out; "(by type: none)" without any. Returns the length written (snprintf).
inline int FormatLine(const Summary& s, char* buf, std::size_t cap) {
    if (!buf || cap == 0) return 0;
    std::string by;
    for (int c = 0; c <= kCategories; ++c) {
        if (!s.by_category[c]) continue;
        if (!by.empty()) by += ", ";
        by += CategoryName(c < kCategories ? c : -1);
        by += ' ';
        by += std::to_string(s.by_category[c]);
    }
    if (by.empty()) by = "none";
    return std::snprintf(buf, cap, "net census: %zu net structure%s (by type: %s), crc 0x%08X", s.n, s.n == 1 ? "" : "s", by.c_str(),
                         static_cast<unsigned>(s.crc));
}

// Two sorted item lists (two games' censuses): how many only in a, only in b (by key and type).
inline void Diff(const std::vector<Item>& a, const std::vector<Item>& b, std::size_t* only_a, std::size_t* only_b) {
    std::size_t i = 0, j = 0, oa = 0, ob = 0;
    while (i < a.size() || j < b.size()) {
        if (j == b.size() || (i < a.size() && a[i] < b[j])) ++oa, ++i;
        else if (i == a.size() || b[j] < a[i]) ++ob, ++j;
        else ++i, ++j;
    }
    if (only_a) *only_a = oa;
    if (only_b) *only_b = ob;
}

// ---------------------------------------------------------------- when to log
// Once per world (after its load: the census is ready a few seconds later), once more when a new link session starts in
// that world (the partner joined: both games then log within seconds of each other), and every 10 minutes (the game's own
// refresh of others' structures runs on a 600 s timer by default: online config +0x74, 0x14347FED0). Times in ms.
enum class Why : std::uint8_t { join, link, periodic, asked };
inline const char* WhyName(Why w) noexcept {
    switch (w) {
        case Why::join: return "join";
        case Why::link: return "link";
        case Why::periodic: return "10 min";
        default: return "asked";
    }
}
struct Schedule {
    static constexpr double kSettleMs = 5000;
    static constexpr double kPeriodMs = 600000;
    bool armed = false;
    double due = 0;
    Why why = Why::join;
    void World(double now) noexcept { armed = true, due = now + kSettleMs, why = Why::join; }
    void Link(double now) noexcept {
        if (!armed) return;
        if (why != Why::join) why = Why::link;  // a join log still waiting covers the link
        if (due > now + kSettleMs) due = now + kSettleMs;
    }
    void Off() noexcept { armed = false; }
    // True when a log is due now; then the next one is a period later.
    bool Take(double now, Why* out) noexcept {
        if (!armed || now < due) return false;
        if (out) *out = why;
        why = Why::periodic;
        due = now + kPeriodMs;
        return true;
    }
};

}  // namespace st::netcensus
