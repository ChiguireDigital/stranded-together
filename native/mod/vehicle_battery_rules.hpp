// Round 44 (M10 G83, docs/coop-session.md "Vehicle battery"): a shared vehicle's battery, the pure part. VBT1 (one body inside an
// SVM1 message of external type 54 on the link's reliable ordered channel 3, vehicle_share.hpp RegisterHandler / SendEvent, so it
// is ordered behind the VOWN messages it depends on), the owner rule and the apply decision of vehicle_battery.cpp. No game memory,
// no link, no Windows: unit-tested in tests/vehicle_battery_rules_tests.cpp.
//
// The battery (verified in Ghidra, round 44): the vehicle entity +0x898 points at a battery object: +0x08 the charge (f32), +0x0C
// its maximum (f32), +0x34 a timer, +0x48 flags (bit 0: a state notify is pending). 0x142F5A260 (the notify) posts the battery
// event when bit 0 is set and clears it. The game's own full charge (the garage 0x142D5CA10, the repair callback 0x142D26230,
// the race reset 0x142D6ED80) writes +0x08 = +0x0C, calls the notify and zeroes +0x34.
//
// The rule: the world that owns the vehicle (VOWN: the host unless the guest drives it under his grant) is the battery's truth.
//   - The owner sends its charge once a second for the shared vehicles it owns near its Sam (periodic), and at once when the
//     ownership leaves it (a GRANT on the host, a RELEASE handed back on the guest): a handoff, the old owner's charge for the new
//     owner, at the new epoch.
//   - The receiver applies a periodic entry only when the sender is the owner in both views at the same epoch; a handoff only when
//     the receiver is the new owner at that epoch. Never while the receiver owns it (its own driving is the truth then).
//   - The value is the sender's fraction times the receiver's own maximum (the same vehicle kind has the same maximum; a
//     different one is logged). Within the tolerance nothing is written.
//   - Her charge (the user's decision, 2026-12-05): the battery belongs to the vehicle and the host's world is authoritative, but
//     charging is free (generators), so a rise while she owns it reaches his world too (session.ini vehicle_battery_guest_charge,
//     default 1; not a HOST PAYS item). 0: her rise is log only in his world (her drain still applies). A rise is applied ONCE per
//     change: the host keeps the guest's last applied fraction per vehicle and VOWN epoch (GuestMemo), and the same value again
//     (a resend) is never written twice. Never above the host's own maximum.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::vbat {

inline constexpr std::uint8_t kSvmType = 54;  // vehicle_share's external type for VBT1 (48..53 are taken)
inline constexpr std::uint8_t kMagic[4] = {'V', 'B', 'T', '1'};
inline constexpr std::size_t kSvmHeaderSize = 8;  // "SVM1" | u8 type | u8 version 1 | u16 0 (vehicle_wire.hpp)
inline constexpr std::size_t kBodyHead = 16;      // magic, from, reason, n, 0, world, sender_ms
inline constexpr std::size_t kEntrySize = 20;     // host_id, kind, owner, u16 0, epoch, cur, max
inline constexpr std::size_t kMaxEntries = 16;
inline constexpr std::size_t kMaxSize = kSvmHeaderSize + kBodyHead + kMaxEntries * kEntrySize;  // 344
inline constexpr double kPeriodMs = 1000.0;       // the owner's periodic send
inline constexpr double kSendRadiusM = 600.0;     // owned vehicles within this of the sender's Sam (nearest first)
inline constexpr double kTolFrac = 0.005;         // 0.5 % of the maximum: nothing written
inline constexpr std::uint8_t kFromHost = 0, kFromGuest = 1;
inline constexpr std::uint8_t kOwnerHost = 0, kOwnerGuest = 1;  // vwire::kOwnerHost / kOwnerGuest

enum class Reason : std::uint8_t { periodic = 0, handoff = 1, dev = 2 };
inline const char* ReasonText(Reason r) noexcept {
    switch (r) {
        case Reason::periodic: return "periodic";
        case Reason::handoff: return "handoff";
        case Reason::dev: return "dev";
    }
    return "?";
}

struct Entry {
    std::uint32_t host_id = 0;
    std::uint8_t kind = 0;
    std::uint8_t owner = kOwnerHost;  // the owner in the sender's view (periodic: the sender; handoff: the new owner)
    std::uint32_t epoch = 0;
    float cur = 0, max = 0;
};
struct Msg {
    std::uint8_t from = kFromHost;
    Reason reason = Reason::periodic;
    std::uint32_t world = 0;
    std::uint32_t sender_ms = 0;
    std::uint8_t n = 0;
    Entry e[kMaxEntries];
};

