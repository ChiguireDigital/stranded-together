// Roads and signs (milestone M10 gaps G80 + G81; docs/coop-session.md "Roads and signs"): the pure part.
//
// Roads (G80). An auto-paver is a Stage construction point of type 36 (category 14, DSRoadRebuilderConstructionPoint) with
// levels like any contributable structure: the materials raise its level (the others' share arrives through AddOthers in
// its update 0x142CEBE50), and its last level is the built road (hidden run g80-road-follow: on story point 13 all 52
// pavers stand at level 1 of 2; the terminal commit's steps took one to 2 in half a second). Its road id is cp+0x520; the
// road's state byte cp+0x5ED (0 unbuilt; 1 kept; 2 worn: the highway manager's fraction fell below config +0x4A4; a road
// built in a hidden run reads 2 at once, its highway entry is not set without the server) is its wear, not its completion.
// The host's game watches the pavers' completion; a newly completed one folds into the story-follow key (coop_session.cpp
// KeysOf), so a completed road arms a normal story follow and her world gets the road with the host's next save.
//
// Signs (G81). The online sign manager [0x147C12F10] (+0x28 count, +0x30 DSNetSignboard* array); a sign's place is +8
// (WorldTransform: pos double[3] first), its kind +0x74 (the game's own numbers, from 0x1434660F0 / 0x14346A1C0 /
// 0x142D53450: 0 own (the local user's handle; at most 100 kept), 1 online, 2 others' from the save; the save's own sign
// reads kind 0 in both worlds), its type byte +0x80. The census is read only: it counts and keys the signs so the host's
// and the guest's logs compare (both load the host's save: the own and saved signs are the same; online ones differ).
//
// Pure: no game memory, no Windows. Unit-tested in tests/road_rules_tests.cpp (ctest st_road_rules_tests).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace st::roadrules {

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
inline std::uint32_t Crc32U32(std::uint32_t crc, std::uint32_t v) noexcept {
    const std::uint8_t b[4] = {static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24)};
    return Crc32Update(crc, b, 4);
}

// ---------------------------------------------------------------- one auto-paver
inline constexpr std::uint8_t kPaverType = 36, kPaverCategory = 14;
struct Paver {
    std::uint32_t id = 0;         // cp+0x30 (a Stage id: the same in both worlds, the guest loaded the host's save)
    std::int32_t road = -1;       // cp+0x520
    std::uint32_t level = 0;      // cp+0x84
    std::uint32_t max_level = 0;  // config +0x98 (0: unreadable)
    std::uint8_t state = 0;       // cp+0x5ED (1 kept, 2 worn)
    bool removing = false;
};
// Built: at its last level (the config's), or any level when the config's is unreadable.
inline bool Complete(std::uint32_t level, std::uint32_t max_level) noexcept { return max_level ? level >= max_level : level >= 1; }
inline bool Complete(const Paver& p) noexcept { return !p.removing && Complete(p.level, p.max_level); }

struct Summary {
    std::size_t n = 0, complete = 0, worn = 0, removing = 0;
    std::uint32_t crc = 0;  // over the sorted ids of the complete ones (0: none)
};
// The CRC of a sorted id list (little-endian u32 each). Empty: 0.
inline std::uint32_t IdsCrc(const std::vector<std::uint32_t>& sorted) noexcept {
    std::uint32_t c = 0;
    for (std::uint32_t id : sorted) c = Crc32U32(c, id);
    return c;
}
inline std::vector<std::uint32_t> CompleteIds(const std::vector<Paver>& all) {
    std::vector<std::uint32_t> ids;
    for (const Paver& p : all)
        if (Complete(p)) ids.push_back(p.id);
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}
inline Summary Summarize(const std::vector<Paver>& all) {
    Summary s;
    s.n = all.size();
    for (const Paver& p : all) {
        if (p.removing) ++s.removing;
        if (p.state == 2) ++s.worn;
    }
    const std::vector<std::uint32_t> ids = CompleteIds(all);
    s.complete = ids.size();
    s.crc = IdsCrc(ids);
    return s;
}
// "roads: N auto-pavers, C complete, W worn, crc 0x%08X" (the caller adds "[world] " and its tail).
inline int FormatLine(const Summary& s, char* buf, std::size_t cap) {
    if (!buf || cap == 0) return 0;
    return std::snprintf(buf, cap, "roads: %zu auto-paver%s, %zu complete, %zu worn%s, crc 0x%08X", s.n, s.n == 1 ? "" : "s", s.complete, s.worn,
                         s.removing ? " (some removing)" : "", static_cast<unsigned>(s.crc));
}

