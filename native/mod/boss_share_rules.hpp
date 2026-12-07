// Round 35 S1 (docs/enemy-sync.md "Round 35 S1: shared Cliff"): the pure rules of the shared Cliff. No game, no link:
// unit-tested in tests/boss_share_rules_tests.cpp (st_boss_share_rules_tests).
//
//   SBS1        the host's Cliff, 10 Hz, unreliable (link CombatFrame::boss): place, yaw, velocity, life, max, stamina, +0x1F8,
//               state, phase and (optional) his pose as a wire::JointFrame (the sam layout BE39C83F)
//   BHT1        a hit on the shared Cliff (the guest to the host) and its result (back), reliable, channel 6 (link PopBossHit)
//   Capability  shared needs both games capable (BST1 kBstShareReady / kBstShareHost fresh) and the class in the shared mask
//   GuestStep   the guest's verdict for her copy (the mirror) each tick: none, freeze, place, hold, refreeze, release
//   Refreeze    at most 1 a second and 3 in 10 s, then local
//   HitGate     the host's gates for a relayed hit (shared, the paired id, realized, alive, phase, awake, 8 m, attack, values, 10 a
//               second, lethal)
//   ClampLife   the host's life on her copy: [1, max] (never 0: her copy never runs his death)
//   Profile     round 35 S2 (design35b 1.1): one row per shareable class (cliff, higgs; kind mirror). The pure part: names, which
//               extras the class takes (gauge, lethal guard, hidden follow, the show after a release), the phase limit, the test
//               attack, the per-hit amount cap, the lethal and attack rules. The game addresses live in boss_share.cpp.
//   Defeat      round 47 (M13 G110): the host's boss defeated (SBS1 kSbsDead / state 2): her frozen copy is held (placed while his
//               frames come, then hidden), its gauge shows 0 while its own life stays 1 (never killed there: no defeat, no BeatBoss in
//               her world), and it is not released when his frames stop or the pair goes; only the area change, the link's loss,
//               her copy's unload or kDefeatHoldMaxMs end it.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "boss_rules.hpp"
#include "enemy_rules.hpp"

