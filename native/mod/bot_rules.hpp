// Round 44 (M10 G75, docs/coop-session.md "Bots"): buddy bots and delivery bots (Director's Cut), the pure part.
//
// The guest of a host_save=1 session plays a sandbox copy of the host's save, so every bot in her world is a copy of one of HIS
// bots (host-owned). Each world used to run its own copy: a saved follow bot followed HER Sam, delivery bots kept running their
// routes in her sandbox, and a bot the host called after his save was missing for her.
//
// Phase 1 (the interim): while linked, the guest holds every bot of her world that is out of its hangar: hidden (actor vt+0x48)
// and asleep (vt+0x50), so none follows her Sam or runs a route; the bits she set are cleared again when the link goes (only those,
// only on the same in-use actor). A bot that leaves her hangar (or appears out) after her world settled is HER dispatch: it is held
// the same way and ONE line goes into her game's own info log (native UI only; no banner).
// Phase 2 (shared units, as far as built): the host sends BOT1 (5 Hz, channel 6, only to a guest whose scene CAPS says kCap2Bots)
// with his bots that are out: the locator GUID, the actor id, the AI mode / riding mode / dock, the place, rotation and velocity, and
// the owner (whoever the bot follows: the host's Sam for a Follow bot, none for a delivery / return run). Her copy that matches (the
// GUID, then the id it matched before, then the nearest unmatched out copy within kAdoptM) is shown, kept asleep and posed each tick
// at his place (extrapolated along his velocity, at most kExtrapCapMs ahead): a frozen mirror. Unmatched copies stay hidden. The
// place error (her mirror's place when his next frame arrives, against that frame) is kept per bot: p50 / p95 / max in the log.
// Not built here (logged as open): the 32-joint bot pose (the mirror stands in its own idle), a host bot with no copy in her world
// (in her hangar: not drawn, logged once), the partner riding a bot (BotRiding via PartnerSeatAt), bot cargo through the cargo table.
// Pure: no game memory, no Windows. Unit-tested in tests/bot_rules_tests.cpp (ctest st_bot_rules_tests).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace st::botrules {

// ---------------------------------------------------------------- the game's values (ds.exe DC, RE'd round 44)
// DSDeliveryBotGameActor (the registry's actor; the script exports read these fields: CheckDeliveryBotAIMode 0x142B9E170 +0x299,
// CheckDeliveryBotRidingAIMode 0x142B9E1F0 +0x29B, CheckDeliveryBotDockingLocation 0x142B9E1B0 +0x154, IsPlayerRiding 0x142B9E290
// +0x152); the enums from their RTTI (EDSDeliveryBotAIMode 0x144C17780, EDSDeliveryBotRidingAIMode 0x144C177F8,
// EDSDeliveryBotDockingLocation 0x144C176A0).
enum AiMode : std::uint8_t { kFollow = 0, kReturn = 1, kDelivery = 2 };
enum RidingMode : std::uint8_t { kAwaitingCommand = 0, kRideReturn = 1, kRideDelivery = 2 };
enum Dock : std::uint8_t { kHangar = 0, kLaunchBay = 1, kUndocked = 2, kDockInvalid = 3 };
inline const char* AiText(std::uint8_t m) {
    switch (m) {
        case kFollow: return "Follow";
        case kReturn: return "Return";
        case kDelivery: return "Delivery";
        default: return "?";
    }
}
inline const char* RidingText(std::uint8_t m) {
    switch (m) {
        case kAwaitingCommand: return "AwaitingCommand";
        case kRideReturn: return "Return";
        case kRideDelivery: return "Delivery";
        default: return "?";
    }
}
inline const char* DockText(std::uint8_t d) {
    switch (d) {
        case kHangar: return "Hangar";
        case kLaunchBay: return "LaunchBay";
        case kUndocked: return "Undocked";
        case kDockInvalid: return "Invalid";
        default: return "?";
    }
}
// actor +0x88 (the actors' common flags): bit 0 hidden (SetHidden), bit 1 asleep (SetSleeping)
inline constexpr std::uint32_t kBitHidden = 1, kBitAsleep = 2;
inline constexpr std::int32_t kStateRealized = 2;  // actor +0x24: the entity exists (the actor teleport moves it then)

