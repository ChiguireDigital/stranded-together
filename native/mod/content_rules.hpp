// Round 47 (M13 G112 + G113, docs/coop-session.md "Story content and rematches"): the pure part of section_content.cpp. No game,
// no Windows: unit-tested in tests/content_rules_tests.cpp.
//
//  * The catalogue: the story content that runs beyond the follow (G112: Heartman's lab m510, the tar belt m590, the ending m660,
//    the DC factory m800 / m810 / m820) and the DC rematches (G113: the nightmare missions 20xxx and the ranked 25xxx), each with
//    its mission id, Order No., episode, area and (a rematch) its boss and base mission. The ids and folders are the packfiles'
//    (ds/mission/main_sub_mission/<id>, ds/mission/nightmare_mission/<id>; tools/re/ds_archive.py grep) [D]; the Order Nos. of
//    m510 (55), m660 (70), m810 (78) and m820 (79) are the cutscene catalogue's (tools/testenv/cutscenes.txt) [D]; m590's and m800's
//    are not known (0: the game's own lookup names it at run time, story_order 0 <n>). A rematch's base mission (20430 -> 430) and its
//    area are [I] except 20610 (area 1400), 20615 (600) and 25500 (510), which hidden runs read [P].
//  * The rematch profile (G113: "reuse the per-class profiles"): which co-op path the existing modules give a rematch's boss with
//    this game's session.ini: the shared Cliff (boss_share), the puppet Higgs (boss_puppet), the catcher link and its one-sided puppet
//    (bt_catlink / bt_catpuppet, catcher_link_types), the Titan link (titan in catcher_link_types), or the host's world only.
//  * The watch: the catalogued missions in a list of missions in progress (the host's: his own story probe on the host, his ORD1 on
//    the guest), as start / end edges; the first read is the baseline (logged, never a notice).
//  * The guest's one native info-log line for the host's start of a catalogued mission (the user's native-UI rule: no banner).
//  * The post-game return (G112 "a forced follow at the post-game return"): the host's staff roll (EndingStaffRoll, gs bit 52) seen
//    and ended, then the first clean moment out of the private room, cutscenes and loads (held kPostGameCleanMs) is the moment his
//    story follow is armed whatever the story and his game is asked for its own autosave (coop_session's follow save), so the guest
//    lands in his post-game world. Given up kPostGameWindowMs after the roll's end.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "room_outfit_rules.hpp"

