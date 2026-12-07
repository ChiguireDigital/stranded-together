// Round 42 (M8 G65): the private room and the partner, the pure part. No game memory, no Windows: unit-tested in
// tests/room_rules_tests.cpp. The game side is player_sync.cpp (the hidden poses, the partner body, the info-log line).
//
// While a player is in the private room (the DSGameState flags PrivateRoom 3, DirectIntoPrivateRoom 30 or StayPrivateRoom
// 39, current or requested, and not FastTravel 12: a fast travel has its own reason) its game sends hidden poses with
// kPoseRoom (pose_wire.hpp) instead of the live one: the room is a world of its own, so the partner's game would otherwise
// show the body standing wherever the room's Sam is (round 7: the partner body in the black suit on the host's screen). The
// partner's game takes the body away (as for a cutscene, after 200 ms of hidden poses) and posts ONE line in its own info
// log: "<name> is in the private room". Nothing is posted when the player leaves: the body simply comes back (the first
// live pose ends the visit, the body may spawn 0.3 s later instead of the cutscene's 1 s). No custom UI (the user's
// native-UI rule: no tag on the nametag).
#pragma once
#include <cstdint>
#include <cstdio>

#include "loc_rules.hpp"

namespace st::roomrules {

// ---------------------------------------------------------------- the sender: is our player in the private room
inline constexpr std::uint64_t kGsPrivateRoom = 1ull << 3;
inline constexpr std::uint64_t kGsFastTravel = 1ull << 12;
inline constexpr std::uint64_t kGsDirectIntoRoom = 1ull << 30;
inline constexpr std::uint64_t kGsStayRoom = 1ull << 39;
inline constexpr std::uint64_t kGsRoomAny = kGsPrivateRoom | kGsDirectIntoRoom | kGsStayRoom;

// The game state as read: current and requested flags. `ok` false (the read's byte check failed): never the room.
inline bool InRoom(bool ok, std::uint64_t cur, std::uint64_t req) {
    if (!ok) return false;
    const std::uint64_t f = cur | req;
    return (f & kGsRoomAny) != 0 && (f & kGsFastTravel) == 0;
}

// ---------------------------------------------------------------- the receiver: one visit, one line
// The spawn delay after a visit (the first live pose after it): the cutscene's 1 s is the default for every other hidden run.
inline constexpr double kBackSpawnMs = 300;
// The line waits until the room's hidden poses have lasted this long (a blip of the flag is not a visit worth a line).
inline constexpr double kPostAfterMs = 1000;
// And never twice within this window (in and out and in again: one line).
inline constexpr double kRepostGapMs = 60000;

struct Visit {
    bool in = false;          // a visit runs: a room pose came, no live pose since
    bool posted = false;      // its line was posted (or skipped by the repost window)
    double since = 0;         // our clock at its first room pose
    double last_post = -1e18; // our clock at the last line posted
    unsigned visits = 0, lines = 0, skipped = 0;
};

enum class Event : std::uint8_t {
    none = 0,
    entered,      // the first room pose of a visit
    post,         // post the line now
    post_skipped, // the line is due but one was posted within kRepostGapMs (logged, not posted)
    left,         // the first live pose after a visit: the body may come back after kBackSpawnMs
};

inline const char* EventName(Event e) {
    switch (e) {
        case Event::entered: return "entered";
        case Event::post: return "post";
        case Event::post_skipped: return "post skipped";
        case Event::left: return "left";
        default: return "none";
    }
}

// A pose from the partner: `hidden` (kPoseHidden without kPoseValid), `room` (with kPoseRoom), or a live one (valid).
// A hidden pose without kPoseRoom inside a visit (the load on the way out, a fast travel from the room's terminal) keeps it.
inline Event OnPose(Visit& v, double now, bool hidden, bool room, bool valid) {
    if (hidden && room) {
        if (!v.in) {
            v.in = true, v.posted = false, v.since = now;
            ++v.visits;
            return Event::entered;
        }
        return Event::none;
    }
    if (!hidden && valid && v.in) {
        v.in = false;
        return Event::left;
    }
    return Event::none;
}

// Each tick: whether the visit's one line is due now.
inline Event Tick(Visit& v, double now) {
    if (!v.in || v.posted || now - v.since < kPostAfterMs) return Event::none;
    v.posted = true;
    if (now - v.last_post < kRepostGapMs) {
        ++v.skipped;
        return Event::post_skipped;
    }
    v.last_post = now;
    ++v.lines;
    return Event::post;
}

// A new link session or the session's end: the visit is forgotten (the repost window too: a new partner).
inline void Reset(Visit& v) { v = Visit{}; }

// The line: "<name> is in the private room" (an empty or missing name: "Your partner").
inline int Line(const char* name, char* out, std::size_t cap) {
    if (!out || !cap) return 0;
    return std::snprintf(out, cap, loc::Text(loc::Msg::room), name && name[0] ? name : loc::Text(loc::Msg::Your_partner));  // round 48: by language
}

}  // namespace st::roomrules
