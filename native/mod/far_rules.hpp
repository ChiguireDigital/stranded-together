// Round 41 (M7 G61, docs/coop-session.md "Far apart"): the players far apart, the pure part. far_apart.cpp asks these rules once
// a second on the guest of a host_save=1 session: is the host (the partner body's source: his newest STP1 pose and his AREA) far
// enough from her that his enemies and vehicles are no longer shared (beyond the enemy mirror radius plus a margin, or in another
// open region), and back in range again? Each new situation posts ONE line in her game's own info log (native_ui; no banner, no
// overlay: the user's native-UI rule), not again within kRepostMs; 'back in range' only after a far line was the last one
// posted. Every return also asks the shared vehicles for the host's table at once (vshare::Regroup) and logs the mirrors 5 s
// later. Unit-tested in tests/far_rules_tests.cpp. No game.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace st::farrules {

// ---------------------------------------------------------------- who has it
// role: 0 solo, 1 host, 2 guest. The guest of a host_save=1 session with far_notice=1 (the default). The host does not get the
// line: his enemies and vehicles are his own whatever her distance, and he has no AREA of hers to tell another region from a
// long distance (logged once at start).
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
        case Gate::off_host: return "off on the host (the guest is told; his enemies and vehicles stay his own)";
        case Gate::off_own_save: return "off (host_save=0)";
        case Gate::off_config: return "off (far_notice=0)";
    }
    return "?";
}

// ---------------------------------------------------------------- timing and distances
inline constexpr double kStepMs = 1000.0;          // the 1 Hz step
inline constexpr double kPoseFreshMs = 3000.0;     // the host's pose older than this: unknown (the link, a load: no decision)
inline constexpr double kFarMarginM = 100.0;       // far: beyond the enemy mirror radius plus this ...
inline constexpr double kFarHoldMs = 5000.0;       // ... for this long (a walk past the edge and back says nothing)
inline constexpr double kBackHoldMs = 1000.0;      // back: within the mirror radius for this long
inline constexpr double kOtherHoldMs = 20000.0;    // another open region for this long (the region follow lands her in ~9 s)
inline constexpr double kRepostMs = 120000.0;      // the same line not again within this
inline constexpr double kCheckAfterMs = 5000.0;    // the mirrors logged this long after a return
inline constexpr double kMinRadiusM = 50.0;        // a radius below this (a broken config) counts as this

inline double FarM(double mirror_radius_m) { return (mirror_radius_m < kMinRadiusM ? kMinRadiusM : mirror_radius_m) + kFarMarginM; }
inline double BackM(double mirror_radius_m) { return mirror_radius_m < kMinRadiusM ? kMinRadiusM : mirror_radius_m; }

// ---------------------------------------------------------------- the situation
enum class Zone : std::uint8_t { none, near_, far_, other };  // none: not decided yet (the session's start)
inline const char* ZoneName(Zone z) {
    switch (z) {
        case Zone::none: return "none";
        case Zone::near_: return "in range";
        case Zone::far_: return "far";
        case Zone::other: return "another region";
    }
    return "?";
}

struct In {
    double now = 0;
    bool session = false;        // a guest in a session (false: everything starts afresh)
    bool busy = false;           // her own load / area change / fast travel / setup, or a coop load (her world not ready): no decision
    bool partner_travel = false; // the host's fast travel is under way (scene::PartnerTravelling): no decision
    bool pose_ok = false;        // the host's newest pose ...
    double pose_age_ms = 1e18;   // ... and its age
    bool area_known = false;     // his fresh AREA and her own area were read
    bool area_settled = false;   // his AREA: the open world, no change pending, no section
    bool area_pose = false;      // his pose arrived after his AREA first named that area (HostPoseInArea)
    int host_area = -1, my_area = -1;
    bool my_open = false;        // her area is an open region (a linear section: no decision, the scene notices say it)
    bool host_open = false;
    double dist_m = -1;          // her Sam to his pose (m); < 0 unknown
    double radius_m = 250;       // enemy_mirror_radius
};

// What the step sees now: the zone, or none with the reason (no decision this step).
inline Zone Classify(const In& in, const char** why) {
    const char* w = "";
    Zone z = Zone::none;
    if (!in.session) w = "no session";
    else if (in.busy) w = "her own load or area change";
    else if (in.partner_travel) w = "the host's fast travel";
    else if (!in.my_open) w = "she is not in an open region";
    else if (in.area_known && !in.area_settled) w = "the host's area is changing or he is in a section";
    else if (in.area_known && in.host_area != in.my_area) z = in.host_open ? Zone::other : Zone::none, w = in.host_open ? "another region" : "the host is in a section";
    else if (!in.pose_ok || in.pose_age_ms > kPoseFreshMs) w = "no fresh pose of the host";
    else if (in.area_known && !in.area_pose) w = "his pose is from before his area change";
    else if (in.dist_m < 0) w = "her place unread";
    else if (in.dist_m > FarM(in.radius_m)) z = Zone::far_, w = "beyond the mirror radius";
    else if (in.dist_m <= BackM(in.radius_m)) z = Zone::near_, w = "within the mirror radius";
    else w = "between the radius and the far distance";
    if (why) *why = w;
    return z;
}

