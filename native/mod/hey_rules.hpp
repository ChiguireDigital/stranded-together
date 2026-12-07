// Round 42 (M7 G60 follow-up, docs/coop-session.md "The Hey relay"): the 'Hey' call relayed, the pure part. hey_relay.cpp sees
// this game's own shout (the pad call button: the input function kDSFunctionCommon_Shout 0xE2, the on-foot shout handler
// 0x1428C51F0 and the zipline's 0x14285B750 queue one of Sam's shout situations on his voice manager) and sends HEY1; the
// partner's game plays the same shout situation through its own voice path (partner_voice's DSTalkComponent::PlaySentence on the
// invisible echo at the partner body's head: positional, the game's own subtitle when the line has one). No icon, banner or
// info-log line (the user's native-UI rule): the voice is the signal; log lines only. Unit-tested in tests/hey_rules_tests.cpp.
// No game.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::heyrules {

// ---------------------------------------------------------------- the shout situations (ds.exe, docs/audio-research.md 12.1)
// Sam's shout situations (DSSentenceSituationResource.SituationStringHash, CRC-32C init 0 no final xor, & 0x7FFFFFFF); no ds.exe
// string names them. The on-foot handler 0x1428C51F0 cycles a counter (ctrl + 0x3EC) through one of three tables:
inline constexpr std::uint32_t kOnFoot[4] = {0x62F7EBFDu, 0x71A71809u, 0x03CC9B0Au, 0x5706FFE1u};     // 0x144BD1660, the normal call
inline constexpr std::uint32_t kOnFootAlt[4] = {0x3A044741u, 0x2954B4B5u, 0x5B3F37B6u, 0x0FF5535Du};  // 0x144BD1680 (player state 0x6F)
inline constexpr std::uint32_t kGesture[12] = {0x674217BCu, 0x7412E448u, 0x0679674Bu, 0x52B303A0u, 0x20D880A3u, 0x33887357u,
                                               0x41E3F054u, 0x1FF0CC70u, 0x6D9B4F73u, 0x068B0CC8u, 0x74E08FCBu, 0x67B07C3Fu};  // 0x144BD1600
inline constexpr std::uint32_t kZipline = 0x50E4B74Eu;  // 0x14285B750 after its 0xE2 check: the call on a zipline

enum class Path : std::uint8_t { none = 0, on_foot, on_foot_alt, gesture, zipline };
inline Path PathOf(std::uint32_t hash) {
    for (std::uint32_t h : kOnFoot)
        if (h == hash) return Path::on_foot;
    for (std::uint32_t h : kOnFootAlt)
        if (h == hash) return Path::on_foot_alt;
    for (std::uint32_t h : kGesture)
        if (h == hash) return Path::gesture;
    return hash == kZipline ? Path::zipline : Path::none;
}
inline bool KnownShout(std::uint32_t hash) { return PathOf(hash) != Path::none; }
inline const char* PathText(Path p) {
    switch (p) {
        case Path::on_foot: return "the call on foot";
        case Path::on_foot_alt: return "the call on foot (the 0x6F state's lines)";
        case Path::gesture: return "the call with a gesture";
        case Path::zipline: return "the call on a zipline";
        default: return "not a shout";
    }
}
// The index of the hash in its table (0 for the zipline; -1 not a shout).
inline int IndexOf(std::uint32_t hash) {
    for (int i = 0; i < 4; ++i)
        if (kOnFoot[i] == hash || kOnFootAlt[i] == hash) return i;
    for (int i = 0; i < 12; ++i)
        if (kGesture[i] == hash) return i;
    return hash == kZipline ? 0 : -1;
}

// ---------------------------------------------------------------- HEY1 (channel 6, 20 B; only to a game whose SCN1 CAPS says kCap2Hey)
// 0 "HEY1", 4 u8 flags, 5 u8 0, 6 u16 0, 8 u32 seq, 12 u32 the shout situation hash, 16 u32 the sender's clock (ms, low half of
// its QueryPerformanceCounter clock: on one machine the receiver's own clock reads the same). Little-endian.
inline constexpr std::size_t kSize = 20;
inline constexpr std::uint8_t kFromHost = 1;   // the host shouted (else the guest)
inline constexpr std::uint8_t kSam = 2;        // the sender's character is Sam (his shout is Sam's voice)
inline constexpr std::uint8_t kVoiceSync = 4;  // the sender has voice_sync=1: its STS1 carries the same shout as a talk
inline constexpr std::uint8_t kDev = 8;        // the sandbox dev op's shout (debug action hey 1), not the pad's
inline constexpr std::uint8_t kFlagMask = 15;