inline constexpr double kSendHz = 5.0;           // the host's BOT1 rate
inline constexpr double kSendGapMs = 1000.0 / kSendHz;
inline constexpr double kScanGapMs = 1000.0;     // the guest's hold scan (and the dispatch watch)
inline constexpr unsigned kSettleScans = 3;      // her world settled: a bot that comes out after this many scans is her dispatch
inline constexpr double kSendM = 1500.0;         // the host sends his out bots this near his Sam (nearest first)
inline constexpr double kAdoptM = 25.0;          // her unmatched out copy this near his bot (no GUID / id match) mirrors it
inline constexpr double kExtrapCapMs = 500.0;    // the mirror runs ahead along his velocity at most this long
inline constexpr double kStaleMs = 2000.0;       // a mirror with no frame for this long is hidden again
inline constexpr double kMovedM = 1.0;           // a held copy found this far from where we put it moved by itself
inline constexpr unsigned kMaxBots = 8;          // per BOT1

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { on = 0, off_solo, off_switch, off_host_save };
// Both roles need host_save=1: the guest's bots are copies of the host's only then (her own world's are hers: untouched).
inline Gate GateOf(int role, bool host_save, bool bot_sync) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!bot_sync) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (not a host or guest)";
        case Gate::off_switch: return "off (bot_sync=0: each world runs its own bots)";
        case Gate::off_host_save: return "off (host_save=0: the guest's bots are her own world's)";
        default: return "?";
    }
}

