// Round 46 (M12 G101, docs/coop-session.md "Throws"): throwables seen on the other screen, the pure part. throw_sync.cpp sees every
// DSThrowable this game's world initializes (a detour on DSThrowable's MsgEntityInit handler 0x14292CB20: the hand grenades, the
// hematic, electric, smoke and EX grenades, the launchers' shells and the MULEs' spears, DSJavelin, whose own init calls it), keeps
// the ones its Sam threw (and, in the world that runs them, its enemies' throws) and streams their flight as THR1 samples; the
// partner's game draws each as a collision-off cutscene prop of the same model (partner_gear's w_* props) along the streamed arc.
// Area damage stays in the thrower's world only (the throwable itself is never copied); her grenade's blast on a frozen mirror of
// a host MULE reaches the host through the existing HIT relay (ThrowOurs below names a blast hers). Unit-tested in
// tests/throw_rules_tests.cpp. No game.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "world_cargo_rules.hpp"  // QuatFromRows / RowsFromQuat (the i16 rotation of BAG1, the same quantisation)

namespace st::throwrules {

// ---------------------------------------------------------------- what was thrown
// DSThrowable +0x430: the EDSWeaponId the ejector that made it wrote (0x14291A750: `mov [throwable+0x430], weapon+0x12`), +0x431 the
// mode's ammo byte. The kinds this build draws; the rest are logged and never sent.
// war_shell (round 47, M13 G111): a DSShell (the war sections' shell launchers, the airplanes' bombs, mortar and gas shells: a
// Throwable of its own class, not a DSThrowable), seen by a second detour on DSShell's MsgEntityInit; sent only by the host and only
// to a partner whose scene CAPS say kCap2WarShells (an older decoder refuses the kind).
enum class Kind : std::uint8_t { none = 0, lethal, hematic, electric, smoke, ex, shell, spear, enemy, other, war_shell };
inline constexpr std::uint8_t kKindMax = 10;
inline Kind KindOfWeapon(std::uint8_t w) noexcept {
    switch (w) {
        case 5: return Kind::lethal;                               // Grenade
        case 6: case 7: case 8: return Kind::hematic;              // BloodGrenade, Lv1Extend, Lv2
        case 9: case 10: case 11: return Kind::electric;           // ElectricalGrenadeLv1, Lv2, Place (the stun bombs)
        case 13: case 14: return Kind::smoke;                      // SmokeGrenade, Lv2
        case 15: case 17: return Kind::other;                      // FreezeGrenade, AmnioticFluidGrenade
        case 18: case 19: case 20: case 21: return Kind::ex;       // ExGrenade0, 1, 1Plus, 2
        case 39: case 40: case 62: return Kind::shell;             // Grenader, AirBurstGrenader, SlipGrenader (the launchers)
        case 66: case 75: case 83: case 84: case 85: case 88: return Kind::enemy;  // Ww1 / Vietnam / Enemy / Ww2 / Afghan / Demens grenades
        default: return Kind::none;
    }
}
// The thrower's class decides a spear (DSJavelin: a MULE's thrown pole; its weapon byte is not the ejector's).
inline Kind KindOf(std::uint8_t weapon, bool javelin) noexcept { return javelin ? Kind::spear : KindOfWeapon(weapon); }
inline bool Drawn(Kind k) noexcept { return k != Kind::none; }
inline const char* KindName(Kind k) noexcept {
    switch (k) {
        case Kind::lethal: return "grenade";
        case Kind::hematic: return "hematic grenade";
        case Kind::electric: return "electric grenade";
        case Kind::smoke: return "smoke grenade";
        case Kind::ex: return "EX grenade";
        case Kind::shell: return "launcher shell";
        case Kind::spear: return "spear";
        case Kind::enemy: return "enemy grenade";
        case Kind::other: return "other grenade";
        case Kind::war_shell: return "war shell";
        default: return "none";
    }
}
// The cutscene prop drawn for a kind (partner_gear kProps; docs/real-partner-body.md 17.4: the four grenade models are the player's
// own parts, exact). EX grenades, shells, enemy and other grenades have no prop of their own: the grenade's shape stands in
// (`exact` false, logged). The spear: the MULE's pole (demo_mrod, the multi rod a MULE throws).
inline const char* PropKeyOf(Kind k, bool* exact = nullptr) noexcept {
    bool e = true;
    const char* key = nullptr;
    switch (k) {
        case Kind::lethal: key = "w_grenade"; break;
        case Kind::hematic: key = "w_blood_grenade"; break;
        case Kind::electric: key = "w_electric_grenade"; break;
        case Kind::smoke: key = "w_smoke_grenade"; break;
        case Kind::spear: key = "w_multi_rod"; break;
        case Kind::ex: key = "w_blood_grenade", e = false; break;
        case Kind::shell: case Kind::enemy: case Kind::other: case Kind::war_shell: key = "w_grenade", e = false; break;
        default: key = nullptr, e = false; break;
    }
    if (exact) *exact = e;
    return key;
}

// ---------------------------------------------------------------- whose throw goes out
enum class Thrower : std::uint8_t { unknown = 0, our_sam, enemy };
// enemy: a human enemy thrower here (not a frozen mirror); runs_here: this world runs it (the host; the guest only for one she owns).
enum class SendWhy : std::uint8_t { send, no_kind, not_ours, mirror, too_far, full };
inline SendWhy SendVerdict(Kind k, Thrower t, bool frozen_mirror, bool runs_here, double dist_from_sam_m, unsigned live, unsigned live_max) noexcept {
    if (!Drawn(k)) return SendWhy::no_kind;
    if (t == Thrower::unknown) return SendWhy::not_ours;
    if (t == Thrower::enemy && frozen_mirror) return SendWhy::mirror;
    if (t == Thrower::enemy && !runs_here) return SendWhy::not_ours;
    if (!(dist_from_sam_m >= 0) || dist_from_sam_m > 200.0) return SendWhy::too_far;
    if (live >= live_max) return SendWhy::full;
    return SendWhy::send;
}
inline const char* SendWhyText(SendWhy w) noexcept {
    switch (w) {
        case SendWhy::send: return "sent";
        case SendWhy::no_kind: return "not sent: not a kind this build draws";
        case SendWhy::not_ours: return "not sent: not this world's throw (another thrower, or an enemy this world does not run)";
        case SendWhy::mirror: return "not sent: thrown by a frozen mirror (the owner's world sends its own)";
        case SendWhy::too_far: return "not sent: over 200 m from this Sam";
        default: return "not sent: the tracker is full";
    }
}

// ---------------------------------------------------------------- a war shell (round 47, M13 G111)
// Where a DSShell came from: the shell launcher whose fire made it (war_gimmicks' detour on the fire 0x142DF9460 names the launcher
// while the original runs, when the shell's init runs inside it), else its thrower (+0x358: an airplane's bomb names the airplane),
// else unknown.
enum class ShellSrc : std::uint8_t { unknown = 0, launcher, thrower };
// Only the host's world sends its shells (his gimmicks are the real ones; her world's own stay in her world: her launchers are
// frozen there). Sent when the partner takes them and the shell starts within kShellSendM of this Sam (a launcher stands far off:
// the receiver draws only within kDrawM of hers).
inline constexpr double kShellSendM = 400.0;
enum class ShellWhy : std::uint8_t { send, not_host, no_peer, too_far, full };
inline ShellWhy ShellVerdict(int role, bool peer_takes, double dist_from_sam_m, unsigned live, unsigned live_max) noexcept {
    if (role != 1) return ShellWhy::not_host;
    if (!peer_takes) return ShellWhy::no_peer;
    if (!(dist_from_sam_m >= 0) || dist_from_sam_m > kShellSendM) return ShellWhy::too_far;
    if (live >= live_max) return ShellWhy::full;
    return ShellWhy::send;
}
inline const char* ShellWhyText(ShellWhy w) noexcept {
    switch (w) {
        case ShellWhy::send: return "sent";
        case ShellWhy::not_host: return "not sent: this world's own shell (only the host's are replayed; it stays here)";
        case ShellWhy::no_peer: return "not sent: the partner does not take war shells (kCap2WarShells: an older build, war_gimmicks=0 or no link)";
        case ShellWhy::too_far: return "not sent: over 400 m from this Sam";
        default: return "not sent: the tracker is full";
    }
}
inline const char* ShellSrcText(ShellSrc s) noexcept {
    return s == ShellSrc::launcher ? "a shell launcher" : s == ShellSrc::thrower ? "its thrower" : "unknown (no launcher fire around it, no thrower)";
}

// ---------------------------------------------------------------- THR1 (channel 6, 52 B; only to a game whose SCN1 CAPS says kCap2Throw)
// Little-endian. 0 "THR1", 4 u8 type (1 a sample, 2 the end), 5 u8 kind, 6 u8 flags, 7 u8 the weapon id, 8 u16 the throw id (the
// sender's, per link session), 10 u16 the sample's seq within the throw, 12 u32 the sender's clock (ms), 16 f32 x3 the position,
// 28 f32 x3 the velocity (m/s, the sender's estimate), 40 i16 x4 the rotation (x, y, z, w / 32767), 48 u16 the throw's age (ms,
// capped), 50 u8 the ammo byte (+0x431), 51 u8 0.
inline constexpr std::size_t kSize = 52;
enum class Type : std::uint8_t { sample = 1, end = 2 };
inline constexpr std::uint8_t kFromHost = 1;   // the host's world threw it
inline constexpr std::uint8_t kEnemy = 2;      // an enemy threw it (else the sender's Sam)
inline constexpr std::uint8_t kTest = 4;       // a test throw (throw_sync 1: no game entity, a computed arc)
inline constexpr std::uint8_t kGone = 8;       // end: the game removed it (a burst or its life over); else lost track (far, unload)
inline constexpr std::uint8_t kFlagMask = 15;
inline constexpr float kMaxCoord = 1.0e6f, kMaxSpeed = 400.0f;

struct Msg {
    Type type = Type::sample;
    Kind kind = Kind::none;
    std::uint8_t flags = 0, weapon = 0, ammo = 0;
    std::uint16_t id = 0, seq = 0, age_ms = 0;
    std::uint32_t sender_ms = 0;
    float pos[3] = {}, vel[3] = {};
    float q[4] = {0, 0, 0, 1};
};

inline void Put16(std::uint8_t* b, std::uint16_t v) noexcept { b[0] = static_cast<std::uint8_t>(v), b[1] = static_cast<std::uint8_t>(v >> 8); }
inline std::uint16_t Get16(const std::uint8_t* b) noexcept { return static_cast<std::uint16_t>(b[0] | (b[1] << 8)); }
inline void Put32(std::uint8_t* b, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) b[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline std::uint32_t Get32(const std::uint8_t* b) noexcept {
    return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) | (static_cast<std::uint32_t>(b[2]) << 16) |
           (static_cast<std::uint32_t>(b[3]) << 24);
}
inline void PutF(std::uint8_t* b, float f) noexcept {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    Put32(b, u);
}
inline float GetF(const std::uint8_t* b) noexcept {
    const std::uint32_t u = Get32(b);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
inline std::int16_t QuantQ(float v) noexcept {
    const float c = v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
    return static_cast<std::int16_t>(std::lround(c * 32767.0f));
}
inline bool ValuesOk(const Msg& m) noexcept {
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(m.pos[k]) || std::fabs(m.pos[k]) > kMaxCoord) return false;
        if (!std::isfinite(m.vel[k]) || std::fabs(m.vel[k]) > kMaxSpeed) return false;
    }
    return true;
}