struct HeyMsg {
    std::uint8_t flags = 0;
    std::uint32_t seq = 0;
    std::uint32_t hash = 0;
    std::uint32_t sender_ms = 0;
};

inline void Put32(std::uint8_t* b, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline std::uint32_t Get32(const std::uint8_t* b) {
    return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) | (static_cast<std::uint32_t>(b[2]) << 16) |
           (static_cast<std::uint32_t>(b[3]) << 24);
}
inline bool HashOk(std::uint32_t h) { return h != 0 && h <= 0x7FFFFFFFu; }

// The bytes written (kSize), 0 when it does not fit or a field is out of range.
inline std::size_t Encode(const HeyMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kSize || (m.flags & ~kFlagMask) != 0 || !HashOk(m.hash)) return 0;
    std::memset(out, 0, kSize);
    std::memcpy(out, "HEY1", 4);
    out[4] = m.flags;
    Put32(out + 8, m.seq);
    Put32(out + 12, m.hash);
    Put32(out + 16, m.sender_ms);
    return kSize;
}
// Strict: the exact size, the magic, known flags only, the reserved bytes 0, a situation hash's range. A hash this build does not
// know as a shout decodes (Decide refuses it, logged): a newer build may know more.
inline bool Decode(const std::uint8_t* b, std::size_t n, HeyMsg& m) {
    if (!b || n != kSize || std::memcmp(b, "HEY1", 4) != 0) return false;
    if ((b[4] & ~kFlagMask) != 0 || b[5] != 0 || b[6] != 0 || b[7] != 0) return false;
    HeyMsg r;
    r.flags = b[4];
    r.seq = Get32(b + 8);
    r.hash = Get32(b + 12);
    r.sender_ms = Get32(b + 16);
    if (!HashOk(r.hash)) return false;
    m = r;
    return true;
}

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { off_solo, off_ini, on };
inline Gate GateOf(int role, bool hey_relay) { return role != 1 && role != 2 ? Gate::off_solo : !hey_relay ? Gate::off_ini : Gate::on; }
inline const char* GateText(Gate g) {
    switch (g) {
        case Gate::off_solo: return "off (not a host or guest)";
        case Gate::off_ini: return "off (hey_relay=0)";
        default: return "on: this player's shout is played from the partner body on the partner's game and the partner's here";
    }
}

// ---------------------------------------------------------------- the sender
inline constexpr double kSendGapMs = 2000.0;  // at most one HEY1 per 2 s (the game's own call repeats about every 1.5 s)
inline bool SendAllowed(double last_send_ms, double now_ms) { return now_ms - last_send_ms >= kSendGapMs; }
inline std::uint8_t FlagsOf(bool host, bool sam, bool voice_sync, bool dev) {
    return static_cast<std::uint8_t>((host ? kFromHost : 0) | (sam ? kSam : 0) | (voice_sync ? kVoiceSync : 0) | (dev ? kDev : 0));
}