// ---------------------------------------------------------------- one bot as read
struct Bot {
    std::uint32_t id = 0;             // actor +0x08 (& 0x1FFFFF); differs between the worlds
    bool in_use = false;              // actor +0x20
    std::int32_t state = -1;          // actor +0x24 (kStateRealized)
    std::uint32_t a88 = 0;            // actor +0x88
    bool has_guid = false;            // the locator's GUID (actor +0x18 -> +8), the census key (actor_census_rules.hpp)
    std::uint8_t guid[16] = {};
    std::uint8_t ai = 0, prev_ai = 0, riding_ai = 0, dock = 0, player_riding = 0;
    double pos[3] = {};
    float rot[9] = {};
};
inline bool PosOk(const double (&p)[3]) noexcept {
    for (double v : p)
        if (!std::isfinite(v) || std::fabs(v) > 1e7) return false;
    return true;
}
// Out of its hangar: in the world (following, on a run, at a launch bay). A hangar bot is not in the world.
inline bool Out(const Bot& b) noexcept { return b.in_use && b.dock != kHangar; }
inline bool GuidEq(const std::uint8_t* a, const std::uint8_t* b) noexcept { return std::memcmp(a, b, 16) == 0; }
inline bool GuidZero(const std::uint8_t* g) noexcept {
    for (int i = 0; i < 16; ++i)
        if (g[i]) return false;
    return true;
}
inline double Dist(const double* a, const double* b) noexcept {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The owner (whoever the bot follows): a Follow bot out in the world follows the Sam of the world it runs in, the sender's; a
// delivery or return run follows no one. The guest never owns a bot here (her dispatch is refused).
enum class Owner : std::uint8_t { none = 0, sender = 1 };
inline Owner OwnerOf(const Bot& b) noexcept { return Out(b) && b.ai == kFollow ? Owner::sender : Owner::none; }

// ---------------------------------------------------------------- the guest's hold
// The bits a held copy should have: a mirror (matched to a host bot) is shown and asleep, every other copy hidden and asleep.
inline std::uint32_t WantBits(bool mirrored) noexcept { return mirrored ? kBitAsleep : (kBitHidden | kBitAsleep); }
// The bits to set now (the game's own bits are left alone) and to clear (only bits we set ourselves and do not want any more).
struct BitsStep {
    std::uint32_t set = 0, clear = 0;
};
inline BitsStep StepBits(std::uint32_t a88, std::uint32_t ours, std::uint32_t want) noexcept {
    BitsStep s;
    s.set = want & ~a88 & (kBitHidden | kBitAsleep);
    s.clear = ours & ~want & a88 & (kBitHidden | kBitAsleep);
    return s;
}
// On release (the link gone, bot_sync off, a reset): only the bits we set that are still set.
inline std::uint32_t ReleaseBits(std::uint32_t a88, std::uint32_t ours) noexcept { return ours & a88 & (kBitHidden | kBitAsleep); }

// Her dispatch: a bot that comes out of her hangar after her world settled, or first appears out then near her Sam (a bot that
// streams in far away is not hers to refuse). `known`: this world load saw this bot before (by id); `was_out`: it was out then.
inline constexpr double kDispatchNearM = 150.0;
inline bool IsDispatch(bool known, bool was_out, bool out_now, unsigned scans_since_load, double dist_m) noexcept {
    if (!out_now) return false;
    if (known) return !was_out;
    return scans_since_load >= kSettleScans && dist_m >= 0 && dist_m <= kDispatchNearM;
}
// "Awake follow bot": a bot of her world out, in Follow mode and not asleep: it would follow HER Sam (the wrong Sam).
inline bool WrongSam(const Bot& b) noexcept { return Out(b) && b.ai == kFollow && !(b.a88 & kBitAsleep); }

// ---------------------------------------------------------------- BOT1 (channel 6; only to a guest whose CAPS says kCap2Bots)
// 0 "BOT1", 4 u8 version (1), 5 u8 count (0..kMaxBots), 6 u16 seq, 8 u32 the sender's clock (ms), 12 u32 0;
// then per bot (kEntrySize): 0 GUID[16], 16 u32 actor id, 20 u8 ai, 21 u8 riding ai, 22 u8 dock, 23 u8 flags, 24 f64 pos[3],
// 48 f32 rot[9], 84 f32 vel[3] (m/s).
inline constexpr std::size_t kHeadSize = 16, kEntrySize = 96, kMaxSize = kHeadSize + kMaxBots * kEntrySize;
inline constexpr std::uint8_t kVersion = 1;
inline constexpr std::uint8_t kFlagRiding = 1, kFlagOwnerSender = 2, kFlagRealized = 4, kFlagGuid = 8, kFlagMask = 15;
struct Entry {
    std::uint8_t guid[16] = {};
    std::uint32_t id = 0;
    std::uint8_t ai = 0, riding_ai = 0, dock = 0, flags = 0;
    double pos[3] = {};
    float rot[9] = {};
    float vel[3] = {};
};
struct Frame {
    std::uint16_t seq = 0;
    std::uint32_t sender_ms = 0;
    std::uint8_t n = 0;
    Entry e[kMaxBots];
};
inline Entry EntryOf(const Bot& b, const float (&vel)[3]) noexcept {
    Entry e;
    std::memcpy(e.guid, b.guid, 16);
    e.id = b.id;
    e.ai = b.ai, e.riding_ai = b.riding_ai, e.dock = b.dock;
    e.flags = static_cast<std::uint8_t>((b.player_riding ? kFlagRiding : 0) | (OwnerOf(b) == Owner::sender ? kFlagOwnerSender : 0) |
                                        (b.state == kStateRealized ? kFlagRealized : 0) | (b.has_guid && !GuidZero(b.guid) ? kFlagGuid : 0));
    for (int i = 0; i < 3; ++i) e.pos[i] = b.pos[i], e.vel[i] = vel[i];
    for (int i = 0; i < 9; ++i) e.rot[i] = b.rot[i];
    return e;
}

namespace detail {
inline void Put(std::uint8_t*& p, const void* v, std::size_t n) {
    std::memcpy(p, v, n);
    p += n;
}
inline void Get(const std::uint8_t*& p, void* v, std::size_t n) {
    std::memcpy(v, p, n);
    p += n;
}
inline bool FloatsOk(const float* f, int n) {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(f[i]) || std::fabs(f[i]) > 1e6f) return false;
    return true;
}
}  // namespace detail

