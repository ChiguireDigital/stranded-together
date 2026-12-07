// Round 46 (M12 G103 + G104, docs/enemy-sync.md section 26.8; docs/coop-session.md "BTs that sense the partner"): bt_sense's pure
// part (no game, no Windows), tested by tests/bt_sense_rules_tests.cpp.
//
// G103: each game's OWN gazers sense the partner's body. ds.exe's near test (the gazer update FUN_142995210, 0x142995C6A) only ever
// measures the LOCAL player (+0x204 from FUN_14283EC70 +0x270), so the partner's body next to a gazer changes nothing in the game.
// bt_sense applies the same rule to the partner's body (`Sense`): the gazer live (state 0 or 2), not dead, not one of the gazers the
// game's own test skips (+0x1B4 0x400000), the body within the gazer's trigger radius ([+0x388] +0x98), released beyond trigger + 2 m.
// What follows from it is bounded: bt_mirror's reaction on this game's realized copy (agitation, kind, the turn toward her body, its
// FOUND / catch / caught dropped: no hunt, no catch, no GameOver here), one native info-log line, and (the host) HGZ to the guest.
// G104: the host's gazers near her body that her own world does not have (a mission's scripted field, a reveal): HGZ lists the host's
// live gazers within 60 m of her body; her game compares them with its own census (by field and locator, never the actor ids) and
// shows the ones it lacks as ONE of her game's own user markers on her sandbox map (a host_save=1 guest only), plus one info-log line.
// Round 47 (M13 D3, the user's decision (b) of 2026-12-06): a gazer in the HOST's world that senses her body may start a REAL hunt in
// his world (`HuntDecide`): the host calls the game's own hunt start FUN_1429B8D60 (the one the gazer's FOUND action 0x6221E6CB
// calls, with the place FOUND takes from its message: her body's) once per sensing episode, under the guards below; the hunt then
// runs natively in his world and reaches her through the existing HUNT / tar relay; HGZ's flag kHfHunt tells her the hunt is hers.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "bt_rules.hpp"