namespace st::bshare {

// ---------------------------------------------------------------- little-endian helpers
namespace detail {
inline void Put16(std::uint8_t* p, std::uint16_t v) noexcept { p[0] = static_cast<std::uint8_t>(v), p[1] = static_cast<std::uint8_t>(v >> 8); }
inline void Put32(std::uint8_t* p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void PutF(std::uint8_t* p, float f) noexcept {
    std::uint32_t u = 0;
    std::memcpy(&u, &f, 4);
    Put32(p, u);
}
inline std::uint16_t Get16(const std::uint8_t* p) noexcept { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }
inline std::uint32_t Get32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
inline float GetF(const std::uint8_t* p) noexcept {
    const std::uint32_t u = Get32(p);
    float f = 0;
    std::memcpy(&f, &u, 4);
    return f;
}
inline bool Fin(float f, float lim) noexcept { return std::isfinite(f) && std::fabs(f) <= lim; }
}  // namespace detail

inline constexpr double kPi = 3.14159265358979323846;
// Yaw on the wire: 2^16 steps a turn.
inline std::uint16_t YawToU16(double yaw) noexcept {
    if (!std::isfinite(yaw)) return 0;
    double t = yaw / (2.0 * kPi);
    t -= std::floor(t);
    long v = std::lround(t * 65536.0);
    return static_cast<std::uint16_t>(v & 0xFFFF);
}
inline float U16ToYaw(std::uint16_t u) noexcept {
    double a = static_cast<double>(u) * (2.0 * kPi / 65536.0);
    if (a >= kPi) a -= 2.0 * kPi;
    return static_cast<float>(a);
}

// ---------------------------------------------------------------- SBS1 (the host's Cliff)
//   0 'SBS1' | 4 u8 version 1 | 5 u8 class (boss::Class, a boss) | 6 u8 flags (kSbs*) | 7 u8 phase (0..3, 0xFF unknown) |
//   8 u32 actor id (1..0x1FFFFE) | 12 u32 seq | 16 u32 sender_ms | 20 f32 pos[3] (m, world) | 32 u16 yaw (2^16 a turn) |
//   34 s16 vel[3] (cm/s) | 40 f32 life | 44 f32 max | 48 f32 stamina | 52 u32 +0x1F8 | 56 u8 state (+0x1F4, 0..15) | 57 u8 0 |
//   58 u16 pose bytes (0 without kSbsPose) | 60 the pose: a wire::JointFrame (STJ1, its layout hash at +12 = 0xBE39C83F)
// Strict: any field out of range, a stray byte or a size that is not 60 + pose bytes and the whole frame is dropped (counted).
inline constexpr std::uint8_t kSbsMagic[4] = {'S', 'B', 'S', '1'};
inline constexpr std::size_t kSbsHeader = 60, kSbsPoseMax = 600, kSbsMaxSize = kSbsHeader + kSbsPoseMax;  // <= link's 1024
inline constexpr std::uint8_t kSbsVersion = 1;
inline constexpr std::uint8_t kSbsPose = 1, kSbsDead = 2, kSbsAsleep = 4, kSbsHidden = 8, kSbsKnown = 0x0F;
inline constexpr std::uint32_t kSbsLayout = 0xBE39C83Fu;  // wire::kSamLayoutHash (Cliff's skeleton is the sam layout [P])
inline constexpr std::size_t kSbsPoseMin = 20;            // a JointFrame's header
inline constexpr float kSbsCoordMax = 2.0e6f, kSbsLifeMax = 1.0e7f, kSbsVelMax = 327.0f;
struct Sbs {
    boss::Class cls = boss::Class::cliff;
    std::uint8_t flags = 0, phase = 0xFF, state = 0;
    std::uint32_t actor_id = 0, seq = 0, sender_ms = 0, f1F8 = 0;
    double pos[3] = {};
    float yaw = 0;          // radians (wire: u16)
    float vel[3] = {};      // m/s (wire: cm/s)
    float life = 0, max = 1, stamina = 0;
    const std::uint8_t* pose = nullptr;  // decode: into the decoded buffer; encode: the JointFrame bytes
    std::uint16_t pose_len = 0;
};
inline bool PoseBytesOk(const std::uint8_t* p, std::size_t n) noexcept {
    return p && n >= kSbsPoseMin && n <= kSbsPoseMax && p[0] == 'S' && p[1] == 'T' && p[2] == 'J' && p[3] == '1' && detail::Get32(p + 12) == kSbsLayout;
}
inline bool SbsFieldsOk(const Sbs& s) noexcept {
    if (!boss::IsBoss(s.cls) || s.actor_id == 0 || s.actor_id >= 0x1FFFFFu || (s.flags & ~kSbsKnown) || s.state > 15) return false;
    if (!(s.phase <= 3 || s.phase == 0xFF)) return false;
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(s.pos[k]) || std::fabs(s.pos[k]) >= kSbsCoordMax) return false;
    if (!detail::Fin(s.life, kSbsLifeMax) || s.life < 0.0f) return false;
    if (!detail::Fin(s.max, kSbsLifeMax) || s.max <= 0.0f) return false;
    if (!detail::Fin(s.stamina, kSbsLifeMax) || !std::isfinite(s.yaw)) return false;
    for (float v : s.vel)
        if (!std::isfinite(v)) return false;
    return ((s.flags & kSbsPose) != 0) == (s.pose_len > 0);
}
// 0 when it does not encode (a field out of range, a pose that is not the sam layout or too big, cap short).
inline std::size_t EncodeSbs(const Sbs& s, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || !SbsFieldsOk(s)) return 0;
    if (s.pose_len && !PoseBytesOk(s.pose, s.pose_len)) return 0;
    const std::size_t size = kSbsHeader + s.pose_len;
    if (cap < size) return 0;
    std::memset(out, 0, kSbsHeader);
    std::memcpy(out, kSbsMagic, 4);
    out[4] = kSbsVersion, out[5] = static_cast<std::uint8_t>(s.cls), out[6] = s.flags, out[7] = s.phase;
    detail::Put32(out + 8, s.actor_id);
    detail::Put32(out + 12, s.seq);
    detail::Put32(out + 16, s.sender_ms);
    for (int k = 0; k < 3; ++k) detail::PutF(out + 20 + 4 * k, static_cast<float>(s.pos[k]));
    detail::Put16(out + 32, YawToU16(s.yaw));
    for (int k = 0; k < 3; ++k) {
        float v = s.vel[k];
        if (v > kSbsVelMax) v = kSbsVelMax;
        if (v < -kSbsVelMax) v = -kSbsVelMax;
        detail::Put16(out + 34 + 2 * k, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(v * 100.0f))));
    }
    detail::PutF(out + 40, s.life);
    detail::PutF(out + 44, s.max);
    detail::PutF(out + 48, s.stamina);
    detail::Put32(out + 52, s.f1F8);
    out[56] = s.state, out[57] = 0;
    detail::Put16(out + 58, s.pose_len);
    if (s.pose_len) std::memcpy(out + kSbsHeader, s.pose, s.pose_len);
    return size;
}
inline bool DecodeSbs(const std::uint8_t* d, std::size_t n, Sbs& out) noexcept {
    if (!d || n < kSbsHeader || n > kSbsMaxSize || std::memcmp(d, kSbsMagic, 4) != 0 || d[4] != kSbsVersion || d[57] != 0) return false;
    Sbs s;
    s.cls = static_cast<boss::Class>(d[5]);
    s.flags = d[6], s.phase = d[7];
    s.actor_id = detail::Get32(d + 8);
    s.seq = detail::Get32(d + 12);
    s.sender_ms = detail::Get32(d + 16);
    for (int k = 0; k < 3; ++k) s.pos[k] = detail::GetF(d + 20 + 4 * k);
    s.yaw = U16ToYaw(detail::Get16(d + 32));
    for (int k = 0; k < 3; ++k) s.vel[k] = static_cast<float>(static_cast<std::int16_t>(detail::Get16(d + 34 + 2 * k))) / 100.0f;
    s.life = detail::GetF(d + 40);
    s.max = detail::GetF(d + 44);
    s.stamina = detail::GetF(d + 48);
    s.f1F8 = detail::Get32(d + 52);
    s.state = d[56];
    s.pose_len = detail::Get16(d + 58);
    if (n != kSbsHeader + s.pose_len) return false;
    s.pose = s.pose_len ? d + kSbsHeader : nullptr;
    if (!SbsFieldsOk(s)) return false;
    if (s.pose_len && !PoseBytesOk(s.pose, s.pose_len)) return false;
    out = s;
    return true;
}

