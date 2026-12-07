// Round 39 (M5 G40): the host's orders relay's pure part (native/mod/order_rules.hpp): the ORD1 codec (strict), the summary
// fold, the piece order, the change test, the send / stale timing, the log lines, the localized text decode; round 40: the
// hidden bits and the done list on the wire, the host's done track, the guest's track mirror decision and her order notices.
// No game.
#include <cstdio>
#include <cstring>

#include "order_rules.hpp"

using namespace st::orderrules;
using st::storyrules::Summary;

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

// Story point 13 as 'story 0' reads it: Order 5 (main, id 60), Order 6 (sub, id 65).
Summary Point13() {
    Summary s;
    s.valid = true;
    s.episode = 2;
    s.done_crc = 0xA1B2C3D4u;
    st::storyrules::AddProgress(s, 60, 5, true);
    st::storyrules::AddProgress(s, 65, 6, false);
    return s;
}

Msg Sample() {
    Msg m;
    m.seq = 0x1234;
    FromSummary(m, Point13());
    m.flags |= kFlagPieces;
    AddPiece(m, 0xDEADBEEFu, 60);
    AddPiece(m, 0x01020304u, 60);
    return m;
}

void TestRoundTrip() {
    const Msg m = Sample();
    std::uint8_t b[kMaxSize] = {};
    const std::size_t n = Encode(m, b, sizeof(b));
    CHECK(n == WireSize(2, 2));
    CHECK(n == 16 + 16 + 16);
    CHECK(IsOrders(b, n));
    CHECK(std::memcmp(b, "ORD1", 4) == 0 && b[4] == 1);
    Msg r;
    CHECK(Decode(b, n, r));
    CHECK(r.seq == 0x1234 && r.episode == 2 && r.done_crc == 0xA1B2C3D4u);
    CHECK(r.flags == (kFlagStory | kFlagPieces));
    CHECK(r.n_orders == 2 && r.orders[0].id == 60 && r.orders[0].order_no == 5 && r.orders[0].main);
    CHECK(r.orders[1].id == 65 && r.orders[1].order_no == 6 && !r.orders[1].main);
    CHECK(r.n_pieces == 2 && r.pieces[0].code == 0x01020304u && r.pieces[1].code == 0xDEADBEEFu && r.pieces[1].mission == 60);
    CHECK(SameContent(m, r));

    // The full message.
    Msg f;
    f.flags = kFlagStory | kFlagPieces | kFlagPiecesCut;
    f.episode = 15;
    f.n_orders = kMaxOrders;
    for (int i = 0; i < kMaxOrders; ++i) f.orders[i] = {static_cast<std::uint32_t>(1000 + i), static_cast<std::uint16_t>(70 + i), i % 2 == 0};
    for (int i = 0; i < kMaxPieces; ++i) CHECK(AddPiece(f, static_cast<std::uint32_t>(0xFFFF0000u + i), 1000));
    CHECK(!AddPiece(f, 1, 1));
    std::uint8_t big[kMaxSize] = {};
    // round 39 G44 / G46, round 40: without the world progress, the timers and the done list, 192 as before
    const std::size_t full = kMaxSize - kProgressSize - kTimersHead - kTimerSize * kMaxTimers - kDoneHead - kDoneSize * kMaxDone - kCargoHead -
                             kCargoSize * kMaxCargo;
    CHECK(Encode(f, big, sizeof(big)) == full && full == 192);
    CHECK(Encode(f, big, full - 1) == 0);
    CHECK(Decode(big, full, r) && SameContent(f, r) && r.episode == 15);

    // No story state: no orders, episode unknown.
    Msg e;
    FromSummary(e, Summary{});
    CHECK(!(e.flags & kFlagStory) && e.n_orders == 0 && e.episode == -1);
    CHECK(Encode(e, b, sizeof(b)) == kFixed && b[8] == kNoEpisode);
    CHECK(Decode(b, kFixed, r) && r.episode == -1 && r.n_orders == 0);
}

void TestStrict() {
    const Msg m = Sample();
    std::uint8_t b[kMaxSize] = {};
    const std::size_t n = Encode(m, b, sizeof(b));
    Msg r;
    CHECK(!Decode(b, n - 1, r));
    CHECK(Decode(b, n, r));
    std::uint8_t c[kMaxSize + 8] = {};
    std::memcpy(c, b, n);
    CHECK(!Decode(c, n + 1, r));  // one byte too many
    auto bad = [&](std::size_t at, std::uint8_t v) {
        std::uint8_t d[kMaxSize];
        std::memcpy(d, b, n);
        d[at] = v;
        Msg x;
        return !Decode(d, n, x);
    };
    CHECK(bad(0, 'X'));         // magic
    CHECK(bad(3, '2'));         // another magic
    CHECK(bad(4, 2));           // version
    CHECK(bad(5, 0x80));        // round 40 (M6): 0x80 is kFlagCargo: its block is missing (the size)
    CHECK(bad(5, 0x10 | kFlagStory));   // round 39 G44: 0x10 is kFlagProgress: its 8 bytes are missing (the size)
    CHECK(bad(5, 0x20 | kFlagStory));   // 0x20 is unknown
    CHECK(bad(8, 16));          // episode out of range
    CHECK(bad(9, 7));           // too many orders (and the size)
    CHECK(bad(10, 17));         // too many pieces
    CHECK(bad(11, 1));          // pad
    CHECK(bad(16 + 6, 2));      // main not 0 / 1
    CHECK(bad(16 + 7, 1));      // round 40: hidden without "read"
    CHECK(bad(16 + 7, 4));      // round 40: an unknown order bit
    CHECK(!bad(16 + 7, kOrderHiddenRead));                 // read, shown
    CHECK(!bad(16 + 7, kOrderHiddenRead | kOrderHidden));  // read, hidden
    CHECK(!bad(8, kNoEpisode)); // unknown episode is fine
    // Orders without the story flag.
    std::uint8_t d[kMaxSize];
    std::memcpy(d, b, n);
    d[5] = kFlagPieces;
    CHECK(!Decode(d, n, r));
    CHECK(!Decode(nullptr, 0, r) && !IsOrders(b, 3));
    // Encode refuses bad counts.
    Msg w = m;
    w.n_orders = 7;
    CHECK(Encode(w, b, sizeof(b)) == 0);
    w = m;
    w.n_pieces = -1;
    CHECK(Encode(w, b, sizeof(b)) == 0);
}