inline std::size_t SizeOf(unsigned n) noexcept { return kHeadSize + n * kEntrySize; }
// The bytes written, 0 when it does not fit or a field is out of range.
inline std::size_t Encode(const Frame& f, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || f.n > kMaxBots || cap < SizeOf(f.n)) return 0;
    for (unsigned i = 0; i < f.n; ++i) {
        const Entry& e = f.e[i];
        if ((e.flags & ~kFlagMask) || e.ai > kDelivery || e.riding_ai > kRideDelivery || e.dock > kDockInvalid || !PosOk(e.pos) ||
            !detail::FloatsOk(e.rot, 9) || !detail::FloatsOk(e.vel, 3))
            return 0;
    }
    std::memset(out, 0, SizeOf(f.n));
    std::uint8_t* p = out;
    detail::Put(p, "BOT1", 4);
    *p++ = kVersion;
    *p++ = f.n;
    detail::Put(p, &f.seq, 2);
    detail::Put(p, &f.sender_ms, 4);
    p += 4;
    for (unsigned i = 0; i < f.n; ++i) {
        const Entry& e = f.e[i];
        detail::Put(p, e.guid, 16);
        detail::Put(p, &e.id, 4);
        *p++ = e.ai, *p++ = e.riding_ai, *p++ = e.dock, *p++ = e.flags;
        detail::Put(p, e.pos, 24);
        detail::Put(p, e.rot, 36);
        detail::Put(p, e.vel, 12);
    }
    return SizeOf(f.n);
}
// Strict: the exact size for its count, the magic, the version, the reserved word 0, every field in range.
inline bool Decode(const std::uint8_t* b, std::size_t n, Frame& out) noexcept {
    if (!b || n < kHeadSize || std::memcmp(b, "BOT1", 4) != 0 || b[4] != kVersion || b[5] > kMaxBots || n != SizeOf(b[5])) return false;
    if (b[12] || b[13] || b[14] || b[15]) return false;
    Frame f;
    const std::uint8_t* p = b + 5;
    f.n = *p++;
    detail::Get(p, &f.seq, 2);
    detail::Get(p, &f.sender_ms, 4);
    p += 4;
    for (unsigned i = 0; i < f.n; ++i) {
        Entry& e = f.e[i];
        detail::Get(p, e.guid, 16);
        detail::Get(p, &e.id, 4);
        e.ai = *p++, e.riding_ai = *p++, e.dock = *p++, e.flags = *p++;
        detail::Get(p, e.pos, 24);
        detail::Get(p, e.rot, 36);
        detail::Get(p, e.vel, 12);
        if ((e.flags & ~kFlagMask) || e.ai > kDelivery || e.riding_ai > kRideDelivery || e.dock > kDockInvalid || !PosOk(e.pos) ||
            !detail::FloatsOk(e.rot, 9) || !detail::FloatsOk(e.vel, 3))
            return false;
    }
    out = f;
    return true;
}

// ---------------------------------------------------------------- the host's velocity
// From his previous read of the same bot (by actor id): (pos - prev) / dt, 0 when dt is under 20 ms or over 2 s or a jump over
// 50 m/s (a teleport: no velocity to run ahead with).
inline void Velocity(const double (&prev)[3], double prev_ms, const double (&pos)[3], double now_ms, float (&vel)[3]) noexcept {
    vel[0] = vel[1] = vel[2] = 0;
    const double dt = (now_ms - prev_ms) / 1000.0;
    if (!(dt >= 0.02 && dt <= 2.0) || !PosOk(prev) || !PosOk(pos)) return;
    float v[3];
    double sp = 0;
    for (int i = 0; i < 3; ++i) v[i] = static_cast<float>((pos[i] - prev[i]) / dt), sp += static_cast<double>(v[i]) * v[i];
    if (std::sqrt(sp) > 50.0) return;
    for (int i = 0; i < 3; ++i) vel[i] = v[i];
}

