// Round 39 (M5 G40 phase 1): the host's orders relayed to the guest, the pure part. ORD1 is a small reliable message (link
// channel 6, split out by its magic like SOD1 / BST1) the host sends at 1 Hz and on a change: the orders in progress as
// 'story 0' reads them (storyrules::Summary progress_*: the Order No., main / sub, the mission id; the G29 record pick) and
// the NameCodes of the order pieces Sam carries (the baggage array, held = 1 with a mission). The guest logs it (no panel:
// removed at the user's request, native UI only); its follow wait, progress and orders feed her follow and holds, and
// (round 40) her native order list: each order's hidden bit (the cuff's show / hide) is mirrored onto her own copy, and an
// order newly in progress or just completed is a line in her game's own info log. Only a game that says kCapOrders in its
// SCN1 HELLO is sent one (an older build's link drops an unknown magic, but no ORD1 goes to it anyway). No game memory, no
// Windows: unit-tested in tests/order_rules_tests.cpp; the game side is order_relay.cpp.
//
// Wire (little-endian, strict size): "ORD1" | u8 version 1 | u8 flags | u16 seq | u8 episode (0xFF unknown) | u8 orders n
// (<= 6) | u8 pieces m (<= 16) | u8 0 | u32 done_crc | n x {u32 mission id, u16 Order No., u8 main 1 / sub 0, u8 order bits
// (round 40: 1 hidden, 2 the hidden bit was read; 0 from an older build)} | m x {u32 NameCode, u32 mission id (0 unknown)}
// [| u32 progress crc | u16 stars | u16 joined: with kFlagProgress only] [| u8 timers t (<= 4) | u8 0 | u16 0 | t x {u32
// mission id (0 none), i32 timer id, u8 kind, i8 state, u8 display, u8 0, f32 limit s, f32 elapsed s}: with kFlagTimers only
// (round 39, G46)] [| u8 done d (<= 4) | u8 0 | u16 0 | d x u32 mission id: with kFlagDone only (round 40)] [| u8 cargo h
// (<= 4) | u8 0 | u16 0 | h x {u32 NameCode, u32 mission id (0 none), u16 baggage index, u8 kind (1 body bag, 2 bomb, 3 living
// cargo), u8 state (1 carried, 2 dropped, 3 gone)}: with kFlagCargo only (round 40, M6 G51-G53; only to a guest whose SCN1 HELLO
// has kCapCargo: an older decoder refuses the flag)]. Size 16 + 8n + 8m (+ 8) (+ 4 + 20t) (+ 4 + 4d) (+ 4 + 12h) (<= 356).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "story_rules.hpp"

