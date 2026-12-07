// Round 41 (M7 G59, docs/coop-session.md "The host on her map"): the partner on the map, the pure part. partner_map.cpp keeps
// one of the game's own user markers (the map screen's route pins: they show on her map, her compass and as the game's own
// in-world marker with its distance) on the host's position in the guest's sandbox world, moved at about 1 Hz, and never puts
// one in the host's world (user markers are saved with the world: his real save would keep it). Unit-tested in
// tests/partner_map_rules_tests.cpp. No game.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace st::pmaprules {

// ---------------------------------------------------------------- who has it
// role: 0 solo, 1 host, 2 guest. Only a host_save=1 guest (her world is the sandbox copy of the host's save that the session
// wipes at each start) with partner_map_marker=1 gets the marker. The host never: a user marker is part of the saved world
// (the complete-100 save holds 7 of them, run 20261124-183504) and no removal before every save of his is proven. A guest on
// her own save (host_save=0) never either: that save is real.
enum class Gate : std::uint8_t { on, off_solo, off_host, off_own_save, off_config };
inline Gate GateOf(int role, bool host_save, bool cfg_on) {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (role == 1) return Gate::off_host;
    if (!host_save) return Gate::off_own_save;
    if (!cfg_on) return Gate::off_config;
    return Gate::on;
}
inline const char* GateText(Gate g) {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (no co-op role)";
        case Gate::off_host:
            return "off on the host: the game's user markers are saved with the world, so a marker on his map would be kept in his "
                   "real save (no non-persistent marker kind is known and no removal before each of his saves is proven)";
        case Gate::off_own_save: return "off (host_save=0: her world is her own real save)";
        case Gate::off_config: return "off (partner_map_marker=0)";
    }
    return "?";
}

// ---------------------------------------------------------------- timing and distances
inline constexpr double kStepMs = 1000.0;        // the 1 Hz step (the marker follows within about 2 s)
inline constexpr double kPoseFreshMs = 5000.0;   // the host's pose older than this: no marker (the link is down / he left)
inline constexpr double kMoveM = 3.0;            // placed again once he is this far (flat) from the marker
inline constexpr double kShowM = 80.0;           // shown from this far (his name tag fades from 150 m, is gone at 300 m) ...
inline constexpr double kHideM = 50.0;           // ... and hidden below this (before the game's own 'reached' removal)
inline constexpr double kShowGapM = 30.0;        // the show distance stays this far above the hide distance
inline constexpr double kReachPadM = 20.0;       // the game removed it as reached at d m: hidden below d + this from then on
inline constexpr double kReachMaxM = 250.0;      // ... at most
inline constexpr double kAdoptM = 1.0;           // a marker in our route within this (flat) of our last place is ours (a reload)
inline constexpr double kVanishWindowMs = 120000.0;  // she removed it this many times in this window: ...
inline constexpr int kVanishMax = 3;
inline constexpr double kPauseMs = 120000.0;         // ... not placed again for this long

inline double FlatDistM(double ax, double ay, double bx, double by) { return std::hypot(ax - bx, ay - by); }
inline bool SameSpot(double ax, double ay, double bx, double by) { return FlatDistM(ax, ay, bx, by) <= kAdoptM; }

// The route letter for the marker: one with no active marker at all (number 0 then holds ours alone, and the game's remove of
// it never touches her own routes), E first, then D .. A. -1: all five routes are hers (no marker; logged).
inline int PickLetter(const bool (&used)[5]) {
    for (int l = 4; l >= 0; --l)
        if (!used[l]) return l;
    return -1;
}

// ---------------------------------------------------------------- the 1 Hz decision
struct State {
    bool shown = false;          // the distance hysteresis says: shown
    double reach_m = kHideM;     // hidden below this (raised when the game removed it as reached)
    int vanished = 0;            // she removed it from her map (count in the window)
    double vanish_since = 0;     // the window's start
    double paused_until = 0;     // not placed again before this (local clock)
};
inline double ShowM(const State& s) { return s.reach_m + kShowGapM > kShowM ? s.reach_m + kShowGapM : kShowM; }
// The distance hysteresis: shown from ShowM, hidden below reach_m.
inline bool WantByDistance(State& s, double dist_m) {
    if (dist_m >= ShowM(s)) s.shown = true;
    else if (dist_m < s.reach_m) s.shown = false;
    return s.shown;
}