inline bool Finite(float v) noexcept { return std::isfinite(v); }
// A plausible battery: a positive finite maximum, a charge within [0, 1.01 * max].
inline bool Plausible(float cur, float max) noexcept { return Finite(cur) && Finite(max) && max > 0.0f && max < 1e7f && cur >= 0.0f && cur <= max * 1.01f; }
inline double Fraction(float cur, float max) noexcept {
    if (!Plausible(cur, max)) return -1.0;
    const double f = static_cast<double>(cur) / static_cast<double>(max);
    return f < 0 ? 0 : f > 1 ? 1 : f;
}
inline double Tolerance(float max) noexcept { return std::fmax(0.01, kTolFrac * static_cast<double>(max)); }

namespace detail {
inline void Put32(std::uint8_t* p, std::uint32_t v) noexcept { std::memcpy(p, &v, 4); }
inline std::uint32_t Get32(const std::uint8_t* p) noexcept {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
}  // namespace detail

// The full SVM1 message; 0 when a field is out of range.
inline std::size_t Encode(const Msg& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || m.n > kMaxEntries || m.from > 1 || static_cast<std::uint8_t>(m.reason) > 2) return 0;
    const std::size_t size = kSvmHeaderSize + kBodyHead + m.n * kEntrySize;
    if (cap < size) return 0;
    std::memset(out, 0, size);
    out[0] = 'S', out[1] = 'V', out[2] = 'M', out[3] = '1', out[4] = kSvmType, out[5] = 1;
    std::uint8_t* b = out + kSvmHeaderSize;
    std::memcpy(b, kMagic, 4);
    b[4] = m.from, b[5] = static_cast<std::uint8_t>(m.reason), b[6] = m.n;
    detail::Put32(b + 8, m.world);
    detail::Put32(b + 12, m.sender_ms);
    for (unsigned i = 0; i < m.n; ++i) {
        const Entry& e = m.e[i];
        if (e.owner > 1 || !Plausible(e.cur, e.max)) return 0;
        std::uint8_t* p = b + kBodyHead + i * kEntrySize;
        detail::Put32(p, e.host_id);
        p[4] = e.kind, p[5] = e.owner;
        detail::Put32(p + 8, e.epoch);
        std::memcpy(p + 12, &e.cur, 4);
        std::memcpy(p + 16, &e.max, 4);
    }
    return size;
}
// `in` is the full SVM1 message (its header included). False for a wrong size / magic / field.
inline bool Decode(const std::uint8_t* in, std::size_t size, Msg& m) noexcept {
    if (!in || size < kSvmHeaderSize + kBodyHead || in[4] != kSvmType) return false;
    const std::uint8_t* b = in + kSvmHeaderSize;
    if (std::memcmp(b, kMagic, 4) != 0 || b[4] > 1 || b[5] > 2 || b[6] > kMaxEntries) return false;
    if (size != kSvmHeaderSize + kBodyHead + b[6] * kEntrySize) return false;
    m = Msg{};
    m.from = b[4], m.reason = static_cast<Reason>(b[5]), m.n = b[6];
    m.world = detail::Get32(b + 8), m.sender_ms = detail::Get32(b + 12);
    for (unsigned i = 0; i < m.n; ++i) {
        const std::uint8_t* p = b + kBodyHead + i * kEntrySize;
        Entry& e = m.e[i];
        e.host_id = detail::Get32(p);
        e.kind = p[4], e.owner = p[5];
        e.epoch = detail::Get32(p + 8);
        std::memcpy(&e.cur, p + 12, 4);
        std::memcpy(&e.max, p + 16, 4);
        if (e.owner > 1 || !Plausible(e.cur, e.max) || !e.host_id) return false;
    }
    return true;
}

