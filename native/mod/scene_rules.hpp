// Round 32 B, the scene presence (docs/real-partner-body.md section 44), the pure part: the cutscene kind from the game state,
// the SCN1 wire (channel 6), "linked" (both games play the same cutscene), the guest's hold, the banner and GUID text. No game
// memory, no Windows: unit-tested in tests/scene_rules_tests.cpp. Round 32 C (section 45): the pause mirror and the host-only
// skip (MaySkip, the PAUSE / RESUME / SKIP decisions). Round 32 E (section 46): the linear sections (AREA, StepSection, the
// guest's SectionHold and its banner).
//
// The kind comes from DSGameState current | requested (0x147BF6E88 +8 / +0x10; requested leads current by a tick, so the edges
// are exact to one tick): 3 Movie (1 << 18), 2 InGameCutscene (1 << 19), 1 Cutscene (0x40) outside the playable private room
// (Stage A's rule, roomoutfit::CutsceneState: PrivateRoom|Cutscene|StayPrivateRoom is the room you walk in, not a cutscene),
// else 0. The root GUID is the cutscene's own (the root Sequence's resource, scene_sync.cpp): the same archive data on both
// games, so two games playing the same scene give the same GUID (design unknown 3, settled by cutscene-signals-probe).
//
// SCN1 (8-byte header "SCN1", u8 version 1, u8 type, u16 seq; little-endian; strict decoders, exact sizes, pads zero):
//   0 HELLO    {u16 caps, u8 role 1 host / 2 guest, u8 pad}                                 12 B
//   1 CUT      {u8 kind 0..3, u8 flags (bit0 Sam bound, bit1 in the private room, bit2 our cutscene pause is open,
//               bit3 held behind the partner's cutscene), u8[16] root guid, u32 frame, u32 stop frame, u32 cut_no,
//               u32 kind_ms, u32 guid_ms}                                                     46 B
//   2 PAUSE    {u32 cut_no, u8 page kind 0..4, u8 flags (bit0 held), u8[2] pad}               16 B  (Stage C)
//   3 RESUME   {u32 cut_no, u8 flags (bit0 held), u8[3] pad}                                  16 B  (Stage C)
//   4 SKIP     {u32 cut_no, u8[16] guid}                                                      28 B  (Stage C)
//   5 AREA     {u16 area (0xFFFF unknown), u16 prev, u16 pending (0xFFFF none), u8 phase 0..3, u8 pad, u16 section
//               (0 none, else a linear area), u32 section_no, u64 gs (kAreaGsMask bits only)}  30 B  (Stage E, the host's)
//   6 STORYTAG {u8 episode, u8 pad, u16 main_done, u16 sub_done, u16 highest_order, u32 crc}  20 B  (Stage D: host_save=0 story_warn)
// The partner's SCN1 HELLO advertises SCN1: nothing else is sent before it (an older build never sees a CUT). kind_ms / guid_ms
// are how long the sender has been in this cutscene / seen this GUID, so a CUT that arrives late (the link came up mid-scene)
// still gives the right first-seen time.
// PAUSE / RESUME name the cutscene they are about by its cut number on the game that plays it: the sender's own (flags 0), or,
// from a guest held behind the host's cutscene (flags bit0 kPauseHeld, page kind 0: it has no pause of its own), the host's
// cut number from the host's CUT. SKIP: the host's cut number and root GUID (the guest matches the GUID).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "room_outfit_rules.hpp"