void TestFromSummary() {
    Summary s = Point13();
    st::storyrules::AddProgress(s, 0, 9, true);                    // id 0: left out
    st::storyrules::AddProgress(s, 0x100000000ull, 10, false);     // does not fit 32 bits: left out
    st::storyrules::AddProgress(s, 320, 39, true);
    Msg m;
    m.flags = kFlagPieces;
    FromSummary(m, s);
    CHECK(m.flags == (kFlagStory | kFlagPieces));
    // Sorted: the main ones by Order No., then the sub ones.
    CHECK(m.n_orders == 3 && m.orders[0].id == 60 && m.orders[1].id == 320 && m.orders[1].order_no == 39 && m.orders[1].main);
    CHECK(m.orders[2].id == 65 && !m.orders[2].main);
    // The mission list's own order at point 13 (run 20261204-042915): Order 6 (sub) before Order 5 (main).
    Summary r;
    r.valid = true;
    st::storyrules::AddProgress(r, 65, 6, false);
    st::storyrules::AddProgress(r, 60, 5, true);
    FromSummary(m, r);
    char line[128];
    FormatOrders(m, line, sizeof(line));
    CHECK(std::strcmp(line, "Order 5 (main, id 60), Order 6 (sub, id 65)") == 0);
    // A bad Order No. reads 0.
    Summary t;
    t.valid = true;
    st::storyrules::AddProgress(t, 5, -1, false);
    FromSummary(m, t);
    CHECK(m.n_orders == 1 && m.orders[0].order_no == 0);
    // Losing the state drops the story flag and the orders, keeps the pieces flag.
    FromSummary(m, Summary{});
    CHECK(m.flags == kFlagPieces && m.n_orders == 0);
    CHECK(PieceMissionId(60) == 60 && PieceMissionId(0x1FFFFFFFFull) == 0);
}

void TestChange() {
    const Msg a = Sample();
    Msg b = a;
    b.seq = 99;
    CHECK(SameContent(a, b));  // seq is not content
    b.orders[1].main = true;
    CHECK(!SameOrders(a, b) && !SameContent(a, b));
    b = a;
    b.pieces[0].code ^= 1;
    CHECK(SameOrders(a, b) && !SamePieces(a, b));
    b = a;
    b.flags |= kFlagPiecesCut;
    CHECK(!SamePieces(a, b));
    b = a;
    b.done_crc ^= 1;
    CHECK(!SameContent(a, b) && SameOrders(a, b));
    // Round 39 (G42): the host's "story follow waits for my save" flag is content (sent at once), not orders or pieces,
    // and it survives the wire.
    b = a;
    b.flags |= kFlagFollowWait;
    CHECK(!SameContent(a, b) && SameOrders(a, b) && SamePieces(a, b));
    {
        std::uint8_t w[kMaxSize] = {};
        const std::size_t wn = Encode(b, w, sizeof(w));
        Msg back;
        CHECK(wn && w[5] == (kFlagStory | kFlagPieces | kFlagFollowWait) && Decode(w, wn, back));
        CHECK((back.flags & kFlagFollowWait) && SameContent(b, back));
        FromSummary(back, Point13());   // a new read keeps the flag (the caller sets or clears it each read)
        CHECK((back.flags & kFlagFollowWait) != 0);
    }
    // Pieces in another slot order read the same.
    Msg x, y;
    x.flags = y.flags = kFlagPieces;
    AddPiece(x, 3, 60);
    AddPiece(x, 1, 65);
    AddPiece(x, 2, 60);
    AddPiece(y, 1, 65);
    AddPiece(y, 2, 60);
    AddPiece(y, 3, 60);
    CHECK(SamePieces(x, y));
    CHECK(x.pieces[0].code == 2 && x.pieces[1].code == 3 && x.pieces[2].mission == 65);
    CHECK(PiecesFor(x, 60) == 2 && PiecesFor(x, 65) == 1 && PiecesFor(x, 1) == 0);
}

void TestTiming() {
    CHECK(SendDue(5000, 0, false));
    CHECK(!SendDue(5000, 4500, false));
    CHECK(SendDue(5000, 4500, true));
    CHECK(SendDue(5500, 4500, false));
    CHECK(!Fresh(5000, 0));
    CHECK(Fresh(5000, 1000) && Fresh(6000, 1000) && !Fresh(6001, 1000));
    CHECK(!Fresh(900, 1000));  // a clock that went back
}

void TestFormat() {
    char s[256];
    const Msg m = Sample();
    FormatOrders(m, s, sizeof(s));
    CHECK(std::strcmp(s, "Order 5 (main, id 60), Order 6 (sub, id 65)") == 0);
    FormatPieces(m, s, sizeof(s));
    CHECK(std::strcmp(s, "2: 0x01020304 (id 60), 0xDEADBEEF (id 60)") == 0);
    // The same piece of the same order counted (point 13: six 0x516B8D6D for id 60, run 20261204-042915).
    Msg six;
    six.flags = kFlagStory | kFlagPieces;
    for (int i = 0; i < 6; ++i) AddPiece(six, 0x516B8D6Du, 60);
    AddPiece(six, 0x516B8D6Du, 65);
    AddPiece(six, 0x11u, 60);
    FormatPieces(six, s, sizeof(s));
    CHECK(std::strcmp(s, "8: 0x00000011 (id 60), 0x516B8D6D (id 60) x6, 0x516B8D6D (id 65)") == 0);
    Msg e;
    FormatOrders(e, s, sizeof(s));
    CHECK(std::strcmp(s, "no story state") == 0);
    FormatPieces(e, s, sizeof(s));
    CHECK(std::strcmp(s, "not read") == 0);
    e.flags = kFlagStory | kFlagPieces;
    FormatOrders(e, s, sizeof(s));
    CHECK(std::strcmp(s, "none") == 0);
    FormatPieces(e, s, sizeof(s));
    CHECK(std::strcmp(s, "0") == 0);
    e.flags |= kFlagPiecesCut;
    FormatPieces(e, s, sizeof(s));
    CHECK(std::strcmp(s, "0, more not listed") == 0);
    // A short buffer stays terminated.
    char t[12];
    FormatOrders(m, t, sizeof(t));
    CHECK(std::strlen(t) == sizeof(t) - 1);
}

