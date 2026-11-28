// The scene presence, the pure part (native/mod/scene_rules.hpp, round 32 B): the kind from the game state, the SCN1 codecs
// (strict: exact sizes, version, pads), Linked, the guest hold (and its releases), the banner and GUID text; round 32 C: MaySkip,
// the cutscene_guest_skip value, the PAUSE / RESUME / SKIP decisions (the pause mirror), SkipLanded.
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "scene_rules.hpp"

using namespace st::scenerules;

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

namespace ro = st::roomoutfit;

void TestKind() {
    CHECK(KindOf(0) == kNone);
    CHECK(KindOf(ro::kGsCutscene) == kCutscene);
    CHECK(KindOf(ro::kGsCutscene | ro::kGsPrivateRoom) == kCutscene);                    // the bed close-ups
    CHECK(KindOf(ro::kGsCutscene | ro::kGsPrivateRoom | ro::kGsStayRoom) == kNone);      // the playable room
    CHECK(KindOf(ro::kGsInGameCut) == kInGameCut);
    CHECK(KindOf(ro::kGsInGameCut | ro::kGsCutscene) == kInGameCut);
    CHECK(KindOf(ro::kGsMovie | ro::kGsInGameCut) == kMovie);
    CHECK(KindOf(ro::kGsPrivateRoom | ro::kGsStayRoom | ro::kGsMovie) == kMovie);
    CHECK(KindOf(0x1) == kNone);
    CHECK(FlagsOf(ro::kGsPrivateRoom, true) == (kFlagBound | kFlagInRoom));
    CHECK(FlagsOf(0, false) == 0);
    CHECK(std::strcmp(KindName(kMovie), "movie") == 0 && std::strcmp(KindName(9), "?") == 0);
}

void TestHello() {
    std::uint8_t b[kScnMax];
    HelloMsg m;
    m.caps = kCapCut;
    m.role = 2;
    const std::size_t n = EncodeHello(7, m, b, sizeof(b));
    CHECK(n == kScnHelloSize);
    CHECK(std::memcmp(b, "SCN1", 4) == 0 && b[4] == 1 && b[5] == kScnHello && b[6] == 7 && b[7] == 0);
    HelloMsg r;
    CHECK(DecodeHello(b, n, r) && r.caps == kCapCut && r.role == 2);
    CHECK(!DecodeHello(b, n - 1, r));
    b[11] = 1;  // the pad
    CHECK(!DecodeHello(b, n, r));
    b[11] = 0;
    b[4] = 2;  // a version this build does not know
    CHECK(!DecodeHello(b, n, r));
    b[4] = 1;
    b[10] = 3;  // role
    CHECK(!DecodeHello(b, n, r));
    m.role = 0;
    CHECK(EncodeHello(1, m, b, sizeof(b)) == 0);
    m.role = 1;
    CHECK(EncodeHello(1, m, b, kScnHelloSize - 1) == 0);
    CHECK(!LooksLikeScn(reinterpret_cast<const std::uint8_t*>("BTS1xxxx"), 8));
}

void TestCut() {
    std::uint8_t b[kScnMax];
    CutMsg m;
    m.kind = kInGameCut;
    m.flags = kFlagBound;
    for (int i = 0; i < 16; ++i) m.guid[i] = static_cast<std::uint8_t>(0x10 + i);
    m.frame = 1234;
    m.stop = 0xFFFFFFFFu;
    m.cut_no = 5;
    m.kind_ms = 4100;
    m.guid_ms = 3900;
    const std::size_t n = EncodeCut(0x1234, m, b, sizeof(b));
    CHECK(n == kScnCutSize && n == 46);
    ScnHeader h;
    CHECK(DecodeScnHeader(b, n, h) && h.type == kScnCut && h.seq == 0x1234);
    CutMsg r;
    CHECK(DecodeCut(b, n, r));
    CHECK(r.kind == kInGameCut && r.flags == kFlagBound && GuidEq(r.guid, m.guid) && r.frame == 1234 && r.stop == 0xFFFFFFFFu &&
          r.cut_no == 5 && r.kind_ms == 4100 && r.guid_ms == 3900);
    CHECK(!CutChanged(m, r));
    r.frame = 99;
    CHECK(!CutChanged(m, r));  // frame alone: the 2 Hz repeat
    r.guid[3] ^= 1;
    CHECK(CutChanged(m, r));
    CHECK(!DecodeCut(b, n + 1, r));
    HelloMsg hm;
    CHECK(!DecodeHello(b, n, hm));  // a CUT is not a HELLO
    b[8] = 4;  // kind out of range
    CHECK(!DecodeCut(b, n, r));
    b[8] = kCutscene;
    b[9] = kFlagPaused | kFlagHeld;  // Stage C's flags
    CHECK(DecodeCut(b, n, r) && r.flags == (kFlagPaused | kFlagHeld));
    b[9] = 16;  // unknown flag
    CHECK(!DecodeCut(b, n, r));
    m.kind = 4;
    CHECK(EncodeCut(1, m, b, sizeof(b)) == 0);
}

