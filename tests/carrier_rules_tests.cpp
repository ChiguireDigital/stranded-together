// Floating carriers, the pure part (native/mod/carrier_rules.hpp; round 44 M10 G76). No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

#include "carrier_rules.hpp"

using namespace st::carrules;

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
    CHECK(GateOf(1, true, false) == Gate::off_switch);
    CHECK(GateOf(2, false, true) == Gate::off_host_save);
    CHECK(GateOf(1, true, true) == Gate::on && GateOf(2, true, true) == Gate::on);
    CHECK(std::strstr(GateText(Gate::off_switch), "carrier_sync=0") != nullptr);
    for (int g = 0; g <= 3; ++g) CHECK(std::strcmp(GateText(static_cast<Gate>(g)), "?") != 0);
}

void TestIds() {
    CHECK(IsCartId(0x012000) && IsCartId(0x012011) && IsCartId(0x013FFF));
    CHECK(!IsCartId(0x010000) && !IsCartId(0x014000) && !IsCartId(kNoId) && !IsCartId(0x020123));
    // the root walk: cart 0x012001 behind cart 0x012000, which Sam (0x000005) pulls
    std::map<std::uint32_t, std::uint32_t> pullers = {{0x012000, 0x000005}, {0x012001, 0x012000}};
    auto next = [&](std::uint32_t id) {
        const auto it = pullers.find(id);
        return it == pullers.end() ? kNoId : it->second;
    };
    CHECK(RootOf(0x012000, next) == 0x000005);  // the second cart's puller is the first cart
    CHECK(RootOf(0x000005, next) == 0x000005);  // pulled directly
    CHECK(RootOf(kNoId, next) == kNoId);
    // a chain whose front cart has no puller: nobody pulls it
    std::map<std::uint32_t, std::uint32_t> loose = {{0x012003, kNoId}};
    auto next2 = [&](std::uint32_t id) {
        const auto it = loose.find(id);
        return it == loose.end() ? kNoId : it->second;
    };
    CHECK(RootOf(0x012003, next2) == kNoId);
    // a loop (corrupt chain) ends without a root
    auto loop = [](std::uint32_t id) { return id == 0x012000 ? 0x012001u : 0x012000u; };
    CHECK(RootOf(0x012000, loop) == kNoId);
}

void TestHold() {
    HoldIn in;
    CHECK(Classify(in).hold == Hold::none && !Classify(in).ours);
    in.sam_id = 0x5, in.root = 0x5;
    CHECK(Classify(in).hold == Hold::sam && Classify(in).ours);
    in.root = 0x20040, in.vehicle_host_id = 0x20040, in.vehicle_ours = false;
    HoldOut o = Classify(in);
    CHECK(o.hold == Hold::vehicle && !o.ours && o.tow_host_id == 0x20040);
    in.vehicle_ours = true;
    CHECK(Classify(in).ours);
    in.sam_rides = true;
    CHECK(Classify(in).hold == Hold::ride && Classify(in).ours);
    HoldIn other;
    other.root = 0x777, other.sam_id = 0x5;
    CHECK(Classify(other).hold == Hold::other && !Classify(other).ours);
    HoldIn dev;
    dev.dev_tow = true;
    CHECK(Classify(dev).hold == Hold::dev && Classify(dev).ours);
    for (int h = 0; h <= 5; ++h) CHECK(std::strcmp(HoldText(static_cast<Hold>(h)), "?") != 0);
}

void TestMatch() {
    const double home[3] = {1226.28, 1318.63, 183.88}, far[3] = {1300, 1318, 184}, zero[3] = {0, 0, 0};
    const double near[3] = {1226.9, 1318.0, 184.0};
    CHECK(Match(0x012003, home, far, 0x012003, home) == MatchHow::home);
    CHECK(Match(0x012003, home, far, 0x012003, near) == MatchHow::home);   // within 2 m
    CHECK(Match(0x012003, home, far, 0x012004, home) == MatchHow::none);   // another id (three carts share one spot)
    CHECK(Match(0x012003, far, home, 0x012003, home) == MatchHow::place);  // our home differs, our copy sits at its home
    CHECK(Match(0x012003, far, far, 0x012003, home) == MatchHow::none);
    CHECK(Match(0x012003, home, home, 0x012003, zero) == MatchHow::none);  // an origin home (G28's stray cart at 0,0,0)
    CHECK(Match(0x010003, home, home, 0x010003, home) == MatchHow::none);  // not a cart id
    CHECK(std::strcmp(MatchText(MatchHow::home), "id + home") == 0);
}