namespace st::contentrules {

// ---------------------------------------------------------------- the catalogue
enum class Kind : std::uint8_t { story = 1, rematch = 2 };
enum class Boss : std::uint8_t { none = 0, cliff, higgs, octopus, quad, whale, titan };
inline const char* BossName(Boss b) noexcept {
    switch (b) {
        case Boss::none: return "none";
        case Boss::cliff: return "Cliff";
        case Boss::higgs: return "Higgs";
        case Boss::octopus: return "the Octopus catcher";
        case Boss::quad: return "the Quad catcher";
        case Boss::whale: return "the Whale catcher";
        case Boss::titan: return "the Titan";
    }
    return "?";
}
// The catcher record's type + 1 (bt_catlink_rules.hpp kClass1*: 1 Octopus, 2 Quad, 3 Whale, 4 Titan) of a catcher boss, else 0.
inline constexpr std::uint8_t CatcherClass1(Boss b) noexcept {
    return b == Boss::octopus ? 1 : b == Boss::quad ? 2 : b == Boss::whale ? 3 : b == Boss::titan ? 4 : 0;
}
struct Item {
    std::uint32_t id;      // the mission id (story 0 / ORD1)
    std::uint16_t order;   // the Order No. (0 unknown)
    std::int8_t episode;   // -1 none or unknown (the DC orders and the rematches)
    std::int16_t area;     // -1 unknown (logged from the host's own area at run time)
    Kind kind;
    Boss boss;             // a rematch's boss
    std::uint32_t base;    // a rematch's base mission (0 for a story item)
    const char* name;
    // A story item: what runs only in the host's world (the log), and the guest's native line after "<host> ..." (one %s: the host)
    const char* host_only;
    const char* notice;
};
inline constexpr Item kItems[] = {
    // G112: the story content beyond the follow (open world: no section follow; each world runs its own copy of the scripts)
    {510, 55, 8, 200, Kind::story, Boss::none, 0, "Heartman's lab (m510)",
     "the hourglass (sqn_00510_hourglass_control, graph_00510_start_timer), the lab door (scn_00510_demo_door_control), the likes he gives",
     "%s is at Heartman's lab: its scenes play in their world, you see them after their next save"},
    {590, 0, 8, 200, Kind::story, Boss::none, 0, "the tar belt crossing (m590)",
     "the BT field bt218 and its catcher area effect, the crater's chiral walls, Amelie's scene, the radio calls",
     "%s is crossing the tar belt: its BTs and tar are in their world"},
    {660, 70, 14, 100, Kind::story, Boss::none, 0, "the last order (m660)",
     "the ending's cutscenes (cs10 / cs11), the crematorium, the staff roll, the return to the private room",
     "%s started the last order: you follow them into the post-game at their save after the staff roll"},
    {800, 0, -1, 100, Kind::story, Boss::none, 0, "the Ruined Factory (m800)", "the factory's doors, scripts and radio",
     "%s started the Ruined Factory order: its doors and fights are in their world"},
    {810, 78, -1, 100, Kind::story, Boss::none, 0, "the Ruined Factory (m810)", "the factory's doors and cutscenes cs56_s50100 / s50105",
     "%s started the Ruined Factory order: its doors and fights are in their world"},
    {820, 79, -1, 100, Kind::story, Boss::none, 0, "the Ruined Factory (m820)", "the factory's cutscenes cs56_s50110 - s50150, the maser unlock",
     "%s started the Ruined Factory order: its doors and fights are in their world"},
    // G113: the DC rematches (ds/mission/nightmare_mission/<id>; started from the private room's nightmare menu)
    {20130, 0, -1, -1, Kind::rematch, Boss::octopus, 130, "the Octopus rematch (20130)", nullptr, nullptr},
    {20430, 0, -1, -1, Kind::rematch, Boss::quad, 430, "the Quad rematch (20430)", nullptr, nullptr},
    {20610, 64, -1, 1400, Kind::rematch, Boss::titan, 610, "the Titan rematch (20610)", nullptr, nullptr},
    {20615, 65, -1, 600, Kind::rematch, Boss::higgs, 615, "the Higgs rematch (20615)", nullptr, nullptr},
    {20640, 0, -1, -1, Kind::rematch, Boss::whale, 640, "the Whale rematch (20640)", nullptr, nullptr},
    {25130, 0, -1, -1, Kind::rematch, Boss::octopus, 130, "the ranked Octopus rematch (25130)", nullptr, nullptr},
    {25320, 0, -1, 500, Kind::rematch, Boss::cliff, 320, "the ranked Cliff rematch, WW1 (25320)", nullptr, nullptr},
    {25430, 0, -1, -1, Kind::rematch, Boss::quad, 430, "the ranked Quad rematch (25430)", nullptr, nullptr},
    {25500, 0, -1, 510, Kind::rematch, Boss::cliff, 500, "the ranked Cliff rematch, WW2 (25500)", nullptr, nullptr},
    {25610, 0, -1, -1, Kind::rematch, Boss::titan, 610, "the ranked Titan rematch (25610)", nullptr, nullptr},
    {25630, 0, -1, 520, Kind::rematch, Boss::cliff, 630, "the ranked Cliff rematch, Vietnam (25630)", nullptr, nullptr},
    {25640, 0, -1, -1, Kind::rematch, Boss::whale, 640, "the ranked Whale rematch (25640)", nullptr, nullptr},
};
inline constexpr int kItemCount = static_cast<int>(sizeof(kItems) / sizeof(kItems[0]));
inline const Item* Find(std::uint64_t id) noexcept {
    for (const Item& it : kItems)
        if (it.id == id) return &it;
    return nullptr;
}
inline int CountKind(Kind k) noexcept {
    int n = 0;
    for (const Item& it : kItems) n += it.kind == k ? 1 : 0;
    return n;
}
// "id 510 (Order 55, Episode 8, area 200): Heartman's lab (m510)"; a rematch: "... : the Higgs rematch (20615), Higgs, base 615".
inline void FormatItem(const Item& it, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    char ord[16] = "Order ?", ep[16] = "no episode", ar[16] = "area ?";
    if (it.order) std::snprintf(ord, sizeof(ord), "Order %u", static_cast<unsigned>(it.order));
    if (it.episode >= 0) std::snprintf(ep, sizeof(ep), "Episode %d", it.episode);
    if (it.area >= 0) std::snprintf(ar, sizeof(ar), "area %d", it.area);
    if (it.kind == Kind::rematch)
        std::snprintf(out, cap, "id %u (%s, %s, %s): %s, %s, base %u", it.id, ord, ep, ar, it.name, BossName(it.boss), it.base);
    else
        std::snprintf(out, cap, "id %u (%s, %s, %s): %s", it.id, ord, ep, ar, it.name);
}

// ---------------------------------------------------------------- the rematch profile (G113)
// This game's switches that decide a boss's co-op path (the caller reads them from its Config).
struct ProfileIn {
    bool boss_sync = true, boss_share = true, boss_puppet = true;
    bool cliff_shared = true;            // cliff in boss_shared_classes
    bool higgs_shared = false;           // higgs in boss_shared_classes
    bool higgs_puppet = true;            // higgs in boss_puppet_classes
    bool catcher_link = false;           // catcher_link=1
    std::uint32_t catcher_types = 0x4;   // catcher_link_types (bit = the record type + 1; 0x4 the Quad)
    bool catcher_puppet = true;          // catcher_puppet=1
};
enum class Path : std::uint8_t { host_only = 0, shared, puppet, catcher_pair, catcher_pair_or_puppet, titan_link, off };
inline const char* PathName(Path p) noexcept {
    switch (p) {
        case Path::host_only: return "host only";
        case Path::shared: return "shared";
        case Path::puppet: return "puppet";
        case Path::catcher_pair: return "catcher link (pair)";
        case Path::catcher_pair_or_puppet: return "catcher link (pair or puppet)";
        case Path::titan_link: return "Titan link";
        case Path::off: return "off";
    }
    return "?";
}
struct Profile {
    Path path = Path::host_only;
    const char* why = "";
};
inline Profile ProfileOf(Boss b, const ProfileIn& in) noexcept {
    if (b == Boss::none) return {Path::off, "not a boss fight"};
    if (!in.boss_sync) return {Path::off, "boss_sync=0: no boss census or link at all"};
    const std::uint8_t c1 = CatcherClass1(b);
    switch (b) {
        case Boss::cliff:
            if (in.cliff_shared && in.boss_share)
                return {Path::shared, "one shared Cliff when her world spawns him too (the war sections do): her copy frozen, her hits relayed to his"};
            return {Path::host_only, in.boss_share ? "cliff is not in boss_shared_classes" : "boss_share=0"};
        case Boss::higgs:
            if (in.higgs_puppet && in.boss_share && in.boss_puppet)
                return {Path::puppet, "her puppet Higgs driven by his frames (boss_puppet_classes=higgs), her hits relayed to his"};
            if (in.higgs_shared && in.boss_share) return {Path::shared, "one shared Higgs when her world spawns him too (higgs in boss_shared_classes)"};
            return {Path::host_only, "higgs is neither a puppet nor shared here"};
        case Boss::octopus:
        case Boss::quad:
        case Boss::whale: {
            if (!in.catcher_link) return {Path::host_only, "catcher_link=0: catcher fights stay each world's own"};
            if (!(in.catcher_types & (1u << c1))) return {Path::host_only, "its type is not in catcher_link_types"};
            if (b == Boss::whale) return {Path::catcher_pair, "paired with hers when her world has one (no Whale body: no one-sided puppet)"};
            if (in.catcher_puppet) return {Path::catcher_pair_or_puppet, "paired with hers, else her one-sided puppet of his; her hits relayed"};
            return {Path::catcher_pair, "paired with hers when her world has one (catcher_puppet=0)"};
        }
        case Boss::titan:
            if (!in.catcher_link) return {Path::host_only, "catcher_link=0: the Titan link needs the catcher link"};
            if (!(in.catcher_types & (1u << c1))) return {Path::host_only, "titan is not in catcher_link_types (opt-in)"};
            return {Path::titan_link, "her Titan puppet at his, her hits on his Titan's own life (never across a phase)"};
        case Boss::none: break;
    }
    return {Path::off, "?"};
}
// The guest's few words for a path (after "<host> started <rematch>: ").
inline const char* PathWords(Path p) noexcept {
    switch (p) {
        case Path::shared: return "you fight the same boss together";
        case Path::puppet: return "you see the boss there and your hits count";
        case Path::catcher_pair: return "your hits count on yours when it pairs with theirs";
        case Path::catcher_pair_or_puppet: return "you see it there and your hits count";
        case Path::titan_link: return "you see it there and your hits count";
        case Path::host_only:
        case Path::off: return "the fight runs in their world only";
    }
    return "";
}

// ---------------------------------------------------------------- the watch
inline constexpr int kWatchMax = 8;
struct Watch {
    bool have = false;
    int n = 0;
    std::uint32_t ids[kWatchMax] = {};
    std::uint32_t starts = 0, ends = 0;
};
struct Edge {
    const Item* item = nullptr;
    bool started = false;    // false: ended (completed, failed or cancelled: the list does not tell)
    bool baseline = false;   // in progress at the first read (no notice)
};
inline void WatchReset(Watch& w) noexcept {
    w.have = false;
    w.n = 0;
}
// One read of the missions in progress (`ids`, n of them; any order; non-catalogued ids ignored): the catalogued ones that came in
// (started) or left (ended) since the last read, at most `cap` written to out. The first read after a reset is the baseline: its
// catalogued ones come out once as started with baseline set. Returns the count written.
inline int WatchStep(Watch& w, const std::uint64_t* ids, int n, Edge* out, int cap) noexcept {
    std::uint32_t now[kWatchMax] = {};
    int m = 0;
    for (int i = 0; ids && i < n && m < kWatchMax; ++i) {
        const Item* it = Find(ids[i]);
        if (!it) continue;
        bool dup = false;
        for (int j = 0; j < m; ++j) dup = dup || now[j] == it->id;
        if (!dup) now[m++] = it->id;
    }
    auto has = [](const std::uint32_t* l, int k, std::uint32_t id) {
        for (int i = 0; i < k; ++i)
            if (l[i] == id) return true;
        return false;
    };
    int k = 0;
    const bool baseline = !w.have;
    for (int i = 0; i < m; ++i)
        if ((baseline || !has(w.ids, w.n, now[i])) && k < cap && out) {
            out[k++] = Edge{Find(now[i]), true, baseline};
            ++w.starts;
        }
    if (!baseline)
        for (int i = 0; i < w.n; ++i)
            if (!has(now, m, w.ids[i]) && k < cap && out) {
                out[k++] = Edge{Find(w.ids[i]), false, false};
                ++w.ends;
            }
    w.have = true;
    w.n = m;
    for (int i = 0; i < m; ++i) w.ids[i] = now[i];
    return k;
}

// ---------------------------------------------------------------- the guest's native line
// The guest's one info-log line for the host's start of a catalogued mission (never for a baseline or an end): a story item's own
// text, a rematch's "<host> started <name>: <path words>". `host` is the host's name (never empty: the caller's fallback).
inline bool NoticeText(const Edge& e, const Profile& p, const char* host, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return false;
    out[0] = 0;
    if (!e.item || !e.started || e.baseline) return false;
    const char* h = host && host[0] ? host : "The host";
    if (e.item->kind == Kind::rematch)
        std::snprintf(out, cap, "%s started %s: %s", h, e.item->name, PathWords(p.path));
    else if (e.item->notice)
        std::snprintf(out, cap, e.item->notice, h);
    return out[0] != 0;
}

// The line waits kNoticeDelayMs (the puppet's or the shared boss's feed starts with the order), then goes one way: posted into her
// info log; not posted while she is in his synced fight (bosssync::GuestInSyncedFight: the boss is in front of her, and the game's
// HUD hides its info log in a boss battle; hidden run 20261206-092310 saw it held there and dropped after 15 s); or log only (a
// host_save=0 guest). Round 35's rule for the boss-battle banner, the same here.
inline constexpr double kNoticeDelayMs = 4000;
enum class NoticeRoute { post, in_fight, log_only };
inline constexpr NoticeRoute NoticeRouteOf(bool host_save, bool in_synced_fight) noexcept {
    return !host_save ? NoticeRoute::log_only : in_synced_fight ? NoticeRoute::in_fight : NoticeRoute::post;
}

// ---------------------------------------------------------------- the post-game return (G112)
inline constexpr std::uint64_t kGsStaffRoll = 1ull << 52, kGsCliffMemories = 1ull << 51;
inline constexpr double kPostGameCleanMs = 5000;            // out of the room and every cutscene this long: the return
inline constexpr double kPostGameWindowMs = 30.0 * 60000;   // after the roll's end: then given up (his own next save carries it)
// What still holds the return after the roll (nullptr: clean): a cutscene or movie, the staff roll's memories (51), the private
// room (3, 30 DirectIntoPrivateRoom, 39 StayPrivateRoom), a load, a setup or an area change (22, 26, 29).
inline const char* PostGameBlock(std::uint64_t gs, bool gs_ok, bool loading) noexcept {
    if (!gs_ok) return "no game state";
    if (st::roomoutfit::CutsceneState(gs)) return (gs & st::roomoutfit::kGsMovie) ? "Movie" : (gs & st::roomoutfit::kGsInGameCut) ? "InGameCutscene" : "Cutscene";
    struct Bit {
        int bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {{52, "EndingStaffRoll"}, {51, "MemoriesOfCliff"}, {3, "PrivateRoom"}, {30, "DirectIntoPrivateRoom"},
                                    {39, "StayPrivateRoom"}, {22, "Loading"}, {26, "Setup"}, {29, "AreaChanging"}};
    for (const Bit& b : kBits)
        if (gs & (1ull << b.bit)) return b.name;
    if (loading) return "Loading";
    return nullptr;
}
struct PostGame {
    bool roll = false;        // the staff roll is on now
    bool waiting = false;     // a roll ended: the return is awaited
    double end_ms = 0;        // when it ended
    double clean_since = 0;   // clean since (0: blocked)
    int rolls = 0, returns = 0, expired = 0;
};
enum class PostGameStep : std::uint8_t { none, roll_start, roll_end, wait, fire, expire };
inline const char* PostGameStepName(PostGameStep s) noexcept {
    switch (s) {
        case PostGameStep::none: return "none";
        case PostGameStep::roll_start: return "the staff roll started";
        case PostGameStep::roll_end: return "the staff roll ended";
        case PostGameStep::wait: return "waiting";
        case PostGameStep::fire: return "the post-game return";
        case PostGameStep::expire: return "given up";
    }
    return "?";
}
// Each tick (the host): `gs` the game state (its EndingStaffRoll bit, a test stand-in ORed in by the caller), `loading` a load or
// setup runs. Unreadable state changes nothing. `block` (optional) gets PostGameBlock's reason while it waits.
inline PostGameStep PostGameTick(PostGame& p, double now_ms, std::uint64_t gs, bool gs_ok, bool loading, const char** block = nullptr) noexcept {
    if (block) *block = nullptr;
    if (!gs_ok) return PostGameStep::none;
    const bool roll = (gs & kGsStaffRoll) != 0;
    if (roll && !p.roll) {
        p.roll = true;
        p.waiting = false;
        p.clean_since = 0;
        ++p.rolls;
        return PostGameStep::roll_start;
    }
    if (roll) return PostGameStep::none;
    if (p.roll) {
        p.roll = false;
        p.waiting = true;
        p.end_ms = now_ms;
        p.clean_since = 0;
        return PostGameStep::roll_end;
    }
    if (!p.waiting) return PostGameStep::none;
    if (now_ms - p.end_ms > kPostGameWindowMs) {
        p.waiting = false;
        ++p.expired;
        return PostGameStep::expire;
    }
    const char* b = PostGameBlock(gs, gs_ok, loading);
    if (b) {
        if (block) *block = b;
        p.clean_since = 0;
        return PostGameStep::wait;
    }
    if (p.clean_since <= 0) p.clean_since = now_ms;
    if (now_ms - p.clean_since < kPostGameCleanMs) return PostGameStep::wait;
    p.waiting = false;
    ++p.returns;
    return PostGameStep::fire;
}
// A new world on the host (a load): a roll seen before it is over (the load carries his story; nothing to return from).
inline void PostGameReset(PostGame& p) noexcept {
    p.roll = false;
    p.waiting = false;
    p.clean_since = 0;
}

}  // namespace st::contentrules