// ---------------------------------------------------------------- BHT1 (a hit on the shared Cliff and its result)
//   0 'BHT1' | 4 u8 version 1 | 5 u8 type (1 hit: the guest to the host, 2 result: back) | 6 u8 class | 7 u8 result (HitR; 0 in a
//   hit) | 8 u32 actor id (the host's Cliff) | 12 u32 hit seq (the guest's, 1..) | 16 u16 attack | 18 u8 flags (kBht*) | 19 u8 kind
//   (1 bullet, 2 sphere/job, 3 direct, 4 test) | 20 f32 amount | 24 f32 mult | 28 f32 a20 | 32 u32 power bits (P+0x64) | 36 u32
//   part (0xFFFFFFFF none) | 40 f32 point[3] (m, world axes from his root) | 52 f32 life before | 56 f32 life after (a result;
//   -1 unknown) | 60 u8 b12E | 61 u8 b180 | 62 u16 0 | 64 u32 v130 | 68 u32 v188     (72 B)
inline constexpr std::uint8_t kBhtMagic[4] = {'B', 'H', 'T', '1'};
inline constexpr std::size_t kBhtSize = 72;
inline constexpr std::uint8_t kBhtVersion = 1, kBhtHit = 1, kBhtResult = 2;
// Round 35 S2 (design35b 1.4, X18): kBhtMeasured = the amount is life points measured on her side (link classes, applied directly);
// a mirror class refuses it (HitR::kind), a link class refuses its absence.
inline constexpr std::uint8_t kBhtLethal = 1, kBhtOnPart = 2, kBhtMeasured = 4, kBhtKnown = 7;
inline constexpr float kBhtLocalMax = 20.0f;
// The results on the wire (BHT1 byte 7): new ones are appended (an older peer drops a result it does not know as a bad BHT1).
enum class HitR : std::uint8_t {
    applied = 0, not_shared, wrong_id, unrealized, dead, phase3, asleep, too_far, attack, values, rate, lethal, failed,
    immune, test_off, kind,  // round 35 S2
    no_change,               // round 35 review fix: applied, but his life did not move (Profile::amount_from_entry)
    count
};
inline const char* HitRText(HitR r) noexcept {
    static const char* const k[] = {"applied", "not shared", "not the paired Cliff", "not realized here", "dead (state 2)", "phase 3",
                                    "asleep or hidden", "the point is beyond 8 m of his root", "an attack a hit cannot carry", "values out of range",
                                    "over 10 hits a second", "lethal (boss_hits_lethal=0, his life <= 1)", "the apply did not deliver",
                                    "immune (entity +0x88 bit 8: his handler drops it)", "a test hit (kind 4) while the host's debug tools are off",
                                    "a measured amount on a mirror class (or none on a link class)",
                                    "no change (his life did not move: his handler takes the damage from the attack's own entry, and drops a hit "
                                    "while he is down or a repeated serial)"};
    static_assert(sizeof(k) / sizeof(k[0]) == static_cast<unsigned>(HitR::count), "HitRText");
    const unsigned i = static_cast<unsigned>(r);
    return i < static_cast<unsigned>(HitR::count) ? k[i] : "?";
}
// The same with the class in the wording where it names one (Cliff's text unchanged).
inline const char* HitRTextFor(HitR r, boss::Class c) noexcept {
    if (r == HitR::wrong_id && c == boss::Class::higgs) return "not the paired Higgs";
    if (r == HitR::lethal && c == boss::Class::higgs) return "lethal (boss_hits_lethal=0: his life <= 1 in phase 2, <= 0 in phases 0 / 1)";
    if (r == HitR::dead && c == boss::Class::higgs) return "dead";
    return HitRText(r);
}
struct Bht {
    std::uint8_t type = kBhtHit;
    boss::Class cls = boss::Class::cliff;
    HitR result = HitR::applied;
    std::uint32_t actor_id = 0, hit_seq = 0;
    std::uint16_t attack = 0;
    std::uint8_t flags = 0, kind = 4, b12E = 0, b180 = 0;
    float amount = 0, mult = 1, a20 = 1;
    std::uint32_t power_bits = 0x3F800000u, part = 0xFFFFFFFFu, v130 = 0, v188 = 0;
    float point[3] = {};
    float life_before = -1, life_after = -1;
};
inline bool BhtFieldsOk(const Bht& h) noexcept {
    if (h.type != kBhtHit && h.type != kBhtResult) return false;
    if (!boss::IsBoss(h.cls) || h.actor_id == 0 || h.actor_id >= 0x1FFFFFu || h.hit_seq == 0) return false;
    if (static_cast<unsigned>(h.result) >= static_cast<unsigned>(HitR::count) || (h.type == kBhtHit && h.result != HitR::applied)) return false;
    if ((h.flags & ~kBhtKnown) || h.kind < 1 || h.kind > 4) return false;  // kinds: 1 bullet, 2 job, 3 direct, 4 test
    if (!std::isfinite(h.amount) || !std::isfinite(h.mult) || !std::isfinite(h.a20)) return false;
    for (float v : h.point)
        if (!detail::Fin(v, kBhtLocalMax)) return false;
    return detail::Fin(h.life_before, kSbsLifeMax) && detail::Fin(h.life_after, kSbsLifeMax);
}
inline std::size_t EncodeBht(const Bht& h, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kBhtSize || !BhtFieldsOk(h)) return 0;
    std::memset(out, 0, kBhtSize);
    std::memcpy(out, kBhtMagic, 4);
    out[4] = kBhtVersion, out[5] = h.type, out[6] = static_cast<std::uint8_t>(h.cls), out[7] = static_cast<std::uint8_t>(h.result);
    detail::Put32(out + 8, h.actor_id);
    detail::Put32(out + 12, h.hit_seq);
    detail::Put16(out + 16, h.attack);
    out[18] = h.flags, out[19] = h.kind;
    detail::PutF(out + 20, h.amount);
    detail::PutF(out + 24, h.mult);
    detail::PutF(out + 28, h.a20);
    detail::Put32(out + 32, h.power_bits);
    detail::Put32(out + 36, h.part);
    for (int k = 0; k < 3; ++k) detail::PutF(out + 40 + 4 * k, h.point[k]);
    detail::PutF(out + 52, h.life_before);
    detail::PutF(out + 56, h.life_after);
    out[60] = h.b12E, out[61] = h.b180;
    detail::Put32(out + 64, h.v130);
    detail::Put32(out + 68, h.v188);
    return kBhtSize;
}
inline bool DecodeBht(const std::uint8_t* d, std::size_t n, Bht& out) noexcept {
    if (!d || n != kBhtSize || std::memcmp(d, kBhtMagic, 4) != 0 || d[4] != kBhtVersion || d[62] || d[63]) return false;
    Bht h;
    h.type = d[5];
    h.cls = static_cast<boss::Class>(d[6]);
    h.result = static_cast<HitR>(d[7]);
    h.actor_id = detail::Get32(d + 8);
    h.hit_seq = detail::Get32(d + 12);
    h.attack = detail::Get16(d + 16);
    h.flags = d[18], h.kind = d[19];
    h.amount = detail::GetF(d + 20);
    h.mult = detail::GetF(d + 24);
    h.a20 = detail::GetF(d + 28);
    h.power_bits = detail::Get32(d + 32);
    h.part = detail::Get32(d + 36);
    for (int k = 0; k < 3; ++k) h.point[k] = detail::GetF(d + 40 + 4 * k);
    h.life_before = detail::GetF(d + 52);
    h.life_after = detail::GetF(d + 56);
    h.b12E = d[60], h.b180 = d[61];
    h.v130 = detail::Get32(d + 64);
    h.v188 = detail::Get32(d + 68);
    if (!BhtFieldsOk(h)) return false;
    out = h;
    return true;
}