void TestLocText() {
    char s[64];
    const std::uint8_t plain[] = {'[', 'C', 'a', 'r', 'g', 'o', ']', '\n', 'O', 'K', '\r', '|', 0, 'x'};
    CHECK(DecodeLocText(plain, sizeof(plain), s, sizeof(s)) == std::strlen("[Cargo] / OK"));
    CHECK(std::strcmp(s, "[Cargo] / OK") == 0);
    // 0x01 + UTF-16: e acute (U+00E9, 2 bytes UTF-8), the euro sign (U+20AC, 3 bytes), a lone surrogate.
    const std::uint8_t esc[] = {'c', 'a', 'f', 1, 0xE9, 0x00, ' ', 1, 0xAC, 0x20, 1, 0x00, 0xD8, 0x07};
    DecodeLocText(esc, sizeof(esc), s, sizeof(s));
    CHECK(std::strcmp(s, "caf\xC3\xA9 \xE2\x82\xAC? ") == 0);
    // A cut escape at the end stops the text.
    const std::uint8_t cut[] = {'a', 1, 0x41};
    DecodeLocText(cut, sizeof(cut), s, sizeof(s));
    CHECK(std::strcmp(s, "a") == 0);
    // A full buffer never cuts a UTF-8 sequence.
    char u[4];
    const std::uint8_t two[] = {'a', 'b', 1, 0xE9, 0x00};
    CHECK(DecodeLocText(two, sizeof(two), u, sizeof(u)) == 2 && std::strcmp(u, "ab") == 0);
    CHECK(DecodeLocText(nullptr, 5, s, sizeof(s)) == 0 && s[0] == 0);
}
// Round 39 (M5 G44): the world progress trails the pieces with kFlagProgress (8 bytes); strict; part of the content.
void TestProgress() {
    Msg m = Sample();
    m.flags |= kFlagProgress;
    m.progress_crc = 0xCAFEF00Du;
    m.stars = 31;
    m.joined = 20;
    std::uint8_t b[kMaxSize] = {};
    const std::size_t n = Encode(m, b, sizeof(b));
    CHECK(n == WireSize(2, 2, true) && n == 16 + 16 + 16 + 8);
    CHECK(b[n - 8] == 0x0D && b[n - 5] == 0xCA && b[n - 4] == 31 && b[n - 2] == 20);
    Msg r;
    CHECK(Decode(b, n, r));
    CHECK((r.flags & kFlagProgress) && r.progress_crc == 0xCAFEF00Du && r.stars == 31 && r.joined == 20);
    CHECK(SameContent(r, m) && SameProgress(r, m));
    CHECK(!Decode(b, n - 8, r) && !Decode(b, n - 1, r));   // its 8 bytes or nothing
    // The flag without the story flag (no world): refused.
    std::uint8_t d[kMaxSize];
    std::memcpy(d, b, n);
    d[5] = kFlagProgress;
    d[9] = 0;
    d[10] = 0;
    std::uint8_t e[kMaxSize] = {};
    std::memcpy(e, d, 16);
    std::memcpy(e + 16, b + n - 8, 8);
    CHECK(!Decode(e, 24, r));
    e[5] = kFlagProgress | kFlagStory;
    CHECK(Decode(e, 24, r) && r.progress_crc == 0xCAFEF00Du && r.n_orders == 0);
    // Without the flag: no trailing bytes; the progress is part of the content (a change of it is news).
    Msg w = m;
    w.flags = static_cast<std::uint8_t>(w.flags & ~kFlagProgress);
    CHECK(Encode(w, b, sizeof(b)) == WireSize(2, 2) && !SameContent(w, m) && !SameProgress(w, m));
    Msg x = m;
    x.progress_crc ^= 1;
    CHECK(!SameContent(x, m));
    x = m;
    x.stars = 32;
    CHECK(!SameContent(x, m));
    x = w;
    x.progress_crc = 5;   // ignored without the flag
    CHECK(SameProgress(x, w) && SameContent(x, w));
    // The largest message without the timers and the done list: 200 bytes (the whole one fits kMaxSize and the link's
    // kOrdersMax queue: order_relay.cpp's static_assert).
    Msg big;
    big.flags = kFlagStory | kFlagPieces | kFlagProgress;
    big.n_orders = kMaxOrders;
    big.n_pieces = kMaxPieces;
    std::uint8_t g[kMaxSize] = {};
    const std::size_t no_timers =
        kMaxSize - kTimersHead - kTimerSize * kMaxTimers - kDoneHead - kDoneSize * kMaxDone - kCargoHead - kCargoSize * kMaxCargo;  // they trail it
    CHECK(Encode(big, g, sizeof(g)) == no_timers && no_timers == 200);
    CHECK(Encode(big, g, no_timers - 1) == 0);
    CHECK(Clamp16(-3) == 0 && Clamp16(70000) == 0xFFFF && Clamp16(31) == 31);
}

