// Buddy bots and delivery bots, the pure part (native/mod/bot_rules.hpp; round 44 M10 G75). No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bot_rules.hpp"

using namespace st::botrules;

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

void TestGate() {
    CHECK(GateOf(0, true, true) == Gate::off_solo);
    CHECK(GateOf(3, true, true) == Gate::off_solo);
    CHECK(GateOf(1, true, false) == Gate::off_switch);
    CHECK(GateOf(2, true, false) == Gate::off_switch);
    CHECK(GateOf(2, false, true) == Gate::off_host_save);  // her own world: her bots are hers
    CHECK(GateOf(1, true, true) == Gate::on);
    CHECK(GateOf(2, true, true) == Gate::on);
    for (int g = 0; g <= static_cast<int>(Gate::off_host_save); ++g) CHECK(std::strcmp(GateText(static_cast<Gate>(g)), "?") != 0);
    CHECK(std::strstr(GateText(Gate::off_switch), "bot_sync=0") != nullptr);
    CHECK(std::strcmp(AiText(kFollow), "Follow") == 0 && std::strcmp(AiText(kDelivery), "Delivery") == 0 && std::strcmp(AiText(9), "?") == 0);
    CHECK(std::strcmp(DockText(kHangar), "Hangar") == 0 && std::strcmp(DockText(kDockInvalid), "Invalid") == 0);
    CHECK(std::strcmp(RidingText(kAwaitingCommand), "AwaitingCommand") == 0);
}

Bot OutBot(std::uint32_t id, double x) {
    Bot b;
    b.id = id, b.in_use = true, b.state = kStateRealized, b.dock = kUndocked, b.ai = kFollow;
    b.pos[0] = x, b.pos[1] = 2000, b.pos[2] = 200;
    b.rot[0] = b.rot[4] = b.rot[8] = 1;
    return b;
}

void TestOutOwner() {
    Bot b = OutBot(1, 0);
    CHECK(Out(b));
    CHECK(OwnerOf(b) == Owner::sender);
    b.ai = kDelivery;
    CHECK(OwnerOf(b) == Owner::none);  // a delivery run follows no one
    b.ai = kFollow, b.dock = kHangar;
    CHECK(!Out(b) && OwnerOf(b) == Owner::none);
    b.dock = kLaunchBay;
    CHECK(Out(b));
    b.in_use = false;
    CHECK(!Out(b));
}

void TestBits() {
    CHECK(WantBits(true) == kBitAsleep);
    CHECK(WantBits(false) == (kBitHidden | kBitAsleep));
    // nothing set yet: both set
    BitsStep s = StepBits(0, 0, WantBits(false));
    CHECK(s.set == 3 && s.clear == 0);
    // the game had it asleep already: only hidden set (and the sleep is not ours)
    s = StepBits(kBitAsleep, 0, WantBits(false));
    CHECK(s.set == kBitHidden && s.clear == 0);
    // held -> mirror: our hidden bit cleared, asleep kept
    s = StepBits(3, 3, WantBits(true));
    CHECK(s.set == 0 && s.clear == kBitHidden);
    // the game's own hidden bit is never cleared
    s = StepBits(3, kBitAsleep, WantBits(true));
    CHECK(s.clear == 0);
    // release: only our bits that are still set
    CHECK(ReleaseBits(3, 3) == 3);
    CHECK(ReleaseBits(1, 3) == 1);
    CHECK(ReleaseBits(3, 0) == 0);
    CHECK(ReleaseBits(0xFF, 0xFF) == 3);  // other flags are not ours to touch
    // unlinked: want 0 clears only ours
    s = StepBits(3, 2, 0);
    CHECK(s.clear == 2 && s.set == 0);
}

void TestDispatch() {
    CHECK(!IsDispatch(false, false, true, 0, 10));             // first scans: her saved bots, not a dispatch
    CHECK(!IsDispatch(false, false, true, kSettleScans - 1, 10));
    CHECK(IsDispatch(false, false, true, kSettleScans, 10));   // appears out near her after the world settled
    CHECK(!IsDispatch(false, false, true, kSettleScans, kDispatchNearM + 1));  // streamed in far away
    CHECK(!IsDispatch(false, false, true, kSettleScans, -1));  // no Sam
    CHECK(IsDispatch(true, false, true, 0, -1));               // left her hangar
    CHECK(!IsDispatch(true, true, true, 99, 1));                // was out already
    CHECK(!IsDispatch(true, false, false, 99, 1));              // still in the hangar
    Bot b = OutBot(1, 0);
    CHECK(WrongSam(b));  // awake follow bot: follows her Sam
    b.a88 = kBitAsleep;
    CHECK(!WrongSam(b));
    b.a88 = 0, b.ai = kDelivery;
    CHECK(!WrongSam(b));
    b.ai = kFollow, b.dock = kHangar;
    CHECK(!WrongSam(b));
}

