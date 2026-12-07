// Structure leftovers, the pure part (native/mod/world_rules.hpp, round 44 M10 G77 + G79): the pods part, the build tools,
// the refund's consumed tool, the pick-up's gained piece, the both-at-once arbitration, her own pods. No game.
#include <cstdio>
#include <string>

#include "world_rules.hpp"

using namespace st::wrules;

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

Piece P(int idx, std::uint32_t code) {
    Piece p;
    p.idx = idx, p.code = code;
    return p;
}

void TestPods() {
    CHECK(Pod(37) && Pod(38) && Pod(39));
    CHECK(!Pod(12) && !Pod(24) && !Pod(-1) && !Pod(99));
    CHECK(!IsSynced(37));                  // off unless the part is shared
    CHECK(!IsSynced(37, true, true));      // ladders / ziplines do not turn it on
    CHECK(IsSynced(37, false, false, true));
    CHECK(!IsSynced(38, false, false, true));  // Stage pod: never created by the mod
    CHECK(!IsSynced(39, false, false, true));  // Net pod: each world keeps its own
    CHECK(!Contributable(37) && !Contributable(37, true));
    CHECK(!DurShared(37, true, true));
    CHECK(IsSynced(12) && IsSynced(44) && IsSynced(41) && IsSynced(31) && IsSynced(34) && IsSynced(3));  // the G78 types
    // her pods are never created in the host's world
    GuestBuildIn in;
    in.record_valid = true, in.host_ready = true, in.type = 37, in.dev = true, in.host_allows_dev = true;
    CHECK(ValidateGuestBuild(in) == GuestBuild::type);
}

void TestTools() {
    CHECK(ToolOf(kToolPcc1) == Tool::pcc && ToolOf(kToolPcc2) == Tool::pcc);
    CHECK(ToolOf(kToolLadder) == Tool::ladder && ToolOf(kToolLadderChiral) == Tool::ladder);
    CHECK(ToolOf(kToolAnchor1) == Tool::anchor && ToolOf(kToolAnchor2) == Tool::anchor && ToolOf(kToolAnchorChiral) == Tool::anchor);
    CHECK(ToolOf(12345u) == Tool::none && !BuildTool(0) && BuildTool(kToolPcc1));
    CHECK(ToolFor(12) == Tool::pcc && ToolFor(21) == Tool::pcc && ToolFor(3) == Tool::pcc);
    CHECK(ToolFor(24) == Tool::ladder && ToolFor(27) == Tool::anchor);
    CHECK(ToolFor(37) == Tool::none && ToolFor(-1) == Tool::none);
    CHECK(ToolFits(12, kToolPcc2) && !ToolFits(12, kToolLadder) && ToolFits(24, kToolLadderChiral) && !ToolFits(27, kToolLadder));
    CHECK(!ToolFits(37, kToolPcc1));
}

void TestFindGone() {
    const Piece before[] = {P(0, kToolPcc1), P(1, kToolPcc1), P(2, kToolLadder), P(3, 777u)};
    const Piece now_pcc[] = {P(0, kToolPcc1), P(2, kToolLadder), P(3, 777u)};
    CHECK(FindGone(12, before, 4, now_pcc, 3) == kToolPcc1);
    CHECK(FindGone(24, before, 4, now_pcc, 3) == 0);  // a ladder build: the PCC that went is not its tool
    const Piece now_lad[] = {P(0, kToolPcc1), P(1, kToolPcc1), P(3, 777u)};
    CHECK(FindGone(24, before, 4, now_lad, 3) == kToolLadder);
    CHECK(FindGone(12, before, 4, before, 4) == 0);   // nothing consumed
    CHECK(FindGone(12, nullptr, 0, now_pcc, 3) == 0); // nothing tracked before
    // two different PCC codes both went: ambiguous, no refund
    const Piece b2[] = {P(0, kToolPcc1), P(1, kToolPcc2)};
    CHECK(FindGone(12, b2, 2, nullptr, 0) == 0);
    // one of two Lv2 went, Lv1 kept
    const Piece b3[] = {P(0, kToolPcc1), P(1, kToolPcc2), P(2, kToolPcc2)};
    const Piece n3[] = {P(0, kToolPcc1), P(1, kToolPcc2)};
    CHECK(FindGone(41, b3, 3, n3, 2) == kToolPcc2);
}