namespace st::scenerules {

enum Kind : std::uint8_t { kNone = 0, kCutscene = 1, kInGameCut = 2, kMovie = 3 };
inline std::uint8_t KindOf(std::uint64_t gs) {
    if (gs & roomoutfit::kGsMovie) return kMovie;
    if (gs & roomoutfit::kGsInGameCut) return kInGameCut;
    if (roomoutfit::CutsceneState(gs)) return kCutscene;
    return kNone;
}
inline const char* KindName(std::uint8_t k) {
    switch (k) {
        case kNone: return "none";
        case kCutscene: return "cutscene";
        case kInGameCut: return "in-game cutscene";
        case kMovie: return "movie";
    }
    return "?";
}
// kFlagPaused: this game's cutscene pause (DemoPause) is open; kFlagHeld: this game (a guest) is held behind the partner's
// cutscene (Stage C: the held guest's START toggles the host's pause by this bit, the host sends PAUSE to a held guest).
enum CutFlag : std::uint8_t { kFlagBound = 1, kFlagInRoom = 2, kFlagPaused = 4, kFlagHeld = 8 };
inline constexpr std::uint8_t kCutFlagMask = 15;
inline std::uint8_t FlagsOf(std::uint64_t gs, bool bound) {
    return static_cast<std::uint8_t>((bound ? kFlagBound : 0) | ((gs & roomoutfit::kGsPrivateRoom) ? kFlagInRoom : 0));
}

// ---------------------------------------------------------------- wire
inline constexpr std::size_t kScnHeader = 8, kScnMax = 64;
enum ScnType : std::uint8_t { kScnHello = 0, kScnCut = 1, kScnPause = 2, kScnResume = 3, kScnSkip = 4, kScnArea = 5, kScnStoryTag = 6 };
inline constexpr std::size_t kScnHelloSize = 12, kScnCutSize = 46, kScnPauseSize = 16, kScnResumeSize = 16, kScnSkipSize = 28,
                             kScnAreaSize = 30, kScnStoryTagSize = 20;
// What a game takes part in: kCapCut (the presence, the banner and the hold); Stage C: kCapPause (it sends and answers
// PAUSE / RESUME: cutscene_pause_sync=1 in a host_save=1 session), kCapSkip (SKIP: a host_save=1 session); Stage E: kCapArea
// (section_follow=1: the host sends AREA, the guest shows its banner and, host_save=1, holds by it).
enum ScnCap : std::uint16_t { kCapCut = 1, kCapPause = 2, kCapSkip = 4, kCapArea = 8, kCapStoryTag = 0x10 };

struct ScnHeader {
    std::uint8_t type = 0;
    std::uint16_t seq = 0;
};
struct HelloMsg {
    std::uint16_t caps = 0;
    std::uint8_t role = 0;  // 1 host, 2 guest
};
struct CutMsg {
    std::uint8_t kind = 0, flags = 0;
    std::uint8_t guid[16] = {};
    std::uint32_t frame = 0, stop = 0, cut_no = 0, kind_ms = 0, guid_ms = 0;
};
enum PauseFlag : std::uint8_t { kPauseHeld = 1 };
inline constexpr std::uint8_t kPageKindMax = 4;  // DemoPause +0x28: 1..4 (3 the plain pause; 0 in a held guest's PAUSE)
struct PauseMsg {
    std::uint32_t cut_no = 0;
    std::uint8_t kind = 0;   // the page kind the sender opened (0: a held guest's request)
    std::uint8_t flags = 0;  // kPauseHeld
};
struct ResumeMsg {
    std::uint32_t cut_no = 0;
    std::uint8_t flags = 0;  // kPauseHeld
};
struct SkipMsg {
    std::uint32_t cut_no = 0;
    std::uint8_t guid[16] = {};
};
// Stage E (design section 7): the linear worlds (the area table 0x143EA5A60): WW1 500, WW2 510, Vietnam 520, the Beach /
// Higgs / the ending 600, Frange (the firing range) 700, the nightmares 1100 / 1200 / 1400; the open world 0..400.
inline constexpr std::uint16_t kNoArea = 0xFFFF;  // the area manager's +0x4C while no change is pending; AREA: not read
inline bool LinearArea(int a) {
    switch (a) {
        case 500: case 510: case 520: case 600: case 700: case 1100: case 1200: case 1400: return true;
    }
    return false;
}
inline bool OpenArea(int a) { return a == 0 || a == 100 || a == 200 || a == 300 || a == 400; }
// The flashbacks have no save at all: the game's save refusal 0x40 is "the area is 500, 510 or 520" (0x142630260, the
// reasons 0x1433FEA20; run 20261128-145639). The guest follows the host into them by the same area change (round 32 E).
inline bool NoSaveArea(int a) { return a == 500 || a == 510 || a == 520; }
// DSGameState bits AREA carries (the first enum, and the second at base 31 [R naming]: Night 31 set by area 520, WW1 32 by 500,
// FiringRangeMode 57 by 700; the others are logged and, the hold ones, acted on).
inline constexpr std::uint64_t kGsSubspace = 1ull << 8, kGsKnotSpace = 1ull << 9, kGsGameOver = 1ull << 13, kGsBossBattle = 1ull << 15,
                               kGsAreaChanging = 1ull << 29, kGsNight = 1ull << 31, kGsWW1 = 1ull << 32, kGsBeach = 1ull << 33,
                               kGsHiggsFight = 1ull << 34, kGsStaySubspace = 1ull << 50, kGsCliffMemories = 1ull << 51, kGsStaffRoll = 1ull << 52,
                               kGsFiringRange = 1ull << 57;
inline constexpr std::uint64_t kAreaGsMask = kGsSubspace | kGsKnotSpace | kGsGameOver | kGsBossBattle | kGsAreaChanging | kGsNight | kGsWW1 |
                                             kGsBeach | kGsHiggsFight | kGsStaySubspace | kGsCliffMemories | kGsStaffRoll | kGsFiringRange;
enum SectionPhase : std::uint8_t { kSecOpen = 0, kSecEntering = 1, kSecIn = 2, kSecLeaving = 3 };
struct AreaMsg {
    std::uint16_t area = kNoArea, prev = kNoArea, pending = kNoArea;
    std::uint8_t phase = kSecOpen;
    std::uint16_t section = 0;      // the section's linear area (entering: the target), 0 in the open world
    std::uint32_t section_no = 0;   // the host's sections so far (a new one: a new number)
    std::uint64_t gs = 0;           // DSGameState current | requested, kAreaGsMask bits only
};
struct StoryTagMsg {
    std::uint8_t episode = 0;
    std::uint16_t main_done = 0, sub_done = 0, highest_order = 0;
    std::uint32_t done_crc = 0;
};

namespace detail {
inline void P8(std::uint8_t* p, std::size_t& at, std::uint8_t v) { p[at++] = v; }
inline void P16(std::uint8_t* p, std::size_t& at, std::uint16_t v) { p[at++] = static_cast<std::uint8_t>(v), p[at++] = static_cast<std::uint8_t>(v >> 8); }
inline void P32(std::uint8_t* p, std::size_t& at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) p[at++] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void P64(std::uint8_t* p, std::size_t& at, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) p[at++] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void PB(std::uint8_t* p, std::size_t& at, const std::uint8_t* b, std::size_t n) {
    std::memcpy(p + at, b, n);
    at += n;
}
inline std::uint8_t G8(const std::uint8_t* p, std::size_t& at) { return p[at++]; }
inline std::uint16_t G16(const std::uint8_t* p, std::size_t& at) {
    const std::uint16_t v = static_cast<std::uint16_t>(p[at] | (p[at + 1] << 8));
    at += 2;
    return v;
}
inline std::uint32_t G32(const std::uint8_t* p, std::size_t& at) {
    std::uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | p[at + static_cast<std::size_t>(i)];
    at += 4;
    return v;
}
inline std::uint64_t G64(const std::uint8_t* p, std::size_t& at) {
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[at + static_cast<std::size_t>(i)];
    at += 8;
    return v;
}
inline void GB(const std::uint8_t* p, std::size_t& at, std::uint8_t* b, std::size_t n) {
    std::memcpy(b, p + at, n);
    at += n;
}
inline std::size_t Head(std::uint8_t* out, std::uint8_t type, std::uint16_t seq) {
    std::size_t at = 0;
    out[at++] = 'S', out[at++] = 'C', out[at++] = 'N', out[at++] = '1';
    P8(out, at, 1);
    P8(out, at, type);
    P16(out, at, seq);
    return at;
}
}  // namespace detail

inline bool LooksLikeScn(const std::uint8_t* d, std::size_t n) { return d && n >= kScnHeader && d[0] == 'S' && d[1] == 'C' && d[2] == 'N' && d[3] == '1'; }
inline std::size_t ScnSizeOf(std::uint8_t type) {
    switch (type) {
        case kScnHello: return kScnHelloSize;
        case kScnCut: return kScnCutSize;
        case kScnPause: return kScnPauseSize;
        case kScnResume: return kScnResumeSize;
        case kScnSkip: return kScnSkipSize;
        case kScnArea: return kScnAreaSize;
        case kScnStoryTag: return kScnStoryTagSize;
    }
    return 0;
}
// The header, and the message's exact size for its type (an unknown type or version: false).
inline bool DecodeScnHeader(const std::uint8_t* d, std::size_t size, ScnHeader& h) {
    if (!LooksLikeScn(d, size) || size > kScnMax || d[4] != 1) return false;
    h.type = d[5];
    std::size_t at = 6;
    h.seq = detail::G16(d, at);
    const std::size_t want = ScnSizeOf(h.type);
    return want != 0 && size == want;
}

inline std::size_t EncodeHello(std::uint16_t seq, const HelloMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnHelloSize || (m.role != 1 && m.role != 2)) return 0;
    std::size_t at = detail::Head(out, kScnHello, seq);
    detail::P16(out, at, m.caps);
    detail::P8(out, at, m.role);
    detail::P8(out, at, 0);
    return at;
}
inline bool DecodeHello(const std::uint8_t* d, std::size_t size, HelloMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnHello) return false;
    std::size_t at = kScnHeader;
    m.caps = detail::G16(d, at);
    m.role = detail::G8(d, at);
    return detail::G8(d, at) == 0 && (m.role == 1 || m.role == 2);
}