// ---------------------------------------------------------------- round 40
void TestHiddenAndDone() {
    Msg m = Sample();
    m.orders[1].hidden_read = true;
    m.orders[1].hidden = true;
    m.orders[0].hidden_read = true;
    std::uint8_t b[kMaxSize] = {};
    std::size_t n = Encode(m, b, sizeof(b));
    CHECK(n == WireSize(2, 2) && b[16 + 7] == kOrderHiddenRead && b[24 + 7] == (kOrderHiddenRead | kOrderHidden));
    Msg r;
    CHECK(Decode(b, n, r) && r.orders[1].hidden && r.orders[1].hidden_read && !r.orders[0].hidden && r.orders[0].hidden_read);
    CHECK(SameContent(m, r));
    char t[200];
    FormatOrders(r, t, sizeof(t));
    CHECK(std::strcmp(t, "Order 5 (main, id 60), Order 6 (sub, id 65, hidden)") == 0);
    // A change of the bit is news; hidden without read never counts.
    Msg x = r;
    x.orders[1].hidden = false;
    CHECK(!SameOrders(x, r) && !SameContent(x, r));
    Msg y = Sample(), z = Sample();
    y.orders[0].hidden = true;  // not read: ignored
    CHECK(SameOrders(y, z));
    CHECK(Encode(y, b, sizeof(b)) && b[16 + 7] == 0);
    z.orders[0].hidden_read = true;
    CHECK(!SameOrders(y, z));  // read vs not read

    // The done list: after the timers, 4 + 4d bytes, kFlagStory needed, no 0 id, at most kMaxDone.
    Msg d = Sample();
    d.flags |= kFlagDone;
    d.n_done = 2;
    d.done[0] = 320;
    d.done[1] = 65;
    n = Encode(d, b, sizeof(b));
    CHECK(n == WireSize(2, 2, false, -1, 2) && n == 48 + 4 + 8);
    CHECK(Decode(b, n, r) && r.n_done == 2 && r.done[0] == 320 && r.done[1] == 65 && SameContent(d, r) && InDone(r, 65) && !InDone(r, 60));
    CHECK(!InDone(Sample(), 65));
    auto bad = [&](std::size_t at, std::uint8_t v, std::size_t size) {
        std::uint8_t e[kMaxSize];
        std::memcpy(e, b, n);
        e[at] = v;
        Msg q;
        return !Decode(e, size, q);
    };
    CHECK(bad(48, 5, n));      // too many
    CHECK(bad(48, 3, n));      // the size
    CHECK(bad(49, 1, n));      // pad
    CHECK(bad(52, 0, n) == false);  // 320's low byte 0x40 -> 0: id 256, fine
    {
        std::uint8_t e[kMaxSize];
        std::memcpy(e, b, n);
        std::memset(e + 52, 0, 4);  // id 0
        CHECK(!Decode(e, n, r));
        std::memcpy(e, b, n);
        e[5] = static_cast<std::uint8_t>(e[5] & ~kFlagStory);  // no story: also no orders allowed: bad either way
        CHECK(!Decode(e, n, r));
    }
    Msg w = d;
    w.done[1] = 66;
    CHECK(!SameDone(w, d) && !SameContent(w, d));
    w = d;
    w.n_done = 5;
    CHECK(Encode(w, b, sizeof(b)) == 0);
    w.n_done = -1;
    CHECK(Encode(w, b, sizeof(b)) == 0);
    // With the timers too: the done block comes after them; the largest message is kMaxSize.
    Msg big;
    big.flags = kFlagStory | kFlagPieces | kFlagProgress | kFlagTimers | kFlagDone;
    big.n_orders = kMaxOrders;
    for (int i = 0; i < kMaxOrders; ++i) big.orders[i] = {static_cast<std::uint32_t>(10 + i), static_cast<std::uint16_t>(i + 1), true, i % 2 == 1, true};
    big.n_pieces = kMaxPieces;
    big.n_timers = kMaxTimers;
    for (int i = 0; i < kMaxTimers; ++i) {
        big.timers[i].kind = kTimerMission;
        big.timers[i].mission = 10;
        big.timers[i].id = i;
        big.timers[i].state = kTimerRun;
        big.timers[i].limit = 60;
    }
    big.n_done = kMaxDone;
    for (int i = 0; i < kMaxDone; ++i) big.done[i] = 900u + static_cast<std::uint32_t>(i);
    std::uint8_t g[kMaxSize] = {};
    const std::size_t no_cargo = kMaxSize - kCargoHead - kCargoSize * kMaxCargo;  // round 40 (M6): the cargo block trails them all
    CHECK(Encode(big, g, sizeof(g)) == no_cargo && no_cargo == 304);
    CHECK(Decode(g, no_cargo, r) && SameContent(big, r) && r.n_done == kMaxDone && r.done[3] == 903 && r.n_timers == kMaxTimers);
    CHECK(r.orders[1].hidden && !r.orders[0].hidden);
}

void TestDoneTrack() {
    DoneTrack t;
    Msg a = Sample();  // 60, 65
    CHECK(DoneStep(t, a, 1000) == 0);  // the first read: nothing left
    std::uint32_t ids[8];
    CHECK(DonePending(t, ids, 8) == 0);
    Msg b = a;
    b.n_orders = 1;  // 65 left
    CHECK(b.orders[0].id == 60);
    CHECK(DoneStep(t, b, 2000) == 1);
    CHECK(DonePending(t, ids, 8) == 1 && ids[0] == 65);
    Msg out = b;
    DoneFill(t, out);
    CHECK((out.flags & kFlagDone) && out.n_done == 0);  // asked about, not completed yet
    CHECK(DoneStep(t, b, 3000) == 0);
    CHECK(DoneMark(t, 65, 3000) && !DoneMark(t, 65, 3100) && !DoneMark(t, 60, 3000));
    DoneFill(t, out);
    CHECK(out.n_done == 1 && out.done[0] == 65 && DonePending(t, ids, 8) == 0);
    // Kept kDoneKeepMs, then gone.
    CHECK(DoneStep(t, b, 3000 + kDoneKeepMs) == 0);
    DoneFill(t, out);
    CHECK(out.n_done == 1);
    DoneStep(t, b, 3001 + kDoneKeepMs);
    DoneFill(t, out);
    CHECK(out.n_done == 0);
    // One never completed (failed): asked about kDoneWaitMs, then dropped.
    Msg c = Sample();
    DoneStep(t, c, 50000);  // 65 back
    DoneStep(t, b, 51000);  // 65 left again
    CHECK(DonePending(t, ids, 8) == 1);
    DoneStep(t, b, 51001 + kDoneWaitMs);
    CHECK(DonePending(t, ids, 8) == 0);
    // A load: more than kDoneBurst leave at once: not asked about.
    DoneTrack u;
    Msg many;
    many.flags = kFlagStory;
    many.n_orders = 4;
    for (int i = 0; i < 4; ++i) many.orders[i] = {static_cast<std::uint32_t>(100 + i), 1, false};
    DoneStep(u, many, 1);
    Msg none;
    none.flags = kFlagStory;
    CHECK(DoneStep(u, none, 2) == 4 && DonePending(u, ids, 8) == 0);
    // No story state: the track starts over (nothing left on the next read).
    DoneStep(u, many, 3);
    Msg title;
    CHECK(DoneStep(u, title, 4) == 0);
    CHECK(DoneStep(u, none, 5) == 0 && DonePending(u, ids, 8) == 0);
    DoneFill(u, title);
    CHECK(!(title.flags & kFlagDone));
    // Newest first, at most kMaxDone.
    DoneTrack v;
    Msg two = Sample();
    double now = 10;
    for (int k = 0; k < 6; ++k) {
        Msg one = two;
        one.orders[0].id = 200u + static_cast<std::uint32_t>(k);
        one.n_orders = 1;
        DoneStep(v, one, now += 10);
        one.n_orders = 0;
        DoneStep(v, one, now += 10);
        DoneMark(v, 200u + static_cast<std::uint32_t>(k), now);
    }
    Msg f;
    f.flags = kFlagStory;
    DoneFill(v, f);
    CHECK(f.n_done == kMaxDone && f.done[0] == 205 && f.done[3] == 202);
}