// The story-follow key's road part: a bijection of the CRC (an odd multiplier), so two different sets never fold alike.
inline std::uint32_t Mix(std::uint32_t crc) noexcept { return (crc ^ 0x524F4144u) * 0x9E3779B1u; }

// The host's road watch in one world: the pavers seen complete so far (only added to: a paver the live list drops for a
// moment is no change), the key's CRC over them and the newly complete ones of each read. The first read is the baseline.
struct Tracker {
    bool have = false;
    std::vector<std::uint32_t> done;  // sorted, unique
    std::uint32_t crc = 0;
    void Reset() noexcept {
        have = false;
        done.clear();
        crc = 0;
    }
    // The ids complete now that were not before (empty on the first read).
    std::vector<std::uint32_t> Update(const std::vector<Paver>& now) {
        const std::vector<std::uint32_t> ids = CompleteIds(now);
        std::vector<std::uint32_t> added;
        std::set_difference(ids.begin(), ids.end(), done.begin(), done.end(), std::back_inserter(added));
        if (!added.empty()) {
            std::vector<std::uint32_t> u;
            std::set_union(done.begin(), done.end(), added.begin(), added.end(), std::back_inserter(u));
            done.swap(u);
            crc = IdsCrc(done);
        }
        const bool first = !have;
        have = true;
        if (first) added.clear();
        return added;
    }
};

// ---------------------------------------------------------------- the sign census (G81)
struct Sign {
    double pos[3] = {};
    std::uint32_t kind = 0;   // +0x74: 0 own, 1 online, 2 others' from the save
    std::uint8_t type = 0;    // +0x80
};
inline const char* SignKindName(std::uint32_t k) noexcept { return k == 0 ? "own" : k == 1 ? "online" : k == 2 ? "saved" : "other"; }
// The key: the place on a 1 m grid and the type ("x,y,z/t"); a non-finite place is "?/t".
inline std::string SignKey(const Sign& s) {
    char b[96];
    for (double v : s.pos)
        if (!std::isfinite(v) || std::fabs(v) > 1e9) {
            std::snprintf(b, sizeof(b), "?/%u", static_cast<unsigned>(s.type));
            return b;
        }
    std::snprintf(b, sizeof(b), "%lld,%lld,%lld/%u", static_cast<long long>(std::llround(s.pos[0])), static_cast<long long>(std::llround(s.pos[1])),
                  static_cast<long long>(std::llround(s.pos[2])), static_cast<unsigned>(s.type));
    return b;
}
struct SignSummary {
    std::size_t n = 0, own = 0, online = 0, saved = 0, other = 0, duplicate_keys = 0;
    std::uint32_t crc = 0;           // over the sorted keys of the own and saved signs (the save's; online ones vary per game)
    std::vector<std::string> keys;   // sorted (own and saved)
};
inline SignSummary SummarizeSigns(const std::vector<Sign>& all) {
    SignSummary s;
    s.n = all.size();
    for (const Sign& g : all) {
        if (g.kind == 0) ++s.own;
        else if (g.kind == 1) ++s.online;
        else if (g.kind == 2) ++s.saved;
        else ++s.other;
        if (g.kind == 0 || g.kind == 2) s.keys.push_back(SignKey(g));
    }
    std::sort(s.keys.begin(), s.keys.end());
    std::uint32_t c = 0;
    for (std::size_t i = 0; i < s.keys.size(); ++i) {
        if (i && s.keys[i] == s.keys[i - 1]) ++s.duplicate_keys;
        c = Crc32Update(c, s.keys[i].data(), s.keys[i].size());
        const std::uint8_t z = 0;
        c = Crc32Update(c, &z, 1);
    }
    s.crc = c;
    return s;
}
// "sign census: N signs (own W, online O, saved S[, other X]), crc 0x%08X"
inline int FormatSignLine(const SignSummary& s, char* buf, std::size_t cap) {
    if (!buf || cap == 0) return 0;
    char other[32] = "";
    if (s.other) std::snprintf(other, sizeof(other), ", other %zu", s.other);
    return std::snprintf(buf, cap, "sign census: %zu sign%s (own %zu, online %zu, saved %zu%s), crc 0x%08X", s.n, s.n == 1 ? "" : "s", s.own, s.online, s.saved,
                         other, static_cast<unsigned>(s.crc));
}