void TestReserved() {
    std::uint8_t b[kScnMax];
    {
        PauseMsg m{77, 3, kPauseHeld};
        const std::size_t n = EncodePause(1, m, b, sizeof(b));
        PauseMsg r;
        CHECK(n == kScnPauseSize && DecodePause(b, n, r) && r.cut_no == 77 && r.kind == 3 && r.flags == kPauseHeld);
        CHECK(b[12] == 3 && b[13] == kPauseHeld);
        b[14] = 1;
        CHECK(!DecodePause(b, n, r));
        b[14] = 0;
        b[12] = 5;  // page kind out of range
        CHECK(!DecodePause(b, n, r));
        b[12] = 4;
        b[13] = 2;  // unknown flag
        CHECK(!DecodePause(b, n, r));
        m.kind = 5;
        CHECK(EncodePause(1, m, b, sizeof(b)) == 0);
        m.kind = 0;
        m.flags = 2;
        CHECK(EncodePause(1, m, b, sizeof(b)) == 0);
    }
    {
        ResumeMsg m{78, kPauseHeld};
        const std::size_t n = EncodeResume(2, m, b, sizeof(b));
        ResumeMsg r;
        CHECK(n == kScnResumeSize && n == 16 && DecodeResume(b, n, r) && r.cut_no == 78 && r.flags == kPauseHeld);
        PauseMsg p;
        CHECK(!DecodePause(b, n, p));  // a RESUME is not a PAUSE (the same size, another type)
        b[15] = 1;
        CHECK(!DecodeResume(b, n, r));
        b[15] = 0;
        b[12] = 2;
        CHECK(!DecodeResume(b, n, r));
        CHECK(!DecodeResume(b, 12, r));  // round 32 B's 12-byte RESUME
    }
    {
        SkipMsg m;
        m.cut_no = 79;
        m.guid[0] = 0xAB;
        m.guid[15] = 0xCD;
        const std::size_t n = EncodeSkip(3, m, b, sizeof(b));
        SkipMsg r;
        CHECK(n == kScnSkipSize && DecodeSkip(b, n, r) && r.cut_no == 79 && r.guid[0] == 0xAB && r.guid[15] == 0xCD);
        CHECK(!DecodeSkip(b, n - 2, r));
    }
    {  // Stage E: AREA (no longer reserved)
        AreaMsg m;
        m.area = 500;
        m.prev = 100;
        m.pending = kNoArea;
        m.phase = kSecIn;
        m.section = 500;
        m.section_no = 7;
        m.gs = kGsWW1 | kGsNight;
        const std::size_t n = EncodeArea(4, m, b, sizeof(b));
        AreaMsg r;
        CHECK(n == kScnAreaSize && n == 30 && DecodeArea(b, n, r) && r.area == 500 && r.prev == 100 && r.pending == kNoArea && r.phase == kSecIn &&
              r.section == 500 && r.section_no == 7 && r.gs == (kGsWW1 | kGsNight));
        CHECK(!AreaChanged(m, r));
        CHECK(!DecodeArea(b, n - 1, r));
        b[15] = 1;  // the pad
        CHECK(!DecodeArea(b, n, r));
        b[15] = 0;
        b[14] = 4;  // phase out of range
        CHECK(!DecodeArea(b, n, r));
        b[14] = kSecIn;
        CHECK(DecodeArea(b, n, r));
        AreaMsg bad = m;
        bad.section = 0;  // in a section without one
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.section = 100;  // not a linear area
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.phase = kSecOpen;  // open with a section
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.gs |= 1ull << 3;  // a bit outside kAreaGsMask
        CHECK(!AreaMsgOk(bad));
        AreaMsg moved = m;
        moved.section_no = 8;
        CHECK(AreaChanged(m, moved));
        moved = m;
        moved.prev = 200;  // prev alone is no change
        CHECK(!AreaChanged(m, moved));
    }
    {
        StoryTagMsg m;
        m.episode = 3;
        m.main_done = 41;
        m.sub_done = 300;
        m.highest_order = 1234;
        m.done_crc = 0xDEADBEEFu;
        const std::size_t n = EncodeStoryTag(5, m, b, sizeof(b));
        StoryTagMsg r;
        CHECK(n == kScnStoryTagSize && DecodeStoryTag(b, n, r) && r.episode == 3 && r.main_done == 41 && r.sub_done == 300 &&
              r.highest_order == 1234 && r.done_crc == 0xDEADBEEFu);
        b[9] = 1;
        CHECK(!DecodeStoryTag(b, n, r));
    }
    // an unknown type
    std::uint8_t u[12] = {'S', 'C', 'N', '1', 1, 9, 0, 0, 0, 0, 0, 0};
    ScnHeader h;
    CHECK(!DecodeScnHeader(u, sizeof(u), h));
    for (std::uint8_t t = 0; t <= kScnStoryTag; ++t) CHECK(ScnSizeOf(t) >= kScnHeader && ScnSizeOf(t) <= kScnMax);
}