void TestTrack() {
    TrackIn in;
    in.host_read = true;
    in.host_hidden = true;
    in.found = true;
    in.state = st::storyrules::kStateProgress;
    in.res_read = true;
    in.res_kind = 1;
    CHECK(TrackDecide(in, nullptr, 0) == TrackAct::set);
    TrackIn x = in;
    x.flags = kInfoHiddenBit;
    CHECK(TrackDecide(x, nullptr, 0) == TrackAct::none);
    x = in;
    x.host_read = false;
    CHECK(TrackDecide(x, nullptr, 0) == TrackAct::not_read);
    x = in;
    x.found = false;
    CHECK(TrackDecide(x, nullptr, 0) == TrackAct::not_here);
    x = in;
    x.state = 16;  // succeeded here already
    CHECK(TrackDecide(x, nullptr, 0) == TrackAct::not_here);
    // A hide only for an order the cuff hides (kind not 0, bit 4 clear); a show always.
    x = in;
    x.res_kind = 0;
    CHECK(TrackDecide(x, nullptr, 0) == TrackAct::not_toggled);
    x.host_hidden = false;
    x.flags = kInfoHiddenBit;
    CHECK(TrackDecide(x, nullptr, 0) == TrackAct::set);
    x = in;
    x.flags = kInfoNoToggleBit;
    CHECK(TrackDecide(x, nullptr, 0) == TrackAct::not_toggled);
    x = in;
    x.res_read = false;
    CHECK(TrackDecide(x, nullptr, 0) == TrackAct::not_toggled);
    // At most kTrackTries sets of one value per kTrackWindowMs.
    TrackMemo memo;
    for (int i = 0; i < kTrackTries; ++i) {
        CHECK(TrackDecide(in, &memo, 1000.0 * i) == TrackAct::set);
        TrackNote(memo, 65, true, 1000.0 * i);
    }
    CHECK(memo.tries == kTrackTries);
    CHECK(TrackDecide(in, &memo, 5000) == TrackAct::gave_up);
    CHECK(TrackDecide(in, &memo, kTrackWindowMs + 1) == TrackAct::set);  // the window is over
    x = in;
    x.host_hidden = false;
    x.flags = kInfoHiddenBit;
    CHECK(TrackDecide(x, &memo, 5000) == TrackAct::set);  // another value
    TrackNote(memo, 65, false, 5000);
    CHECK(memo.tries == 1 && !memo.value);
    CHECK(std::strcmp(TrackActName(TrackAct::gave_up), "given up (her game puts it back)") == 0);
    CHECK(InfoHidden(kInfoHiddenBit | 1) && !InfoHidden(kInfoNoToggleBit));
}

void TestGuestOrderGate() {
    // Only a host_save=1 guest mirrors and posts: with host_save=0 she plays her own real save.
    CHECK(MirrorGate(true, true, true) == GuestOrderGate::on);
    CHECK(MirrorGate(true, true, false) == GuestOrderGate::off_switch);
    CHECK(MirrorGate(true, false, true) == GuestOrderGate::off_own_save);
    CHECK(MirrorGate(true, false, false) == GuestOrderGate::off_own_save);
    CHECK(MirrorGate(false, true, true) == GuestOrderGate::off_not_guest);
    CHECK(NoticeGate(true, true) == GuestOrderGate::on);
    CHECK(NoticeGate(true, false) == GuestOrderGate::off_own_save);
    CHECK(NoticeGate(false, true) == GuestOrderGate::off_not_guest);
    CHECK(std::strcmp(GuestOrderGateName(GuestOrderGate::off_own_save), "off (host_save=0: she plays her own save)") == 0);
}

void TestNotices() {
    NoticeBook book;
    Msg m = Sample();  // 60, 65
    // Not in the world: nothing, no baseline.
    NoticeOut o = NoticeStep(book, m, false);
    CHECK(o.n_new == 0 && !o.baseline && !book.baseline);
    // The first look in the world: the baseline.
    o = NoticeStep(book, m, true);
    CHECK(o.baseline && o.n_new == 0 && book.baseline);
    o = NoticeStep(book, m, true);
    CHECK(!o.baseline && o.n_new == 0);
    // Order 39 starts: one 'undertaken', once.
    Msg n = m;
    n.orders[2] = {320, 39, true};
    n.n_orders = 3;
    SortOrders(n.orders, n.n_orders);
    o = NoticeStep(book, n, true);
    CHECK(o.n_new == 1 && o.fresh[0].id == 320 && o.fresh[0].order_no == 39);
    CHECK(NoticeStep(book, n, true).n_new == 0);
    // A reconnect / reload: the same list again posts nothing (the book lives on).
    CHECK(NoticeStep(book, m, true).n_new == 0 && NoticeStep(book, n, true).n_new == 0);
    // Not in the world (a load): nothing; back in it with a new order: posted then.
    Msg p = n;
    p.orders[p.n_orders++] = {330, 40, true};
    CHECK(NoticeStep(book, p, false).n_new == 0);
    o = NoticeStep(book, p, true);
    CHECK(o.n_new == 1 && o.fresh[0].id == 330);
    // Completed: in his done list and seen running: once.
    Msg q = m;
    q.flags |= kFlagDone;
    q.n_done = 1;
    q.done[0] = 320;
    o = NoticeStep(book, q, true);
    CHECK(o.n_done == 1 && o.done[0] == 320);
    CHECK(NoticeStep(book, q, true).n_done == 0);
    // One she never saw running: no line.
    q.done[0] = 999;
    CHECK(NoticeStep(book, q, true).n_done == 0);
    // A load: more than kNoticeBurst new at once: none posted, all in the book.
    Msg l;
    l.flags = kFlagStory;
    l.n_orders = 3;
    for (int i = 0; i < 3; ++i) l.orders[i] = {static_cast<std::uint32_t>(500 + i), static_cast<std::uint16_t>(50 + i), true};
    o = NoticeStep(book, l, true);
    CHECK(o.n_new == 0 && o.skipped == 3);
    CHECK(NoticeStep(book, l, true).n_new == 0 && NoticeStep(book, l, true).skipped == 0);
    // No story state: nothing.
    CHECK(NoticeStep(book, Msg{}, true).n_new == 0);
    // A completion already in the first list she sees: not posted (old news).
    NoticeBook b2;
    Msg r = Sample();
    r.flags |= kFlagDone;
    r.n_done = 1;
    r.done[0] = 60;
    o = NoticeStep(b2, r, true);
    CHECK(o.baseline && o.n_done == 0);
    CHECK(NoticeStep(b2, r, true).n_done == 0);
    // The timer hold's notice (round 40: a line, no banner).
    char t[120];
    TimerHoldNotice("Taylor", 2, t, sizeof(t));
    CHECK(std::strcmp(t, "Taylor runs Order 2's timer: yours waits for theirs") == 0);
    TimerHoldNotice(nullptr, 0, t, sizeof(t));
    CHECK(std::strcmp(t, "The host runs this order's timer: yours waits for theirs") == 0);
}