// The bytes written (kSize), 0 when it does not fit or a field is out of range.
inline std::size_t Encode(const Msg& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kSize || (m.type != Type::sample && m.type != Type::end) || !Drawn(m.kind) || static_cast<std::uint8_t>(m.kind) > kKindMax ||
        (m.flags & ~kFlagMask) != 0 || !ValuesOk(m))
        return 0;
    std::memset(out, 0, kSize);
    std::memcpy(out, "THR1", 4);
    out[4] = static_cast<std::uint8_t>(m.type);
    out[5] = static_cast<std::uint8_t>(m.kind);
    out[6] = m.flags;
    out[7] = m.weapon;
    Put16(out + 8, m.id);
    Put16(out + 10, m.seq);
    Put32(out + 12, m.sender_ms);
    for (int k = 0; k < 3; ++k) PutF(out + 16 + 4 * k, m.pos[k]), PutF(out + 28 + 4 * k, m.vel[k]);
    for (int k = 0; k < 4; ++k) Put16(out + 40 + 2 * k, static_cast<std::uint16_t>(QuantQ(m.q[k])));
    Put16(out + 48, m.age_ms);
    out[50] = m.ammo;
    return kSize;
}
// Strict: the exact size, the magic, a known type and kind, known flags, the reserved byte 0, finite values in range.
inline bool Decode(const std::uint8_t* b, std::size_t n, Msg& m) noexcept {
    if (!b || n != kSize || std::memcmp(b, "THR1", 4) != 0) return false;
    if ((b[4] != 1 && b[4] != 2) || b[5] == 0 || b[5] > kKindMax || (b[6] & ~kFlagMask) != 0 || b[51] != 0) return false;
    Msg r;
    r.type = static_cast<Type>(b[4]);
    r.kind = static_cast<Kind>(b[5]);
    r.flags = b[6];
    r.weapon = b[7];
    r.id = Get16(b + 8);
    r.seq = Get16(b + 10);
    r.sender_ms = Get32(b + 12);
    for (int k = 0; k < 3; ++k) r.pos[k] = GetF(b + 16 + 4 * k), r.vel[k] = GetF(b + 28 + 4 * k);
    for (int k = 0; k < 4; ++k) r.q[k] = static_cast<float>(static_cast<std::int16_t>(Get16(b + 40 + 2 * k))) / 32767.0f;
    r.age_ms = Get16(b + 48);
    r.ammo = b[50];
    if (!ValuesOk(r)) return false;
    m = r;
    return true;
}