void TestLinked() {
    std::uint8_t a[16] = {1, 2, 3}, b[16] = {1, 2, 3}, z[16] = {}, c[16] = {9};
    CHECK(Linked(a, 1000, b, 1000));
    CHECK(Linked(a, 1000, b, 6000));
    CHECK(!Linked(a, 1000, b, 6001));
    CHECK(Linked(a, 6000, b, 1000));
    CHECK(!Linked(z, 1000, z, 1000));
    CHECK(!Linked(a, 1000, c, 1000));
}

HoldIn GuestIn() {
    HoldIn h;
    h.sync_on = h.hold_on = h.local_guest = h.host_save = h.session = h.in_world = h.link_up = true;
    h.partner_kind = kCutscene;
    return h;
}

void TestHold() {
    HoldIn h = GuestIn();
    CHECK(HoldGuest(h).what == Hold::hold);
    h.host_save = false;
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "host_save=0") == 0);
    h = GuestIn();
    h.hold_on = false;
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "cutscene_hold=0") == 0);
    h = GuestIn();
    h.session = false;
    CHECK(HoldGuest(h).what == Hold::banner);
    h = GuestIn();
    h.in_world = false;  // the guest at the title screen or in a load: never held
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "not in the world") == 0);
    h = GuestIn();
    h.local_guest = false;  // the host is never held
    CHECK(HoldGuest(h).what == Hold::banner);
    h = GuestIn();
    h.linked = true;
    CHECK(HoldGuest(h).what == Hold::none && std::strcmp(HoldGuest(h).why, "linked") == 0);
    h = GuestIn();
    h.partner_ms = kHoldCapMs;
    CHECK(HoldGuest(h).what == Hold::banner);
    h.partner_ms = kHoldCapMs - 1;
    CHECK(HoldGuest(h).what == Hold::hold);
    h = GuestIn();
    h.link_up = false;
    CHECK(HoldGuest(h).what == Hold::none);
    h = GuestIn();
    h.sync_on = false;
    CHECK(HoldGuest(h).what == Hold::none);
    h = GuestIn();
    h.partner_kind = kNone;
    CHECK(HoldGuest(h).what == Hold::none);
}

void TestEpisode() {
    Episode e;
    StepIn in;
    in.h = GuestIn();
    in.now = 1000;
    in.partner_cut = true;
    in.kind = kCutscene;
    in.partner_since = 900;
    in.guid[0] = 7;
    StepOut o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held && e.since == 900 && o.decision.what == Hold::hold);
    in.now = 2000;
    o = StepEpisode(e, in);
    CHECK(!o.begin && !o.hold_on && !o.hold_off && e.held);
    // the cap: released, banner kept
    in.now = 900 + kHoldCapMs;
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !e.held && e.on && o.decision.what == Hold::banner);
    // over
    in.partner_cut = false;
    in.now += 500;
    o = StepEpisode(e, in);
    CHECK(o.end && !o.hold_off && !e.on && o.lasted_ms == kHoldCapMs + 500);
    // a hold ended by the host's end
    in.partner_cut = true;
    in.now = 10000;
    in.partner_since = 0;  // unknown: now
    o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.since == 10000);
    in.partner_cut = false;  // the link went down / the partner's cutscene is over / stale
    in.now = 12500;
    o = StepEpisode(e, in);
    CHECK(o.end && o.hold_off && o.lasted_ms == 2500);
    // linked after the start: released at once, logged once
    in.partner_cut = true;
    in.now = 20000;
    o = StepEpisode(e, in);
    CHECK(o.hold_on);
    in.now = 21000;
    in.linked = true;
    o = StepEpisode(e, in);
    CHECK(o.linked && o.hold_off && !e.held && o.decision.what == Hold::none);
    in.now = 21500;
    o = StepEpisode(e, in);
    CHECK(!o.linked && !o.hold_off);
    // host_save=0: banner only, never a hold
    e = Episode{};
    in.linked = false;
    in.h.host_save = false;
    o = StepEpisode(e, in);
    CHECK(o.begin && !o.hold_on && o.decision.what == Hold::banner);
    // a new GUID inside the same episode
    in.guid[0] = 8;
    o = StepEpisode(e, in);
    CHECK(o.guid_changed && !o.begin);
    // the guest leaves the world (the title, a load) mid-hold: released, banner kept; back in the world: held again
    e = Episode{};
    in.h = GuestIn();
    in.now = 30000;
    in.partner_since = 0;
    o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held);
    in.h.in_world = false;
    in.now = 31000;
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !o.end && !e.held && e.on && o.decision.what == Hold::banner);
    in.h.in_world = true;
    in.now = 32000;
    o = StepEpisode(e, in);
    CHECK(o.hold_on && !o.begin && e.held);
}