// ---------------------------------------------------------------- the receiver
inline constexpr double kPlayGapMs = 1500.0;  // played at most this often (a burst after a stall plays once)
// fragile (round 45, the user's decision (d) of 2026-12-05): this game's partner body is Fragile's porter suit: Fragile's radio line
// "Hey Sam." is played from it instead of the shout situation (never Sam's voice from her body; whatever the Sam flag says).
enum class Verdict : std::uint8_t { play, dup, unknown, not_sam, voice_sync, rate, fragile };
inline constexpr int kVerdicts = 7;
inline const char* VerdictText(Verdict v) {
    switch (v) {
        case Verdict::play: return "played";
        case Verdict::fragile: return "Fragile's line \"Hey Sam.\" (the partner body is Fragile's porter suit)";
        case Verdict::dup: return "not played: a duplicate (not newer than the last one)";
        case Verdict::unknown: return "not played: not a shout situation this build knows";
        case Verdict::not_sam: return "not played: the partner's character is not Sam (his shout is Sam's voice: never from her body)";
        case Verdict::voice_sync: return "not played here: voice_sync=1 on both games plays the same shout as the partner's talk (STS1)";
        default: return "not played: under 1.5 s after the last one played";
    }
}
struct Rx {
    bool have_gen = false, have_seq = false;
    std::uint32_t gen = 0, last_seq = 0;
    double last_play_ms = -1e18;
};
// gen: the link session the message came in; local_voice_sync: this game has voice_sync=1 (partner_voice plays STS1 talks);
// partner_fragile (round 45): this game draws the partner body as Fragile's porter suit (realbody::SlotIsFragileSuit(partner)).
// A Fragile body gets Fragile's line, never the shout situation (Sam's voice), so neither the Sam flag nor voice_sync matters
// there (her STS1 carries no Sam line); the duplicate, unknown and rate checks are the same.
inline Verdict Decide(Rx& r, const HeyMsg& m, std::uint32_t gen, bool local_voice_sync, bool partner_fragile, double now_ms) {
    if (!r.have_gen || gen != r.gen) r.have_gen = true, r.gen = gen, r.have_seq = false;  // a new link session: its seqs start again
    if (r.have_seq && static_cast<std::int32_t>(m.seq - r.last_seq) <= 0) return Verdict::dup;
    r.have_seq = true, r.last_seq = m.seq;
    if (!KnownShout(m.hash)) return Verdict::unknown;
    if (partner_fragile) {
        if (now_ms - r.last_play_ms < kPlayGapMs) return Verdict::rate;
        r.last_play_ms = now_ms;
        return Verdict::fragile;
    }
    if (!(m.flags & kSam)) return Verdict::not_sam;
    if ((m.flags & kVoiceSync) && local_voice_sync) return Verdict::voice_sync;
    if (now_ms - r.last_play_ms < kPlayGapMs) return Verdict::rate;
    r.last_play_ms = now_ms;
    return Verdict::play;
}
inline Verdict Decide(Rx& r, const HeyMsg& m, std::uint32_t gen, bool local_voice_sync, double now_ms) {
    return Decide(r, m, gen, local_voice_sync, false, now_ms);
}
// Which sentence of the situation's list: the game picks its own; the relay takes seq modulo the count (never 0 sentences).
inline unsigned PickOf(std::uint32_t seq, unsigned count) { return count ? static_cast<unsigned>(seq % count) : 0; }
// The time from the shout on the sender's clock to now on this one, when the two read the same clock (one machine: the
// difference is small and not negative); else -1 (another machine: unknown).
inline double SameClockDelayMs(std::uint32_t sender_ms, std::uint32_t now_ms) {
    const std::int32_t d = static_cast<std::int32_t>(now_ms - sender_ms);
    return d >= 0 && d < 60000 ? static_cast<double>(d) : -1.0;
}

// ---------------------------------------------------------------- round 45: Fragile's "Hey Sam." (the user's decision (d))
// Fragile has no call or situation line of her own. Her radio line "Hey Sam." (voice vr0040_frg; text "Hey Sam." in English) is a
// SentenceResource of the mission lines core below, loaded on demand by the receiving game (a StreamingRef by path and GUID, the
// story_jump MovieRef pattern), held while it plays and released kHoldMs after the last play. Found offline with
// tools/re/ds_archive.py (core --strings; the 109-byte object at 77971 of that core, its LocalizedTextResource "Hey Sam.").
inline constexpr const char* kFragileHeyCore = "localized/sentences/ds_lines_mission/lines_m00210/sentences";
// Its ObjectUUID as the game holds it (+0x08; e2369193-9b86-eb43-9d75-4de548a3ce94 in ds_archive.py's little-endian text; its
// sounds are sentences_sentence_939136e2-869b-43eb-9d75-4de548a3ce94.wem.<language>).
inline constexpr std::uint8_t kFragileHeyGuid[16] = {0x93, 0x91, 0x36, 0xE2, 0x86, 0x9B, 0x43, 0xEB,
                                                     0x9D, 0x75, 0x4D, 0xE5, 0x48, 0xA3, 0xCE, 0x94};