// ---------------------------------------------------------------- the sender
inline constexpr unsigned kLiveMax = 16;         // throws tracked at once (more are logged, not sent; 16 since the war shells, M13 G111)
inline constexpr double kSampleMs = 100.0;       // a sample at most this often per throw (and at its start and end)
inline constexpr double kStillResendMs = 500.0;  // a throw lying still: a sample this often (the receiver's stale guard is 1.5 s)
inline constexpr double kMaxLifeMs = 60000.0;    // a throw tracked longer than this ends (lost track; smoke lasts ~15 s)
inline constexpr double kMovedM = 0.02;
inline bool SampleDue(double last_ms, double now_ms, double moved_m) noexcept {
    return now_ms - last_ms >= (moved_m >= kMovedM ? kSampleMs : kStillResendMs);
}
// The velocity from two samples (m/s); 0 when the time is too short.
inline void VelFrom(const double (&p0)[3], double t0_ms, const double (&p1)[3], double t1_ms, float (&v)[3]) noexcept {
    const double dt = (t1_ms - t0_ms) / 1000.0;
    for (int k = 0; k < 3; ++k) v[k] = dt > 0.004 ? static_cast<float>((p1[k] - p0[k]) / dt) : 0.0f;
}
inline std::uint16_t AgeOf(double age_ms) noexcept { return age_ms <= 0 ? 0 : age_ms >= 65535.0 ? 65535 : static_cast<std::uint16_t>(age_ms); }