inline std::size_t EncodeCut(std::uint16_t seq, const CutMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnCutSize || m.kind > kMovie || m.flags > kCutFlagMask) return 0;
    std::size_t at = detail::Head(out, kScnCut, seq);
    detail::P8(out, at, m.kind);
    detail::P8(out, at, m.flags);
    detail::PB(out, at, m.guid, 16);
    detail::P32(out, at, m.frame);
    detail::P32(out, at, m.stop);
    detail::P32(out, at, m.cut_no);
    detail::P32(out, at, m.kind_ms);
    detail::P32(out, at, m.guid_ms);
    return at;
}
inline bool DecodeCut(const std::uint8_t* d, std::size_t size, CutMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnCut) return false;
    std::size_t at = kScnHeader;
    m.kind = detail::G8(d, at);
    m.flags = detail::G8(d, at);
    detail::GB(d, at, m.guid, 16);
    m.frame = detail::G32(d, at);
    m.stop = detail::G32(d, at);
    m.cut_no = detail::G32(d, at);
    m.kind_ms = detail::G32(d, at);
    m.guid_ms = detail::G32(d, at);
    return m.kind <= kMovie && m.flags <= kCutFlagMask;
}

inline std::size_t EncodePause(std::uint16_t seq, const PauseMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnPauseSize || m.kind > kPageKindMax || m.flags > kPauseHeld) return 0;
    std::size_t at = detail::Head(out, kScnPause, seq);
    detail::P32(out, at, m.cut_no);
    detail::P8(out, at, m.kind);
    detail::P8(out, at, m.flags);
    for (int i = 0; i < 2; ++i) detail::P8(out, at, 0);
    return at;
}
inline bool DecodePause(const std::uint8_t* d, std::size_t size, PauseMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnPause) return false;
    std::size_t at = kScnHeader;
    m.cut_no = detail::G32(d, at);
    m.kind = detail::G8(d, at);
    m.flags = detail::G8(d, at);
    return d[14] == 0 && d[15] == 0 && m.kind <= kPageKindMax && m.flags <= kPauseHeld;
}

inline std::size_t EncodeResume(std::uint16_t seq, const ResumeMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnResumeSize || m.flags > kPauseHeld) return 0;
    std::size_t at = detail::Head(out, kScnResume, seq);
    detail::P32(out, at, m.cut_no);
    detail::P8(out, at, m.flags);
    for (int i = 0; i < 3; ++i) detail::P8(out, at, 0);
    return at;
}
inline bool DecodeResume(const std::uint8_t* d, std::size_t size, ResumeMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnResume) return false;
    std::size_t at = kScnHeader;
    m.cut_no = detail::G32(d, at);
    m.flags = detail::G8(d, at);
    return d[13] == 0 && d[14] == 0 && d[15] == 0 && m.flags <= kPauseHeld;
}

inline std::size_t EncodeSkip(std::uint16_t seq, const SkipMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnSkipSize) return 0;
    std::size_t at = detail::Head(out, kScnSkip, seq);
    detail::P32(out, at, m.cut_no);
    detail::PB(out, at, m.guid, 16);
    return at;
}
inline bool DecodeSkip(const std::uint8_t* d, std::size_t size, SkipMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnSkip) return false;
    std::size_t at = kScnHeader;
    m.cut_no = detail::G32(d, at);
    detail::GB(d, at, m.guid, 16);
    return true;
}

inline bool AreaMsgOk(const AreaMsg& m) {
    return m.phase <= kSecLeaving && (m.section == 0 || LinearArea(m.section)) && (m.phase == kSecOpen) == (m.section == 0) && (m.gs & ~kAreaGsMask) == 0;
}
inline std::size_t EncodeArea(std::uint16_t seq, const AreaMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnAreaSize || !AreaMsgOk(m)) return 0;
    std::size_t at = detail::Head(out, kScnArea, seq);
    detail::P16(out, at, m.area);
    detail::P16(out, at, m.prev);
    detail::P16(out, at, m.pending);
    detail::P8(out, at, m.phase);
    detail::P8(out, at, 0);
    detail::P16(out, at, m.section);
    detail::P32(out, at, m.section_no);
    detail::P64(out, at, m.gs);
    return at;
}
inline bool DecodeArea(const std::uint8_t* d, std::size_t size, AreaMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnArea) return false;
    std::size_t at = kScnHeader;
    m.area = detail::G16(d, at);
    m.prev = detail::G16(d, at);
    m.pending = detail::G16(d, at);
    m.phase = detail::G8(d, at);
    const std::uint8_t pad = detail::G8(d, at);
    m.section = detail::G16(d, at);
    m.section_no = detail::G32(d, at);
    m.gs = detail::G64(d, at);
    return pad == 0 && AreaMsgOk(m);
}
// An AREA worth sending at once (the 2 s repeat carries the rest): the area, the pending change, the phase, the section or the
// named bits changed.
inline bool AreaChanged(const AreaMsg& a, const AreaMsg& b) {
    return a.area != b.area || a.pending != b.pending || a.phase != b.phase || a.section != b.section || a.section_no != b.section_no || a.gs != b.gs;
}