namespace st::orderrules {

inline constexpr std::uint8_t kMagic[4] = {'O', 'R', 'D', '1'};
inline constexpr std::uint8_t kVersion = 1;
inline constexpr int kMaxOrders = storyrules::Summary::kMaxProgress, kMaxPieces = 16;
inline constexpr int kMaxTimers = 4, kMaxDone = 4;
inline constexpr std::size_t kFixed = 16, kOrderSize = 8, kPieceSize = 8, kProgressSize = 8, kTimersHead = 4, kTimerSize = 20,
                             kDoneHead = 4, kDoneSize = 4, kCargoHead = 4, kCargoSize = 12,
                             kMaxSize = kFixed + kOrderSize * kMaxOrders + kPieceSize * kMaxPieces + kProgressSize + kTimersHead +
                                        kTimerSize * kMaxTimers + kDoneHead + kDoneSize * kMaxDone + kCargoHead + kCargoSize * 4;
inline constexpr int kMaxCargo = 4;
// kFlagStory: the host read its story state (in a world); without it the order list means nothing. kFlagPieces: the host read
// its baggage array; kFlagPiecesCut: it held more order pieces than kMaxPieces (the list is the first ones, sorted).
// kFlagFollowWait (round 39, G42): the host's story follow waits for his save of a new story (coop::StoryFollowWaiting): the
// guest's banner "Waiting for <host> to save". kFlagProgress (round 39, G44): the host read his world progress
// (story::ReadProgress: storyrules::Progress); its crc, stars and joined Q-pid units trail the pieces (the guest's story
// follow verify compares hers with it). kFlagTimers (round 39, G46): the host read his order timers (order_timers.cpp: the
// mission event timers of DSMissionSystem +0x50 and the scene count timers of the game manager +0x480); they trail the world
// progress (the guest's log and her timer hold read each one's time left, counted on from the message's age while it runs).
// kFlagCargo (round 40, M6 G51-G53): the host's story cargo (body bags, bombs, living cargo: cargorules::StoryOf) his Sam
// carries, put down, or lost in the last kCargoKeepMs (CargoTrack): the guest's 'disposed' line;
// kFlagDone (round 40): the orders that left the host's in-progress list as completed in the last kDoneKeepMs (DoneTrack);
// they trail the timers (the guest's 'Order completed' info-log line).
enum Flag : std::uint8_t {
    kFlagStory = 1,
    kFlagPieces = 2,
    kFlagPiecesCut = 4,
    kFlagFollowWait = 8,
    kFlagProgress = 16,
    kFlagTimers = 32,
    kFlagDone = 64,
    kFlagCargo = 128
};
inline constexpr std::uint8_t kFlagsKnown =
    kFlagStory | kFlagPieces | kFlagPiecesCut | kFlagFollowWait | kFlagProgress | kFlagTimers | kFlagDone | kFlagCargo;
// Round 40: an order's bits (its last wire byte): kOrderHidden the order is hidden from the HUD (DSMissionInfo +0x30 bit 19,
// the cuff order list's show / hide), kOrderHiddenRead the host read that bit (without it the guest leaves hers alone).
enum OrderBit : std::uint8_t { kOrderHidden = 1, kOrderHiddenRead = 2 };
inline constexpr std::uint8_t kOrderBitsKnown = kOrderHidden | kOrderHiddenRead;
inline constexpr std::uint8_t kNoEpisode = 0xFF;

struct Order {
    std::uint32_t id = 0;        // the mission id (the 'story 0' id)
    std::uint16_t order_no = 0;  // the Order No. (+0x40 of the mission resource)
    bool main = false;
    bool hidden = false;       // round 40: hidden from the HUD (the cuff's show / hide), when hidden_read
    bool hidden_read = false;  // round 40: the host read the hidden bit
};
struct Piece {
    std::uint32_t code = 0;     // the baggage item's NameCode
    std::uint32_t mission = 0;  // the order it belongs to (the baggage +0xB0 id), 0 unknown
};
// Round 39 (G46): one order timer. kTimerMission: a mission event timer (DSMissionEventTimerResource's timer: its mission id
// and EventTimerId; the game posts MsgMissionEventTimerNotify CountEnd when elapsed reaches limit); kTimerCount: a scene
// count timer (DSCountTimer: no mission, id = its hash resource's code, limit = TimeSeconds, 0 for a DSCountDynamicTimer).
// state: the timer's own (-1 not started, 0 running, 1 paused, 2 stand-by, 3 ended for a mission timer; the count timers'
// EDSCountTimerState: -1 none, 0 run, 1 pause, 2 stand-by). display: the resource's DisplayMethodType (0 none, 1 count down,
// 2 count up; a count timer 0).
enum TimerKind : std::uint8_t { kTimerMission = 1, kTimerCount = 2 };
enum TimerState : int { kTimerIdle = -1, kTimerRun = 0, kTimerPause = 1, kTimerStandby = 2, kTimerEnded = 3 };
enum TimerDisplay : std::uint8_t { kDisplayNone = 0, kDisplayDown = 1, kDisplayUp = 2 };
struct Timer {
    std::uint32_t mission = 0;  // the mission id ('story 0' id), 0 none (a count timer)
    std::int32_t id = 0;        // EventTimerId / the count timer's hash
    std::uint8_t kind = 0;      // TimerKind
    std::int8_t state = kTimerIdle;
    std::uint8_t display = kDisplayNone;
    float limit = 0;    // seconds (CountSeconds / TimeSeconds); 0 none
    float elapsed = 0;  // seconds counted so far
};
// Round 40 (M6 G51-G53): a story cargo piece of the host's (kFlagCargo). kind = cargorules::Story (1 body bag, 2 bomb, 3 living).
enum CargoKind : std::uint8_t { kCargoBodyBag = 1, kCargoBomb = 2, kCargoLiving = 3 };
enum CargoState : std::uint8_t { kCargoCarried = 1, kCargoDropped = 2, kCargoGone = 3 };
struct Cargo {
    std::uint32_t code = 0;     // the list item's NameCode
    std::uint32_t mission = 0;  // its order (0 none)
    std::uint16_t index = 0;    // the baggage array slot
    std::uint8_t kind = 0, state = 0;
};
struct Msg {
    std::uint8_t flags = 0;
    std::uint16_t seq = 0;
    int episode = -1;  // 0..15; -1 unknown
    std::uint32_t done_crc = 0;
    int n_orders = 0;
    Order orders[kMaxOrders] = {};
    int n_pieces = 0;
    Piece pieces[kMaxPieces] = {};
    // kFlagProgress (G44): the host's world progress (storyrules::Progress crc, stars, joined; 0xFFFF = 65535 or more)
    std::uint32_t progress_crc = 0;
    std::uint16_t stars = 0, joined = 0;
    // kFlagTimers (G46): the host's order timers (mission ones first, then by mission and id: SortTimers)
    int n_timers = 0;
    Timer timers[kMaxTimers] = {};
    // kFlagDone (round 40): the orders the host completed in the last kDoneKeepMs (newest first)
    int n_done = 0;
    std::uint32_t done[kMaxDone] = {};
    // kFlagCargo (round 40, M6): the host's story cargo (gone ones first, newest first; then carried, then dropped)
    int n_cargo = 0;
    Cargo cargo[kMaxCargo] = {};
};

namespace detail {
inline void P16(std::uint8_t* p, std::uint16_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v);
    p[1] = static_cast<std::uint8_t>(v >> 8);
}
inline void P32(std::uint8_t* p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline std::uint16_t G16(const std::uint8_t* p) noexcept { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
inline std::uint32_t G32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) | (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}
}  // namespace detail

inline bool IsOrders(const std::uint8_t* d, std::size_t n) noexcept { return d && n >= 4 && std::memcmp(d, kMagic, 4) == 0; }
inline std::size_t WireSize(int n_orders, int n_pieces, bool progress = false, int n_timers = -1, int n_done = -1, int n_cargo = -1) noexcept {
    return kFixed + kOrderSize * static_cast<std::size_t>(n_orders) + kPieceSize * static_cast<std::size_t>(n_pieces) +
           (progress ? kProgressSize : 0) + (n_timers >= 0 ? kTimersHead + kTimerSize * static_cast<std::size_t>(n_timers) : 0) +
           (n_done >= 0 ? kDoneHead + kDoneSize * static_cast<std::size_t>(n_done) : 0) +
           (n_cargo >= 0 ? kCargoHead + kCargoSize * static_cast<std::size_t>(n_cargo) : 0);
}
namespace detail {
inline void PF(std::uint8_t* p, float v) noexcept {
    std::uint32_t u;
    std::memcpy(&u, &v, 4);
    P32(p, u);
}
inline float GF(const std::uint8_t* p) noexcept {
    const std::uint32_t u = G32(p);
    float v;
    std::memcpy(&v, &u, 4);
    return v;
}
}  // namespace detail
inline std::uint16_t Clamp16(int v) noexcept { return static_cast<std::uint16_t>(v < 0 ? 0 : v > 0xFFFF ? 0xFFFF : v); }

// 0 when the message does not fit or a count is out of range.
inline std::size_t Encode(const Msg& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || m.n_orders < 0 || m.n_orders > kMaxOrders || m.n_pieces < 0 || m.n_pieces > kMaxPieces) return 0;
    const bool prog = (m.flags & kFlagProgress) != 0, tim = (m.flags & kFlagTimers) != 0, don = (m.flags & kFlagDone) != 0,
               car = (m.flags & kFlagCargo) != 0;
    if (tim && (m.n_timers < 0 || m.n_timers > kMaxTimers)) return 0;
    if (don && (m.n_done < 0 || m.n_done > kMaxDone)) return 0;
    if (car && (m.n_cargo < 0 || m.n_cargo > kMaxCargo)) return 0;
    const std::size_t size = WireSize(m.n_orders, m.n_pieces, prog, tim ? m.n_timers : -1, don ? m.n_done : -1, car ? m.n_cargo : -1);
    if (cap < size) return 0;
    std::memset(out, 0, size);
    std::memcpy(out, kMagic, 4);
    out[4] = kVersion;
    out[5] = static_cast<std::uint8_t>(m.flags & kFlagsKnown);
    detail::P16(out + 6, m.seq);
    out[8] = m.episode >= 0 && m.episode < storyrules::kEpisodeCount ? static_cast<std::uint8_t>(m.episode) : kNoEpisode;
    out[9] = static_cast<std::uint8_t>(m.n_orders);
    out[10] = static_cast<std::uint8_t>(m.n_pieces);
    detail::P32(out + 12, m.done_crc);
    std::uint8_t* p = out + kFixed;
    for (int i = 0; i < m.n_orders; ++i, p += kOrderSize) {
        detail::P32(p, m.orders[i].id);
        detail::P16(p + 4, m.orders[i].order_no);
        p[6] = m.orders[i].main ? 1 : 0;
        p[7] = m.orders[i].hidden_read ? static_cast<std::uint8_t>(kOrderHiddenRead | (m.orders[i].hidden ? kOrderHidden : 0)) : 0;
    }
    for (int i = 0; i < m.n_pieces; ++i, p += kPieceSize) {
        detail::P32(p, m.pieces[i].code);
        detail::P32(p + 4, m.pieces[i].mission);
    }
    if (prog) {
        detail::P32(p, m.progress_crc);
        detail::P16(p + 4, m.stars);
        detail::P16(p + 6, m.joined);
        p += kProgressSize;
    }
    if (tim) {
        p[0] = static_cast<std::uint8_t>(m.n_timers);
        p += kTimersHead;
        for (int i = 0; i < m.n_timers; ++i, p += kTimerSize) {
            const Timer& t = m.timers[i];
            detail::P32(p, t.mission);
            detail::P32(p + 4, static_cast<std::uint32_t>(t.id));
            p[8] = t.kind;
            p[9] = static_cast<std::uint8_t>(t.state);
            p[10] = t.display;
            detail::PF(p + 12, t.limit);
            detail::PF(p + 16, t.elapsed);
        }
    }
    if (don) {
        p[0] = static_cast<std::uint8_t>(m.n_done);
        p += kDoneHead;
        for (int i = 0; i < m.n_done; ++i, p += kDoneSize) detail::P32(p, m.done[i]);
    }
    if (car) {
        p[0] = static_cast<std::uint8_t>(m.n_cargo);
        p += kCargoHead;
        for (int i = 0; i < m.n_cargo; ++i, p += kCargoSize) {
            detail::P32(p, m.cargo[i].code);
            detail::P32(p + 4, m.cargo[i].mission);
            detail::P16(p + 8, m.cargo[i].index);
            p[10] = m.cargo[i].kind;
            p[11] = m.cargo[i].state;
        }
    }
    return size;
}

