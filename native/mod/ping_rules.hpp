// Round 41 (M7 G60, docs/coop-session.md "Pings"): pings, native only, the pure part. ping_relay.cpp watches this game's own
// user-marker pool (the map screen's route pins) and sends a PNG1 when the player places a new one; the partner's game shows it
// for 15 s as one of ITS game's own user markers (the guest's sandbox world only) or, on the host (his real save keeps every user
// marker), as one line in his game's own info log with the distance and direction. No overlay pin, chat wheel or text chat (the
// user's native-UI rule). Unit-tested in tests/ping_rules_tests.cpp. No game.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::pingrules {

// ---------------------------------------------------------------- PNG1 (channel 6, 32 B; only to a game whose SCN1 HELLO says kCapPing)
// 0 "PNG1", 4 kind, 5 letter, 6 number, 7 flags, 8 u32 seq, 12 f32 x, 16 f32 y, 20 f32 z, 24 u16 area, 26 u16 0, 28 u32 the marker
// id's low half. Little-endian. The world: +x east, +y north, z up (Port Knot City lies west of Capital Knot City at a lower x,
// Lake Knot City north of South Knot City at a higher y: story_rules.hpp kFacilities).
inline constexpr std::size_t kSize = 32;
inline constexpr std::uint8_t kKindMarker = 0;  // the player placed a user marker on the map
inline constexpr std::uint8_t kKindTest = 1;    // the debug action's test ping (no marker of the sender's)
inline constexpr std::uint8_t kFlagGround = 1;  // z is the ground (the sender's game snapped its marker)
inline constexpr std::uint8_t kNoSlot = 0xFF;   // letter / number of a test ping
inline constexpr double kMaxCoord = 1.0e6;

struct PingMsg {
    std::uint8_t kind = kKindMarker;
    std::uint8_t letter = kNoSlot, number = kNoSlot;
    std::uint8_t flags = 0;
    std::uint32_t seq = 0;
    float pos[3] = {};
    std::uint16_t area = 0xFFFF;
    std::uint32_t id = 0;
};

inline void Put16(std::uint8_t* b, std::uint16_t v) { b[0] = static_cast<std::uint8_t>(v), b[1] = static_cast<std::uint8_t>(v >> 8); }
inline void Put32(std::uint8_t* b, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline std::uint16_t Get16(const std::uint8_t* b) { return static_cast<std::uint16_t>(b[0] | (b[1] << 8)); }
inline std::uint32_t Get32(const std::uint8_t* b) {
    return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) | (static_cast<std::uint32_t>(b[2]) << 16) |
           (static_cast<std::uint32_t>(b[3]) << 24);
}
inline bool CoordOk(double v) { return std::isfinite(v) && std::fabs(v) < kMaxCoord; }
inline bool SlotOk(std::uint8_t letter, std::uint8_t number) { return letter < 5 && number < 10; }

// The bytes written (kSize), 0 when it does not fit or a field is out of range.
inline std::size_t Encode(const PingMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kSize) return 0;
    if (m.kind > kKindTest) return 0;
    if (m.kind == kKindMarker ? !SlotOk(m.letter, m.number) : (m.letter != kNoSlot || m.number != kNoSlot)) return 0;
    for (float c : m.pos)
        if (!CoordOk(c)) return 0;
    std::memset(out, 0, kSize);
    std::memcpy(out, "PNG1", 4);
    out[4] = m.kind, out[5] = m.letter, out[6] = m.number, out[7] = static_cast<std::uint8_t>(m.flags & kFlagGround);
    Put32(out + 8, m.seq);
    for (int i = 0; i < 3; ++i) {
        std::uint32_t u;
        std::memcpy(&u, &m.pos[i], 4);
        Put32(out + 12 + 4 * i, u);
    }
    Put16(out + 24, m.area);
    Put32(out + 28, m.id);
    return kSize;
}
// Strict: the exact size, the magic, a known kind with its slot rule, known flags only, finite coordinates, the reserved field 0.
inline bool Decode(const std::uint8_t* b, std::size_t n, PingMsg& m) {
    if (!b || n != kSize || std::memcmp(b, "PNG1", 4) != 0) return false;
    PingMsg r;
    r.kind = b[4], r.letter = b[5], r.number = b[6], r.flags = b[7];
    if (r.kind > kKindTest || (r.flags & ~kFlagGround) != 0 || Get16(b + 26) != 0) return false;
    if (r.kind == kKindMarker ? !SlotOk(r.letter, r.number) : (r.letter != kNoSlot || r.number != kNoSlot)) return false;
    r.seq = Get32(b + 8);
    for (int i = 0; i < 3; ++i) {
        const std::uint32_t u = Get32(b + 12 + 4 * i);
        std::memcpy(&r.pos[i], &u, 4);
        if (!CoordOk(r.pos[i])) return false;
    }
    r.area = Get16(b + 24);
    r.id = Get32(b + 28);
    m = r;
    return true;
}

