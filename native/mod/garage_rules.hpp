// Round 44 (M10 G82 + G85, docs/coop-session.md "Garages and online vehicles"): the garage's pure part. PARK (one body inside an
// SVM1 message of external type 55 on the link's reliable ordered channel 3, vehicle_share.hpp RegisterHandler / SendEvent, so it
// is ordered behind the ADD / REM it depends on): the parking-slot census the guest compares with her own; the guest's store
// decision; the host's admission of other players' online vehicles. No game memory, no link, no Windows: unit-tested in
// tests/garage_rules_tests.cpp.
//
// The parking manager (DSParkingMenuInfo, verified in Ghidra, round 44): the global [0x147BF5798]; +0x38 the facility it serves
// (-1: none); +0xC0 the last commit's result bits (1 a vehicle stored, 4 one leaves, 8, 0x10 out of a parking box: the script's
// CheckParkingMenuInfoResult tests them); +0xC8 the commit mode (0: the lift vehicle goes down to the garage floor, the plain
// garage; else the parking menu's slots are applied); +0xD0 nine slots of 0x58 (+0 state, +8 the vehicle record, +0x4C a flag,
// +0x50 the unit id out of the slot, 0x1FFFFF none); +0xD0 + 0x3A8 the menu's copy of the nine slots; +0x460 the unit on the lift
// (GetVehicleOnParkingLift), +0x470 the unit being stored (GetStoringVehicleToParking while +0xC0 & 1).
// The store is the script export StoreVehicleToParking 0x142D6EEA0 (thunk 0x142D6DC80, the counterpart of the slot spawn
// 0x142D5CB20 SpawnVehicleSelectedInParking uses): mode 0: 0x142D421D0 (the lift unit teleported onto the garage floor +0x80),
// 0x142D567B0 (repaired and charged), the unit's +0x19C |= 0x10 (in the garage), 0x142D68240 (the parking boxes); mode 1:
// 0x142D33260 (the slots' commit: a store when a slot that is not 2 is 2 in the menu, a leave through 0x142D5CB20),
// 0x142D32560 (the stored unit's cargo moved to the facility and the unit released through 0x142F652E0), 0x142D42F50.
//
// The rules:
//   - PARK: the host sends its census (the manager's facility, mode and nine slots, every live vehicle per kind and those flagged
//     in a garage) when it changes and every 30 s; the guest compares it with her own: unit counts per kind always, the slots
//     only when both managers serve the same facility. Unit ids are not compared (a fallback mirror may differ).
//   - The guest's store: a shared vehicle (bound to the host's) on her lift is not stored in her sandbox: the host has no game path
//     to store a vehicle into a garage his Sam is not at, so her store would only fork the worlds (her garage lists it while his
//     world, and her mirror of it, keep it on the lift). Refused, nothing moves, one line in her game's own info log. Her own
//     sandbox's vehicles (unbound) and a commit that only takes vehicles out pass.
//   - Online vehicles (G85): the host admits other players' vehicles (request flag 0x800) as his game does without the mod and
//     announces them with ADD; the guest mirrors them by id (as LOCAL in her sandbox) and keeps dropping her own. The host admits
//     them while no partner is known yet or the partner takes them (kCap2OnlineVehicles); a partner that does not (an older
//     build) gets the old behaviour: dropped on both games.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::garagerules {

inline constexpr std::uint8_t kSvmType = 55;  // vehicle_share's external type for PARK (53 CAR1, 54 VBT1)
inline constexpr std::uint8_t kMagic[4] = {'P', 'A', 'R', 'K'};
inline constexpr std::size_t kSvmHeaderSize = 8;  // "SVM1" | u8 type | u8 version 1 | u16 0 (vehicle_wire.hpp)
inline constexpr int kSlots = 9;
inline constexpr int kKinds = 4;                   // index 1 roadster, 2 truck, 3 trike (0 unused)
inline constexpr std::size_t kSlotWire = 8;        // u8 state, u8 kind, u16 0, u32 out id
inline constexpr std::size_t kBodySize = 4 + 4 + 4 + 4 + 3 * 4 + kSlots * kSlotWire + 4;  // 104: magic, flags, facility, world, counts, slots, CRC
inline constexpr std::size_t kMsgSize = kSvmHeaderSize + kBodySize;                       // 112
inline constexpr std::uint32_t kNoUnit = 0x1FFFFF;
inline constexpr std::uint8_t kStateParked = 2;    // a slot holding a vehicle the menu can take out (0x142D6ECE0 picks it)
inline constexpr std::uint8_t kInGarageBit = 0x10; // unit +0x19C: the lift vehicle went down (StoreVehicleToParking mode 0)
inline constexpr double kPeriodMs = 30000.0;       // the host's census at least this often
inline constexpr double kPollMs = 1000.0;          // both games read their manager