// Strict: the magic, version 1, no unknown flag, the counts in range, the size exactly theirs, the pads 0, main 0 / 1, the
// order bits known (hidden only when read), the done ids not 0, the cargo kinds and states known.
inline bool Decode(const std::uint8_t* d, std::size_t n, Msg& m) noexcept {
    m = Msg{};
    if (!IsOrders(d, n) || n < kFixed || d[4] != kVersion || (d[5] & ~kFlagsKnown) != 0 || d[11] != 0) return false;
    const int no = d[9], np = d[10];
    const bool prog = (d[5] & kFlagProgress) != 0, tim = (d[5] & kFlagTimers) != 0, don = (d[5] & kFlagDone) != 0,
               car = (d[5] & kFlagCargo) != 0;
    if (no > kMaxOrders || np > kMaxPieces) return false;
    int nt = -1, nd = -1, nc = -1;
    if (tim) {  // round 39 (G46): the timer count heads the trailing block
        const std::size_t at = WireSize(no, np, prog);
        if (n < at + kTimersHead || d[at + 1] != 0 || d[at + 2] != 0 || d[at + 3] != 0 || d[at] > kMaxTimers) return false;
        nt = d[at];
    }
    if (don) {  // round 40: the done count heads the block after the timers
        const std::size_t at = WireSize(no, np, prog, nt);
        if (n < at + kDoneHead || d[at + 1] != 0 || d[at + 2] != 0 || d[at + 3] != 0 || d[at] > kMaxDone) return false;
        nd = d[at];
    }
    if (car) {  // round 40 (M6): the cargo count heads the block after the done list
        const std::size_t at = WireSize(no, np, prog, nt, nd);
        if (n < at + kCargoHead || d[at + 1] != 0 || d[at + 2] != 0 || d[at + 3] != 0 || d[at] > kMaxCargo) return false;
        nc = d[at];
    }
    if (n != WireSize(no, np, prog, nt, nd, nc)) return false;
    if (d[8] != kNoEpisode && d[8] >= storyrules::kEpisodeCount) return false;
    Msg r;
    r.flags = d[5];
    r.seq = detail::G16(d + 6);
    r.episode = d[8] == kNoEpisode ? -1 : d[8];
    r.done_crc = detail::G32(d + 12);
    r.n_orders = no;
    r.n_pieces = np;
    const std::uint8_t* p = d + kFixed;
    for (int i = 0; i < no; ++i, p += kOrderSize) {
        if (p[6] > 1 || (p[7] & ~kOrderBitsKnown) != 0 || ((p[7] & kOrderHidden) && !(p[7] & kOrderHiddenRead))) return false;
        r.orders[i].id = detail::G32(p);
        r.orders[i].order_no = detail::G16(p + 4);
        r.orders[i].main = p[6] == 1;
        r.orders[i].hidden_read = (p[7] & kOrderHiddenRead) != 0;
        r.orders[i].hidden = (p[7] & kOrderHidden) != 0;
    }
    for (int i = 0; i < np; ++i, p += kPieceSize) {
        r.pieces[i].code = detail::G32(p);
        r.pieces[i].mission = detail::G32(p + 4);
    }
    if (prog) {
        r.progress_crc = detail::G32(p);
        r.stars = detail::G16(p + 4);
        r.joined = detail::G16(p + 6);
        if (!(r.flags & kFlagStory)) return false;  // the world progress is a world's (read with the story)
        p += kProgressSize;
    }
    if (tim) {
        if (!(r.flags & kFlagStory)) return false;  // the timers are a world's too
        r.n_timers = nt;
        p += kTimersHead;
        for (int i = 0; i < nt; ++i, p += kTimerSize) {
            Timer& t = r.timers[i];
            t.mission = detail::G32(p);
            t.id = static_cast<std::int32_t>(detail::G32(p + 4));
            t.kind = p[8];
            t.state = static_cast<std::int8_t>(p[9]);
            t.display = p[10];
            t.limit = detail::GF(p + 12);
            t.elapsed = detail::GF(p + 16);
            if ((t.kind != kTimerMission && t.kind != kTimerCount) || p[11] != 0 || t.state < kTimerIdle || t.state > kTimerEnded ||
                t.display > kDisplayUp || !(t.limit >= 0.0f) || !(t.elapsed >= 0.0f) || t.limit > 1e7f || t.elapsed > 1e7f)
                return false;  // also NaN
        }
    }
    if (don) {
        if (!(r.flags & kFlagStory)) return false;  // the done list is a world's too
        r.n_done = nd;
        p += kDoneHead;
        for (int i = 0; i < nd; ++i, p += kDoneSize) {
            r.done[i] = detail::G32(p);
            if (!r.done[i]) return false;
        }
    }
    if (car) {
        if (!(r.flags & kFlagStory)) return false;  // the cargo is a world's too
        r.n_cargo = nc;
        p += kCargoHead;
        for (int i = 0; i < nc; ++i, p += kCargoSize) {
            Cargo& c = r.cargo[i];
            c.code = detail::G32(p);
            c.mission = detail::G32(p + 4);
            c.index = detail::G16(p + 8);
            c.kind = p[10];
            c.state = p[11];
            if (!c.code || c.kind < kCargoBodyBag || c.kind > kCargoLiving || c.state < kCargoCarried || c.state > kCargoGone) return false;
        }
    }
    if (!(r.flags & kFlagStory) && no != 0) return false;  // no story state, no orders
    m = r;
    return true;
}

// The orders in their logged order: the main ones first, then by Order No., then by id (the mission list has Order 6 (sub)
// before Order 5 (main) at story point 13, run 20261204-042915).
inline void SortOrders(Order* o, int n) noexcept {
    auto before = [](const Order& a, const Order& b) noexcept {
        if (a.main != b.main) return a.main;
        if (a.order_no != b.order_no) return a.order_no < b.order_no;
        return a.id < b.id;
    };
    for (int i = 1; i < n; ++i) {
        const Order v = o[i];
        int j = i - 1;
        while (j >= 0 && before(v, o[j])) {
            o[j + 1] = o[j];
            --j;
        }
        o[j + 1] = v;
    }
}

// The orders part of a message from the host's summary, sorted (SortOrders). An id that does not fit 32 bits (none in the
// game: the ids are small) or is 0 is left out.
inline void FromSummary(Msg& m, const storyrules::Summary& s) noexcept {
    m.n_orders = 0;
    m.episode = -1;
    m.done_crc = 0;
    m.flags = static_cast<std::uint8_t>(m.flags & ~kFlagStory);
    if (!s.valid) return;
    m.flags |= kFlagStory;
    m.episode = s.episode >= 0 && s.episode < storyrules::kEpisodeCount ? s.episode : -1;
    m.done_crc = s.done_crc;
    for (int i = 0; i < s.progress_count && i < storyrules::Summary::kMaxProgress && m.n_orders < kMaxOrders; ++i) {
        const std::uint64_t id = s.progress_id[i];
        if (!id || id > 0xFFFFFFFFull) continue;
        Order& o = m.orders[m.n_orders++];
        o.id = static_cast<std::uint32_t>(id);
        o.order_no = s.progress_order[i] > 0 && s.progress_order[i] <= 0xFFFF ? static_cast<std::uint16_t>(s.progress_order[i]) : 0;
        o.main = s.progress_main[i];
    }
    SortOrders(m.orders, m.n_orders);
}

// The baggage +0xB0 value as the wire's mission id: a small id, else 0 (unknown).
inline std::uint32_t PieceMissionId(std::uint64_t raw) noexcept { return raw <= 0xFFFFFFFFull ? static_cast<std::uint32_t>(raw) : 0; }

// The pieces in a stable order (by mission, then NameCode), so the baggage array's slot order does not read as a change.
inline void SortPieces(Piece* p, int n) noexcept {
    for (int i = 1; i < n; ++i) {
        const Piece v = p[i];
        int j = i - 1;
        while (j >= 0 && (p[j].mission > v.mission || (p[j].mission == v.mission && p[j].code > v.code))) {
            p[j + 1] = p[j];
            --j;
        }
        p[j + 1] = v;
    }
}
// Adds a piece (kept sorted); false when the list is full (the caller sets kFlagPiecesCut).
inline bool AddPiece(Msg& m, std::uint32_t code, std::uint32_t mission) noexcept {
    if (m.n_pieces >= kMaxPieces) return false;
    m.pieces[m.n_pieces].code = code;
    m.pieces[m.n_pieces].mission = mission;
    ++m.n_pieces;
    SortPieces(m.pieces, m.n_pieces);
    return true;
}

