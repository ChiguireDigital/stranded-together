// The private room and the partner, the pure part (native/mod/room_rules.hpp; round 42 M8 G65). No game.
#include <cstdio>
#include <cstring>

#include "pose_wire.hpp"
#include "room_rules.hpp"

using namespace st::roomrules;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

void TestInRoom() {
    // the flags as game_actions names them (EDSGameStateForScript)
    static_assert(kGsPrivateRoom == 0x8ull, "PrivateRoom");
    static_assert(kGsFastTravel == 0x1000ull, "FastTravel");
    static_assert(kGsDirectIntoRoom == 0x40000000ull, "DirectIntoPrivateRoom");
    static_assert(kGsStayRoom == 0x8000000000ull, "StayPrivateRoom");
    CHECK(!InRoom(true, 0, 0));
    CHECK(InRoom(true, kGsPrivateRoom, 0));
    CHECK(InRoom(true, 0, kGsPrivateRoom));                      // requested: hidden from the press on
    CHECK(InRoom(true, kGsPrivateRoom | kGsStayRoom, kGsPrivateRoom | kGsStayRoom));  // the playable room (run 20261122)
    CHECK(InRoom(true, kGsDirectIntoRoom, 0));
    CHECK(InRoom(true, kGsStayRoom, 0));
    CHECK(InRoom(true, kGsPrivateRoom | 0x40ull, 0));            // the bed cutscene in the room
    CHECK(!InRoom(false, kGsPrivateRoom, kGsPrivateRoom));       // a failed read is never the room
    // a fast travel (round 41: PrivateRoom|FastTravel|Setup|DirectIntoPrivateRoom) is the fast travel's reason, not the room's
    CHECK(!InRoom(true, kGsPrivateRoom | kGsFastTravel | 0x4000000ull | kGsDirectIntoRoom, 0));
    CHECK(!InRoom(true, kGsPrivateRoom, kGsFastTravel));
    // other states alone are not the room
    CHECK(!InRoom(true, 0x40ull | 0x400000ull | 0x4000000ull | 0x4ull | 0x10000000ull | 0x20000000ull, 0));
    CHECK(!InRoom(true, 1ull << 23, 0));  // HeartmanRoom
}

void TestPoseFlag() {
    // kPoseRoom rides with kPoseHidden (no kPoseValid): every older build drops it as a pose without kPoseValid
    static_assert(st::wire::kPoseRoom == (1u << 5), "kPoseRoom");
    static_assert((st::wire::kPoseRoom & (st::wire::kPoseValid | st::wire::kPoseInVehicle | st::wire::kPosePassenger |
                                          st::wire::kPoseHidden | st::wire::kPoseAsleep)) == 0,
                  "kPoseRoom is a bit of its own");
    st::wire::Pose p;
    p.seq = 7;
    p.rot = st::wire::Quat{};
    p.flags = st::wire::kPoseHidden | st::wire::kPoseRoom;
    std::uint8_t buf[st::wire::kPoseFrameSize];
    CHECK(st::wire::EncodePose(p, buf) == st::wire::kPoseFrameSize);
    st::wire::Pose back;
    CHECK(st::wire::DecodePose(buf, sizeof(buf), back));
    CHECK(back.flags == (st::wire::kPoseHidden | st::wire::kPoseRoom));
    CHECK(back.seq == 7);
}