// ---------------------------------------------------------------- capability (both games)
// A game advertises (BST1 kBstShareReady from the guest, kBstShareHost from the host) while boss_share is on, the class is in its
// shared mask and its own byte checks passed. Shared needs ours, the partner's flag in a BST1 under 5 s old and the class in our mask
// (the partner advertises only with it in its own mask).
inline constexpr double kCapFreshMs = 5000.0;
enum class CapWhy : std::uint8_t { on = 0, config, cls, checks, peer_none, peer_stale, count };
inline const char* CapWhyText(CapWhy w) noexcept {
    static const char* const k[] = {"both games capable", "boss_share=0 or boss_sync=0", "the class is not in boss_shared_classes",
                                    "this game's checks did not pass", "the partner does not advertise it (its boss_share, its mask or its checks)",
                                    "the partner's flag is stale (no BST1 for 5 s)"};
    const unsigned i = static_cast<unsigned>(w);
    return i < static_cast<unsigned>(CapWhy::count) ? k[i] : "?";
}
struct CapIn {
    bool share_on = false;     // boss_share and boss_sync
    bool class_in = false;     // the class in boss_shared_classes
    bool checks_ok = false;    // this game's own checks
    bool peer_flag = false;    // the partner's newest BST1 had its flag
    double peer_age_ms = -1;   // that BST1's age (-1 none)
};
inline constexpr bool Advertise(bool share_on, bool class_in, bool checks_ok) noexcept { return share_on && class_in && checks_ok; }
inline constexpr CapWhy Capability(const CapIn& c) noexcept {
    return !c.share_on                                        ? CapWhy::config
         : !c.class_in                                        ? CapWhy::cls
         : !c.checks_ok                                       ? CapWhy::checks
         : c.peer_age_ms < 0 || c.peer_age_ms >= kCapFreshMs ? CapWhy::peer_stale
         : !c.peer_flag                                       ? CapWhy::peer_none
                                                              : CapWhy::on;
}