// The test throw (throw_sync 1, no game entity): a ballistic arc from `from` along `dir` (unit, horizontal) at `speed` m/s, `up_deg`
// above the horizon, under the game's gravity; its point at t seconds. It lands (ends) when it falls below the start's height minus
// `drop_m` or after kTestLifeS.
inline constexpr double kGravity = 9.81, kTestLifeS = 4.0;
inline void ArcAt(const double (&from)[3], double dir_x, double dir_y, double speed, double up_deg, double t, double (&p)[3], double (&v)[3]) noexcept {
    const double a = up_deg * 3.14159265358979323846 / 180.0;
    const double h = speed * std::cos(a), vz = speed * std::sin(a);
    p[0] = from[0] + dir_x * h * t, p[1] = from[1] + dir_y * h * t, p[2] = from[2] + vz * t - 0.5 * kGravity * t * t;
    v[0] = dir_x * h, v[1] = dir_y * h, v[2] = vz - kGravity * t;
}
inline bool ArcLanded(const double (&from)[3], const double (&p)[3], double t, double drop_m) noexcept {
    return t >= kTestLifeS || (t > 0.2 && p[2] <= from[2] - drop_m);
}

// ---------------------------------------------------------------- the receiver
// Where the partner's throw is drawn now: the newest sample moved on by its velocity for the time since it came (capped: a late link
// holds it at most kPredictCapS ahead), under gravity while it flies (a throw slower than kRestSpeed lies or rolls: no fall).
inline constexpr double kPredictCapS = 0.15, kRestSpeed = 1.0;
inline void Predict(const float (&pos)[3], const float (&vel)[3], double dt_s, double (&out)[3]) noexcept {
    const double t = dt_s < 0 ? 0 : dt_s > kPredictCapS ? kPredictCapS : dt_s;
    const double sp = std::sqrt(static_cast<double>(vel[0]) * vel[0] + static_cast<double>(vel[1]) * vel[1] + static_cast<double>(vel[2]) * vel[2]);
    for (int k = 0; k < 3; ++k) out[k] = pos[k] + vel[k] * t;
    if (sp >= kRestSpeed) out[2] -= 0.5 * kGravity * t * t;
}
inline constexpr double kStaleMs = 1500.0;  // no sample for this long: the throw ends here (lost)
inline constexpr double kDrawM = 250.0;     // drawn within this of this Sam
inline constexpr unsigned kRxMax = 16;  // 16 since the war shells (round 47, M13 G111)
enum class RxEvent : std::uint8_t { none, started, updated, ended, dup, full };
struct RxThrow {
    bool used = false;
    std::uint16_t id = 0, last_seq = 0;
    Kind kind = Kind::none;
    std::uint8_t flags = 0, weapon = 0;
    float pos[3] = {}, vel[3] = {};
    float q[4] = {0, 0, 0, 1};
    double rx_ms = 0, start_ms = 0;
    unsigned samples = 0;
    bool ended = false, gone = false;
    float first[3] = {};
};
struct RxTable {
    RxThrow t[kRxMax];
    std::uint32_t gen = 0;
    bool have_gen = false;
    // A new link session forgets every throw (the ids start again). Returns the slot touched (or -1) and what happened.
    RxEvent Apply(const Msg& m, std::uint32_t link_gen, double now_ms, int* slot) noexcept {
        if (slot) *slot = -1;
        if (!have_gen || link_gen != gen) {
            for (RxThrow& x : t) x = RxThrow{};
            have_gen = true, gen = link_gen;
        }
        int at = -1, free = -1;
        for (int i = 0; i < static_cast<int>(kRxMax); ++i) {
            if (t[i].used && t[i].id == m.id) at = i;
            if (!t[i].used && free < 0) free = i;
        }
        if (at >= 0) {
            RxThrow& x = t[at];
            if (slot) *slot = at;
            if (x.ended || static_cast<std::int16_t>(m.seq - x.last_seq) <= 0) return RxEvent::dup;
            x.last_seq = m.seq;
            Take(x, m, now_ms);
            if (m.type == Type::end) {
                x.ended = true, x.gone = (m.flags & kGone) != 0;
                return RxEvent::ended;
            }
            return RxEvent::updated;
        }
        if (m.type == Type::end) return RxEvent::dup;  // the end of a throw never seen (its samples lost or older): nothing to draw
        if (free < 0) return RxEvent::full;
        RxThrow& x = t[free];
        x = RxThrow{};
        x.used = true, x.id = m.id, x.last_seq = m.seq, x.kind = m.kind, x.flags = m.flags, x.weapon = m.weapon, x.start_ms = now_ms;
        Take(x, m, now_ms);
        std::memcpy(x.first, m.pos, sizeof(x.first));
        if (slot) *slot = free;
        return RxEvent::started;
    }
    static void Take(RxThrow& x, const Msg& m, double now_ms) noexcept {
        std::memcpy(x.pos, m.pos, sizeof(x.pos));
        std::memcpy(x.vel, m.vel, sizeof(x.vel));
        std::memcpy(x.q, m.q, sizeof(x.q));
        x.rx_ms = now_ms;
        ++x.samples;
    }
    // Throws whose samples stopped (kStaleMs) end as lost; returns how many ended now.
    unsigned Expire(double now_ms) noexcept {
        unsigned n = 0;
        for (RxThrow& x : t)
            if (x.used && !x.ended && now_ms - x.rx_ms > kStaleMs) x.ended = true, x.gone = false, ++n;
        return n;
    }
    void Drop(int i) noexcept {
        if (i >= 0 && i < static_cast<int>(kRxMax)) t[i] = RxThrow{};
    }
};

