// Round 44 (M10 G76, docs/coop-session.md "Floating carriers"): floating carriers as the fourth shared vehicle kind, the pure part.
// CAR1 (one body inside an SVM1 message of external type 53 on the link's reliable ordered channel 3, vehicle_share.hpp
// RegisterHandler / SendEvent), the identity match (G28), the hold classification, the host-validated ownership (the VOWN
// pattern), the mirror's extrapolation and the place error. No game memory, no link, no Windows: unit-tested in
// tests/carrier_rules_tests.cpp.
//
// The game (RE'd round 44): a carrier is a DSCartGameActor (actor type 9: id & 0x1FE000 == 0x12000) whose entity is a
// DSHoveringCartEntity. The entity's +0x77C is the actor id of what pulls it (0x1FFFFF none; a cart id: it is chained behind that
// cart, the root walk 0x14264EAD0 follows the chain), +0x774 the cart chained behind it, +0x314 every entity's own actor id (so
// "pulled by our Sam" is root == Sam entity +0x314, "towed by a vehicle" is root == that vehicle entity's +0x314). Our Sam rides it
// when his entity's parent (+0x70) is the cart entity.
//
// Identity (G28, runs 20261203-231551 / -231138): both worlds of a complete save hold the same carts under the same actor ids at
// the same places; there is no locator GUID and places repeat (three carts on one spot), so a cart is matched by its actor id AND
// its home (its first place after the world load) within kMatchM, or the partner's home within kMatchM of our copy's current place.
//
// Ownership (host-validated, the VOWN pattern): the host owns every carrier. The guest claims one when her Sam pulls / rides it or a
// vehicle she drives tows it; the host grants unless his own Sam (or his vehicle) holds his copy; she releases it 2 s after her
// hold ends (at rest), and the host announces it back. The owner sends CAR1 frames of the carriers it holds (15 a second while
// one moves, once a second at rest for kRestFrames); the other world poses its matched copy every tick with the actor teleport
// (held asleep) and logs the place error.
// Round 45 (review fix): the host's word wins over a stale view of hers (his take-back on a link drop, his world reload): see
// "stale ownership views" below.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace st::carrules {

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { on = 0, off_solo, off_switch, off_host_save };
// Both roles need host_save=1 (the guest's carriers are copies of the host's only then).
inline Gate GateOf(int role, bool host_save, bool carrier_sync) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!carrier_sync) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (solo)";
        case Gate::off_switch: return "off (session.ini carrier_sync=0)";
        case Gate::off_host_save: return "off (host_save=0: each world's carriers are its own)";
    }
    return "?";
}

// ---------------------------------------------------------------- ids
inline constexpr std::uint32_t kNoId = 0x1FFFFF;
inline bool IsCartId(std::uint32_t id) noexcept { return id != kNoId && (id & 0x1FE000u) == 0x12000u; }
inline constexpr int kMaxChain = 8;
// The root of a chain: follow `puller` while it is a cart (`next(id)` gives that cart's puller, kNoId when unknown). kNoId: none.
template <class Next>
std::uint32_t RootOf(std::uint32_t puller, Next next) {
    std::uint32_t id = puller;
    for (int i = 0; i < kMaxChain && IsCartId(id); ++i) {
        const std::uint32_t up = next(id);
        if (up == kNoId) return kNoId;  // the chain's front cart has no puller: nobody pulls the chain
        id = up;
    }
    return IsCartId(id) ? kNoId : id;
}