struct Slot {
    std::uint8_t state = 0;
    std::uint8_t kind = 0;                 // the record's +0 & 0xF
    std::uint32_t out_id = kNoUnit;        // +0x50
    bool Out() const noexcept { return out_id != kNoUnit && out_id != 0; }
};
struct Census {
    bool has_pm = false;                   // the parking manager exists
    std::int32_t facility = -1;            // +0x38
    std::uint8_t mode = 0;                 // +0xC8
    std::uint32_t world = 0;               // the sender's world counter
    std::uint16_t alive[kKinds] = {};      // live units per kind
    std::uint16_t garaged[kKinds] = {};    // of those, flagged in a garage (+0x19C & 0x10)
    Slot slots[kSlots];
    unsigned Occupied() const noexcept {
        unsigned n = 0;
        for (const Slot& s : slots) n += s.state == kStateParked ? 1u : 0u;
        return n;
    }
    unsigned Units() const noexcept { return unsigned{alive[1]} + alive[2] + alive[3]; }
};

namespace detail {
inline void Put16(std::uint8_t* p, std::uint16_t v) noexcept { std::memcpy(p, &v, 2); }
inline void Put32(std::uint8_t* p, std::uint32_t v) noexcept { std::memcpy(p, &v, 4); }
inline std::uint16_t Get16(const std::uint8_t* p) noexcept {
    std::uint16_t v;
    std::memcpy(&v, p, 2);
    return v;
}
inline std::uint32_t Get32(const std::uint8_t* p) noexcept {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
inline std::uint32_t Crc(std::uint32_t c, const std::uint8_t* p, std::size_t n) noexcept {
    c = ~c;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}
}  // namespace detail

// The census's fingerprint: what the two worlds must agree on (the facility, the mode, each slot's state, kind and whether its
// vehicle is out, the unit counts). Unit ids are left out.
inline std::uint32_t CensusCrc(const Census& c) noexcept {
    std::uint8_t b[4 + 1 + 1 + kSlots * 3 + kKinds * 4] = {};
    std::size_t n = 0;
    std::memcpy(b, &c.facility, 4), n = 4;
    b[n++] = c.has_pm ? 1 : 0;
    b[n++] = c.mode ? 1 : 0;
    for (const Slot& s : c.slots) b[n++] = s.state, b[n++] = s.kind, b[n++] = s.Out() ? 1 : 0;
    for (int k = 0; k < kKinds; ++k) detail::Put16(b + n, c.alive[k]), n += 2;
    for (int k = 0; k < kKinds; ++k) detail::Put16(b + n, c.garaged[k]), n += 2;
    return detail::Crc(0, b, n);
}

// The full SVM1 message; 0 when the buffer is too small or a field is out of range.
inline std::size_t Encode(const Census& c, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kMsgSize) return 0;
    for (const Slot& s : c.slots)
        if (s.kind > 3 || s.out_id > kNoUnit) return 0;
    std::memset(out, 0, kMsgSize);
    out[0] = 'S', out[1] = 'V', out[2] = 'M', out[3] = '1', out[4] = kSvmType, out[5] = 1;
    std::uint8_t* b = out + kSvmHeaderSize;
    std::memcpy(b, kMagic, 4);
    b[4] = c.has_pm ? 1 : 0;
    b[5] = c.mode ? 1 : 0;
    detail::Put32(b + 8, static_cast<std::uint32_t>(c.facility));
    detail::Put32(b + 12, c.world);
    std::uint8_t* p = b + 16;
    for (int k = 1; k < kKinds; ++k) detail::Put16(p, c.alive[k]), detail::Put16(p + 2, c.garaged[k]), p += 4;
    for (const Slot& s : c.slots) {
        p[0] = s.state, p[1] = s.kind;
        detail::Put32(p + 4, s.out_id);
        p += kSlotWire;
    }
    detail::Put32(p, CensusCrc(c));
    return kMsgSize;
}
// `in` is the full SVM1 message. False for a wrong size / magic / field or a CRC that does not match the body.
inline bool Decode(const std::uint8_t* in, std::size_t size, Census& c) noexcept {
    if (!in || size != kMsgSize || in[4] != kSvmType) return false;
    const std::uint8_t* b = in + kSvmHeaderSize;
    if (std::memcmp(b, kMagic, 4) != 0 || b[4] > 1 || b[5] > 1 || b[6] || b[7]) return false;
    c = Census{};
    c.has_pm = b[4] != 0;
    c.mode = b[5];
    c.facility = static_cast<std::int32_t>(detail::Get32(b + 8));
    c.world = detail::Get32(b + 12);
    const std::uint8_t* p = b + 16;
    for (int k = 1; k < kKinds; ++k) c.alive[k] = detail::Get16(p), c.garaged[k] = detail::Get16(p + 2), p += 4;
    for (Slot& s : c.slots) {
        s.state = p[0], s.kind = p[1];
        if (p[2] || p[3] || s.kind > 3) return false;
        s.out_id = detail::Get32(p + 4);
        if (s.out_id > kNoUnit) return false;
        p += kSlotWire;
    }
    for (int k = 1; k < kKinds; ++k)
        if (c.garaged[k] > c.alive[k]) return false;
    return detail::Get32(p) == CensusCrc(c);
}