// ---------------------------------------------------------------- the guest's match
// Her copies (out of the hangar) and which host bot each mirrors. Match order per host bot: the same GUID; then the copy it
// matched before (`sticky`: her actor id, 0 none) while that copy is still there and not taken; then the nearest untaken copy
// within kAdoptM that has no GUID of its own or whose GUID no host bot claims. -1: no copy here.
struct Copy {
    std::uint32_t id = 0;
    bool has_guid = false;
    std::uint8_t guid[16] = {};
    double pos[3] = {};
};
inline std::vector<int> MatchAll(const Frame& f, const std::vector<Copy>& copies, const std::uint32_t* sticky /* f.n entries or null */) {
    std::vector<int> m(f.n, -1);
    std::vector<char> taken(copies.size(), 0);
    // 1. GUID
    for (unsigned i = 0; i < f.n; ++i) {
        if (!(f.e[i].flags & kFlagGuid)) continue;
        for (std::size_t c = 0; c < copies.size(); ++c)
            if (!taken[c] && copies[c].has_guid && GuidEq(copies[c].guid, f.e[i].guid)) {
                m[i] = static_cast<int>(c), taken[c] = 1;
                break;
            }
    }
    const auto claimed = [&](const Copy& c) {
        if (!c.has_guid) return false;
        for (unsigned i = 0; i < f.n; ++i)
            if ((f.e[i].flags & kFlagGuid) && GuidEq(c.guid, f.e[i].guid)) return true;
        return false;
    };
    // 2. sticky
    if (sticky)
        for (unsigned i = 0; i < f.n; ++i) {
            if (m[i] >= 0 || !sticky[i]) continue;
            for (std::size_t c = 0; c < copies.size(); ++c)
                if (!taken[c] && copies[c].id == sticky[i] && !claimed(copies[c])) {
                    m[i] = static_cast<int>(c), taken[c] = 1;
                    break;
                }
        }
    // 3. the nearest within kAdoptM
    for (unsigned i = 0; i < f.n; ++i) {
        if (m[i] >= 0) continue;
        double best = kAdoptM;
        int bi = -1;
        for (std::size_t c = 0; c < copies.size(); ++c) {
            if (taken[c] || claimed(copies[c]) || !PosOk(copies[c].pos)) continue;
            const double d = Dist(copies[c].pos, f.e[i].pos);
            if (d <= best) best = d, bi = static_cast<int>(c);
        }
        if (bi >= 0) m[i] = bi, taken[static_cast<std::size_t>(bi)] = 1;
    }
    return m;
}

// ---------------------------------------------------------------- the mirror's place
// His place `age_ms` after his frame, along its velocity, at most kExtrapCapMs ahead (never behind).
inline void Extrapolate(const Entry& e, double age_ms, double (&out)[3]) noexcept {
    double t = age_ms;
    if (!(t > 0)) t = 0;
    if (t > kExtrapCapMs) t = kExtrapCapMs;
    for (int i = 0; i < 3; ++i) out[i] = e.pos[i] + static_cast<double>(e.vel[i]) * (t / 1000.0);
}

// ---------------------------------------------------------------- the place error
// The last kErrCap samples (m); the percentile of a copy (nearest rank).
inline constexpr std::size_t kErrCap = 1024;
struct ErrStats {
    std::vector<float> v;
    std::size_t next = 0;
    std::uint64_t n = 0;
    float max = 0;
    void Add(double e) {
        if (!std::isfinite(e) || e < 0) return;
        const float f = static_cast<float>(e);
        if (v.size() < kErrCap) v.push_back(f);
        else v[next] = f, next = (next + 1) % kErrCap;
        ++n;
        if (f > max) max = f;
    }
    void Clear() { v.clear(), next = 0, n = 0, max = 0; }
};
inline double Percentile(const std::vector<float>& v, double q) {
    if (v.empty()) return 0;
    std::vector<float> s(v);
    std::sort(s.begin(), s.end());
    if (!(q > 0)) return s.front();
    if (q >= 1) return s.back();
    std::size_t k = static_cast<std::size_t>(std::ceil(q * static_cast<double>(s.size())));
    if (k < 1) k = 1;
    return s[k - 1];
}

}  // namespace st::botrules