// ---------------------------------------------------------------- the hold (what holds a carrier in one world)
enum class Hold : std::uint8_t { none = 0, sam = 1, ride = 2, vehicle = 3, other = 4, dev = 5 };
inline const char* HoldText(Hold h) noexcept {
    switch (h) {
        case Hold::none: return "none";
        case Hold::sam: return "pulled by Sam";
        case Hold::ride: return "ridden by Sam";
        case Hold::vehicle: return "towed by a vehicle";
        case Hold::other: return "pulled by another actor";
        case Hold::dev: return "dev tow";
    }
    return "?";
}
struct HoldIn {
    std::uint32_t root = kNoId;     // RootOf(entity +0x77C)
    std::uint32_t sam_id = kNoId;   // our Sam entity +0x314
    bool sam_rides = false;         // our Sam's parent is this cart (or the chain's front cart)
    bool dev_tow = false;           // the dev op's tow is on for it
    std::uint32_t vehicle_host_id = 0;  // the root is a shared vehicle: the host's id of it (0: not a shared vehicle)
    bool vehicle_ours = false;      // ... and our world owns that vehicle (VOWN)
};
struct HoldOut {
    Hold hold = Hold::none;
    bool ours = false;              // our world holds it (the owner's side)
    std::uint32_t tow_host_id = 0;  // Hold::vehicle: the towing vehicle (the host's id)
};
inline HoldOut Classify(const HoldIn& in) noexcept {
    HoldOut o;
    if (in.sam_rides) return o.hold = Hold::ride, o.ours = true, o;
    if (in.root != kNoId && in.sam_id != kNoId && in.root == in.sam_id) return o.hold = Hold::sam, o.ours = true, o;
    if (in.root != kNoId && in.vehicle_host_id) return o.hold = Hold::vehicle, o.ours = in.vehicle_ours, o.tow_host_id = in.vehicle_host_id, o;
    if (in.dev_tow) return o.hold = Hold::dev, o.ours = true, o;
    if (in.root != kNoId) return o.hold = Hold::other, o;
    return o;
}