// The guest's comparison of the host's census with her own.
struct Compare {
    bool units_equal = false;    // live units per kind and those in a garage
    bool slots_compared = false; // both managers serve the same facility
    bool slots_equal = false;
    unsigned slot_diff = 0;      // bit i: slot i differs (state, kind or out)
    int first_kind_diff = 0;     // the first kind whose counts differ (0 none)
    bool Equal() const noexcept { return units_equal && (!slots_compared || slots_equal); }
};
inline Compare CompareCensus(const Census& host, const Census& guest) noexcept {
    Compare r;
    r.units_equal = true;
    for (int k = 1; k < kKinds; ++k)
        if (host.alive[k] != guest.alive[k] || host.garaged[k] != guest.garaged[k]) {
            r.units_equal = false;
            if (!r.first_kind_diff) r.first_kind_diff = k;
        }
    r.slots_compared = host.has_pm && guest.has_pm && host.facility == guest.facility && host.facility >= 0;
    if (r.slots_compared) {
        for (int i = 0; i < kSlots; ++i) {
            const Slot& a = host.slots[i];
            const Slot& b = guest.slots[i];
            if (a.state != b.state || a.kind != b.kind || a.Out() != b.Out()) r.slot_diff |= 1u << i;
        }
        r.slots_equal = r.slot_diff == 0;
    }
    return r;
}