namespace st::btrules::sense {

// ---------------------------------------------------------------- timers and distances
constexpr double kGateMs = 250.0;          // the sensing pass and the guest's compare run at 4 Hz
constexpr double kOffSlackM = 2.0;         // a sensing gazer lets go beyond its trigger radius + 2 m
constexpr double kNearHerM = 60.0;         // HGZ lists the host's live gazers within 60 m of her body (the mirror's own reach)
constexpr double kSendMs = 1000.0;         // HGZ once a second while any (and at once on a "senses her" rise)
constexpr double kQuietMs = 3000.0;        // the guest: no HGZ for 3 s ends what it showed
constexpr double kNoticeGapMs = 30000.0;   // one info-log line of a kind per 30 s
constexpr double kHostOnlyHoldMs = 5000.0; // a host-only episode ends 5 s after the last host-only gazer was listed
constexpr double kMarkerMoveM = 10.0;      // the marker follows the nearest host-only gazer once it is 10 m (flat) from it
constexpr double kMarkerStepMs = 1000.0;   // the marker step runs once a second
constexpr unsigned kTrackMax = 32;         // sensing records per game
constexpr std::uint32_t kFlagSkipNear = 0x400000u;  // +0x1B4 bit 22: the game's own near test skips the gazer (0x142995C59)
constexpr std::uint32_t kFlagCaught = 0x2000000u;   // +0x1B4: it holds this game's player

// ---------------------------------------------------------------- G103: the near rule on the partner's body
struct SenseIn {
    bool was = false;                  // it sensed her at the last pass
    bool loading = false;
    const char* not_playing = nullptr;
    bool partner_ok = false;           // her body's place is known here
    bool partner_fresh = false;        // her pose is under 1 s old
    bool pos_ok = false;               // the gazer's place read
    double dist_m = -1;                // her body to the gazer (3D)
    double trigger_m = -1;             // [+0x388] +0x98
    int state = -1;                    // +0x24
    std::uint32_t flags = 0;           // +0x1B4
    float health = 1.0f;               // +0x180 (NaN: unknown)
};
struct SenseOut {
    bool on = false;
    const char* why = nullptr;  // why not (or "within its trigger radius")
};
inline SenseOut Sense(const SenseIn& in) {
    SenseOut o;
    auto no = [&](const char* w) {
        o.on = false, o.why = w;
        return o;
    };
    if (in.loading) return no("a load");
    if (in.not_playing) return no(in.not_playing);
    if (!in.partner_ok) return no("the partner's body is not here");
    if (!in.partner_fresh) return no("the partner's pose is over 1 s old");
    if (!in.pos_ok) return no("its position is unreadable");
    if (in.state != 0 && in.state != 2) return no("not live (state other than 0 / 2)");
    if ((in.flags & kFlagDead) || (std::isfinite(in.health) && in.health <= 0)) return no("dead");
    if (in.flags & kFlagSkipNear) return no("the game's own near test skips it (+0x1B4 0x400000)");
    if (!(std::isfinite(in.trigger_m) && in.trigger_m > 0)) return no("its trigger radius is unknown");
    if (!(std::isfinite(in.dist_m) && in.dist_m >= 0)) return no("the distance is unknown");
    const double reach = in.was ? in.trigger_m + kOffSlackM : in.trigger_m;
    if (in.dist_m > reach) return no(in.was ? "her body went beyond its trigger radius + 2 m" : "her body is beyond its trigger radius");
    o.on = true, o.why = "within its trigger radius";
    return o;
}

// The sensing records (game thread): one per field and locator, the rise / fall edges.
struct Track {
    bool used = false, on = false;
    std::uint32_t field = 0, loc = 0;
    double since_ms = 0, seen_ms = 0;
};
struct TrackTable {
    Track t[kTrackMax];
    Track* Find(std::uint32_t field, std::uint32_t loc) {
        for (Track& x : t)
            if (x.used && x.field == field && x.loc == loc) return &x;
        return nullptr;
    }
    // Find or take a slot (a free one, else the oldest that does not sense now; nullptr when every slot senses).
    Track* Get(std::uint32_t field, std::uint32_t loc, double now_ms) {
        if (Track* x = Find(field, loc)) return x;
        Track* pick = nullptr;
        for (Track& x : t)
            if (!x.used) {
                pick = &x;
                break;
            }
        if (!pick)
            for (Track& x : t)
                if (!x.on && (!pick || x.seen_ms < pick->seen_ms)) pick = &x;
        if (!pick) return nullptr;
        *pick = Track{};
        pick->used = true, pick->field = field, pick->loc = loc, pick->seen_ms = now_ms;
        return pick;
    }
    unsigned OnCount() const {
        unsigned n = 0;
        for (const Track& x : t) n += (x.used && x.on) ? 1u : 0u;
        return n;
    }
    void Clear() {
        for (Track& x : t) x = Track{};
    }
};
// +1 rise, -1 fall, 0 none (and the record updated).
inline int TrackStep(Track& tr, bool on, double now_ms) {
    tr.seen_ms = now_ms;
    if (on == tr.on) return 0;
    tr.on = on;
    if (on) tr.since_ms = now_ms;
    return on ? 1 : -1;
}

// ---------------------------------------------------------------- HGZ (BTS1 type 17, the host -> the guest)
enum HgzBit : std::uint8_t {
    kHgSensesHer = 1,  // the host's gazer senses her body (Sense above)
    kHgNearHost = 2,   // its NEAR bit 0x1000 for the host's own Sam is set (the game's own sensing of the host)
    kHgRealized = 4,   // state 2 (an entity here)
    kHgTest = 8,       // bt_sense 1: a test entry (no gazer)
};
// the message: a test; the last one of an episode (n 0); round 47 (M13 D3) a hunt the host's world started from her body is up there
// (set only for a guest whose scene CAPS say kCap2BtHunt: an older decoder refuses an unknown flag)
enum HgzFlag : std::uint8_t { kHfTest = 1, kHfEnd = 2, kHfHunt = 4 };
constexpr std::uint8_t kHfKnown = kHfTest | kHfEnd | kHfHunt;
struct HgzEntry {
    std::uint32_t field = 0, loc = 0;
    float pos[3] = {};
    std::uint8_t bits = 0, state = 0;
    std::uint16_t dist_dm = kGzDistUnknown;  // her body to it
};
struct BtsHgz {
    std::uint32_t sender_ms = 0;
    std::uint8_t flags = 0;
    std::uint16_t near_n = 0;  // the host's live gazers within 60 m of her (n lists the nearest 8)
    float her[3] = {};         // her body as the host's game has it
    unsigned n = 0;
    HgzEntry e[kBtsHgzMax];
};
inline bool HgzEntryValid(const HgzEntry& e) { return (e.bits & ~0x0Fu) == 0 && detail::PosOk(e.pos); }
inline std::size_t EncodeHgz(std::uint32_t seq, const BtsHgz& m, std::uint8_t* out, std::size_t cap) {
    if (!out || m.n > kBtsHgzMax || cap < kBtsHgzBase + m.n * kBtsHgzEntry || (m.flags & ~static_cast<unsigned>(kHfKnown)) != 0 || !detail::PosOk(m.her))
        return 0;
    for (unsigned i = 0; i < m.n; ++i)
        if (!HgzEntryValid(m.e[i])) return 0;
    std::size_t at = detail::Head(out, kBtsHgz, static_cast<std::uint8_t>(m.n), seq);
    detail::P32(out, at, m.sender_ms);
    detail::P8(out, at, m.flags);
    detail::P8(out, at, 0);
    detail::P16(out, at, m.near_n);
    for (int k = 0; k < 3; ++k) detail::PF(out, at, m.her[k]);
    for (unsigned i = 0; i < m.n; ++i) {
        const HgzEntry& e = m.e[i];
        detail::P32(out, at, e.field);
        detail::P32(out, at, e.loc);
        for (int k = 0; k < 3; ++k) detail::PF(out, at, e.pos[k]);
        detail::P8(out, at, e.bits);
        detail::P8(out, at, e.state);
        detail::P16(out, at, e.dist_dm);
    }
    return at;
}
inline bool DecodeHgz(const std::uint8_t* d, std::size_t size, BtsHgz& m) {
    BtsHeader h;
    if (!DecodeBtsHeader(d, size, h) || h.type != kBtsHgz) return false;
    std::size_t at = kBtsHeader;
    m.sender_ms = detail::G32(d, at);
    m.flags = detail::G8(d, at);
    bool ok = (m.flags & ~static_cast<unsigned>(kHfKnown)) == 0;
    ok &= detail::G8(d, at) == 0;
    m.near_n = detail::G16(d, at);
    for (int k = 0; k < 3; ++k) ok &= detail::GF(d, at, m.her[k]);
    m.n = h.n;
    ok &= m.near_n >= m.n;
    for (unsigned i = 0; i < m.n; ++i) {
        HgzEntry& e = m.e[i];
        e.field = detail::G32(d, at);
        e.loc = detail::G32(d, at);
        for (int k = 0; k < 3; ++k) ok &= detail::GF(d, at, e.pos[k]);
        e.bits = detail::G8(d, at);
        e.state = detail::G8(d, at);
        e.dist_dm = detail::G16(d, at);
        ok &= HgzEntryValid(e);
    }
    return ok;
}

// ---------------------------------------------------------------- the guest's side
// One HGZ entry against her own census: her world has the same field and locator live (here), or not (host only). Unknown when her
// census could not be read (then nothing is shown: a failed read never makes a host-only marker).
enum class Here : std::uint8_t { unknown, live, host_only };
inline Here HereOf(bool census_ok, bool found) { return !census_ok ? Here::unknown : found ? Here::live : Here::host_only; }
inline const char* HereText(Here h) {
    switch (h) {
        case Here::live: return "live in your world too";
        case Here::host_only: return "NOT in your world (host only)";
        default: return "unknown (your census did not read)";
    }
}

// The "a BT in the host's world senses you" line: on a rise of kHgSensesHer, only when her own copy of that gazer does not sense her
// already (her game warns her itself then: its own Odradek, its own BB), at most one per kNoticeGapMs.
inline bool SenseNoticeWant(bool rise, bool own_copy_senses_her, double now_ms, double last_ms) {
    return rise && !own_copy_senses_her && now_ms - last_ms >= kNoticeGapMs;
}

// The host-only episode: from the first host-only gazer listed to kHostOnlyHoldMs after the last one.
struct Episode {
    bool on = false;
    unsigned n = 0;            // episodes started
    double start_ms = 0, last_ms = -1e18;
};
// +1 started, -1 ended, 0 none. any: a host-only gazer is listed in a fresh HGZ now.
inline int EpisodeStep(Episode& ep, bool any, double now_ms) {
    if (any) {
        ep.last_ms = now_ms;
        if (ep.on) return 0;
        ep.on = true, ep.start_ms = now_ms, ++ep.n;
        return 1;
    }
    if (ep.on && now_ms - ep.last_ms >= kHostOnlyHoldMs) {
        ep.on = false;
        return -1;
    }
    return 0;
}

// The marker (her sandbox map only): the game's own user marker on the nearest host-only gazer.
enum class MarkAct : std::uint8_t { none, add, move, remove, gone };
struct MarkIn {
    bool key = false;            // bt_sense_marker=1
    bool sandbox_guest = false;  // a guest with host_save=1 (never the host, never a real-save guest: user markers are saved)
    bool touch = false;          // the pool can be read and written now (her world played, no load / area change / fast travel)
    bool session = false;        // a live co-op session with her world ready
    bool saving = false;         // a save of hers is detected (the marker is taken back first)
    bool episode = false;        // a host-only episode is on (EpisodeStep)
    bool have_target = false;    // the nearest host-only gazer's place is known
    double target[3] = {};
    bool shown = false;          // our marker was placed
    bool have = false;           // and the pool still holds it
    bool paused = false;         // she removed it herself: not again this episode
    double shown_at[3] = {};
    double now_ms = 0, last_ms = -1e18;  // the last add / move
};
struct MarkOut {
    MarkAct act = MarkAct::none;
    const char* why = "";
};
inline double FlatDist(const double* a, const double* b) {
    const double dx = a[0] - b[0], dy = a[1] - b[1];
    return std::sqrt(dx * dx + dy * dy);
}
inline MarkOut MarkDecide(const MarkIn& in) {
    MarkOut o;
    auto out = [&](MarkAct a, const char* w) {
        o.act = a, o.why = w;
        return o;
    };
    if (!in.sandbox_guest) return out(MarkAct::none, "never on this game (its user markers are saved: the host, or a real-save guest)");
    if (!in.touch) return out(MarkAct::none, "held: her world is not played now (the pool is left alone)");
    if (in.shown && !in.have) return out(MarkAct::gone, "gone from her map without a remove of ours (she removed it, or a reload)");
    if (!in.key) return out(in.shown ? MarkAct::remove : MarkAct::none, "bt_sense_marker is 0");
    if (!in.session) return out(in.shown ? MarkAct::remove : MarkAct::none, "no live session");
    if (in.saving) return out(in.shown ? MarkAct::remove : MarkAct::none, "a save of hers");
    if (!in.episode || !in.have_target) return out(in.shown ? MarkAct::remove : MarkAct::none, "no host-only gazer near her now");
    if (in.paused) return out(MarkAct::none, "she removed it herself: not again this episode");
    if (!in.shown) return out(MarkAct::add, "a host-only gazer near her");
    if (FlatDist(in.target, in.shown_at) >= kMarkerMoveM && in.now_ms - in.last_ms >= kMarkerStepMs)
        return out(MarkAct::move, "the nearest host-only gazer is 10 m from the marker");
    return out(MarkAct::none, "shown");
}

// The info-log texts (no live counters: the native notice rule). host: the partner's name as the link has it.
inline void SenseText(const char* host, char* out, std::size_t cap) {
    if (out && cap) std::snprintf(out, cap, "A BT in %s's world senses you", host && host[0] ? host : "the host");
}
inline void HostOnlyText(const char* host, int letter, char* out, std::size_t cap) {
    if (!out || !cap) return;
    if (letter >= 0 && letter < 5)
        std::snprintf(out, cap, "BTs in %s's world near you, not in yours: route %c", host && host[0] ? host : "the host", static_cast<char>('A' + letter));
    else
        std::snprintf(out, cap, "BTs in %s's world near you, not in yours", host && host[0] ? host : "the host");
}
inline void PartnerSensedText(const char* guest, char* out, std::size_t cap) {
    if (out && cap) std::snprintf(out, cap, "A BT senses %s", guest && guest[0] ? guest : "your partner");
}

// ---------------------------------------------------------------- round 47 (M13 D3): a real hunt in the host's world from her body
// The user's decision (b), 2026-12-06. ds.exe's gazer FOUND action (FUN_1429C49D0, case 0x6221E6CB) takes the place of the hunt from
// the local player (FUN_14283EC70 +0x270), or from its message's vec3 argument when Sam is not riding, then calls the hunt start
// FUN_1429B8D60(hunter manager, place, [[comp+0x110]+0xCF] & 1, [[comp+0x108]+0xAC]) (0x1429C4EFA): with no hunter area up it makes
// one at that place (FUN_1429B9180; hm+0x140), the game's own hunt (the crowd, the hands, the tar, a catcher's bring). The host calls
// that same function with her body's place and the sensing gazer's own two arguments, read as FOUND reads them. Never a raw state
// write. When a hunter area is up already the function MOVES it to the place (message 0x3CDC6B9): refused then (his own hunt is his).
// The hunt's grab and pull act on the local player only (the crowd's reads go through FUN_14283EC70): her drawn body is never pulled
// in his world; her own world feels the hunt through the existing relay (his HUNT -> her bt_tar's tar record at its centre, bt_tar=1;
// no hands, no catch, no GameOver from it there).
constexpr double kHuntDwellMs = 5000.0;        // a gazer that senses her body 5 s in a row finds her (or its own FOUND, see `found`)
constexpr double kHuntEpisodeEndMs = 10000.0;  // the sensing episode ends 10 s after the last gazer sensed her
constexpr double kHuntGapMs = 60000.0;         // at least 60 s between two hunt starts, whatever the episodes
constexpr double kHuntHostNearSlackM = 5.0;    // the host's own Sam within its trigger + 5 m: his game's own gazer AI decides (as bt_mirror)
// DSGameState bits (cur | req) that hold a start: KnotSpace 9, FastTravel 12, GameOver 13, Faint 14, BossBattle 15, Loading 22, Setup 26,
// AreaChanging 29, HiggsFight 34, PlayerDied 42.
constexpr std::uint64_t kHuntGsHold = (1ull << 9) | (1ull << 12) | (1ull << 13) | (1ull << 14) | (1ull << 15) | (1ull << 22) | (1ull << 26) |
                                      (1ull << 29) | (1ull << 34) | (1ull << 42);
// The open world (scenerules::OpenArea): never a section (WW1 500, WW2 510, Vietnam 520, the Beach 600), Frange 700, a nightmare.
inline bool HuntOpenArea(int a) { return a == 0 || a == 100 || a == 200 || a == 300 || a == 400; }

// The sensing episode (the host): from the first gazer that senses her body to kHuntEpisodeEndMs after the last one; one hunt each.
struct HuntEpisode {
    bool on = false, started = false;  // started: this episode had its hunt start
    unsigned n = 0;
    double start_ms = 0, last_ms = -1e18;
};
// +1 a new episode, -1 it ended, 0 none. any: a gazer of this game senses her body now.
inline int HuntEpisodeStep(HuntEpisode& ep, bool any, double now_ms) {
    if (any) {
        ep.last_ms = now_ms;
        if (ep.on) return 0;
        ep.on = true, ep.started = false, ep.start_ms = now_ms, ++ep.n;
        return 1;
    }
    if (ep.on && now_ms - ep.last_ms >= kHuntEpisodeEndMs) {
        ep.on = false, ep.started = false;
        return -1;
    }
    return 0;
}

struct HuntIn {
    bool key = false;                  // bt_sense_hunt=1
    bool host = false;                 // this game is the host (only his world hunts from her body)
    bool checks_ok = false;            // the hunt start's byte checks passed
    bool peer = false;                 // the partner's BTS1 hello this link session
    bool peer_real_save = false;       // the partner is a guest on her own real save (host_save=0)
    bool loading = false;
    const char* not_playing = nullptr;
    bool carried = false;              // the host's Sam is carried (a hunter area ends his ride)
    bool gs_ok = false;
    std::uint64_t gs = 0;              // his DSGameState, cur | req
    int my_area = -1, her_area = -1;   // -1 unknown (her area: her BST1, fresh)
    bool hunted_here = false;          // a hunter area is up in his world (hm+0x140)
    bool hm_ready = false;             // the hunter manager read, its +0x138 set
    bool partner_fresh = false;        // her pose under 1 s old (none in a load or a stall)
    bool partner_down = false;         // her beacon says down (dead, Knot Space, faint)
    bool partner_travelling = false;   // her fast travel
    std::uint8_t partner_trouble = 0;  // her TROUBLE kind (1 hunted .. 4 catcher: her own world hunts her)
    bool episode_on = false, episode_started = false;
    double now_ms = 0, last_start_ms = -1e18;
    // the gazer that would find her (the one sensing her longest, or the one whose own FOUND was dropped)
    bool senses = false;
    int state = -1;                    // +0x24 (2 realized: an entity with its AI here)
    std::uint32_t flags = 0;           // +0x1B4 (NEAR 0x1000: it senses the host's own Sam)
    double sensed_ms = 0;              // how long in a row
    bool found = false;                // the mirror dropped its own FOUND (0x6221E6CB) while it sensed her
    double host_dist_m = -1;           // the host's Sam to it (-1 unknown)
    double trigger_m = -1;
};
struct HuntOut {
    bool go = false;
    const char* why = "";      // why not, or what found her
};
inline HuntOut HuntDecide(const HuntIn& in) {
    HuntOut o;
    auto no = [&](const char* w) {
        o.go = false, o.why = w;
        return o;
    };
    if (!in.key) return no("bt_sense_hunt is 0");
    if (!in.host) return no("not the host (only the host's world hunts from her body)");
    if (!in.checks_ok) return no("the hunt start's byte checks failed");
    if (!in.peer) return no("no partner hello");
    if (in.peer_real_save) return no("the partner plays her own real save (host_save=0)");
    if (in.loading) return no("a load here");
    if (in.not_playing) return no(in.not_playing);
    if (in.carried) return no("the host is carried (a hunter area would end his ride)");
    if (!in.gs_ok) return no("his game state is unreadable");
    if (in.gs & kHuntGsHold) return no("his game state holds it (a boss fight, Game Over, Knot Space, a faint, a fast travel, an area change, a load)");
    if (in.my_area < 0 || !HuntOpenArea(in.my_area)) return no("not in the open world (a section, a nightmare, Frange or unknown)");
    if (in.her_area < 0) return no("her area is unknown (no fresh BST1)");
    if (in.her_area != in.my_area) return no("she is in another area");
    if (in.partner_down) return no("she is down (dead, Knot Space or a faint)");
    if (!in.partner_fresh) return no("her pose is over 1 s old (a load or a stall)");
    if (in.partner_travelling) return no("she is fast travelling");
    if (in.partner_trouble >= 1 && in.partner_trouble <= 4) return no("her own world hunts her already (its HUNT reaches here)");
    if (in.hunted_here) return no("a hunt is up in his world already (the game's own start would move it to her)");
    if (!in.hm_ready) return no("his hunter manager is not ready (+0x138)");
    if (!in.episode_on) return no("no sensing episode");
    if (in.episode_started) return no("this episode had its hunt");
    if (in.now_ms - in.last_start_ms < kHuntGapMs) return no("within 60 s of the last hunt start");
    if (!in.senses) return no("no gazer senses her now");
    if (in.state != 2) return no("the gazer is not realized here (no AI of it to find anyone)");
    if ((in.flags & kFlagNear) || (in.host_dist_m >= 0 && std::isfinite(in.trigger_m) && in.host_dist_m <= in.trigger_m + kHuntHostNearSlackM))
        return no("the host's own Sam is near the gazer (his game's own gazer AI decides)");
    if (in.found) {
        o.go = true, o.why = "its own FOUND (dropped by the mirror)";
        return o;
    }
    if (in.sensed_ms >= kHuntDwellMs) {
        o.go = true, o.why = "it sensed her 5 s in a row";
        return o;
    }
    return no("sensing her for less than 5 s");
}

// The info-log lines (no live counters). The host: one on each start; her side: one on each kHfHunt rise (at most one per 30 s).
inline void HuntHostText(const char* guest, char* out, std::size_t cap) {
    if (out && cap) std::snprintf(out, cap, "BTs found %s", guest && guest[0] ? guest : "your partner");
}
inline void HuntHerText(const char* host, char* out, std::size_t cap) {
    if (out && cap) std::snprintf(out, cap, "BTs in %s's world found you", host && host[0] ? host : "the host");
}

// ---------------------------------------------------------------- round 48 (M13 D3 carry-over): the hunt from her body LASTS
// Round 47's runs: the game ended that hunt after 0.3 s. ds.exe (RE, round 48): the hunt's crowd component (comp = hm+0x58[i] - 0x230,
// comp+0x48 == hm+0x140 - 0x20) keeps its target as an ACTOR ID at comp+0x140 (u32; FUN_1429BEB50 copies it from the start's argument
// block, whose +0x18 FUN_1429B8D60 fills with the registry's vt+0x40: the local player's actor id, type 0). The crowd tick
// FUN_1429E29E0 reads it once per tick (0x1429E2A71): a type-0 id is "the player" (his Sam, or his vehicle); it looks the id up in
// the actor registry (0x1429E2E62, FUN_1422FA980) and sets comp+0x228 = "the target is outside the radius +0x278 around +0x260"
// (0x1429E2EFD); an id the registry does not resolve leaves +0x228 false. The crowd's decision FUN_1429E5D50 ends a crowd whose +0x228
// is set with no members (+0x2B0) through FUN_1429B9660 (0x1429E6C34): his Sam far from her body ended it at once. The crowd's own
// constructor (0x1429B44F0) and the registry (0x144AF1150) use 0x1FFFFF as "no actor". The HOLD: while her body is inside the crowd's
// reach, the host writes that "no actor" value into comp+0x140 in place of the player id the game wrote at the start (a bounded write
// of one u32 the game reads each tick as an id, never as a pointer); the crowd then hunts around its own place (the area entity's
// transform, at her body: comp+0x48's own), its player-only steps (the grab gauge, the hands on Sam: the tick's type-0 branch) are
// skipped, and the radius end cannot fire. When she leaves (or a guard below trips) the host writes the player id back and the game's
// own rules end the hunt (his Sam outside the radius) or keep it as his own (his Sam inside). Her body is never the target: it is not
// an actor of the registry (a cutscene-actor entity), and nothing ever acts on it.
constexpr std::uint32_t kCrowdNoTarget = 0x1FFFFFu;   // the crowd constructor's and the registry's "no actor"
constexpr double kHuntLastsMs = 3000.0;               // the info-log lines and kHfHunt only once the hunt has lasted 3 s
constexpr double kHoldFloorM = 20.0;                  // her reach: the crowd radius, at least 20 m (a fresh crowd's radius is 3 m)
constexpr double kHoldSlackM = 5.0;                   // + 5 m before the hold lets go
constexpr double kHoldMaxMs = 120000.0;               // a hold lets go after 2 min (her drawn body is never caught: no natural end)
constexpr double kHoldStaleMs = 3000.0;               // her pose over 3 s old: let go
inline double HoldReachM(double radius_m) { return (std::isfinite(radius_m) && radius_m > kHoldFloorM ? radius_m : kHoldFloorM) + kHoldSlackM; }

struct HoldIn {
    bool key = false;          // bt_sense_hunt_hold=1
    bool checks_ok = false;    // the hold's byte checks passed
    bool held = false;         // comp+0x140 holds kCrowdNoTarget by our write
    bool released = false;     // this hunt's hold let go already (never held again)
    bool crowd = false;        // our hunt's crowd is read: hm+0x140 is our area and a crowd of the list has comp+0x48 == area - 0x20
    int kind = -1;             // comp+0x150 (0 / 1 plain, 2 gold; 3 and 4 are other crowds: never touched)
    std::uint32_t target = 0;  // comp+0x140 now
    std::uint32_t orig = 0;    // the id the game wrote at the start (read before the hold)
    bool link = false;         // the link and the partner's hello
    bool partner_down = false;
    double partner_age_ms = 1e18;  // her pose's age
    bool same_area = false;    // her area == his (fresh)
    bool loading = false;
    double her_dist_m = -1;    // her body to the crowd centre (+0x260), -1 unknown
    double radius_m = -1;      // the crowd radius (+0x278)
    double held_ms = 0;        // how long the hold has been on
};
enum class HoldAct : std::uint8_t { none, hold, release, drop };
struct HoldOut {
    HoldAct act = HoldAct::none;
    const char* why = "";
};
inline bool HoldTargetIsPlayer(std::uint32_t id) { return id != kCrowdNoTarget && ((id >> 13) & 0xFFu) == 0; }
// One step (the host, every BT tick while his hunt from her body is up). hold: write kCrowdNoTarget over `orig`; release: write `orig`
// back (only while comp+0x140 still holds our value); drop: forget the hold without a write (the crowd is gone or the game wrote it).
inline HoldOut HoldStep(const HoldIn& in) {
    HoldOut o;
    auto r = [&](HoldAct a, const char* w) {
        o.act = a, o.why = w;
        return o;
    };
    if (in.held) {
        if (!in.crowd) return r(HoldAct::drop, "the crowd is gone (the game ended the hunt)");
        if (in.target != kCrowdNoTarget) return r(HoldAct::drop, "the game wrote another target (its own value stays)");
        if (in.loading) return r(HoldAct::drop, "a load (the crowd goes with it)");
        if (!in.key || !in.checks_ok) return r(HoldAct::release, "the hold is off");
        if (!in.link) return r(HoldAct::release, "no link or partner hello");
        if (in.partner_down) return r(HoldAct::release, "she is down");
        if (in.partner_age_ms > kHoldStaleMs) return r(HoldAct::release, "her pose is over 3 s old");
        if (!in.same_area) return r(HoldAct::release, "she is in another area");
        if (in.her_dist_m < 0) return r(HoldAct::release, "her distance to the crowd is unknown");
        if (in.her_dist_m > HoldReachM(in.radius_m)) return r(HoldAct::release, "she left the crowd's reach");
        if (in.held_ms >= kHoldMaxMs) return r(HoldAct::release, "2 min held (her drawn body is never caught)");
        return r(HoldAct::none, "held");
    }
    if (in.released) return r(HoldAct::none, "let go already (this hunt is the game's own now)");
    if (!in.key) return r(HoldAct::none, "bt_sense_hunt_hold is 0");
    if (!in.checks_ok) return r(HoldAct::none, "the hold's byte checks failed");
    if (!in.crowd) return r(HoldAct::none, "its crowd is not listed yet");
    if (in.kind < 0 || in.kind > 2) return r(HoldAct::none, "not a plain or gold crowd (kind 3 / 4 are never touched)");
    if (!HoldTargetIsPlayer(in.target) || in.target != in.orig) return r(HoldAct::none, "its target is not the player id the game wrote");
    if (in.loading || !in.link || in.partner_down || in.partner_age_ms > kHoldStaleMs || !in.same_area)
        return r(HoldAct::none, "she is not here now (down, stale, another area, no link or a load)");
    if (in.her_dist_m < 0 || in.her_dist_m > HoldReachM(in.radius_m)) return r(HoldAct::none, "she is outside the crowd's reach");
    return r(HoldAct::hold, "she is inside the crowd's reach");
}
// The host's line (and kHfHunt) once the hunt lasted kHuntLastsMs; before that, nothing is posted.
inline bool HuntLasted(double up_ms) { return up_ms >= kHuntLastsMs; }

}  // namespace st::btrules::sense