// ---------------------------------------------------------------- who does what
// Sending: any co-op role with ping_relay=1 (each game's own new map marker). Receiving: a host_save=1 guest shows the ping as a
// native user marker (her world is the session's sandbox copy); the host and a host_save=0 guest (both on a real save, where a
// user marker is saved with the world) get one info-log line only.
enum class Gate : std::uint8_t { off_solo, off_config, marker, notice };
inline Gate GateOf(int role, bool host_save, bool cfg_on) {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!cfg_on) return Gate::off_config;
    return role == 2 && host_save ? Gate::marker : Gate::notice;
}
inline const char* GateText(Gate g) {
    switch (g) {
        case Gate::off_solo: return "off (no co-op role)";
        case Gate::off_config: return "off (ping_relay=0)";
        case Gate::marker: return "on: the partner's pings as one of this game's own user markers for 15 s (her sandbox world)";
        case Gate::notice:
            return "on: the partner's pings as one line in this game's own info log, no marker (a real save: the game's user markers "
                   "are saved with the world)";
    }
    return "?";
}

// ---------------------------------------------------------------- timing
inline constexpr double kStepMs = 500.0;      // the pool is read twice a second (a ping is on the partner's map within about 1 s)
inline constexpr double kShowMs = 15000.0;    // a ping marker is removed this long after it was placed
inline constexpr double kQueueMs = 30000.0;   // a ping that could not be shown (a load, an area change) is dropped after this
inline constexpr double kSendGapMs = 2000.0;  // at most one PNG1 per this (the newest new marker of a step wins)
inline constexpr double kAdoptM = 1.0;        // a marker in the ping's slot within this (flat) of the ping is ours (a reload)

// ---------------------------------------------------------------- the sender: a new marker in this game's own pool
// Only the difference between two consecutive steps that could read the pool in the same world (the world serial) and area counts;
// any other step takes the pool as it is (a load, an area change, the first read: the save's own markers are never pings).
// `exclude` (bit = slot): the mod's own markers (the partner marker, a ping marker) are never sent.
inline constexpr int kSlots = 50;
struct Detect {
    bool base = false;
    std::uint32_t serial = 0;
    int area = -1;
    std::uint64_t ids[kSlots] = {};  // the id in each slot at the last step (0 empty)
};
struct Seen {
    int slot = -1;
    std::uint64_t id = 0;
};
// Returns the index (into `seen`) of the newest new marker, -1 none; *why the reason (static text).
inline int DetectStep(Detect& d, bool touch, std::uint32_t serial, int area, const Seen* seen, int n, std::uint64_t exclude, const char** why) {
    const char* w = "no new marker";
    int best = -1;
    if (!touch || n < 0) {
        d.base = false;
        w = "the pool is not read (not played)";
    } else {
        const bool fresh = d.base && d.serial == serial && d.area == area;
        std::uint64_t now_ids[kSlots] = {};
        for (int i = 0; i < n; ++i) {
            const int s = seen[i].slot;
            if (s < 0 || s >= kSlots) continue;
            now_ids[s] = seen[i].id;
            if (!fresh || ((exclude >> s) & 1u) || seen[i].id == 0 || d.ids[s] == seen[i].id) continue;
            if (best < 0 || seen[i].id > seen[best].id) best = i;
        }
        if (!fresh) w = !d.base ? "the pool taken as it is (the first read)" : d.serial != serial ? "the pool taken as it is (another world: a load)"
                                                                                                   : "the pool taken as it is (another area)";
        else if (best >= 0) w = "a new map marker";
        std::memcpy(d.ids, now_ids, sizeof(now_ids));
        d.base = true, d.serial = serial, d.area = area;
    }
    if (why) *why = w;
    return best;
}
// The send limiter: true when a new marker may go now (the last one kSendGapMs ago or more).
inline bool SendAllowed(double last_send_ms, double now) { return now - last_send_ms >= kSendGapMs; }