void TestOwnership() {
    Own s;
    OwnStep st = HostOnClaim(s, true, true, false);
    CHECK(st.grant && st.next.owner == kOwnerGuest && st.next.epoch == 1);
    st = HostOnClaim(s, true, true, true);  // his Sam holds it: the host wins
    CHECK(!st.grant && st.deny == Deny::host_holds && st.next.owner == kOwnerHost);
    st = HostOnClaim(s, false, true, false);
    CHECK(!st.grant && st.deny == Deny::unknown);
    st = HostOnClaim(s, true, false, false);
    CHECK(!st.grant && st.deny == Deny::world);
    Own g;
    g.owner = kOwnerGuest, g.epoch = 3;
    st = HostOnClaim(g, true, true, true);  // a repeat after the grant: the same grant again
    CHECK(st.grant && st.next.epoch == 3);
    CHECK(HostOnRelease(g) && g.owner == kOwnerHost && g.epoch == 4);
    CHECK(!HostOnRelease(g) && g.epoch == 4);
    Own v;
    CHECK(GuestOnAnnounce(v, kOwnerGuest, 1) && v.owner == kOwnerGuest && v.epoch == 1);
    CHECK(!GuestOnAnnounce(v, kOwnerHost, 0) && v.owner == kOwnerGuest);  // older
    CHECK(GuestOnAnnounce(v, kOwnerHost, 2) && v.owner == kOwnerHost);
    CHECK(!GuestOnAnnounce(v, 7, 5));
    for (int d = 0; d <= 4; ++d) CHECK(std::strcmp(DenyText(static_cast<Deny>(d)), "?") != 0);
}