inline bool SameOrders(const Msg& a, const Msg& b) noexcept {
    if ((a.flags & kFlagStory) != (b.flags & kFlagStory) || a.n_orders != b.n_orders) return false;
    for (int i = 0; i < a.n_orders; ++i)
        if (a.orders[i].id != b.orders[i].id || a.orders[i].order_no != b.orders[i].order_no || a.orders[i].main != b.orders[i].main ||
            a.orders[i].hidden_read != b.orders[i].hidden_read || (a.orders[i].hidden_read && a.orders[i].hidden != b.orders[i].hidden))
            return false;
    return true;
}
// Round 40: the done list as sent (none = the same when both lack it).
inline bool SameDone(const Msg& a, const Msg& b) noexcept {
    if ((a.flags & kFlagDone) != (b.flags & kFlagDone)) return false;
    if (!(a.flags & kFlagDone)) return true;
    if (a.n_done != b.n_done) return false;
    for (int i = 0; i < a.n_done; ++i)
        if (a.done[i] != b.done[i]) return false;
    return true;
}
// Round 39 (G44): the world progress as sent (none = the same when both lack it).
inline bool SameProgress(const Msg& a, const Msg& b) noexcept {
    if ((a.flags & kFlagProgress) != (b.flags & kFlagProgress)) return false;
    return !(a.flags & kFlagProgress) || (a.progress_crc == b.progress_crc && a.stars == b.stars && a.joined == b.joined);
}
inline bool SamePieces(const Msg& a, const Msg& b) noexcept {
    if ((a.flags & (kFlagPieces | kFlagPiecesCut)) != (b.flags & (kFlagPieces | kFlagPiecesCut)) || a.n_pieces != b.n_pieces) return false;
    for (int i = 0; i < a.n_pieces; ++i)
        if (a.pieces[i].code != b.pieces[i].code || a.pieces[i].mission != b.pieces[i].mission) return false;
    return true;
}
// ---------------------------------------------------------------- round 39 (G46): the order timers
// The timers in a stable order: the mission ones first (by mission, then timer id), then the count timers (by id).
inline bool TimerBefore(const Timer& a, const Timer& b) noexcept {
    if (a.kind != b.kind) return a.kind < b.kind;
    if (a.mission != b.mission) return a.mission < b.mission;
    return a.id < b.id;
}
inline void SortTimers(Timer* t, int n) noexcept {
    for (int i = 1; i < n; ++i) {
        const Timer v = t[i];
        int j = i - 1;
        while (j >= 0 && TimerBefore(v, t[j])) {
            t[j + 1] = t[j];
            --j;
        }
        t[j + 1] = v;
    }
}
// The census keeps the timers that matter: a started one (not idle); when more than kMaxTimers, the mission ones and the
// running ones first (a full list drops the last in that order). false when it was dropped.
inline int TimerRank(const Timer& t) noexcept {
    return (t.kind == kTimerMission ? 0 : 2) + (t.state == kTimerRun ? 0 : 1);
}
inline bool AddTimer(Msg& m, const Timer& t) noexcept {
    if (t.state == kTimerIdle || (t.kind != kTimerMission && t.kind != kTimerCount)) return false;
    if (m.n_timers < kMaxTimers) {
        m.timers[m.n_timers++] = t;
        SortTimers(m.timers, m.n_timers);
        return true;
    }
    int worst = 0;
    for (int i = 1; i < m.n_timers; ++i)
        if (TimerRank(m.timers[i]) >= TimerRank(m.timers[worst])) worst = i;
    if (TimerRank(t) >= TimerRank(m.timers[worst])) return false;
    m.timers[worst] = t;
    SortTimers(m.timers, m.n_timers);
    return true;
}
// The timer set and each one's state, limit and display (not the elapsed time: it moves every frame, the 1 Hz beat carries it).
inline bool SameTimers(const Msg& a, const Msg& b) noexcept {
    if ((a.flags & kFlagTimers) != (b.flags & kFlagTimers) || a.n_timers != b.n_timers) return false;
    for (int i = 0; i < a.n_timers; ++i) {
        const Timer &x = a.timers[i], &y = b.timers[i];
        if (x.mission != y.mission || x.id != y.id || x.kind != y.kind || x.state != y.state || x.display != y.display || x.limit != y.limit)
            return false;
    }
    return true;
}
// The timer of mission `mission` with id `id` (id < 0: the mission's first) in m; nullptr when none.
inline const Timer* TimerFor(const Msg& m, std::uint32_t mission, std::int32_t id = -1) noexcept {
    if (!(m.flags & kFlagTimers)) return nullptr;
    for (int i = 0; i < m.n_timers; ++i)
        if (m.timers[i].kind == kTimerMission && m.timers[i].mission == mission && (id < 0 || m.timers[i].id == id)) return &m.timers[i];
    return nullptr;
}
// The elapsed time now: the sent value plus the message's age while the timer runs (the host's clock runs on between his
// 1 Hz beats), never past the limit (the host's game ends it there).
inline double ElapsedNow(const Timer& t, double age_ms) noexcept {
    double e = t.elapsed;
    if (t.state == kTimerRun && age_ms > 0) e += age_ms / 1000.0;
    if (t.limit > 0 && e > t.limit) e = t.limit;
    return e;
}
// Seconds left (limit - elapsed, >= 0); -1 when the timer has no limit.
inline double LeftNow(const Timer& t, double age_ms) noexcept {
    if (!(t.limit > 0)) return -1;
    const double l = static_cast<double>(t.limit) - ElapsedNow(t, age_ms);
    return l > 0 ? l : 0;
}
// "4:05" / "1:02:03" (whole seconds, rounded up while counting down so 0:00 means ended).
inline std::size_t FormatClock(double s, bool up, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    if (!(s > 0)) s = 0;
    long long v = static_cast<long long>(s);
    if (up && static_cast<double>(v) < s) ++v;
    const long long h = v / 3600, mnt = (v / 60) % 60, sec = v % 60;
    if (h) std::snprintf(out, cap, "%lld:%02lld:%02lld", h, mnt, sec);
    else std::snprintf(out, cap, "%lld:%02lld", mnt, sec);
    return std::strlen(out);
}
inline const char* TimerStateName(int state) noexcept {
    switch (state) {
        case kTimerIdle: return "not started";
        case kTimerRun: return "running";
        case kTimerPause: return "paused";
        case kTimerStandby: return "stand-by";
        case kTimerEnded: return "ended";
        default: return "?";
    }
}
// A timer's text for the log: "4:32 left" (a limit, unless it counts up), "12:05" (counting up), with " (paused)" /
// " (stand-by)"; "time up" once ended.
inline std::size_t TimerText(const Timer& t, double age_ms, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    char c[24];
    if (t.state == kTimerEnded) {
        std::snprintf(out, cap, "time up");
        return std::strlen(out);
    }
    const char* tail = t.state == kTimerPause ? " (paused)" : t.state == kTimerStandby ? " (stand-by)" : "";
    if (t.limit > 0 && t.display != kDisplayUp) {
        FormatClock(LeftNow(t, age_ms), true, c, sizeof(c));
        std::snprintf(out, cap, "%s left%s", c, tail);
    } else {
        FormatClock(ElapsedNow(t, age_ms), false, c, sizeof(c));
        std::snprintf(out, cap, "%s%s", c, tail);
    }
    return std::strlen(out);
}
// The log's list: "id 20 timer #1 287.4 s of 600 s left (running, count down); count timer 0x1234ABCD 12.0 s (running)" /
// "none" / "not read".
inline std::size_t FormatTimers(const Msg& m, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!(m.flags & kFlagTimers)) {
        std::snprintf(out, cap, "not read");
        return std::strlen(out);
    }
    if (!m.n_timers) {
        std::snprintf(out, cap, "none");
        return std::strlen(out);
    }
    std::size_t p = 0;
    for (int i = 0; i < m.n_timers && p + 1 < cap; ++i) {
        const Timer& t = m.timers[i];
        char head[64], body[96];
        if (t.kind == kTimerMission)
            std::snprintf(head, sizeof(head), "id %u timer #%d", static_cast<unsigned>(t.mission), static_cast<int>(t.id));
        else std::snprintf(head, sizeof(head), "count timer 0x%08X", static_cast<unsigned>(t.id));
        if (t.limit > 0)
            std::snprintf(body, sizeof(body), "%.1f s of %.0f s left (%s%s)", static_cast<double>(t.limit) - t.elapsed > 0 ? t.limit - t.elapsed : 0.0,
                          static_cast<double>(t.limit), TimerStateName(t.state),
                          t.display == kDisplayDown ? ", count down" : t.display == kDisplayUp ? ", count up" : "");
        else std::snprintf(body, sizeof(body), "%.1f s (%s, no limit)", static_cast<double>(t.elapsed), TimerStateName(t.state));
        const int k = std::snprintf(out + p, cap - p, "%s%s %s", i ? "; " : "", head, body);
        if (k < 0) break;
        p += static_cast<std::size_t>(k) < cap - p ? static_cast<std::size_t>(k) : cap - p - 1;
    }
    return std::strlen(out);
}

// What the host sends on (besides the 1 Hz beat) and the guest logs on: the orders, the pieces, the episode, the done CRC.
// Round 40 (M6): the same story cargo (kind, state, slot, code, order) in the same order.
inline bool SameCargo(const Msg& a, const Msg& b) noexcept {
    if ((a.flags & kFlagCargo) != (b.flags & kFlagCargo) || a.n_cargo != b.n_cargo) return false;
    for (int i = 0; i < a.n_cargo; ++i)
        if (a.cargo[i].code != b.cargo[i].code || a.cargo[i].mission != b.cargo[i].mission || a.cargo[i].index != b.cargo[i].index ||
            a.cargo[i].kind != b.cargo[i].kind || a.cargo[i].state != b.cargo[i].state)
            return false;
    return true;
}
inline bool SameContent(const Msg& a, const Msg& b) noexcept {
    return SameOrders(a, b) && SamePieces(a, b) && a.episode == b.episode && a.done_crc == b.done_crc &&
           (a.flags & kFlagFollowWait) == (b.flags & kFlagFollowWait) && SameProgress(a, b) && SameTimers(a, b) && SameDone(a, b) &&
           SameCargo(a, b);
}