void TestFindNew() {
    const Piece before[] = {P(0, kToolLadder), P(1, kToolPcc1)};
    const Piece now[] = {P(0, kToolLadder), P(1, kToolPcc1), P(4, kToolLadder)};
    const Piece got = FindNew(24, before, 2, now, 3);
    CHECK(got.idx == 4 && got.code == kToolLadder);
    CHECK(FindNew(27, before, 2, now, 3).idx == -1);  // an anchor pick-up: no anchor gained
    CHECK(FindNew(24, before, 2, before, 2).idx == -1);
    const Piece now_a[] = {P(0, kToolLadder), P(1, kToolPcc1), P(2, kToolAnchorChiral)};
    CHECK(FindNew(28, before, 2, now_a, 3).code == kToolAnchorChiral);
    CHECK(FindNew(24, nullptr, 0, now, 3).idx == 4);  // two ladders new: the newest slot
}

void TestRefund() {
    CHECK(RefundFor(true, false, kToolPcc1, false));
    CHECK(!RefundFor(false, false, kToolPcc1, false));  // world_refund=0
    CHECK(!RefundFor(true, true, kToolPcc1, false));    // dev build: nothing consumed
    CHECK(!RefundFor(true, false, 0, false));           // consumed tool unknown
    CHECK(!RefundFor(true, false, 777u, false));        // not a build tool
    CHECK(!RefundFor(true, false, kToolLadder, true));  // once per request id
    // once per request id through the ReqLog
    ReqLog log;
    CHECK(!log.Seen(0xABCDu, 7));
    log.Add(0xABCDu, 7);
    CHECK(log.Seen(0xABCDu, 7) && !log.Seen(0xABCDu, 8));
}

void TestArbitration() {
    CHECK(BothPickedUp(true, true, true));
    CHECK(!BothPickedUp(false, true, true));  // the host removed it otherwise (dismantle, decay)
    CHECK(!BothPickedUp(true, false, true));  // she never asked: her copy just goes
    CHECK(!BothPickedUp(true, true, false));
}

void TestHerPods() {
    PodIn in;
    in.type = 37, in.snap_ok = true;
    CHECK(GuestPodIsHers(in));  // first seen after the first snapshot, absent at load, unknown to the host
    in.bound = true;
    CHECK(!GuestPodIsHers(in) && GuestPodWho(in) == PodWho::his);
    in.bound = false, in.mirror_pending = true;
    CHECK(GuestPodWho(in) == PodWho::his);
    in.mirror_pending = false, in.snap_ok = false;
    CHECK(GuestPodWho(in) == PodWho::unknown);  // no snapshot yet: no decision
    in.snap_ok = true, in.type = 39;
    CHECK(GuestPodWho(in) == PodWho::unknown);  // an online pod: not a launch of hers
    in.type = 12;
    CHECK(GuestPodWho(in) == PodWho::unknown);
    in.type = 38, in.launched = true;
    CHECK(GuestPodWho(in) == PodWho::unknown);  // a Stage pod: never hers either
    CHECK(!PartnerPrinter(0) && PartnerPrinter(1));
}

// Round 45 (review fix): hers only with positive evidence of her launch.
void TestHerPodsEvidence() {
    PodIn base;
    base.type = 37, base.snap_ok = true;
    // the finding: the host's pod in an EQUAL bucket of her copied world, never bound by the digest: present at world load
    PodIn in = base;
    in.at_load = true;
    CHECK(GuestPodWho(in) == PodWho::his && !GuestPodIsHers(in));
    // ... and its hid in the host's last digest / SUM bucket: his
    in = base;
    in.host_listed = true;
    CHECK(GuestPodWho(in) == PodWho::his);
    // a pod judged his earlier in this world, unbound later (a REM in flight, a link drop): stays his
    in = base;
    in.his_before = true;
    CHECK(GuestPodWho(in) == PodWho::his);
    // her enqueue saw it: hers, even before a snapshot, even at a host id bound under a mapped id
    in = base;
    in.launched = true, in.snap_ok = false;
    CHECK(GuestPodWho(in) == PodWho::hers);
    in.snap_ok = true, in.bound = true, in.at_load = true, in.host_listed = true;
    CHECK(GuestPodWho(in) == PodWho::hers);
    // not launched and present at load: never hers, whatever else
    in = base;
    in.at_load = true, in.bound = false, in.mirror_pending = false;
    CHECK(!GuestPodIsHers(in));
    // first seen after the snapshot but a mirror of the host's waiting to bind: his
    in = base;
    in.mirror_pending = true;
    CHECK(GuestPodWho(in) == PodWho::his);
    CHECK(std::string(PodWhoName(PodWho::hers)) == "hers" && std::string(PodWhoName(PodWho::his)) == "the host's" &&
          std::string(PodWhoName(PodWho::unknown)) == "unknown");
}
}  // namespace

int main() {
    TestPods();
    TestTools();
    TestFindGone();
    TestFindNew();
    TestRefund();
    TestArbitration();
    TestHerPods();
    TestHerPodsEvidence();
    std::printf("world_leftover: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