// Round 45 (review fix): the host takes a carrier back on a link drop / forgets it on his world reload; her stale view recovers.
void TestStaleOwnership() {
    // a link drop: hers at epoch 3 in both views; he takes it back (epoch 4) while she cannot hear it
    Own host, guest;
    host.owner = guest.owner = kOwnerGuest, host.epoch = guest.epoch = 3;
    CHECK(HostOnRelease(host) && host.owner == kOwnerHost && host.epoch == 4);
    // her frames at epoch 3: he answers BACK (his epoch), she takes it
    CHECK(HostOnGuestFrame(host, 3) == Answer::back_again);
    CHECK(GuestOnHost(guest, Kind::back, host.epoch) && guest.owner == kOwnerHost && guest.epoch == 4);
    // she holds it still: CLAIM, GRANT at 5
    OwnStep st = HostOnClaim(host, true, true, false);
    CHECK(st.grant && st.next.epoch == 5);
    host = st.next;
    CHECK(GuestOnHost(guest, Kind::grant, 5) && guest.owner == kOwnerGuest && guest.epoch == 5);
    CHECK(HostOnGuestFrame(host, 5) == Answer::take);
    CHECK(HostOnGuestFrame(host, 4) == Answer::drop);  // a frame from before the newer grant
    // her RELEASE of a carrier he owns already: BACK again (his epoch), no new epoch
    Own h2;
    h2.owner = kOwnerHost, h2.epoch = 7;
    CHECK(HostOnReleaseMsg(h2) == Answer::back_again && h2.epoch == 7 && h2.owner == kOwnerHost);
    // her RELEASE of one she owns (any epoch: she let go of it): his at a new epoch
    Own h3;
    h3.owner = kOwnerGuest, h3.epoch = 2;
    CHECK(HostOnReleaseMsg(h3) == Answer::back_new && h3.owner == kOwnerHost && h3.epoch == 3);
    // his world reload: his records start over (host, epoch 0); hers at epoch 5
    Own reload;
    CHECK(HostOnGuestFrame(reload, 5) == Answer::back_again);
    Own g2;
    g2.owner = kOwnerGuest, g2.epoch = 5;
    CHECK(GuestOnHost(g2, Kind::back, 0) && g2.owner == kOwnerHost && g2.epoch == 0);  // a lower epoch: taken (the old rule refused it)
    Own g3;
    g3.owner = kOwnerGuest, g3.epoch = 5;
    CHECK(!GuestOnAnnounce(g3, kOwnerHost, 0));  // the old rule, for the record
    CHECK(GuestOnHost(g3, Kind::frame, 0) && g3.owner == kOwnerHost && g3.epoch == 0);  // his frame after his reload: taken
    // after his reload a grant may carry a lower epoch than her stale view: taken
    Own g4;
    g4.owner = kOwnerHost, g4.epoch = 9;
    CHECK(GuestOnHost(g4, Kind::grant, 1) && g4.owner == kOwnerGuest && g4.epoch == 1);
    // a host frame at her own epoch while she owns it: not taken (his BACK answer to her frames settles it)
    Own g5;
    g5.owner = kOwnerGuest, g5.epoch = 2;
    CHECK(!GuestOnHost(g5, Kind::frame, 2) && g5.owner == kOwnerGuest);
    CHECK(GuestOnHost(g5, Kind::frame, 3) && g5.owner == kOwnerHost && g5.epoch == 3);
    // a host frame while he owns it in her view: taken at his epoch
    CHECK(GuestOnHost(g5, Kind::frame, 3) && g5.owner == kOwnerHost);
    CHECK(!GuestOnHost(g5, Kind::claim, 4) && !GuestOnHost(g5, Kind::deny, 4) && g5.epoch == 3);
    // her RELEASE retries are capped (an older host ignores them): she takes it as his at the next epoch
    Own g6;
    g6.owner = kOwnerGuest, g6.epoch = 3;
    CHECK(!GuestReleaseGiveUp(g6, kMaxReleases - 1) && g6.owner == kOwnerGuest);
    CHECK(GuestReleaseGiveUp(g6, kMaxReleases) && g6.owner == kOwnerHost && g6.epoch == 4);  // as an older host's take-back did
    CHECK(!GuestReleaseGiveUp(g6, kMaxReleases + 3));  // his already
    for (int a = 0; a <= 3; ++a) CHECK(std::strcmp(AnswerText(static_cast<Answer>(a)), "?") != 0);
}