// ---------------------------------------------------------------- her devote (G80 phase B; round 45, the user's decision (b))
// Her paver devote in her sandbox (the terminal commit's AddOwn on a type-36 point, or the dev op `world_sync 20` on the
// guest) becomes a request to the host: one spend record of the resource ledger (ledger_rules.hpp Kind::road, LDG1: the
// paver's id, road id and place ride with the amounts and the pieces), sent until he answers, applied ONCE per spend id. His
// game applies it to HIS paver of the same id through the game's own path (AddOthers, the silent "others contributed"
// bucket, then the game's Status -> QueueLevelUp: the game's own level-up builds the road), then pays it through G63's
// ledger (his carried pieces, never below zero, his order cargo and hazards never taken). If his game cannot take it, he
// refuses: nothing is applied, nothing is debited, and her game posts ONE native info-log line. Her own paver keeps her
// devote until the follow brings his.
enum class DevoteWhy : std::uint8_t {
    ok = 0,
    off = 1,             // his game does not take road contributions now (road_contrib=0, a byte check, no construction manager)
    no_paver = 2,        // he has no auto-paver with that id
    differs = 3,         // his auto-paver of that id is another road or stands elsewhere
    complete = 4,        // his road is built (the paver at its last level)
    running = 5,         // a level-up runs on his paver
    removing = 6,        // his paver is being removed
    nothing_needed = 7,  // his paver needs none of these materials any more
    dev_real = 8,        // a dev test devote and his saves are real
    fault = 9,           // a game call faulted (nothing applied)
    no_levels = 10,      // the game's Status says it has no levels
};
inline constexpr std::uint8_t kDevoteWhyMax = 10;
inline const char* DevoteWhyName(DevoteWhy w) noexcept {
    switch (w) {
        case DevoteWhy::ok: return "applied";
        case DevoteWhy::off: return "his game does not take road contributions now";
        case DevoteWhy::no_paver: return "he has no auto-paver with that id";
        case DevoteWhy::differs: return "his auto-paver of that id is another road or stands elsewhere";
        case DevoteWhy::complete: return "his road is already built";
        case DevoteWhy::running: return "a level-up runs on his auto-paver";
        case DevoteWhy::removing: return "his auto-paver is being removed";
        case DevoteWhy::nothing_needed: return "his auto-paver needs none of these materials";
        case DevoteWhy::dev_real: return "a dev test devote and his saves are real";
        case DevoteWhy::fault: return "a game call faulted";
        case DevoteWhy::no_levels: return "his auto-paver has no levels";
    }
    return "?";
}
// The few words of the native info-log line (her side).
inline const char* DevoteWhyShort(DevoteWhy w) noexcept {
    switch (w) {
        case DevoteWhy::complete: return "the road is already built there";
        case DevoteWhy::running: return "the road is being built there";
        case DevoteWhy::nothing_needed: return "the auto-paver needs none of these materials";
        case DevoteWhy::no_paver:
        case DevoteWhy::differs: return "the auto-paver is not there";
        case DevoteWhy::removing: return "the auto-paver is being removed";
        default: return "not possible now";
    }
}
// "Road contribution not taken by <host>'s world: <short>" (her ONE native info-log line per refused devote).
inline int FormatRefusal(DevoteWhy w, const char* host, char* buf, std::size_t cap) {
    if (!buf || cap == 0) return 0;
    return std::snprintf(buf, cap, "Road contribution not taken by %s's world: %s", host && host[0] ? host : "the host", DevoteWhyShort(w));
}
inline bool WhyOk(std::uint8_t v) noexcept { return v <= kDevoteWhyMax; }