// ---------------------------------------------------------------- identity
inline constexpr double kMatchM = 2.0;
inline double Dist(const double (&a)[3], const double (&b)[3]) noexcept {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
inline bool PosOk(const double (&p)[3]) noexcept {
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::fabs(p[0]) < 1e6 && std::fabs(p[1]) < 1e6 && std::fabs(p[2]) < 1e6 &&
           !(p[0] == 0 && p[1] == 0 && p[2] == 0);
}
enum class MatchHow : std::uint8_t { none = 0, home = 1, place = 2 };
inline const char* MatchText(MatchHow m) noexcept { return m == MatchHow::home ? "id + home" : m == MatchHow::place ? "id + place" : "no match"; }
// Our copy (`id`, its home, its current place) of the partner's carrier (`pid`, its home).
inline MatchHow Match(std::uint32_t id, const double (&home)[3], const double (&cur)[3], std::uint32_t pid, const double (&phome)[3]) noexcept {
    if (id != pid || !IsCartId(id) || !PosOk(phome)) return MatchHow::none;
    if (PosOk(home) && Dist(home, phome) <= kMatchM) return MatchHow::home;
    if (PosOk(cur) && Dist(cur, phome) <= kMatchM) return MatchHow::place;
    return MatchHow::none;
}

// ---------------------------------------------------------------- ownership (host-validated; the VOWN pattern)
inline constexpr std::uint8_t kOwnerHost = 0, kOwnerGuest = 1;
struct Own {
    std::uint8_t owner = kOwnerHost;
    std::uint32_t epoch = 0;
};
enum class Deny : std::uint8_t { none = 0, host_holds = 1, unknown = 2, world = 3, already = 4 };
inline const char* DenyText(Deny d) noexcept {
    switch (d) {
        case Deny::none: return "-";
        case Deny::host_holds: return "the host's Sam / vehicle holds it";
        case Deny::unknown: return "no matching carrier in the host's world";
        case Deny::world: return "not in the same world";
        case Deny::already: return "already hers";
    }
    return "?";
}
struct OwnStep {
    Own next;
    bool grant = false;
    Deny deny = Deny::none;
};
// Host: the guest claims (her world holds it). The host wins every tie.
inline OwnStep HostOnClaim(const Own& s, bool known, bool same_world, bool host_holds) noexcept {
    OwnStep o;
    o.next = s;
    if (!same_world) return o.deny = Deny::world, o;
    if (!known) return o.deny = Deny::unknown, o;
    if (s.owner == kOwnerGuest) return o.grant = true, o.deny = Deny::already, o;  // a repeat: the same grant again
    if (host_holds) return o.deny = Deny::host_holds, o;
    o.next.owner = kOwnerGuest, o.next.epoch = s.epoch + 1, o.grant = true;
    return o;
}
// Host: the guest releases it (or her link went away): back to the host at a new epoch. False: it was the host's already.
inline bool HostOnRelease(Own& s) noexcept {
    if (s.owner != kOwnerGuest) return false;
    s.owner = kOwnerHost, ++s.epoch;
    return true;
}
// Guest: a grant / back announcement from the host. Taken when it is newer (or the same epoch, the same owner).
inline bool GuestOnAnnounce(Own& s, std::uint8_t owner, std::uint32_t epoch) noexcept {
    if (epoch < s.epoch || owner > 1) return false;
    s.owner = owner, s.epoch = epoch;
    return true;
}
inline constexpr double kReleaseAfterMs = 2000.0;  // her hold ended this long ago (at rest): RELEASE
inline constexpr double kClaimGapMs = 1000.0;      // a claim is repeated at most this often while unanswered

// ---------------------------------------------------------------- CAR1
inline constexpr std::uint8_t kSvmType = 53;  // vehicle_share's external type for CAR1 (48..52 are taken; 54 is VBT1)
inline constexpr std::uint8_t kMagic[4] = {'C', 'A', 'R', '1'};
inline constexpr std::size_t kSvmHeaderSize = 8;
inline constexpr std::size_t kHead = 20;
inline constexpr std::size_t kEntrySize = 100;
inline constexpr std::size_t kMaxEntries = 8;
inline constexpr std::size_t kMaxSize = kSvmHeaderSize + kHead + kMaxEntries * kEntrySize;  // 828 (the link's 1024 cap)
enum class Kind : std::uint8_t { frame = 1, claim = 2, grant = 3, deny = 4, release = 5, back = 6 };
inline const char* KindText(Kind k) noexcept {
    switch (k) {
        case Kind::frame: return "FRAME";
        case Kind::claim: return "CLAIM";
        case Kind::grant: return "GRANT";
        case Kind::deny: return "DENY";
        case Kind::release: return "RELEASE";
        case Kind::back: return "BACK";
    }
    return "?";
}
// ---------------------------------------------------------------- stale ownership views (round 45)
// Round 45 (review fix): the host's word wins. The host takes a carrier back when the partner leaves his world (a link drop: a new
// link session forgets the partner's world; or her world load) and his world reload forgets every record (owner host, epoch 0
// again), so the guest's view can be stale: hers at epoch N while he owns it. CAR1 rides the link's reliable ordered channel 3, so
// the host's latest GRANT / BACK / FRAME is the truth whatever its epoch.
//
// Guest: a GRANT / BACK / FRAME entry from the host. GRANT and BACK are taken at any epoch (a lower one is his world reload); a FRAME
// (he sends frames only of carriers he owns) is taken unless she owns it at that very epoch. True: taken (her view may be unchanged).
inline bool GuestOnHost(Own& s, Kind k, std::uint32_t epoch) noexcept {
    switch (k) {
        case Kind::grant: s.owner = kOwnerGuest, s.epoch = epoch; return true;
        case Kind::back: s.owner = kOwnerHost, s.epoch = epoch; return true;
        case Kind::frame:
            if (s.owner == kOwnerGuest && epoch == s.epoch) return false;
            s.owner = kOwnerHost, s.epoch = epoch;
            return true;
        default: return false;
    }
}
// Host: what he does with a RELEASE or a FRAME entry of the guest.
enum class Answer : std::uint8_t {
    take = 0,        // FRAME: hers at this epoch: pose his copy
    back_new = 1,    // RELEASE: hers (any epoch: she let go of it): his again at a new epoch, BACK
    back_again = 2,  // his already (a take-back she did not hear, or his world reload): BACK with his epoch again (rate-limited)
    drop = 3,        // FRAME: hers at another epoch (a frame from before a newer grant): dropped
};
inline const char* AnswerText(Answer a) noexcept {
    switch (a) {
        case Answer::take: return "take";
        case Answer::back_new: return "back (new epoch)";
        case Answer::back_again: return "back again";
        case Answer::drop: return "drop";
    }
    return "?";
}
inline Answer HostOnReleaseMsg(Own& s) noexcept { return HostOnRelease(s) ? Answer::back_new : Answer::back_again; }
inline Answer HostOnGuestFrame(const Own& s, std::uint32_t epoch) noexcept {
    if (s.owner != kOwnerGuest) return Answer::back_again;
    return epoch == s.epoch ? Answer::take : Answer::drop;
}
inline constexpr double kAnswerGapMs = 1000.0;  // a BACK again at most this often per carrier
// Guest: her RELEASE is repeated once a second; after kMaxReleases unanswered (an older host that took it back on a link drop and
// ignores a RELEASE of a carrier he owns; or one with no such carrier) she takes it as the host's at the next epoch, as he did.
inline constexpr int kMaxReleases = 5;
inline bool GuestReleaseGiveUp(Own& s, int sent) noexcept {
    if (s.owner != kOwnerGuest || sent < kMaxReleases) return false;
    s.owner = kOwnerHost, ++s.epoch;
    return true;
}

inline constexpr std::uint8_t kFlagMoving = 1, kFlagRider = 2;
struct Entry {
    std::uint32_t id = 0;
    Hold hold = Hold::none;
    std::uint8_t flags = 0;
    std::uint32_t tow_host_id = 0;
    std::uint32_t epoch = 0;
    float home[3] = {};
    double pos[3] = {};
    float rot[9] = {};
    float vel[3] = {};
};
struct Msg {
    Kind kind = Kind::frame;
    std::uint8_t from = 0;  // 0 host, 1 guest
    std::uint8_t reason = 0;  // DENY: Deny
    std::uint32_t world = 0, sender_ms = 0;
    std::uint16_t seq = 0;
    std::uint8_t n = 0;
    Entry e[kMaxEntries];
};
namespace detail {
template <class T>
inline void Put(std::uint8_t* p, const T& v) noexcept {
    std::memcpy(p, &v, sizeof(T));
}
template <class T>
inline T Get(const std::uint8_t* p) noexcept {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}
inline bool Fin(const float* f, int n) noexcept {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(f[i])) return false;
    return true;
}
}  // namespace detail
inline std::size_t Encode(const Msg& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || m.n > kMaxEntries || m.from > 1 || static_cast<std::uint8_t>(m.kind) < 1 || static_cast<std::uint8_t>(m.kind) > 6) return 0;
    if (m.kind != Kind::frame && m.n != 1) return 0;
    const std::size_t size = kSvmHeaderSize + kHead + m.n * kEntrySize;
    if (cap < size) return 0;
    std::memset(out, 0, size);
    out[0] = 'S', out[1] = 'V', out[2] = 'M', out[3] = '1', out[4] = kSvmType, out[5] = 1;
    std::uint8_t* b = out + kSvmHeaderSize;
    std::memcpy(b, kMagic, 4);
    b[4] = static_cast<std::uint8_t>(m.kind), b[5] = m.from, b[6] = m.n, b[7] = m.reason;
    detail::Put(b + 8, m.world), detail::Put(b + 12, m.sender_ms), detail::Put(b + 16, m.seq);
    for (unsigned i = 0; i < m.n; ++i) {
        const Entry& e = m.e[i];
        if (!IsCartId(e.id) || static_cast<std::uint8_t>(e.hold) > 5 || !detail::Fin(e.home, 3) || !detail::Fin(e.rot, 9) || !detail::Fin(e.vel, 3) ||
            !std::isfinite(e.pos[0]) || !std::isfinite(e.pos[1]) || !std::isfinite(e.pos[2]))
            return 0;
        std::uint8_t* p = b + kHead + i * kEntrySize;
        detail::Put(p, e.id);
        p[4] = static_cast<std::uint8_t>(e.hold), p[5] = e.flags;
        detail::Put(p + 8, e.tow_host_id), detail::Put(p + 12, e.epoch);
        std::memcpy(p + 16, e.home, 12);
        std::memcpy(p + 28, e.pos, 24);
        std::memcpy(p + 52, e.rot, 36);
        std::memcpy(p + 88, e.vel, 12);
    }
    return size;
}
inline bool Decode(const std::uint8_t* in, std::size_t size, Msg& m) noexcept {
    if (!in || size < kSvmHeaderSize + kHead || in[4] != kSvmType) return false;
    const std::uint8_t* b = in + kSvmHeaderSize;
    if (std::memcmp(b, kMagic, 4) != 0 || b[4] < 1 || b[4] > 6 || b[5] > 1 || b[6] > kMaxEntries) return false;
    if (size != kSvmHeaderSize + kHead + b[6] * kEntrySize) return false;
    if (b[4] != static_cast<std::uint8_t>(Kind::frame) && b[6] != 1) return false;
    m = Msg{};
    m.kind = static_cast<Kind>(b[4]), m.from = b[5], m.n = b[6], m.reason = b[7];
    m.world = detail::Get<std::uint32_t>(b + 8), m.sender_ms = detail::Get<std::uint32_t>(b + 12), m.seq = detail::Get<std::uint16_t>(b + 16);
    for (unsigned i = 0; i < m.n; ++i) {
        const std::uint8_t* p = b + kHead + i * kEntrySize;
        Entry& e = m.e[i];
        e.id = detail::Get<std::uint32_t>(p);
        if (p[4] > 5) return false;
        e.hold = static_cast<Hold>(p[4]), e.flags = p[5];
        e.tow_host_id = detail::Get<std::uint32_t>(p + 8), e.epoch = detail::Get<std::uint32_t>(p + 12);
        std::memcpy(e.home, p + 16, 12);
        std::memcpy(e.pos, p + 28, 24);
        std::memcpy(e.rot, p + 52, 36);
        std::memcpy(e.vel, p + 88, 12);
        if (!IsCartId(e.id) || !detail::Fin(e.home, 3) || !detail::Fin(e.rot, 9) || !detail::Fin(e.vel, 3) || !std::isfinite(e.pos[0]) || !std::isfinite(e.pos[1]) ||
            !std::isfinite(e.pos[2]))
            return false;
    }
    return true;
}