// ---------------------------------------------------------------- round 39 (G46): the guest's timer hold
// The game's mission timer update (0x143356720) posts CountEnd (MsgMissionEventTimerNotify type 2, the order's graph fails
// or moves on) when, with no state change asked for, the running timer's elapsed (double +0x38, compared as a float)
// reaches its limit (float +0x30). The asked-for change is a bit of its flag byte ([+0x58]): 0x40 run, 0x20 pause, 0x10
// stand-by, 0x08 end; the highest asked-for one wins, so only 0x40 alone keeps a running timer running. A limit of 0 or less
// is never held (no countdown to hold).
inline constexpr std::uint8_t kAskPause = 0x20, kAskStandby = 0x10, kAskEnd = 0x08, kAskOtherThanRun = kAskPause | kAskStandby | kAskEnd;
inline bool WouldEnd(int state, std::uint8_t ask, float limit, double elapsed) noexcept {
    return state == kTimerRun && (ask & kAskOtherThanRun) == 0 && limit > 0.0f && static_cast<float>(elapsed) >= limit;
}
// The host leads an order while his fresh ORD1 lists it, and for kLedLingerMs after it left the list (his order completed or
// failed: his story follow brings that to her game; her timer must not fail the order first in the meantime).
inline constexpr double kLedLingerMs = 20000.0;
inline bool LedRecently(double now_ms, double last_listed_ms) noexcept {
    return last_listed_ms > 0 && now_ms >= last_listed_ms && now_ms - last_listed_ms <= kLedLingerMs;
}
struct TimerHoldIn {
    bool on = false;          // timer_hold=1, the guest of a running session in a world
    bool would_end = false;   // WouldEnd on her timer this frame
    bool host_leads = false;  // the mission is one of the host's orders in progress (his fresh ORD1; LedRecently)
    bool host_has = false;    // his ORD1 lists this timer
    int host_state = kTimerIdle;  // its state there
    double host_left = -1;    // its seconds left there now (LeftNow), -1 no limit
};
// Hold her timer's end (skip the update that would post it: her timer stays at its limit) while the host runs the order and
// his own copy of the timer has not ended: his end (or his order's end) is the one that counts, and story follow brings it.
// His copy has ended when his ORD1 says so or when its time left, counted on from the message's age, is up (within
// kHoldEndEpsS): after its end his game may put the timer back to stand-by, which must not hold hers for ever.
inline constexpr double kHoldEndEpsS = 0.05;
inline bool TimerHold(const TimerHoldIn& in) noexcept {
    if (!in.on || !in.would_end || !in.host_leads) return false;
    if (in.host_has && in.host_state == kTimerEnded) return false;  // his ended too: hers may end
    if (in.host_has && in.host_left >= 0 && in.host_left <= kHoldEndEpsS) return false;  // his time is up too
    return true;
}
// The guest's notice while a hold is on (round 40: log and at most one native info-log line, no banner): "Taylor runs Order
// 2's timer: yours waits for theirs".
inline std::size_t TimerHoldNotice(const char* host, int order_no, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    const char* h = host && *host ? host : "The host";
    if (order_no > 0) std::snprintf(out, cap, "%s runs Order %d's timer: yours waits for theirs", h, order_no);
    else std::snprintf(out, cap, "%s runs this order's timer: yours waits for theirs", h);
    return std::strlen(out);
}

// ---------------------------------------------------------------- round 39 (G46): her native timer follows his
// The guest (timer_sync=1): her own copy of a mission timer the host's fresh ORD1 lists (the same mission id, timer id and
// limit, an order he leads) is compared with his once a second. His elapsed now is the sent one counted on by the message's
// age while it runs (ElapsedNow). When both are in the same state and hers is more than kSyncTolS off, her elapsed is set to
// his with the game's own SetCurTime (the timer's vtable +0x28; it also moves the timer's notify index, so no passed
// notify fires again): her game's own timer (its HUD countdown when the order shows one) then reads his. Never within
// kSyncEndS of his end (the hold, TimerHold, covers the end) and at most once per kSyncGapMs per timer.
inline constexpr double kSyncTolS = 0.5, kSyncEndS = 2.0, kSyncGapMs = 5000.0;
enum class SyncAct : std::uint8_t {
    off,            // timer_sync=0 or not in a running session's world
    no_host,        // his ORD1 does not list this timer (or no fresh ORD1)
    not_led,        // the order is not one he leads
    kind_differs,   // not two mission timers
    limit_differs,  // another limit: not the same timer resource
    state_differs,  // running / paused / stand-by differ: logged, left alone
    match,          // within kSyncTolS
    near_end,       // his end is within kSyncEndS: left to the hold
    wait_gap,       // set less than kSyncGapMs ago
    correct         // set hers to his
};
inline const char* SyncActName(SyncAct a) noexcept {
    switch (a) {
        case SyncAct::off: return "off";
        case SyncAct::no_host: return "not in his ORD1";
        case SyncAct::not_led: return "not an order he leads";
        case SyncAct::kind_differs: return "not a mission timer";
        case SyncAct::limit_differs: return "another limit";
        case SyncAct::state_differs: return "another state";
        case SyncAct::match: return "match";
        case SyncAct::near_end: return "his end is near (the hold covers it)";
        case SyncAct::wait_gap: return "set a moment ago";
        case SyncAct::correct: return "set to his";
    }
    return "?";
}
struct TimerSyncIn {
    bool on = false;          // timer_sync=1, the guest of a running session in a world
    bool host_leads = false;  // the mission is one of his orders in progress (LedRecently)
    bool host_has = false;    // his fresh ORD1 lists this timer
    Timer host;               // his copy as sent
    double host_age_ms = 0;   // the ORD1's age
    Timer her;                // her copy (read now)
    double now_ms = 0;
    double last_set_ms = 0;   // her last set of this timer (0 never)
};
struct TimerSyncOut {
    SyncAct act = SyncAct::off;
    double his_elapsed = 0;  // his elapsed now (s)
    double diff = 0;         // hers minus his (s): > 0 her timer is ahead (less time left)
};
inline TimerSyncOut TimerSync(const TimerSyncIn& in) noexcept {
    TimerSyncOut o;
    if (in.host_has) {  // the numbers for the log line, whatever the outcome
        o.his_elapsed = ElapsedNow(in.host, in.host_age_ms);
        o.diff = static_cast<double>(in.her.elapsed) - o.his_elapsed;
    }
    if (!in.on) return o;
    if (!in.host_has) return o.act = SyncAct::no_host, o;
    if (!in.host_leads) return o.act = SyncAct::not_led, o;
    if (in.host.kind != kTimerMission || in.her.kind != kTimerMission) return o.act = SyncAct::kind_differs, o;
    const double dl = static_cast<double>(in.her.limit) - static_cast<double>(in.host.limit);
    if (!(in.host.limit > 0) || dl > 0.01 || dl < -0.01) return o.act = SyncAct::limit_differs, o;
    if (in.her.state != in.host.state ||
        (in.host.state != kTimerRun && in.host.state != kTimerPause && in.host.state != kTimerStandby))
        return o.act = SyncAct::state_differs, o;
    if (o.diff <= kSyncTolS && o.diff >= -kSyncTolS) return o.act = SyncAct::match, o;
    if (static_cast<double>(in.host.limit) - o.his_elapsed < kSyncEndS) return o.act = SyncAct::near_end, o;
    if (in.last_set_ms > 0 && in.now_ms >= in.last_set_ms && in.now_ms - in.last_set_ms < kSyncGapMs) return o.act = SyncAct::wait_gap, o;
    o.act = SyncAct::correct;
    return o;
}

// Send now: on a change, else once a second.
inline bool SendDue(std::uint64_t now_ms, std::uint64_t last_send_ms, bool changed, std::uint64_t period_ms = 1000) noexcept {
    return changed || last_send_ms == 0 || now_ms - last_send_ms >= period_ms;
}
// The guest shows what it has while the last ORD1 is this fresh (the host sends one a second).
inline constexpr std::uint64_t kStaleMs = 5000;
inline bool Fresh(std::uint64_t now_ms, std::uint64_t last_rx_ms, std::uint64_t stale_ms = kStaleMs) noexcept {
    return last_rx_ms != 0 && now_ms >= last_rx_ms && now_ms - last_rx_ms <= stale_ms;
}