// ---------------------------------------------------------------- her blast on a mirror (enemy_combat's OursFor)
// The player throwables' attack ids (EDSAttackId, the RTTI enum 0x144BD7D58): 0x0D Grenade .. 0x1D ExGrenade2 (with the hematic
// 0x0E..0x10, the electric 0x11..0x13, smoke 0x15 / 0x16), the launcher shells 0x38..0x3D, 0x101 GrenadeBody (the grenade itself
// striking), 0x155 / 0x156 SlipGrenade, 0x168..0x16A BloodGrenadeBlast. ElectricZone 0x17B (the stun bomb's field, also a MULE's
// pole: relayed the other way by M11 G93) only right after an electric throw of hers.
inline constexpr bool PlayerThrowAttack(std::uint16_t a) noexcept {
    return (a >= 0x0D && a <= 0x1D && a != 0x14 && a != 0x18) || (a >= 0x38 && a <= 0x3D) || a == 0x101 || a == 0x155 || a == 0x156 ||
           (a >= 0x168 && a <= 0x16A);
}
inline constexpr std::uint16_t kElectricZone = 0x17B;
inline constexpr double kBlastOursMs = 15000.0, kBlastOursM = 30.0;
// A hit on a frozen mirror whose context names no attacker of hers is still hers when it is a player throwable's attack, she threw
// one within kBlastOursMs, and that throw's last place is within kBlastOursM of the mirror. In her world nobody else throws a player
// grenade at the host's enemies (her MULEs are mirrors or hers).
inline bool ThrowOurs(std::uint16_t attack, double ms_since_throw, double dist_m, bool electric_recent) noexcept {
    const bool kind = PlayerThrowAttack(attack) || (attack == kElectricZone && electric_recent);
    return kind && ms_since_throw >= 0 && ms_since_throw <= kBlastOursMs && dist_m >= 0 && dist_m <= kBlastOursM;
}

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { off_solo, off_ini, on };
inline Gate GateOf(int role, bool throw_sync) noexcept { return role != 1 && role != 2 ? Gate::off_solo : !throw_sync ? Gate::off_ini : Gate::on; }
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::off_solo: return "off (not a host or guest)";
        case Gate::off_ini: return "off (throw_sync=0)";
        default: return "on: this world's throws stream to the partner, the partner's are drawn here as collision-off props";
    }
}

}  // namespace st::throwrules