// ---------------------------------------------------------------- the owner's send rate
inline constexpr double kMoveGapMs = 66.0;     // 15 a second while one of ours moves
inline constexpr double kRestGapMs = 1000.0;   // once a second at rest
inline constexpr int kRestFrames = 3;          // rest frames after the last move (then nothing until it moves again)
inline constexpr double kMovingMps = 0.15;     // above this it moves
inline bool SendDue(bool moving, double since_last_ms, int rest_frames_sent) noexcept {
    if (moving) return since_last_ms >= kMoveGapMs;
    return rest_frames_sent < kRestFrames && since_last_ms >= kRestGapMs;
}
// Velocity from two places (m/s); zero for a gap under 5 ms or over 2 s, or a jump over 40 m/s (a teleport).
inline void Velocity(const double (&a)[3], double a_ms, const double (&b)[3], double b_ms, float (&v)[3]) noexcept {
    v[0] = v[1] = v[2] = 0;
    const double dt = (b_ms - a_ms) / 1000.0;
    if (!(dt > 0.005) || dt > 2.0) return;
    float t[3];
    for (int i = 0; i < 3; ++i) t[i] = static_cast<float>((b[i] - a[i]) / dt);
    if (std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]) > 40.0f) return;
    for (int i = 0; i < 3; ++i) v[i] = t[i];
}