struct In {
    bool touch = false;            // her world is played (no load, area change, fast travel; Sam there; the pool readable)
    bool session = false;          // a live host_save=1 session with her world ready
    bool pose_ok = false;          // a pose of the host's this link session (sync::PartnerNewestPose)
    double pose_age_ms = 1e18;
    bool same_map = false;         // his fresh AREA names her open region, nothing changing, and the pose came after it
    double dist_m = -1;            // flat, her Sam to his pose (-1 unknown)
    bool saving = false;           // a save of her game is pending or running (best effort: it may land in her dummy folder)
    bool paused_by_user = false;   // the debug action / menu switched it off for now
    bool have = false;             // our marker is in the pool
    double moved_m = 0;            // his pose from the marker's place (flat)
    double since_place_ms = 1e18;  // since our last add / move
    double now = 0;
};
enum class Act : std::uint8_t { none, add, move, remove };
inline const char* ActName(Act a) {
    switch (a) {
        case Act::add: return "add";
        case Act::move: return "move";
        case Act::remove: return "remove";
        default: return "none";
    }
}
struct Out {
    Act act = Act::none;
    const char* why = "";
};
inline Out Decide(State& s, const In& in) {
    if (!in.touch) return {Act::none, "her world is not played (loading, an area change, a fast travel)"};
    const char* off = nullptr;
    if (!in.session) off = "no live session";
    else if (in.paused_by_user) off = "switched off for now";
    else if (in.saving) off = "her game saves";
    else if (!in.pose_ok || in.pose_age_ms < 0 || in.pose_age_ms > kPoseFreshMs) off = "the host's position is not fresh";
    else if (!in.same_map) off = "the host is not on her map (another region, a section or an area change)";
    else if (in.now < s.paused_until) off = "paused: she removed it from her map";
    else if (in.dist_m < 0) off = "her position is unknown";
    if (off) s.shown = false;
    else if (!WantByDistance(s, in.dist_m)) off = "the host is near (his name tag shows him)";
    if (off) return {in.have ? Act::remove : Act::none, off};
    if (!in.have) return {Act::add, "the host is far"};
    if (in.moved_m >= kMoveM && in.since_place_ms >= kStepMs) return {Act::move, "the host moved"};
    return {Act::none, "in place"};
}

// Our marker vanished from the pool between two played steps of the same world (no load, no remove of ours). Within
// kReachMaxM of the host the game removed it as reached (Sam walked to it): it is hidden below that distance + kReachPadM
// from now on. Farther, she removed it on her map: after kVanishMax of those in kVanishWindowMs it is not placed again for
// kPauseMs. Returns true for 'reached'.
inline bool NoteVanished(State& s, double dist_m, double now) {
    if (dist_m >= 0 && dist_m < kReachMaxM) {
        const double r = dist_m + kReachPadM;
        s.reach_m = r > kReachMaxM ? kReachMaxM : (r > s.reach_m ? r : s.reach_m);
        s.shown = false;
        return true;
    }
    if (s.vanished == 0 || now - s.vanish_since > kVanishWindowMs) s.vanished = 0, s.vanish_since = now;
    if (++s.vanished >= kVanishMax) {
        s.paused_until = now + kPauseMs;
        s.vanished = 0;
    }
    return false;
}

// ---------------------------------------------------------------- the one info-log line (native UI: the game's own info log)
// Posted once per link session at the first placement: which route on her map is the host.
inline void MarkedText(const char* host, int letter, char* out, std::size_t cap) {
    if (!out || !cap) return;
    const char l = letter >= 0 && letter < 5 ? static_cast<char>('A' + letter) : '?';
    std::snprintf(out, cap, "%s is on your map: route %c", host && host[0] ? host : "The host", l);
}

}  // namespace st::pmaprules