// ---------------------------------------------------------------- the class profiles (round 35 S2, design35b 1.1)
enum class ShareKind : std::uint8_t { mirror = 0, link };
// floor1: refused when his life <= 1 unless boss_hits_lethal (Cliff: the lethal guard caps the rest). by_phase (Higgs, X8): his
// applier 0x142FEA2E0 floors at 0 in phases 0 / 1 (a hit may end the phase on the host: host-driven) and clamps at 1 in phase 2.
enum class LethalRule : std::uint8_t { floor1 = 0, by_phase };
// sam: erules::AttackOk (any attack a hit carries). higgs: HiggsAttackOk (his handler 0x142FC8CE0 takes only those).
enum class AttackRule : std::uint8_t { sam = 0, higgs };
struct Profile {
    boss::Class cls;
    ShareKind kind;
    const char* name;           // the log's class word ("cliff")
    const char* title;          // "Cliff"
    bool gauge;                 // her copy's HUD gauge is posted by us (Cliff's life-function message)
    bool lethal_guard;          // boss_buff's lethal guard covers a relayed hit (the Cliff applier detour)
    bool hidden_follow;         // her frozen copy follows the host's hidden flag (his vt+0x48)
    bool show_after_release;    // X7: Occupied{0} can leave her copy hidden (Higgs in phases 0 / 1): shown once after the release
    int max_phase;              // the share holds phases 0..max_phase (3: any); beyond it she holds her copy, the host refuses
    std::uint16_t test_attack;  // boss_hit / boss_hit_send's default attack
    float amount_cap;           // the most amount one BHT1 hit may carry (mirror: the OnHit amount; link: life points)
    float amount_cap_frac;      // link: and at most this share of his max (0: none)
    LethalRule lethal;
    AttackRule attacks;
    bool amount_from_entry;     // review fix: his handler computes the damage from the attack's entry (the relayed amount is not
                                // used, AmountCap does not bound it); an apply that leaves his life unchanged is HitR::no_change
    bool defeat_hold;           // round 47 (M13 G110): the host's defeat holds her copy to the section's end (Cliff: state 2 is his
                                // death 0x142FBCB20; Higgs' fight ends by his phases and the puppet, not held here)
};
// clang-format off
// Round 47 (M13 G110): Cliff's hidden follow is on (the freeze-hide fix: his escapes hide him after the freeze; before it a hidden or
// asleep Cliff is never frozen), with his own vt+0x48 0x142FC58B0 (the boss lever's checked slot).
inline constexpr Profile kProfiles[] = {
    {boss::Class::cliff, ShareKind::mirror, "cliff", "Cliff", true,  true,  true,  false, 3, 0x47,  erules::kHitAmountMax, 0.0f, LethalRule::floor1,   AttackRule::sam,   false, true},
    {boss::Class::higgs, ShareKind::mirror, "higgs", "Higgs", false, false, true,  true,  2, 0x104, erules::kHitAmountMax, 0.0f, LethalRule::by_phase, AttackRule::higgs, true,  false},
};
// clang-format on
inline constexpr const Profile* ProfileOf(boss::Class c) noexcept {
    for (const Profile& p : kProfiles)
        if (p.cls == c) return &p;
    return nullptr;
}
inline constexpr bool Shareable(boss::Class c) noexcept { return ProfileOf(c) != nullptr; }
inline constexpr std::uint8_t ProfileMask() noexcept {
    std::uint8_t m = 0;
    for (const Profile& p : kProfiles) m = static_cast<std::uint8_t>(m | boss::Bit(p.cls));
    return m;
}
// Higgs takes only these attacks (his hit handler's allow-list [D r35-higgs]).
inline constexpr bool HiggsAttackOk(std::uint16_t a) noexcept {
    return (a >= 0x104 && a <= 0x106) || a == 0x10B || (a >= 0x117 && a <= 0x119) || (a >= 0x11D && a <= 0x11F) || (a >= 0x124 && a <= 0x129) ||
           a == 0x15C;
}
inline constexpr bool ProfileAttackOk(const Profile& p, std::uint16_t a) noexcept {
    return p.attacks == AttackRule::higgs ? HiggsAttackOk(a) && erules::AttackOk(a) : erules::AttackOk(a);
}
// The share holds this phase (0xFF / negative: unknown, held only by a profile that takes any phase).
inline constexpr bool PhaseOk(const Profile& p, int phase) noexcept { return p.max_phase >= 3 || (phase >= 0 && phase <= p.max_phase); }
// X18: the per-hit amount cap (max: his max life, <= 0 unknown).
inline float AmountCap(const Profile& p, float max) noexcept {
    float cap = p.amount_cap;
    if (p.amount_cap_frac > 0.0f && std::isfinite(max) && max > 0.0f && max * p.amount_cap_frac < cap) cap = max * p.amount_cap_frac;
    return cap;
}
// A measured amount (kBhtMeasured) as the host takes it: capped to AmountCap; -1 when it is not a damage (not finite, <= 0).
inline float CapMeasured(const Profile& p, float amount, float max) noexcept {
    if (!std::isfinite(amount) || amount <= 0.0f) return -1.0f;
    const float cap = AmountCap(p, max);
    return amount > cap ? cap : amount;
}
// The lethal rule (life: his life now; phase: his phase now, -1 unknown).
inline bool LethalRefused(const Profile& p, bool lethal_allowed, float life, int phase) noexcept {
    if (p.lethal == LethalRule::by_phase && (phase == 0 || phase == 1)) return !(life > 0.0f);  // the applier floors at 0: ends the phase
    return !lethal_allowed && !(life > 1.0f);
}
// X18: a BHT1 hit's kind and flags for the class, before HitGate (host_tools: a hidden run or dev_tools on the host). applied: ok.
inline HitR BhtKindGate(boss::Class c, std::uint8_t kind, std::uint8_t flags, bool host_tools) noexcept {
    const Profile* p = ProfileOf(c);
    if (!p) return HitR::not_shared;
    if (kind == 4 && !host_tools) return HitR::test_off;
    const bool measured = (flags & kBhtMeasured) != 0;
    if (p->kind == ShareKind::mirror ? measured : !measured) return HitR::kind;
    return HitR::applied;
}
// BST1 byte 7 (design35b 1.2): what this game advertises, and whether the partner's message carries the class.
inline constexpr std::uint8_t AdvertiseMask(bool share_on, std::uint32_t shared_classes, std::uint8_t checks_ok_mask) noexcept {
    return share_on ? static_cast<std::uint8_t>(shared_classes & checks_ok_mask & ProfileMask() & boss::kBstShareMaskKnown) : std::uint8_t{0};
}
inline constexpr bool PeerCapable(bool host_side, std::uint8_t peer_flags, std::uint8_t peer_mask, boss::Class c) noexcept {
    return (peer_flags & (host_side ? boss::kBstShareReady : boss::kBstShareHost)) != 0 && (peer_mask & boss::Bit(c)) != 0;
}