// "Order 5 (main, id 60), Order 6 (sub, id 65)" (the [orders] log line, as story 0 writes them; round 40: ", hidden" inside
// the brackets of an order the host hid in his cuff); "none"; "no story state".
inline std::size_t FormatOrders(const Msg& m, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!(m.flags & kFlagStory)) {
        std::snprintf(out, cap, "no story state");
        return std::strlen(out);
    }
    if (!m.n_orders) {
        std::snprintf(out, cap, "none");
        return std::strlen(out);
    }
    std::size_t p = 0;
    for (int i = 0; i < m.n_orders && p + 1 < cap; ++i) {
        const int k = std::snprintf(out + p, cap - p, "%sOrder %u (%s, id %u%s)", i ? ", " : "", static_cast<unsigned>(m.orders[i].order_no),
                                    m.orders[i].main ? "main" : "sub", static_cast<unsigned>(m.orders[i].id),
                                    m.orders[i].hidden_read && m.orders[i].hidden ? ", hidden" : "");
        if (k < 0) break;
        p += static_cast<std::size_t>(k) < cap - p ? static_cast<std::size_t>(k) : cap - p - 1;
    }
    return std::strlen(out);
}
// "3: 0x0BADF00D (id 60) x2, 0x1A2B3C4D (id 65)" (the same piece of the same order counted) / "0" / "not read" (+ ", more not
// listed" when cut).
inline std::size_t FormatPieces(const Msg& m, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!(m.flags & kFlagPieces)) {
        std::snprintf(out, cap, "not read");
        return std::strlen(out);
    }
    int k = std::snprintf(out, cap, "%d%s", m.n_pieces, m.n_pieces ? ":" : "");
    std::size_t p = k > 0 ? (static_cast<std::size_t>(k) < cap ? static_cast<std::size_t>(k) : cap - 1) : 0;
    for (int i = 0; i < m.n_pieces && p + 1 < cap;) {
        int same = 1;
        while (i + same < m.n_pieces && m.pieces[i + same].code == m.pieces[i].code && m.pieces[i + same].mission == m.pieces[i].mission) ++same;
        char times[16] = "";
        if (same > 1) std::snprintf(times, sizeof(times), " x%d", same);
        k = std::snprintf(out + p, cap - p, "%s 0x%08X (id %u)%s", i ? "," : "", static_cast<unsigned>(m.pieces[i].code),
                          static_cast<unsigned>(m.pieces[i].mission), times);
        if (k < 0) break;
        p += static_cast<std::size_t>(k) < cap - p ? static_cast<std::size_t>(k) : cap - p - 1;
        i += same;
    }
    if ((m.flags & kFlagPiecesCut) && p + 1 < cap) std::snprintf(out + p, cap - p, ", more not listed");
    return std::strlen(out);
}
// How many of the host's pieces belong to order id.
inline int PiecesFor(const Msg& m, std::uint32_t id) noexcept {
    int n = 0;
    for (int i = 0; i < m.n_pieces; ++i)
        if (m.pieces[i].mission == id) ++n;
    return n;
}

// ---------------------------------------------------------------- round 40: the host's completed orders (kFlagDone)
// The host: an order that leaves his in-progress list is asked about (its order state, DSMissionInfo +0x2A) for up to
// kDoneWaitMs; once completed it rides ORD1 for kDoneKeepMs (the guest's 'Order completed' line). More than kDoneBurst
// leaving at once is a load, not a delivery: not asked about. No story state (a load, the title) starts over.
inline constexpr double kDoneWaitMs = 30000.0, kDoneKeepMs = 30000.0;
inline constexpr int kDoneBurst = 2;
struct DoneTrack {
    static constexpr int kSlots = 8;
    struct Entry {
        std::uint32_t id = 0;
        std::uint16_t order_no = 0;
        double left_ms = 0;  // when it left the list
        double done_ms = 0;  // when its completion was seen (0: still asked about)
    };
    Entry e[kSlots] = {};
    int n = 0;
    std::uint32_t prev[kMaxOrders] = {};
    std::uint16_t prev_no[kMaxOrders] = {};
    int n_prev = 0;
    bool have_prev = false;
};
// Step 1 (each read): the ids in `now_msg` against the last read; those that left are asked about (DonePending). Returns how
// many left (0 when no story state: the track starts over).
inline int DoneStep(DoneTrack& t, const Msg& now_msg, double now) noexcept {
    // expire first
    int w = 0;
    for (int i = 0; i < t.n; ++i) {
        const DoneTrack::Entry& x = t.e[i];
        const bool keep = x.done_ms > 0 ? now - x.done_ms <= kDoneKeepMs : now - x.left_ms <= kDoneWaitMs;
        if (keep) t.e[w++] = x;
    }
    t.n = w;
    if (!(now_msg.flags & kFlagStory)) {
        t.have_prev = false;
        t.n_prev = 0;
        return 0;
    }
    int left = 0;
    std::uint32_t gone[kMaxOrders] = {};
    std::uint16_t gone_no[kMaxOrders] = {};
    if (t.have_prev) {
        for (int i = 0; i < t.n_prev; ++i) {
            bool still = false;
            for (int j = 0; j < now_msg.n_orders && !still; ++j) still = now_msg.orders[j].id == t.prev[i];
            if (!still) {
                gone_no[left] = t.prev_no[i];
                gone[left++] = t.prev[i];
            }
        }
    }
    if (left <= kDoneBurst) {
        for (int i = 0; i < left; ++i) {
            bool have = false;
            for (int k = 0; k < t.n && !have; ++k) have = t.e[k].id == gone[i];
            if (have) continue;
            if (t.n >= DoneTrack::kSlots) {  // full: the oldest goes
                for (int k = 1; k < t.n; ++k) t.e[k - 1] = t.e[k];
                --t.n;
            }
            DoneTrack::Entry& x = t.e[t.n++];
            x = DoneTrack::Entry{};
            x.id = gone[i];
            x.order_no = gone_no[i];
            x.left_ms = now;
        }
    }
    t.n_prev = 0;
    for (int j = 0; j < now_msg.n_orders && t.n_prev < kMaxOrders; ++j) {
        t.prev_no[t.n_prev] = now_msg.orders[j].order_no;
        t.prev[t.n_prev++] = now_msg.orders[j].id;
    }
    t.have_prev = true;
    return left;
}
// Step 2: the ids still asked about (into ids, at most cap); the caller reads each one's order state.
inline int DonePending(const DoneTrack& t, std::uint32_t* ids, int cap) noexcept {
    int k = 0;
    for (int i = 0; i < t.n && k < cap; ++i)
        if (t.e[i].done_ms <= 0) ids[k++] = t.e[i].id;
    return k;
}
// Step 3: the game says `id` is completed: true the first time (the caller logs it).
inline bool DoneMark(DoneTrack& t, std::uint32_t id, double now) noexcept {
    for (int i = 0; i < t.n; ++i)
        if (t.e[i].id == id && t.e[i].done_ms <= 0) {
            t.e[i].done_ms = now > 0 ? now : 1;
            return true;
        }
    return false;
}
// Step 4: the completed ones into the message (newest first, at most kMaxDone; kFlagDone only with a story state).
inline void DoneFill(const DoneTrack& t, Msg& m) noexcept {
    m.n_done = 0;
    m.flags = static_cast<std::uint8_t>(m.flags & ~kFlagDone);
    if (!(m.flags & kFlagStory)) return;
    m.flags |= kFlagDone;
    for (int i = t.n - 1; i >= 0 && m.n_done < kMaxDone; --i)
        if (t.e[i].done_ms > 0) m.done[m.n_done++] = t.e[i].id;
}
inline bool InDone(const Msg& m, std::uint32_t id) noexcept {
    if (!(m.flags & kFlagDone)) return false;
    for (int i = 0; i < m.n_done; ++i)
        if (m.done[i] == id) return true;
    return false;
}