// Round 39 (G46): the order timers: the census list, the wire, the clock text, the hold and the sync decisions.
Timer MT(std::uint32_t mission, int id, int state, float limit, float elapsed, std::uint8_t display = kDisplayDown) {
    Timer t;
    t.kind = kTimerMission;
    t.mission = mission;
    t.id = id;
    t.state = static_cast<std::int8_t>(state);
    t.display = display;
    t.limit = limit;
    t.elapsed = elapsed;
    return t;
}
void TestTimers() {
    // The census: idle and unknown kinds are left out; sorted (mission ones first, by mission, id); a full list keeps the
    // mission and running ones.
    Msg m;
    m.flags = kFlagStory | kFlagTimers;
    CHECK(!AddTimer(m, MT(50, 1, kTimerIdle, 600, 0)));
    Timer odd = MT(50, 1, kTimerRun, 600, 0);
    odd.kind = 9;
    CHECK(!AddTimer(m, odd));
    Timer c;
    c.kind = kTimerCount;
    c.id = 0x1234;
    c.state = kTimerRun;
    c.elapsed = 3;
    CHECK(AddTimer(m, c));
    CHECK(AddTimer(m, MT(50, 2, kTimerRun, 600, 10)));
    CHECK(AddTimer(m, MT(20, 1, kTimerPause, 300, 5)));
    CHECK(m.n_timers == 3 && m.timers[0].mission == 20 && m.timers[1].mission == 50 && m.timers[2].kind == kTimerCount);
    CHECK(AddTimer(m, MT(70, 1, kTimerRun, 100, 1)));
    CHECK(m.n_timers == kMaxTimers);
    CHECK(AddTimer(m, MT(80, 1, kTimerRun, 100, 1)));  // a running mission timer beats the count timer
    CHECK(m.n_timers == kMaxTimers && m.timers[3].mission == 80);
    for (int i = 0; i < m.n_timers; ++i) CHECK(m.timers[i].kind == kTimerMission);
    CHECK(!AddTimer(m, MT(90, 1, kTimerPause, 100, 1)));  // the paused one at 20 ranks the same: no swap
    CHECK(TimerFor(m, 50, 2) && TimerFor(m, 50, 2)->elapsed == 10 && TimerFor(m, 50) && !TimerFor(m, 50, 7) && !TimerFor(m, 60));
    // The wire: timers round trip exactly; a change of state / limit / set is a change, the elapsed alone is not.
    FromSummary(m, Point13());
    m.flags |= kFlagTimers;
    std::uint8_t buf[kMaxSize];
    const std::size_t n = Encode(m, buf, sizeof(buf));
    CHECK(n == WireSize(m.n_orders, m.n_pieces, false, m.n_timers));
    Msg r;
    CHECK(Decode(buf, n, r) && r.n_timers == m.n_timers && SameTimers(m, r) && SameContent(m, r));
    for (int i = 0; i < m.n_timers; ++i) CHECK(r.timers[i].elapsed == m.timers[i].elapsed && r.timers[i].id == m.timers[i].id);
    Msg e = r;
    e.timers[1].elapsed += 5;
    CHECK(SameTimers(e, r));
    e.timers[1].state = kTimerPause;
    CHECK(!SameTimers(e, r) && !SameContent(e, r));
    e = r;
    e.timers[0].limit = 1;
    CHECK(!SameTimers(e, r));
    // Timers without the story flag are refused.
    Msg ns = m;
    ns.flags = kFlagTimers;
    ns.n_orders = 0;
    const std::size_t n2 = Encode(ns, buf, sizeof(buf));
    CHECK(n2 > 0 && !Decode(buf, n2, r));
    // The clock: counted on by the message's age while it runs, never past the limit; paused stays.
    const Timer run = MT(50, 1, kTimerRun, 600, 100);
    CHECK(ElapsedNow(run, 1500) == 101.5 && LeftNow(run, 1500) == 498.5);
    CHECK(LeftNow(run, 1e9) == 0 && ElapsedNow(run, 1e9) == 600);
    CHECK(ElapsedNow(MT(50, 1, kTimerPause, 600, 100), 5000) == 100);
    CHECK(LeftNow(MT(50, 1, kTimerRun, 0, 100), 0) == -1);
    char t[64];
    TimerText(run, 0, t, sizeof(t));
    CHECK(std::strcmp(t, "8:20 left") == 0);
    TimerText(MT(50, 1, kTimerPause, 600, 100.5f), 0, t, sizeof(t));
    CHECK(std::strcmp(t, "8:20 left (paused)") == 0);
    TimerText(MT(50, 1, kTimerEnded, 600, 600), 0, t, sizeof(t));
    CHECK(std::strcmp(t, "time up") == 0);
    TimerText(MT(50, 1, kTimerRun, 600, 65, kDisplayUp), 0, t, sizeof(t));
    CHECK(std::strcmp(t, "1:05") == 0);
    FormatClock(3725, false, t, sizeof(t));
    CHECK(std::strcmp(t, "1:02:05") == 0);
    char big[400];
    Msg one;
    one.flags = kFlagStory | kFlagTimers;
    CHECK(AddTimer(one, MT(50, 1, kTimerRun, 600, 100)));
    FormatTimers(one, big, sizeof(big));
    CHECK(std::strcmp(big, "id 50 timer #1 500.0 s of 600 s left (running, count down)") == 0);
    one.n_timers = 0;
    FormatTimers(one, big, sizeof(big));
    CHECK(std::strcmp(big, "none") == 0);
    one.flags = kFlagStory;
    FormatTimers(one, big, sizeof(big));
    CHECK(std::strcmp(big, "not read") == 0);

    // The hold: only a running timer at its limit with no other change asked ends; held while the host leads the order and
    // his copy has not ended.
    CHECK(WouldEnd(kTimerRun, 0, 600, 600.0) && WouldEnd(kTimerRun, 0x40, 600, 601.0));
    CHECK(!WouldEnd(kTimerRun, 0, 600, 599.9) && !WouldEnd(kTimerPause, 0, 600, 600.0) && !WouldEnd(kTimerRun, 0, 0, 1.0));
    CHECK(!WouldEnd(kTimerRun, kAskPause, 600, 600.0) && !WouldEnd(kTimerRun, kAskStandby, 600, 600.0) && !WouldEnd(kTimerRun, kAskEnd, 600, 600.0));
    CHECK(LedRecently(1000, 1000) && LedRecently(21000, 1000) && !LedRecently(21001, 1000) && !LedRecently(1000, 0) && !LedRecently(500, 1000));
    TimerHoldIn h;
    h.on = h.would_end = h.host_leads = true;
    CHECK(TimerHold(h));
    h.host_has = true;
    h.host_state = kTimerRun;
    CHECK(TimerHold(h));
    h.host_state = kTimerEnded;
    CHECK(!TimerHold(h));  // his ended too: hers may end
    h.host_state = kTimerStandby;  // after his end his game may put it back to stand-by: his time left decides
    h.host_left = 0;
    CHECK(!TimerHold(h));
    h.host_left = 0.04;
    CHECK(!TimerHold(h));
    h.host_left = 3;
    CHECK(TimerHold(h));
    h.host_left = -1;  // his has no limit: held
    CHECK(TimerHold(h));
    h.host_has = false;
    h.host_left = 0;  // not his timer: his time left means nothing
    CHECK(TimerHold(h));
    h.host_has = true;
    h.host_state = kTimerRun;
    h.on = false;
    CHECK(!TimerHold(h));
    h.on = true;
    h.host_leads = false;
    CHECK(!TimerHold(h));
    h.host_leads = true;
    h.would_end = false;
    CHECK(!TimerHold(h));

    // The sync: her copy follows his.
    TimerSyncIn s;
    s.on = s.host_leads = s.host_has = true;
    s.host = MT(50, 1, kTimerRun, 600, 300);
    s.host_age_ms = 400;  // his elapsed now 300.4
    s.her = MT(50, 1, kTimerRun, 600, 280);  // her game loaded the save 20 s later
    s.now_ms = 100000;
    TimerSyncOut o = TimerSync(s);
    CHECK(o.act == SyncAct::correct && o.his_elapsed > 300.39 && o.his_elapsed < 300.41 && o.diff < -20.39 && o.diff > -20.41);
    s.her.elapsed = 300.6f;  // within 0.5 s
    o = TimerSync(s);
    CHECK(o.act == SyncAct::match);
    s.her.elapsed = 310;  // hers ahead (less left): set back too
    CHECK(TimerSync(s).act == SyncAct::correct);
    s.last_set_ms = 97000;  // 3 s ago
    CHECK(TimerSync(s).act == SyncAct::wait_gap);
    s.last_set_ms = 95000;  // 5 s ago
    CHECK(TimerSync(s).act == SyncAct::correct);
    s.host.elapsed = 598.5f;  // his end within 2 s: left to the hold
    CHECK(TimerSync(s).act == SyncAct::near_end);
    s.host.elapsed = 300;
    s.her.limit = 300;  // another resource
    CHECK(TimerSync(s).act == SyncAct::limit_differs);
    s.her.limit = 600;
    s.her.state = kTimerPause;
    CHECK(TimerSync(s).act == SyncAct::state_differs);
    s.her.state = kTimerRun;
    s.host.state = kTimerEnded;
    s.her.state = kTimerEnded;
    CHECK(TimerSync(s).act == SyncAct::state_differs);  // an ended timer is never set
    s.host.state = s.her.state = kTimerPause;  // both paused: no age counted, still follows
    s.host_age_ms = 5000;
    o = TimerSync(s);
    CHECK(o.act == SyncAct::correct && o.his_elapsed == 300);
    s.host.state = s.her.state = kTimerRun;
    s.host_leads = false;
    CHECK(TimerSync(s).act == SyncAct::not_led);
    s.host_leads = true;
    s.host_has = false;
    CHECK(TimerSync(s).act == SyncAct::no_host);
    s.host_has = true;
    s.her.kind = kTimerCount;
    CHECK(TimerSync(s).act == SyncAct::kind_differs);
    s.her.kind = kTimerMission;
    s.on = false;
    o = TimerSync(s);
    CHECK(o.act == SyncAct::off && o.his_elapsed == 305 && o.diff == 5);  // off: still the numbers for the log line (5 s old, running)
    CHECK(std::strcmp(SyncActName(SyncAct::match), "match") == 0 && std::strcmp(SyncActName(SyncAct::correct), "set to his") == 0);
}

}  // namespace