inline std::size_t EncodeStoryTag(std::uint16_t seq, const StoryTagMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnStoryTagSize) return 0;
    std::size_t at = detail::Head(out, kScnStoryTag, seq);
    detail::P8(out, at, m.episode);
    detail::P8(out, at, 0);
    detail::P16(out, at, m.main_done);
    detail::P16(out, at, m.sub_done);
    detail::P16(out, at, m.highest_order);
    detail::P32(out, at, m.done_crc);
    return at;
}
inline bool DecodeStoryTag(const std::uint8_t* d, std::size_t size, StoryTagMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnStoryTag) return false;
    std::size_t at = kScnHeader;
    m.episode = detail::G8(d, at);
    const std::uint8_t pad = detail::G8(d, at);
    m.main_done = detail::G16(d, at);
    m.sub_done = detail::G16(d, at);
    m.highest_order = detail::G16(d, at);
    m.done_crc = detail::G32(d, at);
    return pad == 0;
}

// ---------------------------------------------------------------- presence rules
inline bool GuidZero(const std::uint8_t (&g)[16]) {
    for (std::uint8_t b : g)
        if (b) return false;
    return true;
}
inline bool GuidEq(const std::uint8_t (&a)[16], const std::uint8_t (&b)[16]) { return std::memcmp(a, b, 16) == 0; }
// A CUT worth sending at once (the 2 Hz repeat carries the frame): kind, flags, GUID or cut number changed.
inline bool CutChanged(const CutMsg& a, const CutMsg& b) {
    return a.kind != b.kind || a.flags != b.flags || a.cut_no != b.cut_no || !GuidEq(a.guid, b.guid);
}

inline constexpr double kLinkWindowMs = 5000;    // the same GUID first seen on both games within 5 s
inline constexpr double kHoldCapMs = 600000;     // a hold never lasts more than 10 min
// The sender's fall debounce: a kind of 0 goes out only after 300 ms of none (Stage A's roomoutfit::kCutHoldMs), so a one-tick
// gap between back-to-back sequences is not a release and a new hold on the guest.
inline constexpr double kCutFallMs = 300;
inline constexpr double kPartnerStaleMs = 3000;  // a partner in a cutscene repeats its CUT at 2 Hz: silent for 3 s = over
// Linked: both games play the same cutscene (the same non-zero root GUID), first seen within kLinkWindowMs of each other (on the
// local clock; the partner's first-seen time is its CUT's arrival minus its guid_ms).
inline bool Linked(const std::uint8_t (&a)[16], double a_first_ms, const std::uint8_t (&b)[16], double b_first_ms) {
    if (GuidZero(a) || GuidZero(b) || !GuidEq(a, b)) return false;
    const double d = a_first_ms - b_first_ms;
    return d <= kLinkWindowMs && d >= -kLinkWindowMs;
}

enum class Hold : std::uint8_t { none, banner, hold };
struct HoldIn {
    bool sync_on = true;        // session.ini cutscene_sync
    bool hold_on = true;        // session.ini cutscene_hold
    bool local_guest = false;   // this game is the guest (only a guest is ever held)
    bool host_save = false;     // a host_save=1 session is configured
    bool session = false;       // ... and it is active (coop::Active)
    bool in_world = false;      // ... and this game is in the session's world (coop::WorldReady: not the title, not a load)
    bool link_up = false;
    std::uint8_t partner_kind = 0;  // the partner's CUT kind (0 when stale)
    bool linked = false;
    double partner_ms = 0;      // how long the partner has been in it
};
struct HoldOut {
    Hold what = Hold::none;
    const char* why = "";
};
// What this game shows while the partner is in a cutscene: nothing, the banner, or the banner and the guest's input held.
inline HoldOut HoldGuest(const HoldIn& in) {
    if (!in.sync_on) return {Hold::none, "cutscene_sync=0"};
    if (!in.link_up) return {Hold::none, "no link"};
    if (in.partner_kind == kNone) return {Hold::none, "not in a cutscene"};
    if (in.linked) return {Hold::none, "linked"};  // both watch the same scene: nothing to wait for
    if (!in.local_guest) return {Hold::banner, "host (never held)"};
    if (!in.host_save) return {Hold::banner, "host_save=0"};
    if (!in.hold_on) return {Hold::banner, "cutscene_hold=0"};
    if (!in.session) return {Hold::banner, "the co-op save session is off"};
    // A guest at the title screen (EXIT GAME, the menus) or in a load is never held: it re-holds when it is back in the world.
    if (!in.in_world) return {Hold::banner, "not in the world"};
    if (in.partner_ms >= kHoldCapMs) return {Hold::banner, "the 10 min cap"};
    return {Hold::hold, "held"};
}

// ---------------------------------------------------------------- Stage C: the pause mirror and the skip (section 45)
// Either player pauses, only the host skips. host_save=1 only: with host_save=0 the guest is on its own real save and nothing
// here acts (no pause opened or closed, no skip refused or mirrored).
//
// The skip. The guest skips its own copy of a cutscene only when it is not linked to the host's (a linked scene is skipped by
// the host alone) and session.ini cutscene_guest_skip allows it (never: not even its own scenes; solo, the default: its own
// scenes only, its world is disposable and the next story follow overwrites it).
enum class GuestSkip : std::uint8_t { never = 0, solo = 1 };
// session.ini cutscene_guest_skip: "never" / "0", "solo" / "1"; anything else: -1 (the caller keeps its default).
inline int ParseGuestSkip(const char* v) {
    if (!v) return -1;
    if (std::strcmp(v, "never") == 0 || std::strcmp(v, "0") == 0) return 0;
    if (std::strcmp(v, "solo") == 0 || std::strcmp(v, "1") == 0) return 1;
    return -1;
}
inline const char* GuestSkipName(int m) { return m == 0 ? "never" : m == 1 ? "solo" : "?"; }
struct Decision {
    bool act = false;
    const char* why = "";
};
// May this game's OnSkip run? The host always; a guest in a host_save=0 session always (its own save: cosmetic rules only);
// else not while its cutscene is linked to the host's, nor ever with cutscene_guest_skip=never.
inline Decision MaySkip(GuestSkip mode, bool local_guest, bool host_save, bool linked) {
    if (!local_guest) return {true, "host"};
    if (!host_save) return {true, "host_save=0"};
    if (linked) return {false, "linked to the host's cutscene"};
    if (mode == GuestSkip::never) return {false, "cutscene_guest_skip=never"};
    return {true, "solo cutscene"};
}
inline bool GuestMaySkip(GuestSkip mode, bool local_guest, bool linked) { return MaySkip(mode, local_guest, true, linked).act; }

