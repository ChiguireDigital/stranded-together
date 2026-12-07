// The players far apart, the pure part (native/mod/far_rules.hpp; round 41 M7 G61). No game.
#include <cstdio>
#include <cstring>

#include "far_rules.hpp"

using namespace st::farrules;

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

// The guest in Central (200), the host's AREA there too, his pose fresh and after the AREA, `dist` m away.
In At(double now, double dist) {
    In in;
    in.now = now;
    in.session = true;
    in.pose_ok = true;
    in.pose_age_ms = 100;
    in.area_known = true;
    in.area_settled = true;
    in.area_pose = true;
    in.host_area = 200;
    in.my_area = 200;
    in.my_open = true;
    in.host_open = true;
    in.dist_m = dist;
    in.radius_m = 250;
    return in;
}

// Steps once a second from t0 to t1 (inclusive) with the same input but the time; the last Out and how many lines of each act.
struct Run {
    Out last;
    int far_lines = 0, other_lines = 0, back_lines = 0, quiet = 0, returns = 0;
};
Run Steps(State& s, In in, double t0, double t1) {
    Run r;
    for (double t = t0; t <= t1; t += 1000) {
        in.now = t;
        const Out o = Step(s, in);
        if (o.act == Act::far_line) ++r.far_lines;
        if (o.act == Act::other_line) ++r.other_lines;
        if (o.act == Act::back_line) ++r.back_lines;
        if (o.act == Act::far_quiet || o.act == Act::back_quiet) ++r.quiet;
        if (o.returned) ++r.returns;
        if (o.changed) r.last = o;
    }
    return r;
}

void TestGate() {
    CHECK(GateOf(2, true, true) == Gate::on);
    CHECK(GateOf(1, true, true) == Gate::off_host);
    CHECK(GateOf(0, true, true) == Gate::off_solo);
    CHECK(GateOf(2, false, true) == Gate::off_own_save);
    CHECK(GateOf(2, true, false) == Gate::off_config);
    CHECK(std::strstr(GateText(Gate::off_host), "host") != nullptr);
    CHECK(std::strcmp(GateText(Gate::on), "on") == 0);
}

void TestDistances() {
    CHECK(FarM(250) == 350);
    CHECK(BackM(250) == 250);
    CHECK(FarM(10) == kMinRadiusM + kFarMarginM);  // a broken radius
    CHECK(BackM(-5) == kMinRadiusM);
    CHECK(FarM(400) == 500);
}

void TestClassify() {
    const char* why = nullptr;
    CHECK(Classify(At(0, 100), &why) == Zone::near_);
    CHECK(Classify(At(0, 250), &why) == Zone::near_);  // the radius itself is in range
    CHECK(Classify(At(0, 300), &why) == Zone::none);   // the band: undecided
    CHECK(std::strstr(why, "between") != nullptr);
    CHECK(Classify(At(0, 351), &why) == Zone::far_);
    In in = At(0, 100);
    in.host_area = 400;
    CHECK(Classify(in, &why) == Zone::other);           // another open region whatever the distance
    in.host_open = false;
    CHECK(Classify(in, &why) == Zone::none);            // the host in a linear area: the scene notices say it
    in = At(0, 500);
    in.session = false;
    CHECK(Classify(in, &why) == Zone::none);
    in = At(0, 500);
    in.busy = true;
    CHECK(Classify(in, &why) == Zone::none);
    CHECK(std::strstr(why, "load") != nullptr);
    in = At(0, 500);
    in.partner_travel = true;
    CHECK(Classify(in, &why) == Zone::none);
    CHECK(std::strstr(why, "fast travel") != nullptr);
    in = At(0, 500);
    in.my_open = false;                                  // she is in a section
    CHECK(Classify(in, &why) == Zone::none);
    in = At(0, 500);
    in.area_settled = false;                             // his area changing
    CHECK(Classify(in, &why) == Zone::none);
    in = At(0, 500);
    in.pose_age_ms = kPoseFreshMs + 1;
    CHECK(Classify(in, &why) == Zone::none);
    in = At(0, 500);
    in.pose_ok = false;
    CHECK(Classify(in, &why) == Zone::none);
    in = At(0, 500);
    in.area_pose = false;                                // his pose from before his area change
    CHECK(Classify(in, &why) == Zone::none);
    in = At(0, -1);
    CHECK(Classify(in, &why) == Zone::none);
    // no AREA of his (an old build, section follow off on the host): the distance alone
    in = At(0, 500);
    in.area_known = false;
    in.area_settled = false;
    in.area_pose = false;
    in.host_area = -1;
    CHECK(Classify(in, &why) == Zone::far_);
    in.dist_m = 50;
    CHECK(Classify(in, &why) == Zone::near_);
}