// ---------------------------------------------------------------- the guest's copy (the mirror)
inline constexpr double kSbsFreshMs = 500.0;      // entry needs a frame this young; a frozen copy places only while it is
inline constexpr double kSbsLostMs = 3000.0;      // a frozen copy with no frame for 3 s is released (held before that)
inline constexpr double kEntryMaxDistM = 250.0;   // the host's Cliff within 250 m of hers at entry
inline constexpr double kPhaseHoldMs = 5000.0;    // review fix: a frozen copy held this long for a phase the share does not hold: released
inline constexpr double kDefeatHoldMaxMs = 300000.0;  // round 47 (M13 G110): a defeat hold ends after 5 min at the most
enum class GuestV : std::uint8_t { none = 0, freeze, place, hold, refreeze, release };
enum class GuestWhy : std::uint8_t {
    ok = 0, not_shared, not_paired, unrealized, dead, cutscene, no_frame, stale, too_far, not_holding, retry_wait, refreeze_given_up, hidden,
    occupied, phase,                // phase: round 35 S2
    defeated, link_lost, defeat_max,  // round 47 (M13 G110): the defeat hold
    count
};
inline const char* GuestVText(GuestV v) noexcept {
    static const char* const k[] = {"none", "freeze", "place", "hold", "refreeze", "release"};
    return static_cast<unsigned>(v) < 6 ? k[static_cast<unsigned>(v)] : "?";
}
inline const char* GuestWhyText(GuestWhy w) noexcept {
    static const char* const k[] = {"ok", "not shared", "not paired", "her Cliff is not realized", "her Cliff is dead", "a cutscene",
                                    "no SBS1 from the host", "the SBS1 frames are late", "the host's Cliff is beyond 250 m of hers",
                                    "not holding (10 m after 3 teleports in 2 s)", "the not-holding retry wait (5 s)",
                                    "Occupied dropped too often (3 re-freezes in 10 s)", "her Cliff or the host's is hidden or asleep",
                                    "her Cliff is already Occupied (the game's own sequence, or a release still pending)",
                                    "a phase the share does not hold", "the host's Cliff is defeated (held to the section's end)",
                                    "the link is down", "the defeat hold ran 5 min"};
    static_assert(sizeof(k) / sizeof(k[0]) == static_cast<unsigned>(GuestWhy::count), "GuestWhyText");
    const unsigned i = static_cast<unsigned>(w);
    return i < static_cast<unsigned>(GuestWhy::count) ? k[i] : "?";
}
// The same for a class (Cliff: GuestWhyText's own wording; another class: "her copy" / "the host's boss").
inline const char* GuestWhyTextFor(GuestWhy w, boss::Class c) noexcept {
    if (c == boss::Class::cliff) return GuestWhyText(w);
    switch (w) {
        case GuestWhy::unrealized: return "her copy is not realized";
        case GuestWhy::dead: return "her copy is dead";
        case GuestWhy::too_far: return "the host's boss is beyond 250 m of hers";
        case GuestWhy::hidden: return "her copy or the host's is hidden or asleep";
        case GuestWhy::occupied: return "her copy is already Occupied (the game's own sequence, or a release still pending)";
        case GuestWhy::phase: return "a phase the share does not hold (Higgs: 3, or unknown)";
        case GuestWhy::defeated: return "the host's boss is defeated (held to the section's end)";
        default: return GuestWhyText(w);
    }
}
struct GuestIn {
    bool frozen = false;        // we hold her copy now
    bool shared = false;        // boss_sync's mode shared for the pair (capability included)
    bool paired = false;        // her Cliff is the host's pair
    bool realized = false;      // her Cliff realized, his entity the one we know
    bool dead = false;          // her copy's state 2
    bool cutscene = false;
    double frame_age_ms = -1;   // the newest SBS1's age (-1 none)
    double host_dist_m = -1;    // the host's Cliff (newest SBS1) to hers (-1 unknown)
    bool not_holding = false;   // erules::NotHolding this tick
    bool retry_wait = false;    // a not-holding release under 5 s ago
    bool occupied = true;       // +0x1F8 bit 14 now (frozen only)
    bool refreeze_ok = true;    // RefreezeGate allows one now
    bool hidden = false;        // entry: her Cliff's +0x88 bits 0 / 1, or the host's (SBS1 kSbsHidden / kSbsAsleep): Occupied{1} would
                                // show and wake hers (0x142FF2660's vt+0x48 / vt+0x50) and nothing would hide her again
    bool game_occupied = false; // entry: +0x1F8 bit 14 already set (not ours): our Occupied{0} would end the game's own hold
    bool phase_ok = true;       // round 35 S2: PhaseOk for hers and the host's (Cliff: always); frozen: held, not placed
    double phase_bad_ms = 0;    // review fix: frozen, how long phase_ok has been false (kPhaseHoldMs: released)
    bool connected = true;      // round 47 (M13 G110): the link is up (shared also needs it; the defeat hold reads it alone)
    bool defeated = false;      // round 47: frozen and the defeat hold latched (DefeatLatch)
    double defeat_ms = 0;       // round 47: how long the defeat hold has run
};
struct GuestOut {
    GuestV v = GuestV::none;
    GuestWhy why = GuestWhy::ok;
};
inline GuestOut GuestStep(const GuestIn& in) noexcept {
    if (!in.frozen) {
        const GuestWhy w = !in.shared                                               ? GuestWhy::not_shared
                         : !in.paired                                               ? GuestWhy::not_paired
                         : !in.realized                                             ? GuestWhy::unrealized
                         : in.dead                                                  ? GuestWhy::dead
                         : in.cutscene                                              ? GuestWhy::cutscene
                         : in.game_occupied                                         ? GuestWhy::occupied
                         : in.hidden                                                ? GuestWhy::hidden
                         : !in.phase_ok                                             ? GuestWhy::phase
                         : in.frame_age_ms < 0                                      ? GuestWhy::no_frame
                         : in.frame_age_ms >= kSbsFreshMs                           ? GuestWhy::stale
                         : in.host_dist_m < 0 || in.host_dist_m > kEntryMaxDistM   ? GuestWhy::too_far
                         : in.retry_wait                                            ? GuestWhy::retry_wait
                                                                                    : GuestWhy::ok;
        return {w == GuestWhy::ok ? GuestV::freeze : GuestV::none, w};
    }
    // frozen: a cutscene defers everything (Occupied{0} runs vt+0x138, which hides and sleeps him while one plays)
    if (in.cutscene) return {GuestV::hold, GuestWhy::cutscene};
    // round 47 (M13 G110): the host's boss defeated: held to the section's end (the area change releases it before GuestStep). Not
    // released when his frames stop or the pair goes (his actor removed): released only on the link's loss, her copy's unload or
    // after kDefeatHoldMaxMs; placed (his death as he plays it) only while his frames are fresh, else held where it is.
    if (in.defeated) {
        if (!in.connected) return {GuestV::release, GuestWhy::link_lost};
        if (!in.realized) return {GuestV::release, GuestWhy::unrealized};
        if (in.defeat_ms >= kDefeatHoldMaxMs) return {GuestV::release, GuestWhy::defeat_max};
        if (!in.occupied) return {in.refreeze_ok ? GuestV::refreeze : GuestV::hold, GuestWhy::defeated};  // never given up here
        if (in.not_holding) return {GuestV::hold, GuestWhy::defeated};
        if (in.shared && in.paired && in.frame_age_ms >= 0 && in.frame_age_ms < kSbsFreshMs) return {GuestV::place, GuestWhy::defeated};
        return {GuestV::hold, GuestWhy::defeated};
    }
    if (!in.shared) return {GuestV::release, GuestWhy::not_shared};
    if (!in.paired) return {GuestV::release, GuestWhy::not_paired};
    if (!in.realized) return {GuestV::release, GuestWhy::unrealized};
    if (in.frame_age_ms < 0 || in.frame_age_ms >= kSbsLostMs) return {GuestV::release, in.frame_age_ms < 0 ? GuestWhy::no_frame : GuestWhy::stale};
    // a phase beyond the share (Higgs 3: the host's ending): held where it is, no place, no life; review fix: released after
    // kPhaseHoldMs (never held for the rest of the fight; entry refuses it again while the phase is not held)
    if (!in.phase_ok) return in.phase_bad_ms >= kPhaseHoldMs ? GuestOut{GuestV::release, GuestWhy::phase} : GuestOut{GuestV::hold, GuestWhy::phase};
    if (in.not_holding) return {GuestV::release, GuestWhy::not_holding};
    if (!in.occupied) return in.refreeze_ok ? GuestOut{GuestV::refreeze, GuestWhy::ok} : GuestOut{GuestV::release, GuestWhy::refreeze_given_up};
    if (in.frame_age_ms >= kSbsFreshMs) return {GuestV::hold, GuestWhy::stale};
    return {GuestV::place, GuestWhy::ok};
}
// Re-freezes (Occupied posted again after bit 14 dropped while frozen): at most one a second and 3 within 10 s.
struct RefreezeGate {
    static constexpr unsigned kN = 3;
    static constexpr double kGapMs = 1000.0, kWindowMs = 10000.0;
    double t[kN] = {-1e18, -1e18, -1e18};
    unsigned head = 0;
    void Reset() noexcept {
        for (double& x : t) x = -1e18;
        head = 0;
    }
    bool Ok(double now) const noexcept {
        unsigned in = 0;
        double newest = -1e18;
        for (double x : t) {
            if (x > -1e17 && now - x < kWindowMs) ++in;
            if (x > newest) newest = x;
        }
        return in < kN && now - newest >= kGapMs;
    }
    void Note(double now) noexcept {
        t[head] = now;
        head = (head + 1) % kN;
    }
};
// SBS1 is unreliable: a frame is newer when its seq is past the last accepted one (serial order, wrap-safe). A seq at or before it
// is a reorder (dropped) while it is close (64) and recent (the last accepted under 3 s ago); otherwise the host restarted his
// sender (seq from 1 again) and the frame is taken.
inline constexpr std::uint32_t kSbsReorderSpan = 64;
inline bool SbsAccept(bool have_last, std::uint32_t last_seq, std::uint32_t seq, double since_last_ms) noexcept {
    if (!have_last) return true;
    if (static_cast<std::int32_t>(seq - last_seq) > 0) return true;
    return !(last_seq - seq < kSbsReorderSpan && since_last_ms >= 0.0 && since_last_ms < kSbsLostMs);
}
// The host's life on her copy: [1, max]; a bad value gives -1 (nothing written).
inline float ClampLife(float life, float max) noexcept {
    if (!std::isfinite(life) || !std::isfinite(max) || max < 1.0f || max > kSbsLifeMax) return -1.0f;
    if (life < 1.0f) return 1.0f;
    return life > max ? max : life;
}
// The HUD gauge is posted only when its int value changes.
inline constexpr bool GaugeDue(int last_posted, float life) noexcept { return life >= 0.0f && static_cast<int>(life) != last_posted; }
// Round 47 (M13 G110): the host's boss is defeated in his frame (his death 0x142FBCB20 sets +0x1F4 = 2; SBS1 carries it as kSbsDead
// and the state). A life of 0 alone is not a defeat (the life function sets 1 when he may not die yet).
inline constexpr bool HostDefeated(std::uint8_t flags, std::uint8_t state) noexcept { return (flags & kSbsDead) != 0 || state == 2; }
// The defeat hold latches once: her copy frozen, its profile holds a defeat, and the host's newest frame (of the boss it follows) says
// defeated.
inline constexpr bool DefeatLatch(const Profile& p, bool frozen, bool latched, bool frame_of_pair, std::uint8_t flags, std::uint8_t state) noexcept {
    return p.defeat_hold && frozen && !latched && frame_of_pair && HostDefeated(flags, state);
}
// Her gauge's value: 0 once defeated (the game's own post at his death is (int)0, 0x142FE9C10), else her copy's life. Her copy's own
// life stays ClampLife's 1: its death and the section's defeat never run in her world.
inline constexpr float GaugeValue(bool defeated, float life) noexcept { return defeated ? 0.0f : life; }
// In the defeat hold her copy is hidden once his frames stop (his actor gone: the end cutscene, the area change) and kept hidden;
// the hidden follow does not run there (his last frame may still say visible).
inline constexpr bool DefeatHide(bool defeated, double frame_age_ms, bool hers_hidden) noexcept {
    return defeated && !hers_hidden && (frame_age_ms < 0 || frame_age_ms >= kSbsLostMs);
}
// Round 35 S2, the hidden follow (Profile::hidden_follow, Higgs teleports by hiding [I]): her frozen copy hidden while the host's
// is (SBS1 kSbsHidden), shown again when his shows, but only when we hid it (we_hid): a hide of her game's own stays.
enum class HideV : std::uint8_t { none = 0, hide, show };
inline constexpr HideV HiddenFollow(bool host_hidden, bool hers_hidden, bool we_hid) noexcept {
    return host_hidden && !hers_hidden ? HideV::hide : !host_hidden && hers_hidden && we_hid ? HideV::show : HideV::none;
}
// X7: after a release, her copy shown once when the release left it hidden (Higgs' Occupied{0} in phases 0 / 1 runs vt+0x48(0)
// then vt+0x48(1)) and the host's newest SBS1 has him visible.
inline constexpr bool ShowAfterRelease(const Profile& p, bool hers_hidden, bool host_known, bool host_hidden) noexcept {
    return p.show_after_release && hers_hidden && host_known && !host_hidden;
}
// Review fix (X7 reachable): the +0x88 bits a release set that its own restore undoes at once (bit 0 hidden, bit 1 asleep). For a
// show_after_release profile, a hide the release set stays while the host's newest SBS1 has his hidden (ShowAfterRelease then
// leaves it, as the hidden follow would); else it is undone with the rest (Cliff: both bits, always).
inline constexpr std::uint32_t ReleaseUndoBits(const Profile& p, bool host_known, bool host_hidden) noexcept {
    return p.show_after_release && host_known && host_hidden ? 2u : 3u;
}