inline constexpr double kEchoMs = 2000;          // our own open / close request's OnOpen / OnClose comes within 2 s
inline constexpr double kSkipOpenWaitMs = 2000;  // the guest's skip mirror: its pause open within 2 s
inline constexpr double kSkipSettleMs = 300;     // ... then OnSkip 300 ms after the page opened
inline constexpr double kSkipCheckMs = 3000;     // ... and whether the cutscene ended, 3 s after OnSkip
inline constexpr double kPressGapMs = 600;       // a held guest's START: one press per 600 ms

// What one game knows when a pause event happens (scene_sync.cpp fills it on the game thread).
struct MirrorIn {
    bool pause_sync = true;          // session.ini cutscene_pause_sync
    bool host_save = false;          // a host_save=1 session
    bool partner = false;            // the link is up and the partner's SCN1 HELLO has kCapPause
    bool local_cut = false;          // this game plays a cutscene (kind != 0)
    std::uint32_t local_cut_no = 0;
    bool partner_cut = false;        // the partner's fresh CUT has kind != 0
    std::uint32_t partner_cut_no = 0;
    bool linked = false;             // both play the same cutscene
    bool partner_held = false;       // the partner's CUT has kFlagHeld (held behind our cutscene)
    bool held = false;               // this game is held behind the partner's cutscene (its input blocked)
    bool pause_open = false;         // this game's DemoPause is open
    bool menu_open = false;          // another menu or a system pause (gs PauseMenu | SystemPause)
};
inline Decision MirrorGate(const MirrorIn& in) {
    if (!in.pause_sync) return {false, "cutscene_pause_sync=0"};
    if (!in.host_save) return {false, "host_save=0"};
    if (!in.partner) return {false, "no partner with the pause mirror"};
    return {true, ""};
}
// Our DemoPause opened (the OnOpen hook): PAUSE to the partner unless it is our own echo of the partner's PAUSE, there is no
// cutscene here, or the partner neither plays the same one nor waits behind ours.
inline Decision LocalOpenSends(const MirrorIn& in, bool echo) {
    if (echo) return {false, "our echo of the partner's pause"};
    const Decision g = MirrorGate(in);
    if (!g.act) return g;
    if (!in.local_cut) return {false, "no cutscene here"};
    if (in.linked) return {true, "linked"};
    if (in.partner_held) return {true, "the partner waits behind our cutscene"};
    return {false, "the partner is not in this cutscene"};
}
// Our DemoPause closed (the OnClose hook; skip_bytes: DemoPause +0x29 or 0x147BE630A was set before it: a skip, not a resume):
// RESUME unless it was a skip or our echo of the partner's RESUME.
inline Decision LocalCloseSends(const MirrorIn& in, bool echo, bool skip_bytes) {
    if (skip_bytes) return {false, "a skip"};
    if (echo) return {false, "our echo of the partner's resume"};
    const Decision g = MirrorGate(in);
    if (!g.act) return g;
    if (in.linked) return {true, "linked"};
    if (in.partner_held) return {true, "the partner waits behind our cutscene"};
    if (in.local_cut) return {false, "the partner is not in this cutscene"};
    return {false, "no cutscene here"};
}
// Does a PAUSE / RESUME name the cutscene this game plays? A held guest's (kPauseHeld) names ours by our cut number; one from a
// partner in its own cutscene names that one by its number, and it must be ours too (linked).
inline Decision NamesOurs(const MirrorIn& in, std::uint32_t cut_no, std::uint8_t flags) {
    if (!in.local_cut) return {false, "no cutscene here"};
    if (flags & kPauseHeld) {
        if (cut_no != in.local_cut_no) return {false, "a stale request (another cut number)"};
        return {true, "the partner waits behind our cutscene"};
    }
    if (!in.linked) return {false, "not linked"};
    if (in.partner_cut && cut_no != in.partner_cut_no) return {false, "a stale request (another cut number)"};
    return {true, "linked"};
}
// The partner's PAUSE: open ours (as the scene 2 debug action does, kind 3) when it names our cutscene and no menu is open.
inline Decision RemotePauseOpens(const MirrorIn& in, const PauseMsg& m) {
    const Decision g = MirrorGate(in);
    if (!g.act) return g;
    const Decision n = NamesOurs(in, m.cut_no, m.flags);
    if (!n.act) return n;
    if (in.pause_open) return {false, "the pause is already open"};
    if (in.menu_open) return {false, "a menu is open"};
    return n;
}
// The partner's RESUME: close ours (OnContinue) when it is open and the RESUME names our cutscene.
inline Decision RemoteResumeCloses(const MirrorIn& in, const ResumeMsg& m) {
    const Decision g = MirrorGate(in);
    if (!g.act) return g;
    if (!in.pause_open) return {false, "no pause open here"};
    return NamesOurs(in, m.cut_no, m.flags);
}
// A guest held behind the host's cutscene has no cutscene (nor pause) of its own: its START (kept from the game by the hold)
// asks the host to pause, or, while the host's CUT says paused, to resume.
enum class Press : std::uint8_t { none, pause, resume };
inline Press HeldPress(const MirrorIn& in, bool partner_paused) {
    if (!MirrorGate(in).act || !in.held || !in.partner_cut) return Press::none;
    return partner_paused ? Press::resume : Press::pause;
}
// The host's SKIP on the guest: skip here too when this game plays the same cutscene (the same non-zero root GUID).
inline Decision RemoteSkipApplies(bool local_guest, bool host_save, bool local_cut, const std::uint8_t (&local_guid)[16], const SkipMsg& m) {
    if (!local_guest) return {false, "not a guest"};
    if (!host_save) return {false, "host_save=0"};
    if (!local_cut) return {false, "no cutscene here"};
    if (GuidZero(local_guid)) return {false, "no root GUID here"};
    if (!GuidEq(local_guid, m.guid)) return {false, "a different cutscene"};
    return {true, "the same cutscene"};
}
// 3 s after a skip: did the cutscene it was for end? (no cutscene now, another cut number, or another root GUID)
inline bool SkipLanded(std::uint32_t cut_no_before, const std::uint8_t (&guid_before)[16], std::uint8_t kind_now, std::uint32_t cut_no_now,
                       const std::uint8_t (&guid_now)[16]) {
    if (kind_now == kNone || cut_no_now != cut_no_before) return true;
    return !GuidEq(guid_before, guid_now);
}