void TestVisit() {
    Visit v;
    // live poses: nothing
    CHECK(OnPose(v, 0, false, false, true) == Event::none);
    CHECK(Tick(v, 100) == Event::none);
    // a hidden pose without the room flag (a cutscene): no visit
    CHECK(OnPose(v, 200, true, false, false) == Event::none);
    CHECK(!v.in);
    CHECK(OnPose(v, 300, false, false, true) == Event::none);
    // the room: entered once, the line after 1 s, once
    CHECK(OnPose(v, 1000, true, true, false) == Event::entered);
    CHECK(v.in && v.visits == 1);
    CHECK(OnPose(v, 1033, true, true, false) == Event::none);
    CHECK(Tick(v, 1500) == Event::none);
    CHECK(Tick(v, 1999) == Event::none);
    CHECK(Tick(v, 2000) == Event::post);
    CHECK(v.lines == 1);
    CHECK(Tick(v, 2100) == Event::none);
    CHECK(Tick(v, 30000) == Event::none);
    // the way out: a load's hidden poses without the room flag keep the visit; no line on leaving
    CHECK(OnPose(v, 40000, true, false, false) == Event::none);
    CHECK(v.in);
    CHECK(Tick(v, 41000) == Event::none);
    // the first live pose ends it
    CHECK(OnPose(v, 50000, false, false, true) == Event::left);
    CHECK(!v.in);
    CHECK(OnPose(v, 50033, false, false, true) == Event::none);
    CHECK(Tick(v, 51000) == Event::none);
    // back in within 60 s of the line: a visit, its line skipped (logged)
    CHECK(OnPose(v, 55000, true, true, false) == Event::entered);
    CHECK(v.visits == 2);
    CHECK(Tick(v, 56000) == Event::post_skipped);
    CHECK(v.skipped == 1 && v.lines == 1);
    CHECK(Tick(v, 57000) == Event::none);
    CHECK(OnPose(v, 58000, false, false, true) == Event::left);
    // after the window: a line again
    CHECK(OnPose(v, 70000, true, true, false) == Event::entered);
    CHECK(Tick(v, 70500) == Event::none);
    CHECK(Tick(v, 71000) == Event::post);
    CHECK(v.lines == 2);
    // a blip (a room pose then a live one within 1 s): no line
    CHECK(OnPose(v, 72000, false, false, true) == Event::left);
    CHECK(OnPose(v, 200000, true, true, false) == Event::entered);
    CHECK(Tick(v, 200500) == Event::none);
    CHECK(OnPose(v, 200600, false, false, true) == Event::left);
    CHECK(Tick(v, 202000) == Event::none);
    CHECK(v.lines == 2);
    // a fast travel from the room's terminal (hidden asleep, no room flag) then the destination's room: one visit
    CHECK(OnPose(v, 300000, true, true, false) == Event::entered);
    CHECK(Tick(v, 301000) == Event::post);
    CHECK(OnPose(v, 302000, true, false, false) == Event::none);
    CHECK(OnPose(v, 320000, true, true, false) == Event::none);
    CHECK(Tick(v, 321000) == Event::none);
    CHECK(v.lines == 3 && v.visits == 5);
    // a live pose that is not valid (never sent; dropped) does not end it
    CHECK(OnPose(v, 322000, false, false, false) == Event::none);
    CHECK(v.in);
    // the session's end forgets it (and the window)
    Reset(v);
    CHECK(!v.in && v.lines == 0 && v.visits == 0);
    CHECK(OnPose(v, 322100, true, true, false) == Event::entered);
    CHECK(Tick(v, 323100) == Event::post);
}

void TestLine() {
    char b[96];
    CHECK(Line("Taylor", b, sizeof(b)) > 0);
    CHECK(std::strcmp(b, "Taylor is in the private room") == 0);
    Line("", b, sizeof(b));
    CHECK(std::strcmp(b, "Your partner is in the private room") == 0);
    Line(nullptr, b, sizeof(b));
    CHECK(std::strcmp(b, "Your partner is in the private room") == 0);
    CHECK(Line("x", nullptr, 4) == 0);
    char small[8];
    Line("Taylor", small, sizeof(small));
    CHECK(std::strlen(small) == 7);
    CHECK(std::strcmp(EventName(Event::post), "post") == 0);
    CHECK(std::strcmp(EventName(Event::left), "left") == 0);
    static_assert(kBackSpawnMs < 1000, "back within 1 s");
}
}  // namespace

int main() {
    TestInRoom();
    TestPoseFlag();
    TestVisit();
    TestLine();
    std::printf("room_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