// ---------------------------------------------------------------- the host's gates for a relayed hit
inline constexpr double kBossApplyMaxM = 8.0;   // the hit point from his root (MULE's 3 m is too tight for Cliff)
inline constexpr unsigned kHitsPerSecond = 10;
struct HitRate {
    double t[kHitsPerSecond] = {};
    unsigned n = 0, head = 0;
    void Reset() noexcept { n = 0, head = 0; }
    bool Ok(double now) const noexcept { return n < kHitsPerSecond || now - t[head] >= 1000.0; }  // t[head]: the oldest when full
    void Note(double now) noexcept {
        t[head] = now;
        head = (head + 1) % kHitsPerSecond;
        if (n < kHitsPerSecond) ++n;
    }
};
struct HitIn {
    boss::Class cls = boss::Class::cliff;  // round 35 S2: the profile's attack, amount and lethal rules
    bool shared = false;
    bool id_ok = false;       // the hit names the host's paired Cliff
    bool realized = false;
    int state = 0;            // +0x1F4
    int phase = 0;            // +0x1FC
    bool asleep = false;      // actor +0x88 bits 0 / 1
    bool immune = false;      // round 35 S2: entity +0x88 bit 8 (the Higgs handler drops the hit)
    double dist_m = 0;        // the point's distance from his root
    std::uint16_t attack = 0;
    float amount = 0, mult = 1, a20 = 1;
    std::uint32_t power_bits = 0x3F800000u, part = 0xFFFFFFFFu;
    bool rate_ok = true;
    bool lethal_allowed = false;  // boss_hits_lethal
    float life = 0;               // his life now
    float max = -1;               // his max life (-1 unknown): the amount cap of a link class
};
inline HitR HitGate(const HitIn& h) noexcept {
    const Profile* p = ProfileOf(h.cls);
    if (!h.shared || !p) return HitR::not_shared;
    if (!h.id_ok) return HitR::wrong_id;
    if (!h.realized) return HitR::unrealized;
    if (h.state == 2) return HitR::dead;
    if (h.phase == 3 || !PhaseOk(*p, h.phase)) return HitR::phase3;
    if (h.asleep) return HitR::asleep;
    if (h.immune) return HitR::immune;
    if (!(h.dist_m >= 0.0 && h.dist_m <= kBossApplyMaxM)) return HitR::too_far;
    if (!ProfileAttackOk(*p, h.attack)) return HitR::attack;
    if (!erules::HitValuesOk(h.amount, h.mult, h.a20, h.power_bits, h.part) || !(h.amount <= AmountCap(*p, h.max))) return HitR::values;
    if (!h.rate_ok) return HitR::rate;
    if (LethalRefused(*p, h.lethal_allowed, h.life, h.phase)) return HitR::lethal;
    return HitR::applied;
}
// boss_hits_lethal=0: the most life damage one relayed hit may do so that his life stays >= 1 (the Cliff hook caps entry +0 to it).
// coef: the life function's largest multiplier (max(1, c38, c34, c38 x c34) of his config; 100 when unreadable).
inline double LethalRoom(float life, double coef) noexcept {
    if (!std::isfinite(life) || life <= 1.0f) return 0.0;
    if (!std::isfinite(coef) || coef < 1.0) coef = 100.0;
    return (static_cast<double>(life) - 1.0) / coef;
}
inline double LifeCoef(float c34, float c38) noexcept {
    if (!std::isfinite(c34) || !std::isfinite(c38) || c34 < 0.0f || c38 < 0.0f || c34 >= 100.0f || c38 >= 100.0f) return 100.0;
    double m = 1.0;
    const double a = c34, b = c38, ab = a * b;
    if (a > m) m = a;
    if (b > m) m = b;
    if (ab > m) m = ab;
    return m;
}