// One partner cutscene, from its start to its end, as the presence tracker sees it (scene_sync.cpp steps it every tick).
struct Episode {
    bool on = false;
    double since = 0;           // local clock: the partner's cutscene start
    std::uint8_t kind = 0;
    std::uint8_t guid[16] = {};
    Hold what = Hold::none;
    bool held = false, ever_held = false, linked = false;
};
struct StepIn {
    double now = 0;
    bool partner_cut = false;   // the partner's latest CUT has kind != 0, is fresh and the link is up
    std::uint8_t kind = 0;
    std::uint8_t guid[16] = {};
    double partner_since = 0;   // local clock: when the partner's cutscene began (arrival - kind_ms)
    bool linked = false;
    HoldIn h;                   // partner_kind / partner_ms / linked filled here
};
struct StepOut {
    bool begin = false, end = false, hold_on = false, hold_off = false, linked = false, guid_changed = false;
    double lasted_ms = 0;
    HoldOut decision;
};
inline StepOut StepEpisode(Episode& e, const StepIn& in) {
    StepOut o;
    if (!in.partner_cut) {
        if (e.on) {
            o.end = true;
            o.lasted_ms = in.now - e.since;
            o.hold_off = e.held;
        }
        e = Episode{};
        return o;
    }
    if (!e.on) {
        e = Episode{};
        e.on = true;
        e.since = in.partner_since > 0 && in.partner_since <= in.now ? in.partner_since : in.now;
        e.kind = in.kind;
        std::memcpy(e.guid, in.guid, 16);
        o.begin = true;
    } else if (!GuidEq(e.guid, in.guid) || e.kind != in.kind) {
        std::memcpy(e.guid, in.guid, 16);
        e.kind = in.kind;
        o.guid_changed = true;
    }
    HoldIn h = in.h;
    h.partner_kind = in.kind;
    h.partner_ms = in.now - e.since;
    h.linked = in.linked;
    o.decision = HoldGuest(h);
    e.what = o.decision.what;
    if (in.linked && !e.linked) o.linked = true;
    e.linked = in.linked;
    const bool want = o.decision.what == Hold::hold;
    if (want != e.held) {
        e.held = want;
        (want ? o.hold_on : o.hold_off) = true;
        if (want) e.ever_held = true;
    }
    return o;
}

// ---------------------------------------------------------------- Stage E: linear sections (design section 7)
// Follow by save, never by an area call on the guest (the mission graph enters these worlds with an in-session area switch;
// called on the guest it would land there without the mission state). The host's area manager (u16 [[0x147AE90E8]+0x48] while
// +0xA8, the pending change +0x4C with DSGameState AreaChanging) gives the section's start and end (StepSection, the host's
// tick); the host tells the guest (AREA); a start or end arms the host's story follow at once (coop_rules StorySectionArm: the
// game's next save there is offered without the 20 s spacing); the guest is held until it is in the same section by that
// save (SectionHold). The other linear moments: the host's Game Over, Knot Space and the staff roll hold the guest, Subspace
// and a boss battle are a banner.
inline const char* SectionName(int a) {
    switch (a) {
        case 500: return "WW1";
        case 510: return "WW2";
        case 520: return "Vietnam";
        case 600: return "the Beach";
        case 700: return "Frange";
        case 1100: return "nightmare 1";
        case 1200: return "nightmare 2";
        case 1400: return "nightmare 4";
    }
    return "?";
}
// "<host> is in <phrase>"
inline const char* SectionPhrase(int a) {
    switch (a) {
        case 500: return "a flashback (WW1)";
        case 510: return "a flashback (WW2)";
        case 520: return "a flashback (Vietnam)";
        case 600: return "the Beach";
        case 700: return "Frange (the firing range)";
        case 1100:
        case 1200:
        case 1400: return "a nightmare";
    }
    return "a linear section";
}
inline const char* PhaseName(std::uint8_t p) {
    switch (p) {
        case kSecOpen: return "open world";
        case kSecEntering: return "entering";
        case kSecIn: return "in";
        case kSecLeaving: return "leaving";
    }
    return "?";
}

inline constexpr double kSectionSettleMs = 3000;     // an announced change that did not come, a leave that went back: 3 s
inline constexpr double kAreaRepeatMs = 2000;        // the host repeats its AREA every 2 s
inline constexpr double kAreaStaleMs = 10000;        // ... silent for 10 s: the guest lets its section hold go
inline constexpr double kSectionCountdownMs = 10000; // a guest held through the whole section: 10 s after its end