// ---------------------------------------------------------------- round 40 (M6 G51-G53): the host's story cargo
void TestCargo() {
    Msg m = Sample();
    m.flags |= kFlagCargo;
    m.n_cargo = 2;
    m.cargo[0] = Cargo{506360244u, 30, 77, kCargoBodyBag, kCargoGone};
    m.cargo[1] = Cargo{1382690150u, 0, 7831, kCargoLiving, kCargoCarried};
    std::uint8_t b[kMaxSize] = {};
    const std::size_t n = Encode(m, b, sizeof(b));
    CHECK(n == WireSize(2, 2, false, -1, -1, 2) && n == 48 + 4 + 24);
    CHECK(b[48] == 2 && b[49] == 0 && b[50] == 0 && b[51] == 0);
    Msg r;
    CHECK(Decode(b, n, r) && SameContent(m, r) && SameCargo(m, r));
    CHECK(r.n_cargo == 2 && r.cargo[0].code == 506360244u && r.cargo[0].mission == 30 && r.cargo[0].index == 77 &&
          r.cargo[0].kind == kCargoBodyBag && r.cargo[0].state == kCargoGone && r.cargo[1].index == 7831);
    auto bad = [&](std::size_t at, std::uint8_t v) {
        std::uint8_t d[kMaxSize];
        std::memcpy(d, b, n);
        d[at] = v;
        Msg x;
        return !Decode(d, n, x);
    };
    CHECK(bad(48, 3));               // count and size disagree
    CHECK(bad(48, 5));               // too many
    CHECK(bad(49, 1));               // pad
    CHECK(bad(52 + 10, 0) && bad(52 + 10, 4));  // kind
    CHECK(bad(52 + 11, 0) && bad(52 + 11, 4));  // state
    {
        std::uint8_t d[kMaxSize];
        std::memcpy(d, b, n);
        std::memset(d + 52, 0, 4);  // NameCode 0
        CHECK(!Decode(d, n, r));
        std::memcpy(d, b, n);
        d[5] = static_cast<std::uint8_t>(d[5] & ~kFlagStory);  // the cargo is a world's
        d[9] = 0;
        CHECK(!Decode(d, n, r));
    }
    // a change of the cargo is news; without the flag the bytes are not there
    Msg x = m;
    x.cargo[1].state = kCargoDropped;
    CHECK(!SameContent(x, m) && !SameCargo(x, m));
    x = m;
    x.flags = static_cast<std::uint8_t>(x.flags & ~kFlagCargo);
    CHECK(Encode(x, b, sizeof(b)) == WireSize(2, 2) && !SameContent(x, m));
    x = m;
    x.n_cargo = 5;
    CHECK(Encode(x, b, sizeof(b)) == 0);
    // the largest: every block, 356 bytes, the link's kOrdersMax
    Msg big;
    big.flags = kFlagStory | kFlagPieces | kFlagProgress | kFlagTimers | kFlagDone | kFlagCargo;
    big.n_orders = kMaxOrders;
    big.n_pieces = kMaxPieces;
    big.n_timers = kMaxTimers;
    for (int i = 0; i < kMaxTimers; ++i) big.timers[i].kind = kTimerCount, big.timers[i].limit = 1;
    big.n_done = kMaxDone;
    for (int i = 0; i < kMaxDone; ++i) big.done[i] = 1u + static_cast<std::uint32_t>(i);
    big.n_cargo = kMaxCargo;
    for (int i = 0; i < kMaxCargo; ++i) big.cargo[i] = Cargo{100u + static_cast<std::uint32_t>(i), 270, static_cast<std::uint16_t>(i), kCargoBomb, kCargoCarried};
    std::uint8_t g[kMaxSize] = {};
    CHECK(Encode(big, g, sizeof(g)) == kMaxSize && kMaxSize == 356);
    CHECK(Decode(g, kMaxSize, r) && SameContent(big, r) && r.n_cargo == kMaxCargo && r.cargo[3].code == 103u);
    char t[400];
    FormatCargo(m, t, sizeof(t));
    CHECK(std::strcmp(t, "body bag 506360244 (#77, order 30) gone; living cargo 1382690150 (#7831, order 0) carried") == 0);
    FormatCargo(Sample(), t, sizeof(t));
    CHECK(std::strcmp(t, "not sent") == 0);
    FormatCargo(m, t, 12);
    CHECK(std::strlen(t) == 11);
}