// ---------------------------------------------------------------- the decision
enum class Verdict : std::uint8_t {
    apply = 0,       // write `target` and notify
    same,            // within the tolerance: nothing written
    not_owner,       // the sender is not the owner in our view (or we own it)
    stale_epoch,     // older than our view
    newer_epoch,     // newer than our view (our VOWN has not caught up): skipped, the next one applies
    bad,             // an implausible value on either side
    charge_refused,  // vehicle_battery_guest_charge=0: the guest's rise not applied on the host (log only)
    charge_done,     // the guest's rise was applied already (the same value at the same epoch again): nothing written
};
inline const char* VerdictText(Verdict v) noexcept {
    switch (v) {
        case Verdict::apply: return "apply";
        case Verdict::same: return "same";
        case Verdict::not_owner: return "not the owner";
        case Verdict::stale_epoch: return "stale epoch";
        case Verdict::newer_epoch: return "newer epoch";
        case Verdict::bad: return "bad value";
        case Verdict::charge_refused: return "her charge refused (vehicle_battery_guest_charge=0)";
        case Verdict::charge_done: return "her charge applied already";
    }
    return "?";
}
struct Decision {
    Verdict v = Verdict::bad;
    float target = 0;  // the charge to write (the receiver's maximum times the sender's fraction)
};
// The host's memo of the guest's last value applied in his world, per vehicle: her rise is applied once per change.
struct GuestMemo {
    std::uint32_t epoch = 0xFFFFFFFFu;  // the VOWN epoch of that value (none yet)
    double frac = -1.0;                 // her fraction then
};
// True when `frac` at `epoch` is a new value of hers: another epoch, or more than the tolerance away from the one applied last.
inline bool GuestValueNew(const GuestMemo& g, std::uint32_t epoch, double frac, float max) noexcept {
    if (g.epoch != epoch || g.frac < 0) return true;
    const double tol = Tolerance(max) / static_cast<double>(max > 0 ? max : 1.0f);
    return std::fabs(frac - g.frac) > tol;
}
inline void GuestNote(GuestMemo& g, std::uint32_t epoch, double frac) noexcept { g.epoch = epoch, g.frac = frac; }

// `we_are`: kOwnerHost / kOwnerGuest (our role as an owner code). `local_owner` / `local_epoch`: our VOWN view of that vehicle.
// `guest_charge`: the host takes a rise from the guest (session.ini vehicle_battery_guest_charge, default 1). `memo` (the host,
// optional): the guest's last value applied for this vehicle; a rise to the same value at the same epoch is charge_done.
inline Decision Decide(const Msg& m, const Entry& e, std::uint8_t we_are, std::uint8_t local_owner, std::uint32_t local_epoch, float local_cur, float local_max,
                       bool guest_charge, const GuestMemo* memo = nullptr) noexcept {
    Decision d;
    if (!Plausible(local_cur, local_max) || !Plausible(e.cur, e.max)) return d;
    if (m.from == we_are) return d.v = Verdict::not_owner, d;  // our own echo: never
    if (e.epoch < local_epoch) return d.v = Verdict::stale_epoch, d;
    if (m.reason == Reason::handoff) {
        // the old owner's charge for the new owner: we must be the new owner in both views, at the same epoch
        if (e.owner != we_are) return d.v = Verdict::not_owner, d;
        if (e.epoch > local_epoch) return d.v = Verdict::newer_epoch, d;
        if (local_owner != we_are) return d.v = Verdict::not_owner, d;
    } else {
        // periodic / dev: the sender owns it in both views (so we do not)
        if (e.owner != m.from) return d.v = Verdict::not_owner, d;
        if (e.epoch > local_epoch) {
            // a newer epoch: only the host's own vehicle in our (the guest's) view too is taken (her view of his epochs may lag: she
            // saw no VOWN for it since her load); anything else waits for our VOWN view to catch up
            if (!(m.from == kFromHost && local_owner == kOwnerHost)) return d.v = Verdict::newer_epoch, d;
        } else if (local_owner != m.from) {
            return d.v = Verdict::not_owner, d;
        }
    }
    const double f = Fraction(e.cur, e.max);
    d.target = static_cast<float>(f * static_cast<double>(local_max));
    if (d.target > local_max) d.target = local_max;  // never above the receiver's own maximum
    if (std::fabs(static_cast<double>(d.target) - static_cast<double>(local_cur)) <= Tolerance(local_max)) return d.v = Verdict::same, d;
    if (we_are == kOwnerHost && m.from == kFromGuest && d.target > local_cur) {
        if (!guest_charge) return d.v = Verdict::charge_refused, d;
        if (memo && !GuestValueNew(*memo, e.epoch, f, local_max)) return d.v = Verdict::charge_done, d;
    }
    d.v = Verdict::apply;
    return d;
}

// The handoff: our view of a vehicle's owner went from us to the partner (`was` -> `now`, epochs rising): the old owner (us) sends.
inline bool HandoffDue(std::uint8_t we_are, std::uint8_t was_owner, std::uint32_t was_epoch, std::uint8_t now_owner, std::uint32_t now_epoch) noexcept {
    return was_owner == we_are && now_owner != we_are && now_epoch > was_epoch;
}

}  // namespace st::vbat