// ---------------------------------------------------------------- the guest's store (StoreVehicleToParking)
// The commit (mode 1) stores a vehicle: a slot whose state is not parked is parked in the menu's copy and its +0x4C flag is clear
// (0x142D33260's store branch).
inline bool CommitStores(const std::uint8_t (&cur)[kSlots], const std::uint8_t (&menu)[kSlots], const std::uint8_t (&flag4c)[kSlots]) noexcept {
    for (int i = 0; i < kSlots; ++i)
        if (cur[i] != kStateParked && menu[i] == kStateParked && flag4c[i] == 0) return true;
    return false;
}
struct StoreIn {
    bool on = false;            // garage_guard=1, the byte checks passed
    bool guest = false;         // this game is the host_save=1 guest
    bool sharing = false;       // the real shared vehicles are in effect with the host (vshare::RealInEffect)
    bool lift_unit = false;     // a unit stands on the lift (+0x460)
    bool lift_bound = false;    // it is bound to the host's vehicle
    bool commit_mode = false;   // +0xC8 != 0
    bool commit_stores = false; // CommitStores over the slots
};
enum class StoreAct : std::uint8_t { pass = 0, refuse = 1 };
enum class StoreWhy : std::uint8_t { off = 0, host = 1, not_sharing = 2, no_lift_unit = 3, her_own = 4, no_store = 5, shared = 6 };
struct StoreVerdict {
    StoreAct act = StoreAct::pass;
    StoreWhy why = StoreWhy::off;
};
inline StoreVerdict DecideStore(const StoreIn& in) noexcept {
    if (!in.on) return {StoreAct::pass, StoreWhy::off};
    if (!in.guest) return {StoreAct::pass, StoreWhy::host};
    if (!in.sharing) return {StoreAct::pass, StoreWhy::not_sharing};
    if (!in.lift_unit) return {StoreAct::pass, StoreWhy::no_lift_unit};
    if (!in.lift_bound) return {StoreAct::pass, StoreWhy::her_own};
    if (in.commit_mode && !in.commit_stores) return {StoreAct::pass, StoreWhy::no_store};
    return {StoreAct::refuse, StoreWhy::shared};
}
inline const char* StoreWhyText(StoreWhy w) noexcept {
    switch (w) {
        case StoreWhy::off: return "the guard is off";
        case StoreWhy::host: return "the host's own garage";
        case StoreWhy::not_sharing: return "no real shared vehicles with the host now";
        case StoreWhy::no_lift_unit: return "no vehicle on the lift";
        case StoreWhy::her_own: return "a vehicle of her sandbox only (not the host's)";
        case StoreWhy::no_store: return "the commit stores nothing (a take-out only)";
        case StoreWhy::shared: return "a shared vehicle (the host's): his world keeps it on the lift";
    }
    return "?";
}

// ---------------------------------------------------------------- online vehicles (G85)
// The host admits other players' online vehicles (request flag 0x800) while no partner is known yet or the partner takes them.
inline bool AdmitOnline(bool host, bool ini_on, bool peer_known, bool peer_takes) noexcept {
    return host && ini_on && (!peer_known || peer_takes);
}
// The game's persisted entry (0x74 bytes, the save writer 0x142F7CF20) of an online vehicle: an online handle at +0x30 or a
// category at +0x3E other than LOCAL (0). The guest's exact-id mirror clears both (her copy is LOCAL in her sandbox).
inline constexpr std::size_t kEntryHandle = 0x30, kEntryCategory = 0x3E, kEntryMin = 0x40;
inline bool EntryOnline(const std::uint8_t* entry, std::size_t size) noexcept {
    if (!entry || size < kEntryMin) return false;
    return detail::Get32(entry + kEntryHandle) != 0 || entry[kEntryCategory] != 0;
}
// The host's admission line (vehicle_share OnlineAdmissionTick) is logged on each change of this state: 0 dropped, 1 admitted
// with no partner known yet, 2 admitted and the partner mirrors them (the line a test waits for after the partner's CAPS).
inline int AdmissionState(bool admit, bool peer_known) noexcept { return !admit ? 0 : peer_known ? 2 : 1; }
// round 45 (G85 proof, dev tools only): the request flags of the game's online-vehicle producers (0x1434B3C20 / 0x1434B4660:
// `flags & 0xFFFFFC0E | 0xC0A | (their own value & 0x3F) << 4`; here bits 4-9 stay the record's own): bit 0 cleared, 0x800 online,
// bit 1 the category (the queue 0x142F98F40 copies flag bits 0-1 to unit +0x198 bits 11-12, the save writer 0x142F7CF20 writes
// those to the entry's +0x3E), bits 3 and 10 the unit's online marks (+0x19C |= 0x20, +0x19D |= 4).
inline constexpr std::uint32_t kOnlineFlag = 0x800, kOnlineSet = 0xC0Au;
inline std::uint32_t OnlineShapedFlags(std::uint32_t flags) noexcept { return (flags & ~1u) | kOnlineSet; }
// The category the entry of a unit spawned from these request flags gets (+0x3E): flag bits 0-1.
inline std::uint8_t EntryCategoryFromFlags(std::uint32_t flags) noexcept { return static_cast<std::uint8_t>(flags & 3u); }

}  // namespace st::garagerules