void TestSkip() {
    CHECK(GuestMaySkip(GuestSkip::never, false, true));  // the host always may
    CHECK(!GuestMaySkip(GuestSkip::never, true, false));
    CHECK(GuestMaySkip(GuestSkip::solo, true, false));
    CHECK(!GuestMaySkip(GuestSkip::solo, true, true));
    // MaySkip: the reasons, host_save=0 (cosmetic only: never refused), linked before never
    CHECK(MaySkip(GuestSkip::never, false, true, true).act && std::strcmp(MaySkip(GuestSkip::never, false, true, true).why, "host") == 0);
    CHECK(MaySkip(GuestSkip::never, true, false, true).act);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, false, true).why, "host_save=0") == 0);
    CHECK(!MaySkip(GuestSkip::solo, true, true, true).act);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, true, true).why, "linked to the host's cutscene") == 0);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, true, false).why, "cutscene_guest_skip=never") == 0);
    CHECK(MaySkip(GuestSkip::solo, true, true, false).act && std::strcmp(MaySkip(GuestSkip::solo, true, true, false).why, "solo cutscene") == 0);
    // the ini value
    CHECK(ParseGuestSkip("never") == 0 && ParseGuestSkip("0") == 0 && ParseGuestSkip("solo") == 1 && ParseGuestSkip("1") == 1);
    CHECK(ParseGuestSkip("always") == -1 && ParseGuestSkip("") == -1 && ParseGuestSkip(nullptr) == -1);
    CHECK(std::strcmp(GuestSkipName(0), "never") == 0 && std::strcmp(GuestSkipName(1), "solo") == 0 && std::strcmp(GuestSkipName(7), "?") == 0);
    // the host's SKIP on the guest: the same non-zero root GUID only
    std::uint8_t g[16] = {};
    SkipMsg m;
    m.cut_no = 4;
    CHECK(!RemoteSkipApplies(true, true, true, g, m).act && std::strcmp(RemoteSkipApplies(true, true, true, g, m).why, "no root GUID here") == 0);
    g[0] = 0x21;
    m.guid[0] = 0x21;
    CHECK(RemoteSkipApplies(true, true, true, g, m).act);
    CHECK(std::strcmp(RemoteSkipApplies(true, true, false, g, m).why, "no cutscene here") == 0);
    CHECK(std::strcmp(RemoteSkipApplies(true, false, true, g, m).why, "host_save=0") == 0);
    CHECK(std::strcmp(RemoteSkipApplies(false, true, true, g, m).why, "not a guest") == 0);
    m.guid[15] = 1;
    CHECK(std::strcmp(RemoteSkipApplies(true, true, true, g, m).why, "a different cutscene") == 0);
    // did the skip land: the cutscene over, a new cut number, or another GUID
    std::uint8_t g2[16] = {};
    g2[0] = 0x21;
    CHECK(!SkipLanded(3, g, kCutscene, 3, g2));
    CHECK(SkipLanded(3, g, kNone, 3, g2));
    CHECK(SkipLanded(3, g, kCutscene, 4, g2));
    g2[1] = 9;  // the next scene (e3f62619 after the bed scene) under the same cut number
    CHECK(SkipLanded(3, g, kCutscene, 3, g2));
}