// Round 35 puppet phase 3 (review fix: pure and tested). The host: her BHT1 is a hit on the puppet when we send this boss
// (ours) in puppet mode and the view is a puppet, not a shared copy; it is taken (shared) only with boss_puppet_hits=1.
struct PuppetHitTake {
    bool puppet = false;  // a hit on her puppet of our boss
    bool shared = false;  // taken as on a shared copy (HitArgs.shared)
};
inline PuppetHitTake PuppetHitTaken(bool ours, bool sending_puppet, bool view_have, bool view_puppet, bool view_shared, bool puppet_hits) noexcept {
    PuppetHitTake r;
    r.puppet = ours && sending_puppet && view_have && view_puppet && !view_shared;
    r.shared = ours && view_have && (view_shared || (r.puppet && puppet_hits));
    return r;
}
// The guest: send her hit on the puppet only while the view is a puppet (not a shared copy) of the host we are linked to.
inline bool PuppetSendOk(bool view_have, bool view_puppet, bool view_shared, std::uint32_t view_peer_id, std::uint32_t host_id) noexcept {
    if (!view_have || !view_puppet || view_shared || !host_id) return false;
    return (view_peer_id & 0x1FFFFFu) == (host_id & 0x1FFFFFu);
}

}  // namespace st::bshare