void TestWire() {
    Msg m;
    m.kind = Kind::frame, m.from = 1, m.world = 7, m.sender_ms = 123456, m.seq = 9, m.n = 2;
    for (unsigned i = 0; i < 2; ++i) {
        Entry& e = m.e[i];
        e.id = 0x012000 + i, e.hold = Hold::sam, e.flags = kFlagMoving, e.tow_host_id = 0x20040, e.epoch = 3;
        e.home[0] = 1226.28f, e.home[1] = 1318.63f, e.home[2] = 183.88f;
        e.pos[0] = 1250.125 + i, e.pos[1] = 1320.5, e.pos[2] = 184.25;
        e.rot[0] = e.rot[4] = e.rot[8] = 1;
        e.vel[0] = 2.5f;
    }
    std::uint8_t buf[kMaxSize];
    const std::size_t n = Encode(m, buf, sizeof(buf));
    CHECK(n == kSvmHeaderSize + kHead + 2 * kEntrySize);
    CHECK(std::memcmp(buf, "SVM1", 4) == 0 && buf[4] == kSvmType && buf[5] == 1 && buf[6] == 0 && buf[7] == 0);
    Msg d;
    CHECK(Decode(buf, n, d));
    CHECK(d.kind == Kind::frame && d.from == 1 && d.world == 7 && d.sender_ms == 123456 && d.seq == 9 && d.n == 2);
    CHECK(d.e[1].id == 0x012001 && d.e[1].hold == Hold::sam && d.e[1].flags == kFlagMoving && d.e[1].tow_host_id == 0x20040 && d.e[1].epoch == 3);
    CHECK(d.e[1].pos[0] == 1251.125 && d.e[1].home[1] == 1318.63f && d.e[1].vel[0] == 2.5f && d.e[1].rot[8] == 1);
    CHECK(!Decode(buf, n - 1, d));
    buf[kSvmHeaderSize] = 'X';
    CHECK(!Decode(buf, n, d));
    // a claim carries exactly one entry
    Msg c;
    c.kind = Kind::claim, c.n = 2;
    c.e[0].id = c.e[1].id = 0x012000;
    CHECK(Encode(c, buf, sizeof(buf)) == 0);
    c.n = 1;
    CHECK(Encode(c, buf, sizeof(buf)) == kSvmHeaderSize + kHead + kEntrySize);
    CHECK(Decode(buf, kSvmHeaderSize + kHead + kEntrySize, d) && d.kind == Kind::claim);
    // a non-cart id / a NaN are refused
    Msg bad = m;
    bad.e[0].id = 0x020000;
    CHECK(Encode(bad, buf, sizeof(buf)) == 0);
    bad = m;
    bad.e[0].pos[2] = std::nan("");
    CHECK(Encode(bad, buf, sizeof(buf)) == 0);
    static_assert(kMaxSize <= 1024, "the link's cap");
    for (int k = 1; k <= 6; ++k) CHECK(std::strcmp(KindText(static_cast<Kind>(k)), "?") != 0);
}

void TestRateMirror() {
    CHECK(SendDue(true, 70, 0) && !SendDue(true, 30, 0));
    CHECK(SendDue(false, 1000, 0) && !SendDue(false, 500, 0) && !SendDue(false, 5000, kRestFrames));
    const double a[3] = {0, 0, 0}, b[3] = {3, 0, 0};
    float v[3];
    Velocity(a, 0, b, 1000, v);
    CHECK(std::fabs(v[0] - 3.0f) < 1e-5f && v[1] == 0);
    Velocity(a, 0, b, 3000, v);  // a gap over 2 s
    CHECK(v[0] == 0);
    const double jump[3] = {100, 0, 0};
    Velocity(a, 0, jump, 1000, v);  // 100 m/s: a teleport
    CHECK(v[0] == 0);
    Entry e;
    e.pos[0] = 10, e.vel[0] = 2, e.flags = kFlagMoving;
    double p[3];
    Extrapolate(e, 100, p);
    CHECK(std::fabs(p[0] - 10.2) < 1e-9);
    Extrapolate(e, 5000, p);  // capped at 300 ms
    CHECK(std::fabs(p[0] - 10.6) < 1e-9);
    e.flags = 0;
    Extrapolate(e, 100, p);  // at rest: none
    CHECK(p[0] == 10);
    ErrStats s;
    for (int i = 1; i <= 100; ++i) s.Add(i / 100.0);
    s.Add(std::nan(""));
    CHECK(s.n == 100 && std::fabs(Percentile(s.v, 0.5) - 0.5) < 1e-6 && std::fabs(Percentile(s.v, 0.95) - 0.95) < 1e-6 && std::fabs(s.max - 1.0f) < 1e-6);
    s.Clear();
    CHECK(s.n == 0 && Percentile(s.v, 0.5) == 0);
    const double sam[3] = {100, 200, 50};
    double t[3];
    TowPlace(sam, 0, 2, t);  // facing +y: 2.5 m behind
    CHECK(std::fabs(t[0] - 100) < 1e-9 && std::fabs(t[1] - 197.5) < 1e-9 && std::fabs(t[2] - 50.5) < 1e-9);
    TowPlace(sam, 0, 0, t);  // no facing: +x assumed
    CHECK(std::fabs(t[0] - 97.5) < 1e-9);
}
}  // namespace

int main() {
    TestGate();
    TestIds();
    TestHold();
    TestMatch();
    TestOwnership();
    TestStaleOwnership();
    TestWire();
    TestRateMirror();
    std::printf("carrier_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