void TestPauseMirror() {
    MirrorIn in;
    in.pause_sync = true;
    in.host_save = true;
    in.partner = true;
    in.local_cut = true;
    in.local_cut_no = 7;
    // the gate
    {
        MirrorIn x = in;
        x.pause_sync = false;
        CHECK(!LocalOpenSends(x, false).act && std::strcmp(LocalOpenSends(x, false).why, "cutscene_pause_sync=0") == 0);
        x = in;
        x.host_save = false;
        CHECK(std::strcmp(LocalOpenSends(x, false).why, "host_save=0") == 0);
        CHECK(!RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).act);
        CHECK(HeldPress(x, false) == Press::none);
        x = in;
        x.partner = false;
        CHECK(std::strcmp(LocalOpenSends(x, false).why, "no partner with the pause mirror") == 0);
    }
    // the host in its cutscene, the guest held behind it
    MirrorIn host = in;
    host.partner_held = true;
    CHECK(LocalOpenSends(host, false).act);
    CHECK(!LocalOpenSends(host, true).act && std::strcmp(LocalOpenSends(host, true).why, "our echo of the partner's pause") == 0);
    host.partner_held = false;
    CHECK(!LocalOpenSends(host, false).act && std::strcmp(LocalOpenSends(host, false).why, "the partner is not in this cutscene") == 0);
    host.partner_held = true;
    // the held guest's PAUSE names our cut number
    CHECK(RemotePauseOpens(host, PauseMsg{7, 0, kPauseHeld}).act);
    CHECK(std::strcmp(RemotePauseOpens(host, PauseMsg{6, 0, kPauseHeld}).why, "a stale request (another cut number)") == 0);
    CHECK(std::strcmp(RemotePauseOpens(host, PauseMsg{7, 3, 0}).why, "not linked") == 0);  // not held, not linked
    {
        MirrorIn x = host;
        x.pause_open = true;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "the pause is already open") == 0);
        x.pause_open = false;
        x.menu_open = true;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "a menu is open") == 0);
        x.menu_open = false;
        x.local_cut = false;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "no cutscene here") == 0);
    }
    // RESUME closes only an open pause, of our cutscene
    CHECK(std::strcmp(RemoteResumeCloses(host, ResumeMsg{7, kPauseHeld}).why, "no pause open here") == 0);
    host.pause_open = true;
    CHECK(RemoteResumeCloses(host, ResumeMsg{7, kPauseHeld}).act);
    CHECK(!RemoteResumeCloses(host, ResumeMsg{8, kPauseHeld}).act);
    // our close: RESUME unless a skip or an echo
    CHECK(LocalCloseSends(host, false, false).act);
    CHECK(std::strcmp(LocalCloseSends(host, false, true).why, "a skip") == 0);
    CHECK(std::strcmp(LocalCloseSends(host, true, false).why, "our echo of the partner's resume") == 0);
    {
        MirrorIn x = host;
        x.partner_held = false;
        CHECK(std::strcmp(LocalCloseSends(x, false, false).why, "the partner is not in this cutscene") == 0);
        x.local_cut = false;
        CHECK(std::strcmp(LocalCloseSends(x, false, false).why, "no cutscene here") == 0);
    }
    // the held guest: no cutscene of its own; START toggles by the host's paused flag
    MirrorIn guest = in;
    guest.local_cut = false;
    guest.local_cut_no = 0;
    guest.held = true;
    guest.partner_cut = true;
    guest.partner_cut_no = 7;
    CHECK(HeldPress(guest, false) == Press::pause);
    CHECK(HeldPress(guest, true) == Press::resume);
    {
        MirrorIn x = guest;
        x.held = false;
        CHECK(HeldPress(x, false) == Press::none);
        x = guest;
        x.partner_cut = false;
        CHECK(HeldPress(x, false) == Press::none);
    }
    // the host's own PAUSE reaches a held guest: nothing to open there
    CHECK(std::strcmp(RemotePauseOpens(guest, PauseMsg{7, 3, 0}).why, "no cutscene here") == 0);
    CHECK(!LocalOpenSends(guest, false).act);
    // linked: both in cut #7 / #3; the PAUSE names the sender's own cut number
    MirrorIn a = in;
    a.linked = true;
    a.partner_cut = true;
    a.partner_cut_no = 3;
    CHECK(LocalOpenSends(a, false).act && std::strcmp(LocalOpenSends(a, false).why, "linked") == 0);
    CHECK(RemotePauseOpens(a, PauseMsg{3, 3, 0}).act);
    CHECK(std::strcmp(RemotePauseOpens(a, PauseMsg{2, 3, 0}).why, "a stale request (another cut number)") == 0);
    a.pause_open = true;
    CHECK(RemoteResumeCloses(a, ResumeMsg{3, 0}).act);
    CHECK(!RemoteResumeCloses(a, ResumeMsg{2, 0}).act);
    // no loop: our echo open / close never sends back
    CHECK(!LocalOpenSends(a, true).act && !LocalCloseSends(a, true, false).act);
}

void TestText() {
    std::uint8_t g[16] = {0x03, 0x02, 0x01, 0x00, 0x05, 0x04, 0x07, 0x06, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    char t[40];
    GuidText(g, t, sizeof(t));
    CHECK(std::strcmp(t, "00010203-0405-0607-0809-0a0b0c0d0e0f") == 0);
    char b[120];
    BannerText("Sam", 12.4, false, b, sizeof(b));
    CHECK(std::strcmp(b, "Sam is in a cutscene (12 s)") == 0);
    BannerText(nullptr, 3, true, b, sizeof(b));
    CHECK(std::strcmp(b, "Your partner is in a cutscene: you wait until it ends (3 s)") == 0);
    BannerText("", -5, false, b, sizeof(b));
    CHECK(std::strcmp(b, "Your partner is in a cutscene (0 s)") == 0);
    BannerText("Sam", 8, true, b, sizeof(b), true);
    CHECK(std::strcmp(b, "Sam is in a cutscene (paused): you wait until it ends (8 s)") == 0);
    BannerText("Sam", 8, false, b, sizeof(b), true);
    CHECK(std::strcmp(b, "Sam is in a cutscene (paused) (8 s)") == 0);
    PausedByText("Fragile", b, sizeof(b));
    CHECK(std::strcmp(b, "Paused by Fragile") == 0);
    PausedByText(nullptr, b, sizeof(b));
    CHECK(std::strcmp(b, "Paused by your partner") == 0);
}
}  // namespace