void TestCargoTrack() {
    CargoTrack t;
    CargoSeen s[4];
    // not held yet: not tracked
    s[0] = CargoSeen{506360244u, 30, 77, kCargoBodyBag, false};
    CHECK(CargoStep(t, s, 1, true, 1000) == 0 && t.n == 0);
    // held: carried
    s[0].held = true;
    s[1] = CargoSeen{555u, 270, 90, kCargoBomb, true};
    CHECK(CargoStep(t, s, 2, true, 2000) == 0 && t.n == 2);
    Msg m;
    m.flags = kFlagStory;
    CargoFill(t, m, true);
    CHECK((m.flags & kFlagCargo) && m.n_cargo == 2 && m.cargo[0].state == kCargoCarried && m.cargo[1].state == kCargoCarried);
    CargoFill(t, m, false);  // an older guest
    CHECK(!(m.flags & kFlagCargo) && m.n_cargo == 0);
    Msg nostory;
    CargoFill(t, nostory, true);
    CHECK(!(nostory.flags & kFlagCargo));
    // the body bag put down: dropped (still in its slot)
    s[0].held = false;
    CHECK(CargoStep(t, s, 2, true, 3000) == 0);
    CargoFill(t, m, true);
    CHECK(m.n_cargo == 2 && m.cargo[0].code == 555u && m.cargo[0].state == kCargoCarried && m.cargo[1].state == kCargoDropped);
    // the bomb gone (its slot empty): gone, first in the message
    CHECK(CargoStep(t, s, 1, true, 4000) == 1);
    CargoFill(t, m, true);
    CHECK(m.n_cargo == 2 && m.cargo[0].code == 555u && m.cargo[0].state == kCargoGone && m.cargo[1].state == kCargoDropped);
    // the slot reused by another piece (another code): the body bag gone too
    s[0].code = 999u;
    CHECK(CargoStep(t, s, 1, true, 5000) == 1);
    // the gone ones ride kCargoKeepMs, then are forgotten
    CHECK(CargoStep(t, s, 0, true, 4000 + kCargoKeepMs) == 0 && t.n == 2);
    CHECK(CargoStep(t, s, 0, true, 4001 + kCargoKeepMs) == 0 && t.n == 1);
    CHECK(CargoStep(t, s, 0, true, 5001 + kCargoKeepMs) == 0 && t.n == 0);
    // a load (more than kCargoBurst at once): forgotten silently
    CargoSeen h[3] = {{1u, 0, 1, kCargoBomb, true}, {2u, 0, 2, kCargoBomb, true}, {3u, 0, 3, kCargoBodyBag, true}};
    CHECK(CargoStep(t, h, 3, true, 10000) == 0 && t.n == 3);
    CHECK(CargoStep(t, h, 0, true, 11000) == 0 && t.n == 0);
    // no story state (the title, a load): starts over
    CHECK(CargoStep(t, h, 3, true, 12000) == 0 && t.n == 3);
    CHECK(CargoStep(t, nullptr, 0, false, 13000) == 0 && t.n == 0);
    // never more than kSlots; unknown kinds and code 0 are not tracked
    CargoSeen many[12];
    for (int i = 0; i < 12; ++i) many[i] = CargoSeen{100u + static_cast<std::uint32_t>(i), 0, static_cast<std::uint16_t>(i), kCargoLiving, true};
    many[0].kind = 0;
    many[1].code = 0;
    CHECK(CargoStep(t, many, 12, true, 14000) == 0 && t.n == CargoTrack::kSlots);
    // the guest: a line per change, the notice for a gone body bag or bomb only
    CargoHeard hd;
    Cargo c{555u, 270, 90, kCargoBomb, kCargoCarried};
    CHECK(CargoNews(hd, c) && !CargoNews(hd, c));
    CHECK(!CargoNotice(c));
    c.state = kCargoGone;
    CHECK(CargoNews(hd, c) && CargoNotice(c) && !CargoNews(hd, c));
    Cargo l{7u, 0, 1, kCargoLiving, kCargoGone};
    CHECK(!CargoNotice(l));
    Cargo bb{8u, 30, 2, kCargoBodyBag, kCargoGone};
    CHECK(CargoNotice(bb));
    char t2[96];
    CargoNoticeText(c, "Fragile", t2, sizeof(t2));
    CHECK(std::strcmp(t2, "Fragile disposed of the bomb") == 0);
    CargoNoticeText(bb, "", t2, sizeof(t2));
    CHECK(std::strcmp(t2, "The host disposed of the body bag") == 0);
    for (int i = 0; i < 20; ++i) CHECK(CargoNews(hd, Cargo{1000u + static_cast<std::uint32_t>(i), 0, 3, kCargoBomb, kCargoCarried}));
    CHECK(hd.n == CargoHeard::kSlots);
    CHECK(std::strcmp(CargoKindName(kCargoLiving), "living cargo") == 0 && std::strcmp(CargoStateName(kCargoDropped), "put down") == 0);
}

int main() {
    TestCargo();
    TestCargoTrack();
    TestRoundTrip();
    TestStrict();
    TestFromSummary();
    TestChange();
    TestTiming();
    TestFormat();
    TestLocText();
    TestProgress();
    TestHiddenAndDone();
    TestDoneTrack();
    TestTrack();
    TestGuestOrderGate();
    TestNotices();
    TestTimers();
    std::printf("order_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