// The line posted (or not) at a change.
enum class Act : std::uint8_t { none, far_line, other_line, back_line, far_quiet, back_quiet };
struct Out {
    Act act = Act::none;
    Zone from = Zone::none, to = Zone::none;
    bool changed = false;        // the zone changed this step (whatever is posted)
    bool returned = false;       // far / other -> in range: the shared vehicles are asked again, the mirrors checked in 5 s
    const char* why = "";
};

struct State {
    Zone zone = Zone::none;      // the decided situation
    Zone cand = Zone::none;      // what the steps see now, and since when
    int cand_area = -1;          // its area (other) or -1
    double cand_since = 0;
    int last_posted = 0;         // the last line posted: 0 none, 1 a far / other line, 2 back
    int last_far_area = -1;      // the other line's area (-1: the far line)
    double far_posted_ms = -1e18, back_posted_ms = -1e18;
    int last_area = -1;          // the host's area of the current other zone
    void Reset() { *this = State{}; }
};

inline double HoldMs(Zone z) { return z == Zone::near_ ? kBackHoldMs : z == Zone::far_ ? kFarHoldMs : z == Zone::other ? kOtherHoldMs : 0; }

// One 1 Hz step. A new zone counts only once it has held for its hold time; an unknown step (Classify none) keeps the decided
// zone and restarts the hold. Lines: far / other when entered (not within kRepostMs of the same line: a quiet change), back
// when in range again after a far / other line was the last one posted (not within kRepostMs of the last back line).
inline Out Step(State& s, const In& in) {
    Out o;
    if (!in.session) {
        if (s.zone != Zone::none || s.cand != Zone::none) s.Reset();
        o.why = "no session";
        return o;
    }
    const Zone z = Classify(in, &o.why);
    if (z == Zone::none) {
        s.cand = Zone::none;
        return o;
    }
    const int area = z == Zone::other ? in.host_area : -1;
    if (z != s.cand || area != s.cand_area) s.cand = z, s.cand_area = area, s.cand_since = in.now;
    if (in.now - s.cand_since < HoldMs(z)) return o;
    if (z == s.zone && (z != Zone::other || area == s.last_area)) return o;
    o.from = s.zone, o.to = z, o.changed = true;
    s.zone = z;
    s.last_area = area;
    if (z == Zone::near_) {
        o.returned = o.from == Zone::far_ || o.from == Zone::other;
        if (!o.returned) return o;  // the session's first decision: nothing to say
        if (s.last_posted == 1 && in.now - s.back_posted_ms >= kRepostMs) {
            o.act = Act::back_line;
            s.last_posted = 2, s.back_posted_ms = in.now;
        } else {
            o.act = Act::back_quiet;
        }
        return o;
    }
    // far or another region
    // the same far / other line (the same area) posted within kRepostMs: quiet (a flap across the edge)
    if (s.last_far_area == area && in.now - s.far_posted_ms < kRepostMs) {
        o.act = Act::far_quiet;
        return o;
    }
    o.act = z == Zone::other ? Act::other_line : Act::far_line;
    s.last_posted = 1, s.last_far_area = area, s.far_posted_ms = in.now;
    return o;
}

// ---------------------------------------------------------------- the texts (stable: no live distance)
inline const char* NameOr(const char* n, const char* fallback) { return n && n[0] ? n : fallback; }
// "the East", "the Central region", "the West", else "another region" (scene_rules RegionPhrase's words).
inline const char* RegionPhrase(int a) {
    switch (a) {
        case 100: return "the East";
        case 200: return "the Central region";
        case 400: return "the West";
    }
    return "another region";
}
// "<host> is far away: enemies and vehicles are not shared"
inline void FarText(const char* host, char* out, std::size_t cap) {
    if (out && cap) std::snprintf(out, cap, "%s is far away: enemies and vehicles are not shared", NameOr(host, "The host"));
}
// "<host> is in the West: enemies and vehicles are not shared"
inline void OtherText(const char* host, int area, char* out, std::size_t cap) {
    if (out && cap) std::snprintf(out, cap, "%s is in %s: enemies and vehicles are not shared", NameOr(host, "The host"), RegionPhrase(area));
}
// "<host> is back in range: enemies and vehicles are shared again"
inline void BackText(const char* host, char* out, std::size_t cap) {
    if (out && cap) std::snprintf(out, cap, "%s is back in range: enemies and vehicles are shared again", NameOr(host, "The host"));
}
inline const char* ActName(Act a) {
    switch (a) {
        case Act::none: return "none";
        case Act::far_line: return "far line";
        case Act::other_line: return "other-region line";
        case Act::back_line: return "back line";
        case Act::far_quiet: return "far (posted within the repost window: quiet)";
        case Act::back_quiet: return "back (quiet)";
    }
    return "?";
}

}  // namespace st::farrules