struct SectionState {
    bool have = false;
    std::uint8_t phase = kSecOpen;
    std::uint16_t area = kNoArea, prev = kNoArea;  // the last area read, the one before it
    std::uint16_t section = 0;                     // the section's linear area (entering: the target)
    std::uint32_t no = 0;                          // sections started (start and moved)
    double since = 0;                              // the section's start
    std::uint16_t announced = kNoArea;             // the last pending area seen with AreaChanging
    bool load_gap = false;                         // a load ran since the last reading
    bool change_seen = false;                      // AreaChanging seen without a pending area (its read off)
    double odd_since = 0;                          // entering without a change under way / leaving back in: since
};
struct SectionIn {
    double now = 0;
    bool ok = false;        // the area was read (the manager valid)
    bool loading = false;   // a load or setup now: nothing is read (the dev tools' load-hang rule)
    std::uint16_t area = kNoArea, pending = kNoArea;
    bool changing = false;  // DSGameState AreaChanging
    bool pending_ok = true; // the pending area is readable (its byte check)
};
enum class SectionEdge : std::uint8_t { none = 0, start = 1, end = 2, moved = 3 };
inline const char* EdgeName(SectionEdge e) {
    return e == SectionEdge::start ? "start" : e == SectionEdge::end ? "end" : e == SectionEdge::moved ? "moved" : "none";
}
struct SectionOut {
    SectionEdge edge = SectionEdge::none;
    bool area_changed = false;
    bool first = false;      // the first reading (the session began in a section: its own load carries it)
    bool story = false;      // the edge counts for story follow: an announced area change, or no load between the readings
    bool cancelled = false;  // end: the announced change did not come
    std::uint16_t from = kNoArea, to = kNoArea;
    std::uint16_t section = 0;  // start / moved: the new section; end: the one that ended
    double lasted_ms = 0;       // end: how long the section lasted
};
// One host reading (game thread, every tick). A start: the area enters the linear set, or AreaChanging is set with a linear
// pending area (entering). An end: the area is back in the open world (or an entering change did not come within 3 s). A
// move: another linear area. A real save load into a section is not the section's (not announced by AreaChanging: story
// false): the load's own M1 offer carries it.
inline SectionOut StepSection(SectionState& s, const SectionIn& in) {
    SectionOut o;
    // The announcement first: the area itself is unreadable during the change (the manager's valid byte) and a load follows.
    if (in.changing && in.pending != kNoArea) s.announced = in.pending;
    if (in.changing && !in.pending_ok) s.change_seen = true;
    if (in.loading) {
        s.load_gap = true;
        return o;
    }
    if (!in.ok) return o;
    const bool to_lin = in.changing && LinearArea(in.pending);
    const bool to_open = in.changing && OpenArea(in.pending);
    o.from = s.area;
    o.to = in.area;
    if (in.area != s.area) {
        o.area_changed = s.have;
        s.prev = s.area;
        s.area = in.area;
    }
    auto counts = [&](std::uint16_t a) { return !s.load_gap || s.announced == a || s.change_seen; };
    auto begin = [&](SectionEdge e, std::uint16_t sec, std::uint8_t ph) {
        o.story = counts(sec);
        s.phase = ph;
        s.section = sec;
        ++s.no;
        s.since = in.now;
        s.odd_since = 0;
        o.edge = e;
        o.section = sec;
    };
    auto finish = [&](bool cancelled) {
        o.story = !cancelled && counts(in.area);
        o.edge = SectionEdge::end;
        o.cancelled = cancelled;
        o.section = s.section;
        o.lasted_ms = in.now - s.since;
        s.phase = kSecOpen;
        s.section = 0;
        s.odd_since = 0;
    };
    if (!s.have) {
        s.have = true;
        o.first = true;
        o.from = kNoArea;
        if (LinearArea(in.area)) begin(SectionEdge::start, in.area, kSecIn);
        else if (to_lin) begin(SectionEdge::start, in.pending, kSecEntering);
        o.story = false;
    } else {
        switch (s.phase) {
            case kSecOpen:
                if (LinearArea(in.area)) begin(SectionEdge::start, in.area, kSecIn);
                else if (to_lin) begin(SectionEdge::start, in.pending, kSecEntering);
                break;
            case kSecEntering:
                if (in.area == s.section) {
                    s.phase = kSecIn;
                    s.odd_since = 0;
                } else if (LinearArea(in.area)) {
                    begin(SectionEdge::moved, in.area, kSecIn);
                } else if (!to_lin) {  // the change is no longer under way, the area still the old one
                    if (!s.odd_since) s.odd_since = in.now;
                    else if (in.now - s.odd_since >= kSectionSettleMs) finish(true);
                } else {
                    s.odd_since = 0;
                }
                break;
            case kSecIn:
            case kSecLeaving:
                if (OpenArea(in.area)) {
                    finish(false);
                } else if (LinearArea(in.area) && in.area != s.section) {
                    begin(SectionEdge::moved, in.area, kSecIn);
                } else if (to_open) {
                    s.phase = kSecLeaving;
                    s.odd_since = 0;
                } else if (s.phase == kSecLeaving && !in.changing) {  // a leave that did not come: still in it
                    if (!s.odd_since) s.odd_since = in.now;
                    else if (in.now - s.odd_since >= kSectionSettleMs) {
                        s.phase = kSecIn;
                        s.odd_since = 0;
                    }
                }
                break;
        }
    }
    if (o.edge != SectionEdge::none) s.announced = kNoArea, s.change_seen = false;
    s.load_gap = false;
    return o;
}
inline AreaMsg AreaOf(const SectionState& s, std::uint16_t pending, std::uint64_t gs) {
    AreaMsg m;
    m.area = s.have ? s.area : kNoArea;
    m.prev = s.have ? s.prev : kNoArea;
    m.pending = (gs & kGsAreaChanging) ? pending : kNoArea;
    m.phase = s.phase;
    m.section = s.phase == kSecOpen ? 0 : s.section;
    m.section_no = s.no;
    m.gs = gs & kAreaGsMask;
    return m;
}

// The other linear moments, from the host's state bits: the hold ones first.
enum Moment : std::uint8_t { kMomNone = 0, kMomGameOver, kMomKnotSpace, kMomStaffRoll, kMomSubspace, kMomBoss };
inline std::uint8_t MomentOf(std::uint64_t gs) {
    if (gs & kGsGameOver) return kMomGameOver;
    if (gs & kGsKnotSpace) return kMomKnotSpace;
    if (gs & kGsStaffRoll) return kMomStaffRoll;
    if (gs & (kGsSubspace | kGsStaySubspace)) return kMomSubspace;
    if (gs & kGsBossBattle) return kMomBoss;
    return kMomNone;
}
inline bool MomentHolds(std::uint8_t m) { return m == kMomGameOver || m == kMomKnotSpace || m == kMomStaffRoll; }
inline const char* MomentName(std::uint8_t m) {
    switch (m) {
        case kMomGameOver: return "Game Over";
        case kMomKnotSpace: return "Knot Space";
        case kMomStaffRoll: return "the staff roll";
        case kMomSubspace: return "Subspace";
        case kMomBoss: return "a boss battle";
    }
    return "none";
}