void TestFarAndBack() {
    State s;
    // together: the first decision says nothing
    Run r = Steps(s, At(0, 30), 0, 3000);
    CHECK(s.zone == Zone::near_);
    CHECK(r.far_lines + r.back_lines + r.other_lines + r.quiet == 0);
    CHECK(r.returns == 0);
    // she goes 500 m away: the far line after 5 s, once
    r = Steps(s, At(0, 500), 10000, 14000);
    CHECK(s.zone == Zone::near_);  // 4 s: not yet
    CHECK(r.far_lines == 0);
    r = Steps(s, At(0, 500), 15000, 40000);
    CHECK(s.zone == Zone::far_);
    CHECK(r.far_lines == 1);
    CHECK(r.last.from == Zone::near_ && r.last.to == Zone::far_);
    // back next to him: the back line after 1 s, with the return
    r = Steps(s, At(0, 5), 41000, 41500);
    CHECK(r.back_lines == 0);
    r = Steps(s, At(0, 5), 42000, 50000);
    CHECK(s.zone == Zone::near_);
    CHECK(r.back_lines == 1);
    CHECK(r.returns == 1);
    CHECK(r.last.returned);
}

void TestHoldRestarts() {
    State s;
    Steps(s, At(0, 10), 0, 2000);
    // 4 s far, 1 s in the band, 4 s far: never 5 s in a row: no far line
    Steps(s, At(0, 500), 3000, 6000);
    Steps(s, At(0, 300), 7000, 7000);
    Run r = Steps(s, At(0, 500), 8000, 11000);
    CHECK(s.zone == Zone::near_);
    CHECK(r.far_lines == 0);
    // an unknown step (a load) restarts it too
    In busy = At(0, 500);
    busy.busy = true;
    Steps(s, busy, 12000, 12000);
    r = Steps(s, At(0, 500), 13000, 16000);
    CHECK(r.far_lines == 0);
    r = Steps(s, At(0, 500), 17000, 18000);
    CHECK(r.far_lines == 1);
    // unknown steps keep the decided zone
    Steps(s, busy, 19000, 60000);
    CHECK(s.zone == Zone::far_);
}

void TestRepostWindow() {
    State s;
    Steps(s, At(0, 10), 0, 2000);
    Run r = Steps(s, At(0, 500), 3000, 10000);
    CHECK(r.far_lines == 1);
    r = Steps(s, At(0, 10), 11000, 13000);
    CHECK(r.back_lines == 1);
    // far again within 2 min: quiet; back again: quiet too (the last line posted was a back line)
    r = Steps(s, At(0, 500), 14000, 22000);
    CHECK(r.far_lines == 0 && r.quiet == 1);
    CHECK(s.zone == Zone::far_);
    r = Steps(s, At(0, 10), 23000, 25000);
    CHECK(r.back_lines == 0 && r.quiet == 1);
    CHECK(r.returns == 1);  // the vehicles are still asked on a quiet return
    // after the window: posted again
    r = Steps(s, At(0, 500), 130000, 140000);
    CHECK(r.far_lines == 1);
    r = Steps(s, At(0, 10), 141000, 143000);
    CHECK(r.back_lines == 1);  // a far line was posted last and the last back line is over 2 min old
}

void TestBackWindow() {
    // back lines are also kept 2 min apart
    State s;
    Steps(s, At(0, 10), 0, 1000);
    Steps(s, At(0, 500), 2000, 8000);       // far line at 7 s
    Run r = Steps(s, At(0, 10), 9000, 11000);
    CHECK(r.back_lines == 1);               // back line at ~10 s
    r = Steps(s, At(0, 500), 200000, 206000);
    CHECK(r.far_lines == 1);                // far line again (2 min after the first)
    r = Steps(s, At(0, 10), 207000, 209000);
    CHECK(r.back_lines == 1);               // back again (2 min after the first back)
}