void TestWire() {
    Frame f;
    f.seq = 77, f.sender_ms = 123456, f.n = 2;
    Bot b = OutBot(0x42000, 2587.33);
    b.has_guid = true;
    for (int i = 0; i < 16; ++i) b.guid[i] = static_cast<std::uint8_t>(0xA0 + i);
    b.player_riding = 1;
    const float vel[3] = {1.5f, 0, -0.25f};
    f.e[0] = EntryOf(b, vel);
    CHECK(f.e[0].flags == (kFlagRiding | kFlagOwnerSender | kFlagRealized | kFlagGuid));
    Bot c = OutBot(0x42001, 100);
    c.ai = kDelivery, c.state = 0;
    const float z[3] = {};
    f.e[1] = EntryOf(c, z);
    CHECK(f.e[1].flags == 0);
    std::uint8_t buf[kMaxSize];
    const std::size_t n = Encode(f, buf, sizeof(buf));
    CHECK(n == SizeOf(2) && n == kHeadSize + 2 * kEntrySize);
    CHECK(Encode(f, buf, n - 1) == 0);
    Frame r;
    CHECK(Decode(buf, n, r));
    CHECK(r.seq == 77 && r.sender_ms == 123456 && r.n == 2);
    CHECK(r.e[0].id == 0x42000 && GuidEq(r.e[0].guid, b.guid) && r.e[0].pos[0] == 2587.33 && r.e[0].vel[0] == 1.5f && r.e[0].vel[2] == -0.25f);
    CHECK(r.e[0].rot[4] == 1.0f && r.e[1].ai == kDelivery && r.e[1].dock == kUndocked);
    CHECK(!Decode(buf, n - 1, r));
    CHECK(!Decode(buf, n + 1, r));
    std::uint8_t bad[kMaxSize];
    std::memcpy(bad, buf, n);
    bad[0] = 'X';
    CHECK(!Decode(bad, n, r));
    std::memcpy(bad, buf, n);
    bad[4] = 2;  // a newer version
    CHECK(!Decode(bad, n, r));
    std::memcpy(bad, buf, n);
    bad[12] = 1;  // the reserved word
    CHECK(!Decode(bad, n, r));
    std::memcpy(bad, buf, n);
    bad[kHeadSize + 20] = 3;  // an AI mode out of range
    CHECK(!Decode(bad, n, r));
    std::memcpy(bad, buf, n);
    bad[kHeadSize + 23] = 0x10;  // an unknown flag
    CHECK(!Decode(bad, n, r));
    std::memcpy(bad, buf, n);
    const double nan = std::nan("");
    std::memcpy(bad + kHeadSize + 24, &nan, 8);  // a NaN place
    CHECK(!Decode(bad, n, r));
    std::memcpy(bad, buf, n);
    bad[5] = kMaxBots + 1;
    CHECK(!Decode(bad, SizeOf(kMaxBots + 1), r));
    // empty frame
    Frame e;
    e.seq = 1;
    CHECK(Encode(e, buf, sizeof(buf)) == kHeadSize && Decode(buf, kHeadSize, r) && r.n == 0);
    // out of range on encode
    f.e[1].dock = 9;
    CHECK(Encode(f, buf, sizeof(buf)) == 0);
    f.e[1].dock = kUndocked, f.e[1].vel[0] = INFINITY;
    CHECK(Encode(f, buf, sizeof(buf)) == 0);
    static_assert(kMaxSize <= 800, "link::kBotMax");
}

void TestVelocity() {
    const double a[3] = {0, 0, 0}, b[3] = {2, 0, -1};
    float v[3];
    Velocity(a, 1000, b, 1200, v);
    CHECK(std::fabs(v[0] - 10.0f) < 1e-4f && std::fabs(v[2] + 5.0f) < 1e-4f);
    Velocity(a, 1000, b, 1010, v);  // too short a gap
    CHECK(v[0] == 0 && v[2] == 0);
    Velocity(a, 1000, b, 4000, v);  // too long
    CHECK(v[0] == 0);
    const double far[3] = {100, 0, 0};
    Velocity(a, 1000, far, 1200, v);  // 500 m/s: a teleport
    CHECK(v[0] == 0);
}