// ---------------------------------------------------------------- round 40: the guest's order list follows the host's
// The cuff's order list hides / shows an order with the game's setter 0x143344CE0 (DSMissionInfo +0x30 bit 19: the HUD,
// the map and the compass skip a hidden order's destination). The cuff only toggles an order whose mission resource's kind
// byte (+0x46) is not 0 and whose +0x30 bit 4 is clear (its handler 0x1431F9D10); the HUD's own path only ever shows one.
// The guest's copy of an order the host relays follows his bit when it is in progress in her game (state 4), the same gate
// for a hide (a show is always the game's own), at most kTrackTries sets of the same value per order within kTrackWindowMs
// (her game putting it back is not fought).
inline constexpr std::uint32_t kInfoHiddenBit = 1u << 19, kInfoNoToggleBit = 1u << 4;
inline constexpr int kTrackTries = 3;
inline constexpr double kTrackWindowMs = 60000.0;
enum class TrackAct { none, set, not_read, not_here, not_toggled, gave_up };
inline const char* TrackActName(TrackAct a) noexcept {
    switch (a) {
        case TrackAct::none: return "the same";
        case TrackAct::set: return "set";
        case TrackAct::not_read: return "not read by the host";
        case TrackAct::not_here: return "not in progress here";
        case TrackAct::not_toggled: return "not an order the cuff hides";
        case TrackAct::gave_up: return "given up (her game puts it back)";
    }
    return "?";
}
struct TrackIn {
    bool host_read = false;    // Order::hidden_read
    bool host_hidden = false;  // Order::hidden
    bool found = false;        // her DSMissionInfo for the id
    std::uint16_t state = 0;   // its +0x2C
    std::uint32_t flags = 0;   // its +0x30
    std::uint8_t res_kind = 0; // its mission resource's +0x46 (0: no resource read)
    bool res_read = false;
};
struct TrackMemo {
    std::uint32_t id = 0;
    bool value = false;
    int tries = 0;
    double first_ms = 0;
};
inline bool InfoHidden(std::uint32_t flags) noexcept { return (flags & kInfoHiddenBit) != 0; }
inline TrackAct TrackDecide(const TrackIn& in, const TrackMemo* memo, double now) noexcept {
    if (!in.host_read) return TrackAct::not_read;
    if (!in.found || in.state != storyrules::kStateProgress) return TrackAct::not_here;
    if (InfoHidden(in.flags) == in.host_hidden) return TrackAct::none;
    if (in.host_hidden && (!in.res_read || in.res_kind == 0 || (in.flags & kInfoNoToggleBit))) return TrackAct::not_toggled;
    if (memo && memo->value == in.host_hidden && memo->tries >= kTrackTries && now - memo->first_ms <= kTrackWindowMs) return TrackAct::gave_up;
    return TrackAct::set;
}
// After a set: the memo counts it (a new value or an old window starts over).
inline void TrackNote(TrackMemo& memo, std::uint32_t id, bool value, double now) noexcept {
    if (memo.id != id || memo.value != value || now - memo.first_ms > kTrackWindowMs) {
        memo.id = id;
        memo.value = value;
        memo.tries = 0;
        memo.first_ms = now;
    }
    ++memo.tries;
}

// Round 40 (review): the mirror (TrackDecide's sets) and the order lines (NoticeStep's posts) act only on a host_save=1 guest,
// whose game runs the host's save. With host_save=0 she plays her OWN real save: the setter would write his show / hide into
// her save, and his order changes are not hers. The host never mirrors or posts. Off: her bits are left alone and nothing is
// posted (his orders are still logged).
enum class GuestOrderGate { on, off_not_guest, off_switch, off_own_save };
inline GuestOrderGate MirrorGate(bool guest, bool host_save, bool mirror_switch) noexcept {
    if (!guest) return GuestOrderGate::off_not_guest;
    if (!host_save) return GuestOrderGate::off_own_save;
    return mirror_switch ? GuestOrderGate::on : GuestOrderGate::off_switch;
}
inline GuestOrderGate NoticeGate(bool guest, bool host_save) noexcept {
    if (!guest) return GuestOrderGate::off_not_guest;
    return host_save ? GuestOrderGate::on : GuestOrderGate::off_own_save;
}
inline const char* GuestOrderGateName(GuestOrderGate g) noexcept {
    switch (g) {
        case GuestOrderGate::on: return "on";
        case GuestOrderGate::off_not_guest: return "off (not the guest)";
        case GuestOrderGate::off_switch: return "off (order_track_mirror=0)";
        case GuestOrderGate::off_own_save: return "off (host_save=0: she plays her own save)";
    }
    return "?";
}

// ---------------------------------------------------------------- round 40: the guest's order lines in her info log
// An order newly in progress in the host's ORD1 posts the game's own localized 'Order undertaken: "<name>."' in her info
// log; one in his done list that she saw in progress posts 'Order completed: "<name>."'. Only while she is in the world: the
// first list she sees in the world is the baseline (nothing posted for the orders already running at her join); more than
// kNoticeBurst new at once is a load (the baseline again). The book lives as long as the game (a reconnect or a reload posts
// nothing twice).
inline constexpr int kNoticeBurst = 2;
struct NoticeBook {
    static constexpr int kIds = 32;
    std::uint32_t seen[kIds] = {};  // in progress at some point (posted or baseline)
    int n_seen = 0;
    std::uint32_t done[kIds] = {};  // completion posted
    int n_done = 0;
    bool baseline = false;
};
struct NoticeOut {
    int n_new = 0, n_done = 0;
    Order fresh[kMaxOrders] = {};              // 'Order undertaken' for each
    std::uint32_t done[kMaxDone] = {};         // 'Order completed' for each
    bool baseline = false;                     // this step set the baseline (nothing posted)
    int skipped = 0;                           // new orders over the burst (a load)
};
namespace detail {
inline bool Has(const std::uint32_t* a, int n, std::uint32_t id) noexcept {
    for (int i = 0; i < n; ++i)
        if (a[i] == id) return true;
    return false;
}
inline void Add(std::uint32_t* a, int& n, int cap, std::uint32_t id) noexcept {
    if (Has(a, n, id)) return;
    if (n >= cap) {  // full: the oldest goes
        for (int i = 1; i < n; ++i) a[i - 1] = a[i];
        --n;
    }
    a[n++] = id;
}
}  // namespace detail
inline NoticeOut NoticeStep(NoticeBook& b, const Msg& m, bool in_world) noexcept {
    NoticeOut o;
    if (!in_world || !(m.flags & kFlagStory)) return o;
    int fresh = 0;
    for (int i = 0; i < m.n_orders; ++i)
        if (!detail::Has(b.seen, b.n_seen, m.orders[i].id)) ++fresh;
    const bool base = !b.baseline || fresh > kNoticeBurst;
    if (b.baseline && fresh > kNoticeBurst) o.skipped = fresh;
    for (int i = 0; i < m.n_orders; ++i) {
        if (detail::Has(b.seen, b.n_seen, m.orders[i].id)) continue;
        if (!base) o.fresh[o.n_new++] = m.orders[i];
        detail::Add(b.seen, b.n_seen, NoticeBook::kIds, m.orders[i].id);
    }
    o.baseline = !b.baseline;
    b.baseline = true;
    if (m.flags & kFlagDone)
        for (int i = 0; i < m.n_done && o.n_done < kMaxDone; ++i) {
            const std::uint32_t id = m.done[i];
            if (!detail::Has(b.seen, b.n_seen, id) || detail::Has(b.done, b.n_done, id)) continue;  // never seen running, or posted
            detail::Add(b.done, b.n_done, NoticeBook::kIds, id);
            if (o.baseline) continue;  // the first look: an old completion
            o.done[o.n_done++] = id;
        }
    return o;
}

// A LocalizedTextResource's text (the game's form: a byte per character, 0x01 + UTF-16 lo, hi for one beyond a byte) as
// UTF-8 on one line: a newline reads " / ", '\r' and '|' are dropped, other controls read ' ', a surrogate reads '?'. Stops at
// a 0 byte, at the end or when out is full (never a cut UTF-8 sequence). Returns the length.
inline std::size_t DecodeLocText(const std::uint8_t* b, std::size_t n, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    std::size_t o = 0;
    auto put = [&](const char* s, std::size_t k) noexcept -> bool {
        if (o + k + 1 > cap) return false;
        std::memcpy(out + o, s, k);
        o += k;
        return true;
    };
    for (std::size_t i = 0; b && i < n && b[i];) {
        std::uint32_t c;
        if (b[i] == 1) {
            if (i + 2 >= n) break;
            c = static_cast<std::uint32_t>(b[i + 1] | (b[i + 2] << 8));
            i += 3;
        } else {
            c = b[i];
            ++i;
        }
        char u[4];
        bool ok;
        if (c == '\n') ok = put(" / ", 3);
        else if (c == '\r' || c == '|') ok = true;
        else if (c < 0x20) ok = put(" ", 1);
        else if (c >= 0xD800 && c <= 0xDFFF) ok = put("?", 1);
        else if (c < 0x80) {
            u[0] = static_cast<char>(c);
            ok = put(u, 1);
        } else if (c < 0x800) {
            u[0] = static_cast<char>(0xC0 | (c >> 6));
            u[1] = static_cast<char>(0x80 | (c & 0x3F));
            ok = put(u, 2);
        } else {
            u[0] = static_cast<char>(0xE0 | (c >> 12));
            u[1] = static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            u[2] = static_cast<char>(0x80 | (c & 0x3F));
            ok = put(u, 3);
        }
        if (!ok) break;
    }
    out[o] = 0;
    return o;
}