void TestOtherRegion() {
    State s;
    Steps(s, At(0, 10), 0, 2000);
    In west = At(0, 10);
    west.host_area = 400;
    // the region follow normally lands her in ~9 s: nothing said
    Run r = Steps(s, west, 3000, 15000);
    CHECK(r.other_lines == 0);
    r = Steps(s, At(0, 10), 16000, 20000);
    CHECK(r.back_lines + r.quiet == 0);
    CHECK(r.returns == 0);
    // 20 s in the West (section_follow_area=0): one line naming it
    r = Steps(s, west, 21000, 60000);
    CHECK(r.other_lines == 1);
    CHECK(s.zone == Zone::other);
    char text[200];
    OtherText("Taylor", west.host_area, text, sizeof(text));
    CHECK(std::strcmp(text, "Taylor is in the West: enemies and vehicles are not shared") == 0);
    // he moves on to the East: a new line (another situation)
    In east = west;
    east.host_area = 100;
    r = Steps(s, east, 61000, 90000);
    CHECK(r.other_lines == 1);
    // back in her region and near: back
    r = Steps(s, At(0, 10), 91000, 93000);
    CHECK(r.back_lines == 1);
    CHECK(r.returns == 1);
}

void TestStartFarAndSessionEnd() {
    State s;
    // the session starts with them apart: the far line once the hold is over
    Run r = Steps(s, At(0, 900), 0, 6000);
    CHECK(r.far_lines == 1);
    CHECK(r.last.from == Zone::none);
    // the session ends: everything afresh, no back line
    In off = At(0, 10);
    off.session = false;
    r = Steps(s, off, 7000, 8000);
    CHECK(s.zone == Zone::none);
    CHECK(r.back_lines == 0);
    r = Steps(s, At(0, 10), 9000, 12000);
    CHECK(s.zone == Zone::near_);
    CHECK(r.back_lines == 0 && r.returns == 0);
}

// A coop load of the guest (story follow, the death reload: her world not ready) is busy, not a session end: the far zone and
// the 2 min repost window are kept, so no second far line after it, and a landing near him after it says back.
void TestCoopLoadKeepsState() {
    State s;
    Run r = Steps(s, At(0, 500), 0, 6000);
    CHECK(r.far_lines == 1);
    In load = At(0, 500);
    load.busy = true;  // her world not ready
    r = Steps(s, load, 7000, 17000);
    CHECK(s.zone == Zone::far_);
    CHECK(r.far_lines == 0);
    r = Steps(s, At(0, 500), 18000, 40000);  // still far after the load: nothing new
    CHECK(r.far_lines == 0 && r.quiet == 0);
    r = Steps(s, load, 41000, 50000);        // a reload that lands her near him
    r = Steps(s, At(0, 5), 51000, 55000);
    CHECK(r.back_lines == 1 && r.returns == 1);
}

void TestTexts() {
    char t[200];
    FarText("Taylor", t, sizeof(t));
    CHECK(std::strcmp(t, "Taylor is far away: enemies and vehicles are not shared") == 0);
    FarText("", t, sizeof(t));
    CHECK(std::strcmp(t, "The host is far away: enemies and vehicles are not shared") == 0);
    BackText("Taylor", t, sizeof(t));
    CHECK(std::strcmp(t, "Taylor is back in range: enemies and vehicles are shared again") == 0);
    OtherText(nullptr, 200, t, sizeof(t));
    CHECK(std::strcmp(t, "The host is in the Central region: enemies and vehicles are not shared") == 0);
    OtherText("A", 0, t, sizeof(t));
    CHECK(std::strcmp(t, "A is in another region: enemies and vehicles are not shared") == 0);
    // stable texts: no digits (no live distance, so the line never changes while the situation lasts)
    FarText("Taylor", t, sizeof(t));
    bool digit = false;
    for (const char* p = t; *p; ++p) digit = digit || (*p >= '0' && *p <= '9');
    CHECK(!digit);
    char small[8];
    FarText("Taylor", small, sizeof(small));
    CHECK(std::strlen(small) == 7);
    CHECK(std::strcmp(ZoneName(Zone::far_), "far") == 0);
    CHECK(std::strcmp(ActName(Act::back_line), "back line") == 0);
}

}  // namespace

int main() {
    TestGate();
    TestDistances();
    TestClassify();
    TestFarAndBack();
    TestHoldRestarts();
    TestRepostWindow();
    TestBackWindow();
    TestOtherRegion();
    TestStartFarAndSessionEnd();
    TestCoopLoadKeepsState();
    TestTexts();
    std::printf("far_rules_tests: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