enum class SecText : std::uint8_t { none, in_section, left, countdown, moment };
struct SectionHoldIn {
    bool follow_on = true;      // session.ini section_follow
    bool hold_on = true;        // session.ini section_hold
    bool local_guest = false;
    bool host_save = false;
    bool session = false;       // coop::Active, the guest
    bool in_world = false;      // coop::WorldReady
    bool link_up = false;
    bool fresh = false;         // the host's AREA arrived within kAreaStaleMs
    AreaMsg partner;
    bool local_ok = false;      // this game's area was read
    std::uint16_t local_area = kNoArea;
    double now = 0;
    double end_ms = 0;          // the host's last section end, local clock (0: none)
    bool held_at_end = false;   // this guest was held by that section when it ended
    double held_ms = 0;         // how long the current hold has lasted
};
struct SectionHoldOut {
    Hold what = Hold::none;
    SecText text = SecText::none;
    std::uint8_t moment = kMomNone;
    std::uint16_t section = 0;
    double left_ms = 0;         // countdown: what is left
    const char* why = "";
};
// What the guest shows and whether it is held, for the host's AREA. Held while the host is in a section and this game is not
// in the same area (it gets there by the host's next save, story follow); while this game is still in a linear area the host
// has left (the host's next save brings it back); for kSectionCountdownMs after the end of a section it was held through
// (no save inside); and through the host's Game Over, Knot Space and staff roll. host_save=0: the banner only, and nothing
// about this game's own linear areas (its own save). A moment that does not hold (Subspace, a boss battle) never releases a
// section / left / countdown hold: its banner shows only when none of those applies.
inline SectionHoldOut SectionHold(const SectionHoldIn& in) {
    SectionHoldOut o;
    if (!in.follow_on) return o.why = "section_follow=0", o;
    if (!in.link_up) return o.why = "no link", o;
    if (!in.fresh) return o.why = "no AREA from the host", o;
    auto gate = [&](SecText t) {
        o.text = t;
        o.what = Hold::banner;
        if (!in.local_guest) o.why = "host (never held)";
        else if (!in.host_save) o.why = "host_save=0";
        else if (!in.hold_on) o.why = "section_hold=0";
        else if (!in.session) o.why = "the co-op save session is off";
        else if (!in.in_world) o.why = "not in the world";
        else if (in.held_ms >= kHoldCapMs) o.why = "the 10 min cap";
        else o.what = Hold::hold, o.why = "held";
        return o;
    };
    const AreaMsg& p = in.partner;
    const std::uint8_t m = MomentOf(p.gs);
    o.moment = m;
    if (m != kMomNone && MomentHolds(m)) return gate(SecText::moment);
    // a moment that does not hold: its banner only when the section rules below give nothing
    auto open = [&](const char* why) {
        if (m == kMomNone) return o.why = why, o;
        o.what = Hold::banner;
        o.text = SecText::moment;
        o.section = 0;
        o.why = "a banner only";
        return o;
    };
    if (p.phase != kSecOpen && p.section) {
        o.section = p.section;
        if (in.local_ok && in.local_area == p.section) return open("this game is in the same section");
        return gate(SecText::in_section);
    }
    if (!in.host_save) return open("the host is in the open world");
    if (in.local_ok && LinearArea(in.local_area)) {
        o.section = in.local_area;
        return gate(SecText::left);
    }
    if (in.held_at_end && in.end_ms > 0 && in.now >= in.end_ms && in.now - in.end_ms < kSectionCountdownMs) {
        o.left_ms = kSectionCountdownMs - (in.now - in.end_ms);
        return gate(SecText::countdown);
    }
    return open("the host is in the open world");
}

// ---------------------------------------------------------------- text
// Decima's GGUUID text (GearGuidText's order): the first three groups little-endian.
inline void GuidText(const std::uint8_t (&g)[16], char* out, std::size_t cap) {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", g[3], g[2], g[1], g[0], g[5], g[4], g[7],
                  g[6], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}
// "<name> is in a cutscene (12 s)"; held: "<name> is in a cutscene: you wait until it ends (12 s)"; paused (the partner's
// CUT has kFlagPaused): "<name> is in a cutscene (paused)...". name: the partner's Steam name (a nullptr or empty one:
// "Your partner").
inline void BannerText(const char* name, double secs, bool held, char* out, std::size_t cap, bool paused = false) {
    if (!out || !cap) return;
    const char* n = name && name[0] ? name : "Your partner";
    const char* p = paused ? " (paused)" : "";
    if (secs < 0) secs = 0;
    if (held) std::snprintf(out, cap, "%s is in a cutscene%s: you wait until it ends (%.0f s)", n, p, secs);
    else std::snprintf(out, cap, "%s is in a cutscene%s (%.0f s)", n, p, secs);
}
// Stage E: the section / moment banner. name: the host's Steam name ("" / nullptr: "The host").
//   in a section:  "<name> is in a flashback (WW1)", held: "...: you join at their next save there" (a flashback, which
//                  has no save: "...: you follow them in")
//   left:          "<name> is back in the open world: you follow at their next save"
//   countdown:     "<name> is back in the open world: you go on in 7 s"
//   moments:       "<name>'s game is over: you wait for the retry", "<name> is in Knot Space", "<name> watches the staff roll",
//                  "<name> is in Subspace", "<name> is in a boss battle"
inline void SectionText(const char* name, const SectionHoldOut& o, char* out, std::size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    const char* n = name && name[0] ? name : "The host";
    const bool held = o.what == Hold::hold;
    switch (o.text) {
        case SecText::none: return;
        case SecText::in_section:
            std::snprintf(out, cap, "%s is in %s%s", n, SectionPhrase(o.section),
                          !held ? "" : NoSaveArea(o.section) ? ": you follow them in" : ": you join at their next save there");
            return;
        case SecText::left: std::snprintf(out, cap, "%s is back in the open world: you follow at their next save", n); return;
        case SecText::countdown: {
            const int s = static_cast<int>((o.left_ms + 999.0) / 1000.0);
            std::snprintf(out, cap, "%s is back in the open world: you go on in %d s", n, s < 0 ? 0 : s);
            return;
        }
        case SecText::moment:
            switch (o.moment) {
                case kMomGameOver: std::snprintf(out, cap, "%s's game is over%s", n, held ? ": you wait for the retry" : ""); return;
                case kMomKnotSpace: std::snprintf(out, cap, "%s is in Knot Space%s", n, held ? ": you wait until they are back" : ""); return;
                case kMomStaffRoll: std::snprintf(out, cap, "%s watches the staff roll%s", n, held ? ": you wait until it ends" : ""); return;
                case kMomSubspace: std::snprintf(out, cap, "%s is in Subspace", n); return;
                case kMomBoss: std::snprintf(out, cap, "%s is in a boss battle", n); return;
            }
            return;
    }
}
// Stage C: "Paused by <name>" while our cutscene pause is open because the partner paused.
inline void PausedByText(const char* name, char* out, std::size_t cap) {
    if (!out || !cap) return;
    std::snprintf(out, cap, "Paused by %s", name && name[0] ? name : "your partner");
}

}  // namespace st::scenerules