// ---------------------------------------------------------------- round 40 (M6 G51-G53): the host's story cargo (kFlagCargo)
// The host: each read lists the story cargo pieces in his baggage array (CargoSeen: slot, NameCode, order, kind, held by Sam).
// A piece is tracked once his Sam held it; then it is carried (held), dropped (in the array, not held: put down, on a
// vehicle, at a terminal) or gone (its slot empty or another piece: the game deleted it: a bomb thrown into tar or the sea, a
// body bag cremated, a delivery that consumed it). A gone piece rides ORD1 for kCargoKeepMs, then is forgotten. More than
// kCargoBurst going at once is a load, not a disposal: forgotten silently. No story state (a load, the title) starts over.
inline constexpr double kCargoKeepMs = 15000.0;
inline constexpr int kCargoBurst = 2;
struct CargoSeen {
    std::uint32_t code = 0, mission = 0;
    std::uint16_t index = 0;
    std::uint8_t kind = 0;
    bool held = false;
};
struct CargoTrack {
    static constexpr int kSlots = 8;
    struct Entry {
        Cargo c;
        double gone_ms = 0;  // when it went (0: still in the array)
    };
    Entry e[kSlots] = {};
    int n = 0;
};
inline const char* CargoKindName(std::uint8_t k) noexcept {
    return k == kCargoBodyBag ? "body bag" : k == kCargoBomb ? "bomb" : k == kCargoLiving ? "living cargo" : "?";
}
inline const char* CargoStateName(std::uint8_t s) noexcept {
    return s == kCargoCarried ? "carried" : s == kCargoDropped ? "put down" : s == kCargoGone ? "gone" : "?";
}
// One read: `seen` (n of them; story = false: no story state). Returns how many tracked pieces went this read (0 after a
// burst: those were forgotten).
inline int CargoStep(CargoTrack& t, const CargoSeen* seen, int n, bool story, double now) noexcept {
    if (!story) {
        t.n = 0;
        return 0;
    }
    int w = 0;  // expire the gone ones
    for (int i = 0; i < t.n; ++i)
        if (!(t.e[i].gone_ms > 0 && now - t.e[i].gone_ms > kCargoKeepMs)) t.e[w++] = t.e[i];
    t.n = w;
    int went = 0;
    bool still[CargoTrack::kSlots] = {};
    for (int i = 0; i < t.n; ++i) {
        if (t.e[i].gone_ms > 0) continue;
        for (int j = 0; j < n && !still[i]; ++j)
            if (seen[j].index == t.e[i].c.index && seen[j].code == t.e[i].c.code) {
                still[i] = true;
                t.e[i].c.state = seen[j].held ? kCargoCarried : kCargoDropped;
                t.e[i].c.mission = seen[j].mission;
            }
        if (!still[i]) ++went;
    }
    w = 0;
    for (int i = 0; i < t.n; ++i) {
        if (t.e[i].gone_ms <= 0 && !still[i]) {
            if (went > kCargoBurst) continue;  // a load: forgotten
            t.e[i].c.state = kCargoGone;
            t.e[i].gone_ms = now > 0 ? now : 1;
        }
        t.e[w++] = t.e[i];
    }
    t.n = w;
    for (int j = 0; j < n; ++j) {  // newly held ones
        if (!seen[j].held || !seen[j].code || seen[j].kind < kCargoBodyBag || seen[j].kind > kCargoLiving) continue;
        bool have = false;
        for (int i = 0; i < t.n && !have; ++i) have = t.e[i].gone_ms <= 0 && t.e[i].c.index == seen[j].index && t.e[i].c.code == seen[j].code;
        if (have) continue;
        if (t.n >= CargoTrack::kSlots) {  // full: the oldest goes
            for (int k = 1; k < t.n; ++k) t.e[k - 1] = t.e[k];
            --t.n;
        }
        CargoTrack::Entry& x = t.e[t.n++];
        x = CargoTrack::Entry{};
        x.c.code = seen[j].code;
        x.c.mission = seen[j].mission;
        x.c.index = seen[j].index;
        x.c.kind = seen[j].kind;
        x.c.state = kCargoCarried;
    }
    return went > kCargoBurst ? 0 : went;
}
// Into the message: gone ones first (newest first), then carried, then dropped; at most kMaxCargo; kFlagCargo with a story
// state only (send = false: a guest without kCapCargo: never).
inline void CargoFill(const CargoTrack& t, Msg& m, bool send) noexcept {
    m.n_cargo = 0;
    m.flags = static_cast<std::uint8_t>(m.flags & ~kFlagCargo);
    if (!send || !(m.flags & kFlagStory)) return;
    m.flags |= kFlagCargo;
    for (int pass = 0; pass < 3; ++pass) {
        const std::uint8_t want = pass == 0 ? kCargoGone : pass == 1 ? kCargoCarried : kCargoDropped;
        if (pass == 0) {
            for (int i = t.n - 1; i >= 0 && m.n_cargo < kMaxCargo; --i)
                if (t.e[i].c.state == want) m.cargo[m.n_cargo++] = t.e[i].c;
        } else {
            for (int i = 0; i < t.n && m.n_cargo < kMaxCargo; ++i)
                if (t.e[i].c.state == want) m.cargo[m.n_cargo++] = t.e[i].c;
        }
    }
}
inline void FormatCargo(const Msg& m, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    out[0] = 0;
    if (!(m.flags & kFlagCargo)) {
        std::snprintf(out, cap, "not sent");
        return;
    }
    if (!m.n_cargo) {
        std::snprintf(out, cap, "none");
        return;
    }
    std::size_t at = 0;
    for (int i = 0; i < m.n_cargo && at + 1 < cap; ++i) {
        const Cargo& c = m.cargo[i];
        const int w = std::snprintf(out + at, cap - at, "%s%s %u (#%u, order %u) %s", i ? "; " : "", CargoKindName(c.kind), c.code,
                                    static_cast<unsigned>(c.index), c.mission, CargoStateName(c.state));
        if (w < 0) break;
        at += static_cast<std::size_t>(w);
        if (at >= cap) at = cap - 1;
    }
}
// The guest: each piece's state the first time she hears it (a line per change; a gone body bag or bomb: her notice).
struct CargoHeard {
    static constexpr int kSlots = 16;
    struct Entry {
        std::uint32_t code = 0;
        std::uint16_t index = 0;
        std::uint8_t state = 0;
    };
    Entry e[kSlots] = {};
    int n = 0;
};
// true when `c` is news (its state changed since last heard, or first heard); remembers it.
inline bool CargoNews(CargoHeard& h, const Cargo& c) noexcept {
    for (int i = 0; i < h.n; ++i)
        if (h.e[i].code == c.code && h.e[i].index == c.index) {
            if (h.e[i].state == c.state) return false;
            h.e[i].state = c.state;
            return true;
        }
    if (h.n >= CargoHeard::kSlots) {
        for (int k = 1; k < h.n; ++k) h.e[k - 1] = h.e[k];
        --h.n;
    }
    h.e[h.n++] = CargoHeard::Entry{c.code, c.index, c.state};
    return true;
}
// A gone body bag or bomb is the guest's notice ("<host> disposed of the bomb"); living cargo and other states are log-only.
inline bool CargoNotice(const Cargo& c) noexcept { return c.state == kCargoGone && (c.kind == kCargoBodyBag || c.kind == kCargoBomb); }
inline void CargoNoticeText(const Cargo& c, const char* host, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%s disposed of the %s", host && host[0] ? host : "The host", c.kind == kCargoBomb ? "bomb" : "body bag");
}

}  // namespace st::orderrules