// ---------------------------------------------------------------- the guest: the ping marker
struct Show {
    bool pending = false;        // a ping waits to be shown
    PingMsg msg;                 // ... this one
    double rx_ms = 0;            // ... received then (local clock)
    bool active = false;         // our ping marker is (or should be) in the pool
    int letter = -1;             // its route (number 0)
    std::uint64_t id = 0;
    double pos[3] = {};
    double placed_ms = 0;
};
struct ShowIn {
    bool touch = false;      // her world is played and the pool read
    bool session = false;    // a live host_save=1 session with her world ready
    bool saving = false;     // a save of her game is pending or running
    bool same_map = false;   // the pending ping's area is hers
    bool have = false;       // our ping marker is in the pool
    double now = 0;
};
enum class ShowAct : std::uint8_t { none, add, remove, drop, gone };
inline const char* ShowActName(ShowAct a) {
    switch (a) {
        case ShowAct::add: return "add";
        case ShowAct::remove: return "remove";
        case ShowAct::drop: return "drop";
        case ShowAct::gone: return "gone";
        default: return "none";
    }
}
struct ShowOut {
    ShowAct act = ShowAct::none;
    const char* why = "";
};
// One decision per step; the caller does it and updates the state (Placed / Removed / Dropped / Gone below).
inline ShowOut ShowDecide(const Show& s, const ShowIn& in) {
    if (!in.touch) return {ShowAct::none, s.pending ? "queued: her world is not played (a load, an area change, a fast travel)" : "not played"};
    if (s.active && !in.have) return {ShowAct::gone, "the ping marker is gone (reached, or removed on her map)"};
    if (s.active && in.have) {
        if (!in.session) return {ShowAct::remove, "the session ended"};
        if (in.saving) return {ShowAct::remove, "her game saves"};
        if (!s.pending && in.now - s.placed_ms >= kShowMs) return {ShowAct::remove, "shown 15 s"};
    }
    if (s.pending) {
        if (in.now - s.rx_ms > kQueueMs) return {ShowAct::drop, "too old (30 s): never shown"};
        if (!in.session) return {ShowAct::drop, "no live session"};
        if (!in.same_map) return {ShowAct::drop, "the spot is on another map"};
        if (in.saving) return {ShowAct::none, "queued: her game saves"};
        return {ShowAct::add, s.active ? "a new ping (the old one replaced in the same slot)" : "a new ping"};
    }
    return {ShowAct::none, s.active ? "shown" : "none"};
}
inline void Placed(Show& s, int letter, std::uint64_t id, double now) {
    s.active = true, s.letter = letter, s.id = id, s.placed_ms = now;
    for (int i = 0; i < 3; ++i) s.pos[i] = s.msg.pos[i];
    s.pending = false;
}
inline void Removed(Show& s) { s.active = false, s.id = 0; }
inline void Dropped(Show& s) { s.pending = false; }
// A marker in the ping's slot is ours: our id, or (a reload of a save of hers brought it back) the same spot.
inline bool IsOurs(const Show& s, int letter, int number, std::uint64_t id, double x, double y) {
    if (s.letter < 0 || letter != s.letter || number != 0) return false;
    return id == s.id || std::hypot(x - s.pos[0], y - s.pos[1]) <= kAdoptM;
}

// ---------------------------------------------------------------- texts (the game's own info log)
inline double FlatDistM(double ax, double ay, double bx, double by) { return std::hypot(ax - bx, ay - by); }
// The direction from (fx, fy) to (tx, ty) on the 8-point compass (+x east, +y north); "here" within 1 m.
inline const char* Compass8(double fx, double fy, double tx, double ty) {
    const double dx = tx - fx, dy = ty - fy;
    if (std::hypot(dx, dy) < 1.0) return "here";
    static const char* const kDir[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
    double deg = std::atan2(dx, dy) * 57.29577951308232;  // 0 north, 90 east
    if (deg < 0) deg += 360.0;
    const int i = static_cast<int>(std::floor((deg + 22.5) / 45.0)) % 8;
    return kDir[i];
}
inline void DistText(double m, char* out, std::size_t cap) {
    if (!out || !cap) return;
    if (m < 0) std::snprintf(out, cap, "?");
    else if (m < 1000.0) std::snprintf(out, cap, "%.0f m", m);
    else std::snprintf(out, cap, "%.1f km", m / 1000.0);
}
// "<name> marked a spot 60 m north-east of you" plus ": route D, 15 s" when it is on her map as a marker (letter >= 0), or
// " (on another map)" when it is not on this map. dist_m < 0: no distance (her Sam unknown).
inline void PingText(const char* name, double dist_m, const char* dir, int letter, bool other_map, char* out, std::size_t cap) {
    if (!out || !cap) return;
    const char* who = name && name[0] ? name : "Your partner";
    if (other_map) {
        std::snprintf(out, cap, "%s marked a spot on another map", who);
        return;
    }
    char d[24];
    DistText(dist_m, d, sizeof(d));
    const bool here = dir && std::strcmp(dir, "here") == 0;
    if (dist_m < 0) std::snprintf(out, cap, "%s marked a spot", who);
    else if (here) std::snprintf(out, cap, "%s marked a spot where you stand", who);
    else std::snprintf(out, cap, "%s marked a spot %s %s of you", who, d, dir ? dir : "?");
    if (letter >= 0 && letter < 5) {
        const std::size_t len = std::strlen(out);
        if (len + 1 < cap) std::snprintf(out + len, cap - len, ": route %c, 15 s", static_cast<char>('A' + letter));
    }
}

}  // namespace st::pingrules