// His paver of the requested id, as his game reads it.
struct HisPaver {
    bool found = false;
    std::int32_t road = -1;
    double pos[3] = {};
    bool removing = false;
    std::uint32_t level = 0, max_level = 0;
    std::uint8_t status = 1;  // the game's Status 0x142C59770: 0 enough, 1 missing, 2 at its last level, 3 no levels, 4 a level-up runs
};
inline constexpr double kPaverGuardM = 5.0;  // the same Stage paver stands at the same place in both worlds (the same save)
// Whether his game takes her devote on his paver. `on`: road_contrib=1 with the road and contribution byte checks.
inline DevoteWhy DecideDevote(bool on, const HisPaver& h, std::int32_t road, const double (&pos)[3]) noexcept {
    if (!on) return DevoteWhy::off;
    if (!h.found) return DevoteWhy::no_paver;
    if (h.removing) return DevoteWhy::removing;
    double d2 = 0;
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(pos[i]) || !std::isfinite(h.pos[i])) return DevoteWhy::differs;
        d2 += (pos[i] - h.pos[i]) * (pos[i] - h.pos[i]);
    }
    if (h.road != road || d2 > kPaverGuardM * kPaverGuardM) return DevoteWhy::differs;
    if (h.status == 2 || Complete(h.level, h.max_level)) return DevoteWhy::complete;
    if (h.status == 3) return DevoteWhy::no_levels;
    if (h.status == 4) return DevoteWhy::running;
    return DevoteWhy::ok;
}
// What his paver takes of her devote: each material up to what it still needs for its last level (need_total - invested);
// the rest is the excess (not applied, and not paid by the host).
struct DevoteClamp {
    std::int32_t applied[6] = {}, excess[6] = {};
    bool any_applied = false, any_excess = false;
};
inline DevoteClamp ClampDevote(const std::int32_t (&m)[6], const std::int32_t (&need_total)[6], const std::int32_t (&invested)[6]) noexcept {
    DevoteClamp c;
    for (int i = 0; i < 6; ++i) {
        const std::int32_t want = m[i] > 0 ? m[i] : 0;
        const std::int32_t room = need_total[i] > invested[i] ? need_total[i] - invested[i] : 0;
        c.applied[i] = want < room ? want : room;
        c.excess[i] = want - c.applied[i];
        if (c.applied[i] > 0) c.any_applied = true;
        if (c.excess[i] > 0) c.any_excess = true;
    }
    return c;
}
// His game's answer to one devote (world_share.cpp HostRoadDevote, for res_ledger's Apply).
struct DevoteIn {
    std::uint32_t paver = 0;
    std::int32_t road = -1;
    double pos[3] = {};
    std::int32_t m[6] = {};
    std::uint32_t seq = 0;  // the spend id's sequence number (the log)
};
struct DevoteOut {
    DevoteWhy why = DevoteWhy::fault;
    std::int32_t applied[6] = {}, excess[6] = {};
    std::int32_t inv_before[6] = {}, inv_after[6] = {};
    std::uint32_t level = 0, max_level = 0;
    std::uint8_t status = 0;  // after the apply
    bool queued = false;      // the game's level-up requested
};

// After her next load (the host's follow save): her paver against his numbers after his newest applied devote.
inline const char* PaverVerdict(const std::int32_t (&hers)[6], std::uint32_t her_level, const std::int32_t (&his)[6], std::uint32_t his_level) noexcept {
    if (her_level < his_level) return "DIFFER (her level is lower)";
    if (her_level > his_level) return "equal or further (her paver passed his level: a level-up since)";
    for (int i = 0; i < 6; ++i)
        if (hers[i] < his[i]) return "DIFFER (her paver has less)";
    for (int i = 0; i < 6; ++i)
        if (hers[i] != his[i]) return "equal or further (her paver has more: a devote since)";
    return "equal (her paver follows his)";
}

}  // namespace st::roadrules