inline bool IsFragileHey(const std::uint8_t* guid) { return guid && std::memcmp(guid, kFragileHeyGuid, 16) == 0; }

inline constexpr double kLoadTimeoutMs = 10000.0;  // the reference never loaded: given up (released) for this call
inline constexpr double kPlayWaitMs = 5000.0;      // a call that waited longer for the load is not played (too late to fit the call)
inline constexpr double kHoldMs = 15000.0;         // the loaded line is held this long after its last play (the line is ~1 s), then released
inline constexpr unsigned kMaxLoadFails = 3;       // this many failed loads: the line is off for the session (log only)

// The loader's state (game thread). The impure side does the act LineStep returns and reports back.
enum class LinePhase : std::uint8_t { idle, loading, ready, off };
struct Line {
    LinePhase phase = LinePhase::idle;
    bool want = false;          // a call waits to be played
    std::uint32_t want_seq = 0;
    double want_ms = 0;         // when that call came
    double load_ms = 0;         // when the reference was asked for
    double used_ms = 0;         // the last play (or the load, before one)
    unsigned fails = 0, loads = 0, plays = 0, late = 0, releases = 0;
};
enum class LineAct : std::uint8_t { none, load, play, late, timeout, release };
inline const char* LineActText(LineAct a) {
    switch (a) {
        case LineAct::load: return "load";
        case LineAct::play: return "play";
        case LineAct::late: return "late";
        case LineAct::timeout: return "timeout";
        case LineAct::release: return "release";
        default: return "none";
    }
}
// A call to play (a newer one replaces a waiting one). False: the line is off for the session.
inline bool LineWant(Line& l, std::uint32_t seq, double now_ms) {
    if (l.phase == LinePhase::off) return false;
    l.want = true, l.want_seq = seq, l.want_ms = now_ms;
    return true;
}
// Every tick: what to do now. loaded: the reference holds the resource (only read while loading). The state moves on here, except
// a load the impure side could not even ask for (LineFailed) and a play's outcome (LinePlayed).
inline LineAct LineStep(Line& l, bool loaded, double now_ms) {
    switch (l.phase) {
        case LinePhase::off: return LineAct::none;
        case LinePhase::idle:
            if (!l.want) return LineAct::none;
            if (now_ms - l.want_ms > kPlayWaitMs) return l.want = false, ++l.late, LineAct::late;
            l.phase = LinePhase::loading, l.load_ms = now_ms, ++l.loads;
            return LineAct::load;
        case LinePhase::loading:
            if (loaded) {
                l.phase = LinePhase::ready, l.used_ms = now_ms;
                break;  // ready: the same tick may play
            }
            if (now_ms - l.load_ms <= kLoadTimeoutMs) return LineAct::none;
            l.want = false, l.phase = ++l.fails >= kMaxLoadFails ? LinePhase::off : LinePhase::idle;
            return LineAct::timeout;  // the impure side releases the reference
        case LinePhase::ready: break;
    }
    if (l.want) {
        l.want = false;
        if (now_ms - l.want_ms > kPlayWaitMs) return ++l.late, LineAct::late;
        l.used_ms = now_ms;
        return LineAct::play;
    }
    if (now_ms - l.used_ms < kHoldMs) return LineAct::none;
    l.phase = LinePhase::idle, ++l.releases;
    return LineAct::release;
}
// The load could not be asked for or the loaded object is not the line (the impure side released what it had): the call is
// dropped; kMaxLoadFails of them turn the line off. hard: off at once (a call into the game faulted).
inline void LineFailed(Line& l, bool hard) {
    l.want = false;
    l.phase = hard || ++l.fails >= kMaxLoadFails ? LinePhase::off : LinePhase::idle;
}
inline void LinePlayed(Line& l, bool ok) { l.plays += ok ? 1u : 0u; }

}  // namespace st::heyrules