// ---------------------------------------------------------------- the mirror
inline constexpr double kMaxExtrapMs = 300.0;   // the frame's velocity carried at most this far
inline constexpr double kMirrorHoldMs = 3000.0;  // a mirror stays posed (asleep) this long after the owner's last frame
// The mirror's target: the newest frame carried forward by its velocity for the time since it arrived (at most kMaxExtrapMs;
// none at rest).
inline void Extrapolate(const Entry& e, double age_ms, double (&out)[3]) noexcept {
    const bool moving = (e.flags & kFlagMoving) != 0;
    const double t = moving ? (std::min)((std::max)(age_ms, 0.0), kMaxExtrapMs) / 1000.0 : 0.0;
    for (int i = 0; i < 3; ++i) out[i] = e.pos[i] + static_cast<double>(e.vel[i]) * t;
}

// ---------------------------------------------------------------- the place error
inline constexpr std::size_t kErrCap = 4096;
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

// ---------------------------------------------------------------- the dev tow (hidden runs; not the game's pull)
inline constexpr double kTowBackM = 2.5;   // the carrier is kept this far behind Sam
inline constexpr double kTowSlackM = 4.0;  // ... once it is farther than this from him
// The place behind Sam (`fwd` his facing, unit length in the ground plane).
inline void TowPlace(const double (&sam)[3], double fx, double fy, double (&out)[3]) noexcept {
    double n = std::sqrt(fx * fx + fy * fy);
    if (!(n > 1e-6)) fx = 1, fy = 0, n = 1;
    out[0] = sam[0] - fx / n * kTowBackM, out[1] = sam[1] - fy / n * kTowBackM, out[2] = sam[2] + 0.5;
}

}  // namespace st::carrules