// Stage E: the host's area tracker (StepSection) and its timings.
SectionIn Rd(double now, std::uint16_t area, bool changing = false, std::uint16_t pending = kNoArea) {
    SectionIn in;
    in.now = now;
    in.ok = true;
    in.area = area;
    in.changing = changing;
    in.pending = pending;
    return in;
}
SectionIn Off(double now, bool changing = false, std::uint16_t pending = kNoArea) {
    SectionIn in;
    in.now = now;
    in.changing = changing;
    in.pending = pending;
    return in;
}
SectionIn Ld(double now) {
    SectionIn in;
    in.now = now;
    in.loading = true;
    return in;
}

void TestSection() {
    CHECK(LinearArea(500) && LinearArea(510) && LinearArea(520) && LinearArea(600) && LinearArea(700) && LinearArea(1100) && LinearArea(1200) &&
          LinearArea(1400));
    CHECK(!LinearArea(0) && !LinearArea(100) && !LinearArea(1300) && !LinearArea(kNoArea));
    CHECK(OpenArea(0) && OpenArea(100) && OpenArea(400) && !OpenArea(500) && !OpenArea(kNoArea));
    // the game's save refusal 0x40 (0x142630260): the three flashbacks only
    CHECK(NoSaveArea(500) && NoSaveArea(510) && NoSaveArea(520) && !NoSaveArea(600) && !NoSaveArea(700) && !NoSaveArea(1100) && !NoSaveArea(200));
    {  // an announced area change in and out (the area jump: AreaChanging with the pending area, a load, the arrival)
        SectionState s;
        SectionOut o = StepSection(s, Rd(0, 100));
        CHECK(o.edge == SectionEdge::none && o.first && s.have && s.phase == kSecOpen);
        o = StepSection(s, Off(100, true, 500));  // the area unreadable during the change: the announcement still counts
        CHECK(o.edge == SectionEdge::none && s.announced == 500);
        StepSection(s, Ld(200));
        o = StepSection(s, Rd(300, 500));
        CHECK(o.edge == SectionEdge::start && o.story && o.section == 500 && o.from == 100 && o.to == 500 && !o.first);
        CHECK(s.phase == kSecIn && s.section == 500 && s.no == 1 && s.announced == kNoArea && s.prev == 100);
        o = StepSection(s, Rd(400, 500));
        CHECK(o.edge == SectionEdge::none);
        o = StepSection(s, Rd(1000, 500, true, 100));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecLeaving);
        StepSection(s, Off(1050, true, 100));
        StepSection(s, Ld(1100));
        o = StepSection(s, Rd(1200, 100));
        CHECK(o.edge == SectionEdge::end && o.story && !o.cancelled && o.section == 500 && o.lasted_ms == 900);
        CHECK(s.phase == kSecOpen && s.section == 0);
        // a save load into a section: not announced, so not the section's (its own offer carries it)
        StepSection(s, Ld(2000));
        o = StepSection(s, Rd(2100, 510));
        CHECK(o.edge == SectionEdge::start && !o.story && o.section == 510 && s.no == 2);
        // another linear area without a load: moved
        o = StepSection(s, Rd(3000, 520));
        CHECK(o.edge == SectionEdge::moved && o.story && o.section == 520 && s.no == 3 && s.section == 520);
        // and out by a load (unannounced): an end, not followed
        StepSection(s, Ld(4000));
        o = StepSection(s, Rd(4100, 0));
        CHECK(o.edge == SectionEdge::end && !o.story && o.lasted_ms == 1100);
    }
    {  // entering: the change seen with the area still readable; it does not come within 3 s: cancelled
        SectionState s;
        StepSection(s, Rd(10, 100));
        SectionOut o = StepSection(s, Rd(20, 100, true, 500));
        CHECK(o.edge == SectionEdge::start && o.story && s.phase == kSecEntering && s.section == 500);
        o = StepSection(s, Rd(30, 100, true, 500));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecEntering);
        o = StepSection(s, Rd(40, 100));  // the change is no longer under way
        CHECK(o.edge == SectionEdge::none && s.odd_since == 40);
        o = StepSection(s, Rd(40 + kSectionSettleMs - 1, 100));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecEntering);
        o = StepSection(s, Rd(40 + kSectionSettleMs, 100));
        CHECK(o.edge == SectionEdge::end && o.cancelled && !o.story && o.section == 500 && s.phase == kSecOpen);
    }
    {  // entering, then the arrival: no second edge
        SectionState s;
        StepSection(s, Rd(10, 100));
        CHECK(StepSection(s, Rd(20, 100, true, 600)).edge == SectionEdge::start);
        StepSection(s, Off(30, true, 600));
        StepSection(s, Ld(40));
        const SectionOut o = StepSection(s, Rd(50, 600));
        CHECK(o.edge == SectionEdge::none && o.area_changed && s.phase == kSecIn && s.section == 600 && s.no == 1);
    }
    {  // a leave that does not come: back in after 3 s, no edge
        SectionState s;
        StepSection(s, Rd(1, 500));
        StepSection(s, Rd(100, 500, true, 100));
        CHECK(s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200, 500)).edge == SectionEdge::none && s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200 + kSectionSettleMs - 1, 500)).edge == SectionEdge::none && s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200 + kSectionSettleMs, 500)).edge == SectionEdge::none && s.phase == kSecIn);
    }
    {  // the first reading in a section: a start, never story follow (the session's own load carries it)
        SectionState s;
        const SectionOut o = StepSection(s, Rd(1, 500));
        CHECK(o.edge == SectionEdge::start && o.first && !o.story && o.section == 500 && o.from == kNoArea);
    }
    {  // the pending area unreadable (its byte check): AreaChanging alone makes the load's arrival count
        SectionState s;
        StepSection(s, Rd(1, 100));
        SectionIn c = Off(10, true, kNoArea);
        c.pending_ok = false;
        StepSection(s, c);
        CHECK(s.change_seen);
        StepSection(s, Ld(20));
        const SectionOut o = StepSection(s, Rd(30, 600));
        CHECK(o.edge == SectionEdge::start && o.story && !s.change_seen);
    }
    {  // a load and the area unreadable: nothing changes
        SectionState s;
        StepSection(s, Rd(1, 100));
        CHECK(StepSection(s, Ld(10)).edge == SectionEdge::none && s.load_gap);
        CHECK(StepSection(s, Off(20)).edge == SectionEdge::none && s.load_gap && s.area == 100);
        CHECK(StepSection(s, Rd(30, 100)).edge == SectionEdge::none && !s.load_gap);
    }
    {  // AreaOf
        SectionState s;
        StepSection(s, Rd(1, 100));
        StepSection(s, Rd(10, 500));
        AreaMsg m = AreaOf(s, 0x1234, kGsWW1 | (1ull << 3));
        CHECK(m.area == 500 && m.prev == 100 && m.pending == kNoArea && m.phase == kSecIn && m.section == 500 && m.section_no == 1 && m.gs == kGsWW1);
        CHECK(AreaMsgOk(m));
        m = AreaOf(s, 100, kGsAreaChanging);
        CHECK(m.pending == 100 && AreaMsgOk(m));
        const SectionState none;
        m = AreaOf(none, kNoArea, 0);
        CHECK(m.area == kNoArea && m.phase == kSecOpen && m.section == 0 && AreaMsgOk(m));
    }
}