void TestMatch() {
    Frame f;
    f.n = 3;
    for (int i = 0; i < 3; ++i) {
        f.e[i].id = 100 + static_cast<std::uint32_t>(i);
        f.e[i].pos[0] = 1000.0 * i, f.e[i].pos[1] = 0, f.e[i].pos[2] = 0;
    }
    f.e[0].flags = kFlagGuid;
    std::memset(f.e[0].guid, 0x11, 16);
    std::vector<Copy> c(4);
    // copy 0: GUID of host 0, far away
    c[0].id = 7, c[0].has_guid = true, std::memset(c[0].guid, 0x11, 16), c[0].pos[0] = 5000;
    // copy 1: near host 1 (no GUID)
    c[1].id = 8, c[1].pos[0] = 1010;
    // copy 2: near host 2 but its GUID is host 0's? no: another GUID nobody claims
    c[2].id = 9, c[2].has_guid = true, std::memset(c[2].guid, 0x22, 16), c[2].pos[0] = 2005;
    // copy 3: near host 0 but host 0 is matched by GUID already
    c[3].id = 10, c[3].pos[0] = 3;
    std::vector<int> m = MatchAll(f, c, nullptr);
    CHECK(m.size() == 3 && m[0] == 0 && m[1] == 1 && m[2] == 2);
    // sticky beats the nearest
    std::uint32_t sticky[kMaxBots] = {0, 10, 0};  // host 1 mirrored her id 10 before
    m = MatchAll(f, c, sticky);
    CHECK(m[1] == 3);
    // out of reach: no copy
    c[1].pos[0] = 1000 + kAdoptM + 1;
    m = MatchAll(f, c, nullptr);
    CHECK(m[1] == -1);
    c[3].pos[0] = 9000;
    m = MatchAll(f, c, nullptr);
    CHECK(m[1] == -1);
    // a copy whose GUID a host bot claims is never adopted by another (a duplicate of host 0's GUID next to host 2)
    std::vector<Copy> c2 = {c[0], c[0]};
    c2[1].id = 11, c2[1].pos[0] = 2001;
    m = MatchAll(f, c2, nullptr);
    CHECK(m[0] == 0 && m[2] == -1);
    c2[1].has_guid = false;  // no GUID: adopted by the nearest rule
    m = MatchAll(f, c2, nullptr);
    CHECK(m[0] == 0 && m[2] == 1);
    // an empty frame
    Frame e;
    CHECK(MatchAll(e, c, nullptr).empty());
}

void TestExtrapolateErr() {
    Entry e;
    e.pos[0] = 10, e.vel[0] = 2;
    double p[3];
    Extrapolate(e, 250, p);
    CHECK(std::fabs(p[0] - 10.5) < 1e-9);
    Extrapolate(e, 5000, p);  // capped
    CHECK(std::fabs(p[0] - (10 + 2 * kExtrapCapMs / 1000.0)) < 1e-9);
    Extrapolate(e, -100, p);  // never behind
    CHECK(p[0] == 10);
    ErrStats s;
    CHECK(Percentile(s.v, 0.5) == 0);
    for (int i = 1; i <= 100; ++i) s.Add(i * 0.1);
    s.Add(-1);
    s.Add(std::nan(""));
    CHECK(s.n == 100);
    CHECK(std::fabs(Percentile(s.v, 0.5) - 5.0) < 1e-4);
    CHECK(std::fabs(Percentile(s.v, 0.95) - 9.5) < 1e-4);
    CHECK(std::fabs(s.max - 10.0f) < 1e-4f);
    for (std::size_t i = 0; i < kErrCap + 10; ++i) s.Add(1.0);
    CHECK(s.v.size() == kErrCap);
    s.Clear();
    CHECK(s.n == 0 && s.v.empty() && s.max == 0);
}
}  // namespace

int main() {
    TestGate();
    TestOutOwner();
    TestBits();
    TestDispatch();
    TestWire();
    TestVelocity();
    TestMatch();
    TestExtrapolateErr();
    std::printf("bot_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