SectionHoldIn HoldBase() {
    SectionHoldIn in;
    in.local_guest = true;
    in.host_save = true;
    in.session = true;
    in.in_world = true;
    in.link_up = true;
    in.fresh = true;
    in.partner.area = 500;
    in.partner.prev = 100;
    in.partner.phase = kSecIn;
    in.partner.section = 500;
    in.partner.section_no = 1;
    in.local_ok = true;
    in.local_area = 100;
    in.now = 50000;
    return in;
}

void TestSectionHold() {
    SectionHoldIn in = HoldBase();
    SectionHoldOut o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.section == 500 && std::strcmp(o.why, "held") == 0);
    in.local_area = 500;  // followed by the host's save there
    o = SectionHold(in);
    CHECK(o.what == Hold::none && std::strcmp(o.why, "this game is in the same section") == 0);
    in = HoldBase();
    in.local_ok = false;  // this game loading: still the section's
    CHECK(SectionHold(in).what == Hold::hold);
    in = HoldBase();
    in.host_save = false;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section && std::strcmp(o.why, "host_save=0") == 0);
    in = HoldBase();
    in.hold_on = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "section_hold=0") == 0);
    in = HoldBase();
    in.local_guest = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "host (never held)") == 0);
    in = HoldBase();
    in.session = false;
    CHECK(SectionHold(in).what == Hold::banner);
    in = HoldBase();
    in.in_world = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "not in the world") == 0);
    in = HoldBase();
    in.held_ms = kHoldCapMs - 1;
    CHECK(SectionHold(in).what == Hold::hold);
    in.held_ms = kHoldCapMs;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "the 10 min cap") == 0);
    in = HoldBase();
    in.fresh = false;
    CHECK(SectionHold(in).what == Hold::none && SectionHold(in).text == SecText::none);
    in = HoldBase();
    in.link_up = false;
    CHECK(SectionHold(in).what == Hold::none);
    in = HoldBase();
    in.follow_on = false;
    CHECK(SectionHold(in).what == Hold::none);
    in = HoldBase();
    in.partner.phase = kSecEntering;  // the host's change under way
    CHECK(SectionHold(in).what == Hold::hold);
    // the host back in the open world
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.area = 100;
    o = SectionHold(in);
    CHECK(o.what == Hold::none && o.text == SecText::none);
    in.local_area = 500;  // this game still in the section: held until the host's next save
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::left && o.section == 500);
    in.host_save = false;  // host_save=0: this game's own linear areas are its own
    CHECK(SectionHold(in).what == Hold::none);
    // held through the whole section (no save inside): a 10 s countdown after its end
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.held_at_end = true;
    in.end_ms = 40000;
    in.now = 40000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown && o.left_ms == kSectionCountdownMs);
    in.now = 46000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown && o.left_ms == 4000);
    in.now = 40000 + kSectionCountdownMs - 1;
    CHECK(SectionHold(in).text == SecText::countdown);
    in.now = 40000 + kSectionCountdownMs;
    CHECK(SectionHold(in).what == Hold::none);
    in.now = 46000;
    in.held_at_end = false;
    CHECK(SectionHold(in).what == Hold::none);
    // the moments: Game Over, Knot Space, the staff roll hold; Subspace and a boss battle are a banner
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.gs = kGsGameOver;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::moment && o.moment == kMomGameOver);
    in.partner.gs = kGsKnotSpace;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).moment == kMomKnotSpace);
    in.partner.gs = kGsStaffRoll;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).moment == kMomStaffRoll);
    in.partner.gs = kGsSubspace;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.moment == kMomSubspace && std::strcmp(o.why, "a banner only") == 0);
    in.partner.gs = kGsBossBattle;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).moment == kMomBoss);
    in.host_save = false;
    in.partner.gs = kGsGameOver;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).moment == kMomGameOver);
    in = HoldBase();
    in.partner.gs = kGsKnotSpace;  // a moment over a section
    CHECK(SectionHold(in).text == SecText::moment && SectionHold(in).what == Hold::hold);
    // review fix: a moment that does not hold never releases a section, left or countdown hold
    in = HoldBase();
    in.partner.gs = kGsBossBattle;  // Cliff inside WW1, the guest not there yet
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.section == 500 && o.moment == kMomBoss);
    in.partner.gs = kGsSubspace | kGsStaySubspace;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).text == SecText::in_section);
    in.local_area = 500;  // the guest is there: the boss banner
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.moment == kMomSubspace && std::strcmp(o.why, "a banner only") == 0);
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.gs = kGsBossBattle;
    in.local_area = 500;  // left: the guest still in the section
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::left && o.moment == kMomBoss);
    in.local_area = 100;
    in.held_at_end = true;  // the countdown
    in.end_ms = 45000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown);
    in.held_at_end = false;  // nothing else: the boss banner
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.section == 0);
    in.host_save = false;  // host_save=0, the host in a section: the section banner, not the moment's
    in.partner.phase = kSecIn;
    in.partner.section = 500;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section);
    CHECK(MomentOf(kGsGameOver | kGsKnotSpace) == kMomGameOver && MomentOf(kGsKnotSpace | kGsStaffRoll) == kMomKnotSpace);
    CHECK(MomentOf(kGsStaySubspace) == kMomSubspace && MomentOf(kGsBossBattle | kGsSubspace) == kMomSubspace);
    CHECK(MomentOf(kGsWW1 | kGsNight | kGsAreaChanging) == kMomNone);
    CHECK(MomentHolds(kMomGameOver) && MomentHolds(kMomStaffRoll) && !MomentHolds(kMomSubspace) && !MomentHolds(kMomBoss));
}

void TestSectionText() {
    char b[200];
    SectionHoldOut o;
    o.what = Hold::hold;
    o.text = SecText::in_section;
    o.section = 500;
    SectionText("Alice", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Alice is in a flashback (WW1): you follow them in") == 0);   // no save there: the area change
    o.section = 600;
    SectionText("Alice", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Alice is in the Beach: you join at their next save there") == 0);
    o.section = 500;
    o.what = Hold::banner;
    SectionText(nullptr, o, b, sizeof(b));
    CHECK(std::strcmp(b, "The host is in a flashback (WW1)") == 0);
    o.section = 600;
    SectionText("", o, b, sizeof(b));
    CHECK(std::strcmp(b, "The host is in the Beach") == 0);
    o.section = 1200;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in a nightmare") == 0);
    o.section = 700;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Frange (the firing range)") == 0);
    o.what = Hold::hold;
    o.text = SecText::left;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you follow at their next save") == 0);
    o.text = SecText::countdown;
    o.left_ms = 5500;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you go on in 6 s") == 0);
    o.left_ms = 10000;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you go on in 10 s") == 0);
    o.text = SecText::moment;
    o.moment = kMomGameOver;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo's game is over: you wait for the retry") == 0);
    o.moment = kMomStaffRoll;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo watches the staff roll: you wait until it ends") == 0);
    o.what = Hold::banner;
    o.moment = kMomSubspace;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Subspace") == 0);
    o.moment = kMomKnotSpace;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Knot Space") == 0);
    o.text = SecText::none;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(b[0] == 0);
    CHECK(std::strcmp(SectionName(510), "WW2") == 0 && std::strcmp(SectionName(1400), "nightmare 4") == 0 && std::strcmp(SectionName(100), "?") == 0);
}

int main() {
    TestKind();
    TestHello();
    TestCut();
    TestReserved();
    TestLinked();
    TestHold();
    TestEpisode();
    TestSkip();
    TestPauseMirror();
    TestText();
    TestSection();
    TestSectionHold();
    TestSectionText();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
