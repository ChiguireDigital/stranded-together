// Round 34 (design F, G, H): the pure boss rules. No game, no link: unit-tested in tests/boss_rules_tests.cpp (st_boss_rules_tests).
//
//   ClassOf        a damage component's class by its vt[0] (the GetRTTI getter): Cliff, Higgs, Titan, Quad, the catcher base, the
//                  warrior (a soldier, not a boss); MULE and anything else none
//   ParseClasses   "cliff,higgs" -> a class bit mask (boss_shared_classes, boss_buff_classes)
//   Decide         the presence model per boss: shared, host_only, local or none
//   Scale          the health buff (x1.25 health = x0.8 damage on the authoritative copy), ScaleValue (sentinels untouched) and
//                  the applier's reentrancy flag (Reentry)
//   Watch          the watchdog's verdicts B1..B5 for one boss or mirror, with the cutscene and its 2 s tail suppressed; times
//                  come in, no clock inside
//   Escalation     the fallbacks F1 / F2 / F3 for a section (F2 twice or a FAULT: F3), reset by a section edge
//   BST1           the boss status record (both ways, 1 Hz; n 0 with the sender's area every 5 s while it sees no boss)
//   boss_sync      the two censuses paired into modes (PairOf, HostMode, GuestMode, Forced), Authoritative, PartnerPresent /
//                  PartnerForBuff, the guest's banner of the host's boss health (HealthPct, BannerGate)
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::boss {

// ---------------------------------------------------------------- classes
enum class Class : std::uint8_t { none = 0, cliff = 1, higgs = 2, titan = 3, quad = 4, catcher_base = 5, warrior = 6 };
inline constexpr unsigned kClasses = 7;
inline constexpr std::uint32_t Bit(Class c) noexcept { return 1u << static_cast<unsigned>(c); }
inline constexpr std::uint32_t kClassMask = 0x7Eu;  // cliff..warrior
// The damage components' vt[0] (each `48 8D 05 rel32 C3`, its target the class's RTTI), at the 0x140000000 image base [P]
inline constexpr std::uint64_t kVt0Cliff = 0x142FBF080, kVt0Higgs = 0x142FAE240, kVt0Titan = 0x1429EB3B0, kVt0Quad = 0x1429EA190,
                               kVt0Warrior = 0x142B80A00, kVt0Mule = 0x142AFB290, kVt0CatcherBase = 0x142A0C2C0;
// `slide`: the load address minus 0x140000000 (vt0 is the live value). DSMuleDamageComponent and every other value: none.
inline constexpr Class ClassOf(std::uint64_t vt0, std::uint64_t slide = 0) noexcept {
    const std::uint64_t v = vt0 - slide;
    return v == kVt0Cliff ? Class::cliff : v == kVt0Higgs ? Class::higgs : v == kVt0Titan ? Class::titan : v == kVt0Quad ? Class::quad
         : v == kVt0CatcherBase ? Class::catcher_base : v == kVt0Warrior ? Class::warrior : Class::none;
}
inline constexpr bool IsBoss(Class c) noexcept { return c != Class::none && c != Class::warrior && static_cast<unsigned>(c) < kClasses; }
inline const char* ClassName(Class c) noexcept {
    static const char* const k[kClasses] = {"none", "cliff", "higgs", "titan", "quad", "catcher", "warrior"};
    return static_cast<unsigned>(c) < kClasses ? k[static_cast<unsigned>(c)] : "?";
}
// "cliff,higgs" (commas, semicolons or spaces; any case; "catcher" or "catcher_base"; "none" and empty: nothing). An unknown name
// adds nothing and counts in *bad.
inline std::uint32_t ParseClasses(const char* s, unsigned* bad = nullptr) noexcept {
    std::uint32_t m = 0;
    unsigned nbad = 0;
    auto sep = [](char c) { return c == ',' || c == ' ' || c == '\t' || c == ';'; };
    if (s) {
        while (*s) {
            while (*s && sep(*s)) ++s;
            char w[16] = {};
            unsigned n = 0;
            bool too_long = false;
            while (*s && !sep(*s)) {
                const char c = *s++;
                if (n < sizeof(w) - 1)
                    w[n++] = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
                else
                    too_long = true;
            }
            if (!n) continue;
            bool found = false;
            if (!too_long) {
                found = std::strcmp(w, "none") == 0;
                for (unsigned i = 1; i < kClasses && !found; ++i)
                    if (std::strcmp(w, ClassName(static_cast<Class>(i))) == 0) m |= 1u << i, found = true;
                if (!found && std::strcmp(w, "catcher_base") == 0) m |= Bit(Class::catcher_base), found = true;
            }
            if (!found) ++nbad;
        }
    }
    if (bad) *bad = nbad;
    return m;
}
// "cliff,higgs" ("none" for 0) into out (always terminated when cap > 0); the length written.
inline std::size_t ClassesText(std::uint32_t mask, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    std::size_t k = 0;
    out[0] = 0;
    auto put = [&](const char* t) {
        for (; *t && k + 1 < cap; ++t) out[k++] = *t;
        out[k] = 0;
    };
    for (unsigned i = 1; i < kClasses; ++i)
        if (mask & (1u << i)) {
            if (k) put(",");
            put(ClassName(static_cast<Class>(i)));
        }
    if (!k) put("none");
    return k;
}

// ---------------------------------------------------------------- the presence model (design F 3)
// shared: both worlds have it, the identity matches (the caller: the same GUID, else the only one of its class), she has exactly
// one of its class, and the class is in boss_shared_classes. host_only: she has none (a marker and the host's hp bar from BST1).
// local: both have it, not shared (each world runs its own). none: the host has none.
// Round 35 puppet phase 2 (docs/enemy-sync.md section 33): puppet: she has none and puppet_ok (PuppetMask: the class in
// boss_puppet_classes on both, the host's BST1 puppet mask has it (can feed), the guest's has it (can show), both statuses fresh):
// her world shows a puppet of the host's boss (bpuppet), driven by his SBS1. Without puppet_ok it stays host_only.
enum class Mode : std::uint8_t { none = 0, shared = 1, host_only = 2, local = 3, puppet = 4 };
inline constexpr Mode Decide(bool host_has, bool guest_has, bool same_identity, unsigned guest_count_of_class, bool class_allowed,
                             bool puppet_ok = false) noexcept {
    return !host_has  ? Mode::none
         : !guest_has ? (puppet_ok ? Mode::puppet : Mode::host_only)
         : same_identity && guest_count_of_class == 1 && class_allowed ? Mode::shared
                                                                        : Mode::local;
}
// The guest fights this boss with the host (the host's "<host> is in a boss battle" banner is then noise): shared (one boss, the
// host's) with both games in the same area (review fix: a pair by class alone can be shared across two areas, and boss_share then
// sends nothing), or puppet with his SBS1 feed live (she sees and hits his boss). local / host_only: not the same fight.
inline constexpr bool SyncedFight(Mode m, bool same_area, bool puppet_feed_live) noexcept {
    return (m == Mode::shared && same_area) || (m == Mode::puppet && puppet_feed_live);
}
inline const char* ModeName(Mode m) noexcept {
    switch (m) {
        case Mode::none: return "none";
        case Mode::shared: return "shared";
        case Mode::host_only: return "host_only";
        case Mode::local: return "local";
        case Mode::puppet: return "puppet";
    }
    return "?";
}
// ModeName's inverse (boss_watch reads bosssync::ModeName back); none for anything else (null too).
inline Mode ModeFromName(const char* s) noexcept {
    if (!s) return Mode::none;
    static constexpr Mode kNamed[4] = {Mode::shared, Mode::host_only, Mode::local, Mode::puppet};
    for (Mode m : kNamed) {
        const char* n = ModeName(m);
        std::size_t i = 0;
        while (n[i] && s[i] == n[i]) ++i;
        if (!n[i] && !s[i]) return m;
    }
    return Mode::none;
}

// ---------------------------------------------------------------- the health buff (design G)
inline constexpr double kMultMin = 1.0, kMultMax = 2.0, kMultDefault = 1.25;
inline constexpr float kSentinelMin = 9999.0f;  // FLT_MAX and the +10000 kill sentinels stay as they are
struct BuffCfg {
    bool on = true;                                                 // boss_buff
    double health_mult = kMultDefault;                              // boss_health_mult (clamped 1.0..2.0)
    std::uint32_t classes = Bit(Class::cliff) | Bit(Class::higgs);  // boss_buff_classes
    int when = 1;                                                   // boss_buff_when: 1 shared mode only, 2 whenever a partner is present
};
// Not finite: 1.0 (no buff).
inline double ClampMult(double m) noexcept { return !std::isfinite(m) ? kMultMin : m < kMultMin ? kMultMin : m > kMultMax ? kMultMax : m; }
// 1 / mult (1.25 -> 0.8) when the buff is on, the class is in its classes, this game is authoritative for the boss, the partner is
// present (link up, peer WorldReady, the same section, a beacon < 20 s) and (when == 2 or the mode is shared); else 1.0.
inline double Scale(const BuffCfg& c, Class cls, bool authoritative, bool partner_present, Mode mode) noexcept {
    if (!c.on || cls == Class::none || static_cast<unsigned>(cls) >= kClasses || !(c.classes & Bit(cls)) || !authoritative || !partner_present) return 1.0;
    if (c.when != 2 && mode != Mode::shared) return 1.0;
    return 1.0 / ClampMult(c.health_mult);
}
// A damage or stun value scaled: only finite values with 0 < v < 9999 (and a scale in (0, 1]); the rest untouched.
inline float ScaleValue(float v, double s) noexcept {
    if (!std::isfinite(v) || v <= 0.0f || v >= kSentinelMin || !std::isfinite(s) || s <= 0.0 || s > 1.0) return v;
    return static_cast<float>(static_cast<double>(v) * s);
}
// One scale per applier call: the hook holds a thread_local bool; only the outermost scope scales (First()).
class Reentry {
public:
    explicit Reentry(bool& flag) noexcept : f_(flag), first_(!flag) { f_ = true; }
    ~Reentry() {
        if (first_) f_ = false;
    }
    Reentry(const Reentry&) = delete;
    Reentry& operator=(const Reentry&) = delete;
    bool First() const noexcept { return first_; }

private:
    bool& f_;
    bool first_;
};

// ---------------------------------------------------------------- the watchdog (design H)
enum class Verdict : std::uint8_t { none = 0, b1 = 1, b2 = 2, b3 = 3, b4 = 4, b5 = 5 };
inline constexpr unsigned kVerdicts = 6;
enum class Severity : std::uint8_t { none = 0, note = 1, warning = 2, broken = 3 };
inline const char* VerdictText(Verdict v) noexcept {
    static const char* const k[kVerdicts] = {"none", "B1 statue", "B2 two bosses", "B3 hits lost", "B4 host stall", "B5 divergence"};
    return static_cast<unsigned>(v) < kVerdicts ? k[static_cast<unsigned>(v)] : "?";
}
inline const char* SeverityText(Severity s) noexcept {
    static const char* const k[4] = {"none", "note", "warning", "BROKEN"};
    return static_cast<unsigned>(s) < 4 ? k[static_cast<unsigned>(s)] : "?";
}
inline constexpr double kTailMs = 2000.0;                            // the CutsceneHold tail
inline constexpr double kB1AgeMs = 3000.0, kB1ForMs = 5000.0;        // a mirror's frame older than 3 s, for 5 s
inline constexpr double kB2ForMs = 5000.0;
inline constexpr double kB3WindowMs = 10000.0, kB3GraceMs = 1000.0;  // a HIT younger than 1 s may still have its HITRES coming
inline constexpr unsigned kB3Hits = 5;
inline constexpr double kB4StillM = 0.2, kB4ForMs = 30000.0, kB4NearM = 40.0;
inline constexpr double kB5FarM = 30.0, kB5ForMs = 10000.0;
// The severity a verdict has (B2 in local mode: expected, only noted).
inline constexpr Severity SeverityOf(Verdict v, Mode m) noexcept {
    return v == Verdict::b1 || v == Verdict::b3 ? Severity::broken
         : v == Verdict::b2                     ? (m == Mode::shared || m == Mode::puppet ? Severity::broken : Severity::note)
         : v == Verdict::b4 || v == Verdict::b5 ? Severity::warning
                                                : Severity::none;
}
struct WatchIn {
    double now_ms = 0;
    bool cutscene = false;   // a cutscene plays (here or on the partner)
    bool both_ready = true;  // both games WorldReady
    Mode mode = Mode::none;  // Decide's for this boss
    // B1: a mirror of the host's copy here (a boss or a soldier) and its newest frame's age
    bool mirrored = false;
    double frame_age_ms = 0;
    // B2: its class in each world
    bool host_has = false, guest_has = false;
    // B4 (the authoritative copy): its place, health (-1 unknown), phase (-1 unknown), the nearest player (-1 unknown)
    bool have_host = false;
    double host_pos[3] = {};
    double host_health = -1;
    int host_phase = -1;
    double player_dist_m = -1;
    // B5 (local mode): her boss from the host's (-1 unknown)
    double her_dist_m = -1;
};
struct Evidence {
    double frame_age_ms = 0;  // B1
    double for_ms = 0;        // how long First()'s condition has held
    unsigned hits_sent = 0;   // B3: in the window, older than the grace
    bool applied_in_window = false;
    bool bad_refusal = false;  // B3: lethal / values / world
    double moved_m = 0;        // B4: from the anchor
    double her_dist_m = -1;    // B5
};
struct WatchOut {
    bool quiet = false;       // suppressed (a cutscene, its tail, a world not ready)
    std::uint8_t active = 0;  // 1 << Verdict: conditions held long enough
    std::uint8_t fired = 0;   // the rising edges this step (log and act once)
    Severity sev[kVerdicts] = {};
    Evidence ev;
    bool Fired(Verdict v) const noexcept { return (fired >> static_cast<unsigned>(v)) & 1u; }
    bool Active(Verdict v) const noexcept { return (active >> static_cast<unsigned>(v)) & 1u; }
    // The most severe fired verdict (BROKEN first: B1, B3, B2; then B2 as a note, B4, B5); none.
    Verdict First() const noexcept {
        static const Verdict k[5] = {Verdict::b1, Verdict::b3, Verdict::b2, Verdict::b4, Verdict::b5};
        for (Verdict v : k)
            if (Fired(v) && sev[static_cast<unsigned>(v)] == Severity::broken) return v;
        for (Verdict v : k)
            if (Fired(v)) return v;
        return Verdict::none;
    }
};
// One boss (or mirrored soldier): Step at 1 Hz on the game thread, the HIT events in between. A cutscene, the 2 s after it
// and a world not ready on either side suppress everything and start every window again.
class Watch {
public:
    static constexpr unsigned kRing = 32;
    void Reset() noexcept {
        for (double& s : since_) s = -1;
        was_ = 0, nsent_ = 0, last_applied_ = -1e18, last_world_ = -1e18, bad_ = false, anchor_ = false;
    }
    // A HIT sent (the guest; when the link took it) and its HITRES. Any HITRES answers the oldest HIT still waiting: only HITs
    // that never got one count as lost (a plain refusal, e.g. dead, rate, hidden or unrealized, is an answer, not a loss). bad: a
    // refusal of lethal or values, BROKEN at once; world_refusal: a refusal of world, BROKEN only when a second one comes within
    // the 10 s window (one at a world change is transient). Ignored while quiet.
    void OnHitSent(double now) noexcept {
        if (quiet_) return;
        if (nsent_ == kRing) Drop1();
        sent_[nsent_++] = now;
    }
    void OnHitResult(double now, bool applied, bool bad_refusal, bool world_refusal = false) noexcept {
        if (quiet_) return;
        if (nsent_) Drop1();
        if (applied) last_applied_ = now;
        if (bad_refusal) bad_ = true;
        if (world_refusal) {
            if (now - last_world_ < kB3WindowMs) bad_ = true;
            last_world_ = now;
        }
    }
    WatchOut Step(const WatchIn& in) noexcept {
        WatchOut o;
        const double now = in.now_ms;
        if (in.cutscene) tail_end_ = now + kTailMs;
        quiet_ = in.cutscene || !in.both_ready || now < tail_end_;
        if (quiet_) {
            Reset();
            o.quiet = true;
            return o;
        }
        bool cond[kVerdicts] = {};
        // B1
        cond[1] = in.mirrored && in.frame_age_ms > kB1AgeMs;
        // B2: the same class in both worlds, not mirrored, while shared (BROKEN) or local (a note); round 35 phase 2: or puppet
        // (her census has the class and the puppet too: BROKEN, so F2 pins it local and the puppet goes)
        cond[2] = in.host_has && in.guest_has && !in.mirrored &&
                  (in.mode == Mode::shared || in.mode == Mode::local || in.mode == Mode::puppet);
        // B3: >= 5 HITs without a HITRES (each older than the grace) in 10 s and none applied, or a bad refusal
        while (nsent_ && sent_[0] <= now - kB3WindowMs) Drop1();
        unsigned graced = 0;
        for (unsigned i = 0; i < nsent_; ++i) graced += sent_[i] <= now - kB3GraceMs ? 1u : 0u;
        const bool applied = last_applied_ > now - kB3WindowMs;
        cond[3] = bad_ || (graced >= kB3Hits && !applied);
        o.ev.hits_sent = graced, o.ev.applied_in_window = applied, o.ev.bad_refusal = bad_;
        bad_ = false;
        // B4: the anchor moves on with any motion >= 0.2 m, a damage or a phase change, or no player within 40 m
        double moved = 0;
        if (in.have_host) {
            if (anchor_) {
                const double dx = in.host_pos[0] - apos_[0], dy = in.host_pos[1] - apos_[1], dz = in.host_pos[2] - apos_[2];
                moved = std::sqrt(dx * dx + dy * dy + dz * dz);
            }
            const bool in_reach = in.player_dist_m >= 0 && in.player_dist_m <= kB4NearM;
            if (!anchor_ || !(moved < kB4StillM) || std::fabs(in.host_health - ahealth_) > 1e-3 || in.host_phase != aphase_ || !in_reach || since_[4] < 0) {
                anchor_ = true;
                for (int k = 0; k < 3; ++k) apos_[k] = in.host_pos[k];
                ahealth_ = in.host_health, aphase_ = in.host_phase;
                since_[4] = in_reach ? now : -1;
                moved = 0;
            }
            cond[4] = since_[4] >= 0;
        } else {
            anchor_ = false;
            since_[4] = -1;
        }
        o.ev.moved_m = moved;
        // B5
        cond[5] = in.mode == Mode::local && in.her_dist_m > kB5FarM;
        o.ev.her_dist_m = in.her_dist_m;
        o.ev.frame_age_ms = in.frame_age_ms;
        static constexpr double kFor[kVerdicts] = {0, kB1ForMs, kB2ForMs, 0, kB4ForMs, kB5ForMs};
        unsigned act = 0;
        for (unsigned v = 1; v < kVerdicts; ++v) {
            if (v != 4) {
                if (!cond[v]) since_[v] = -1;
                else if (since_[v] < 0) since_[v] = now;
            }
            if (cond[v] && since_[v] >= 0 && now - since_[v] >= kFor[v]) {
                act |= 1u << v;
                o.sev[v] = SeverityOf(static_cast<Verdict>(v), in.mode);
            }
        }
        o.active = static_cast<std::uint8_t>(act);
        o.fired = static_cast<std::uint8_t>(act & ~static_cast<unsigned>(was_));
        was_ = o.active;
        const Verdict f = o.First();
        o.ev.for_ms = f == Verdict::none ? 0 : now - since_[static_cast<unsigned>(f)];
        return o;
    }

private:
    void Drop1() noexcept {
        for (unsigned i = 1; i < nsent_; ++i) sent_[i - 1] = sent_[i];
        --nsent_;
    }
    double since_[kVerdicts] = {-1, -1, -1, -1, -1, -1};
    std::uint8_t was_ = 0;
    double sent_[kRing] = {};
    unsigned nsent_ = 0;
    double last_applied_ = -1e18, last_world_ = -1e18;
    bool bad_ = false, quiet_ = false;
    double tail_end_ = -1e18;
    bool anchor_ = false;
    double apos_[3] = {}, ahealth_ = -1;
    int aphase_ = -1;
};

// ---------------------------------------------------------------- the fallbacks (design H)
enum class Fallback : std::uint8_t { none = 0, f1 = 1, f2 = 2, f3 = 3 };
inline const char* FallbackText(Fallback f) noexcept {
    static const char* const k[4] = {"none", "release mirror", "section local AI", "sync off"};
    return static_cast<unsigned>(f) < 4 ? k[static_cast<unsigned>(f)] : "?";
}
// F1 for B1; F2 for a BROKEN B2 and for B3; nothing for a note or a warning.
inline constexpr Fallback FallbackFor(Verdict v, Severity s) noexcept {
    return s != Severity::broken ? Fallback::none : v == Verdict::b1 ? Fallback::f1 : v == Verdict::b2 || v == Verdict::b3 ? Fallback::f2 : Fallback::none;
}
// One section's escalation. F2 forces that boss id to local until the next section edge; F2 twice in one section, or any boss
// FAULT, is F3 (enemy sync off for the section, the banner). A change of the section edge counter ends all of it.
class Escalation {
public:
    static constexpr unsigned kMaxIds = 32;
    // The section edge counter (GetSectionEvents' edges); the first call only takes it. true: it changed and a fallback was in
    // force (log "fallback ended").
    bool Edge(std::uint32_t edges) noexcept {
        if (!init_) {
            init_ = true, edges_ = edges;
            return false;
        }
        if (edges == edges_) return false;
        edges_ = edges;
        const bool was = off_ || f2_ || n_;
        f2_ = 0, n_ = 0, off_ = false;
        return was;
    }
    // The fallback to take for a verdict on boss `id` (F1 never escalates). Once off, nothing more. An id already forced local
    // in this section gets nothing more (its HITs still in flight at the F2 are no second F2: one target never makes F3 alone).
    Fallback OnVerdict(std::uint32_t id, Verdict v, Severity s) noexcept {
        const Fallback f = FallbackFor(v, s);
        if (off_ || f == Fallback::none) return Fallback::none;
        if (f == Fallback::f1) return f;
        if (ForcedLocal(id)) return Fallback::none;
        if (n_ < kMaxIds) ids_[n_++] = id;
        if (++f2_ >= 2) {
            off_ = true;
            return Fallback::f3;
        }
        return Fallback::f2;
    }
    Fallback OnFault() noexcept {
        if (off_) return Fallback::none;
        off_ = true;
        return Fallback::f3;
    }
    bool Off() const noexcept { return off_; }
    unsigned F2Count() const noexcept { return f2_; }
    bool ForcedLocal(std::uint32_t id) const noexcept {
        for (unsigned i = 0; i < n_; ++i)
            if (ids_[i] == id) return true;
        return false;
    }

private:
    bool init_ = false, off_ = false;
    std::uint32_t edges_ = 0;
    unsigned f2_ = 0, n_ = 0;
    std::uint32_t ids_[kMaxIds] = {};
};

// ---------------------------------------------------------------- BST1, the boss status (design F 2)
// Both ways, 1 Hz (the host: its bosses; the guest: her census, the same format). All little-endian.
//   header 20 B: 'BST1' | u8 version 2 | u8 n (0..8) | u8 flags (bit0 the sender is the guest, bit1 share ready, bit2 share host; the rest 0) |
//                u8 share mask (round 35 S2: bit n = boss::Class n the sender can share now; 0 without a share flag) | u32 seq |
//                u32 sender_ms | u16 area (the sender's current area, 0xFFFF unknown) | u16 0
//   entry 48 B: 0 u8 class (1..6) | 1 u8 phase (0xFF unknown) | 2 u8 gs (kGs*) | 3 u8 0 | 4 u32 actor id (1..0x1FFFFE) | 8 16 B
//               GUID (zero: none) | 24 i32 pos[3] mm | 36 f32 health (-1 unknown, else 0..1e7) | 40 f32 max (-1 unknown, else
//               > 0 and <= 1e7) | 44 u32 0
// n 0 (round 34 boss_sync): "no boss here", the header alone (20 B): the sender's area and that its world is ready, every 5 s
// while it sees no boss (boss_sync.cpp: the partner-present rule needs the partner's area). Version 2 added the area and n 0
// (version 1, a 16 B header and n 1..8, was never released).
inline constexpr std::size_t kBstHeader = 20, kBstEntry = 48;
inline constexpr unsigned kBstMax = 8;
inline constexpr std::size_t kBstMaxSize = kBstHeader + kBstMax * kBstEntry;  // 404 B
inline constexpr std::uint8_t kBstVersion = 2, kBstFromGuest = 1;
// Round 35 S1 (boss_share): the sender can share Cliff: kBstShareReady the guest (her mirror's byte checks passed),
// kBstShareHost the host (the capture slot and the boss apply path). Set only while boss_share is on and the class is in
// boss_shared_classes (default empty), so a default-configured game sends the old flag set; a round 34 peer's strict decoder drops
// a BST1 with these bits (it then sees no partner boss: local both sides, never a half-shared boss).
inline constexpr std::uint8_t kBstShareReady = 2, kBstShareHost = 4, kBstFlagsKnown = 7;
// Round 35 S2 (design35b 1.2): header byte 7 = the sender's per-class share capability (bit n = boss::Class n: a boss class in its
// boss_shared_classes whose own checks passed and that its role can do). Only boss classes (cliff..catcher_base, 0x3E); nonzero
// only with a share flag (kBstShareReady / kBstShareHost). A round 35 S1 decoder (byte 7 strictly 0) drops such a BST1 whole: no
// partner boss, local both sides (the fail-safe S1 chose for its flag bits).
inline constexpr std::uint8_t kBstShareMaskKnown = 0x3E;
inline constexpr bool ShareMaskOk(std::uint8_t flags, std::uint8_t mask) noexcept {
    return !(mask & ~kBstShareMaskKnown) && (mask == 0 || (flags & (kBstShareReady | kBstShareHost)) != 0);
}
// Round 35 puppet phase 2 (design-final 5.1): header byte 18 = the sender's puppet mask (bit n = boss::Class n, boss classes only,
// 0x3E): the host's classes it can feed (SBS1 for a puppet), the guest's classes she can show. Sent nonzero only when
// boss_puppet_classes is set: an older decoder (byte 18 strictly 0) drops such a BST1 whole, so a mixed pair never sees puppet_ok
// and stays host_only (the older peer loses its boss status and banner while it does). Byte 19 stays zero.
inline constexpr std::uint8_t kBstPuppetMaskKnown = 0x3E;
inline constexpr bool PuppetMaskOk(std::uint8_t mask) noexcept { return !(mask & ~kBstPuppetMaskKnown); }
inline constexpr std::uint16_t kBstAreaUnknown = 0xFFFF;
// The DSGameState bits carried: 15 BossBattle, 16 BeatBoss, 32 WW1, 34 HiggsFight, 42 PlayerDied (round 35 S0: the player's
// death state, set by 0x1428FD570; once misread as a catcher no-damage bit)
inline constexpr std::uint8_t kGsBossBattle = 1, kGsBeatBoss = 2, kGsWW1 = 4, kGsHiggsFight = 8, kGsPlayerDied = 16, kGsKnown = 0x1F;
inline constexpr std::uint8_t GsBitsOf(std::uint64_t flags) noexcept {
    return static_cast<std::uint8_t>(((flags >> 15) & 1u) * kGsBossBattle | ((flags >> 16) & 1u) * kGsBeatBoss | ((flags >> 32) & 1u) * kGsWW1 |
                                     ((flags >> 34) & 1u) * kGsHiggsFight | ((flags >> 42) & 1u) * kGsPlayerDied);
}
inline constexpr double kBstMaxCoordM = 2.0e6;
inline constexpr float kBstHealthMax = 1.0e7f;
struct Status {
    Class cls = Class::none;
    std::uint8_t phase = 0xFF;
    std::uint8_t gs = 0;
    std::uint32_t actor_id = 0;
    std::uint8_t guid[16] = {};
    double pos[3] = {};  // m, world (mm on the wire)
    float health = -1, max = -1;
};
struct StatusMsg {
    std::uint8_t flags = 0;
    std::uint8_t share_mask = 0;   // round 35 S2: header byte 7 (ShareMaskOk)
    std::uint8_t puppet_mask = 0;  // round 35 puppet phase 2: header byte 18 (PuppetMaskOk)
    std::uint32_t seq = 0, sender_ms = 0;
    std::uint16_t area = kBstAreaUnknown;
    std::uint8_t n = 0;
    Status s[kBstMax];
};
namespace detail {
inline void Put32(std::uint8_t* p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline std::uint16_t Get16(const std::uint8_t* p) noexcept { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }
inline std::uint32_t Get32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
inline bool StatusOk(const Status& s) noexcept {
    if (s.cls == Class::none || static_cast<unsigned>(s.cls) >= kClasses || (s.gs & ~kGsKnown) || s.actor_id == 0 || s.actor_id >= 0x1FFFFFu) return false;
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(s.pos[k]) || std::fabs(s.pos[k]) >= kBstMaxCoordM) return false;
    const bool h = s.health == -1.0f || (std::isfinite(s.health) && s.health >= 0.0f && s.health <= kBstHealthMax);
    const bool m = s.max == -1.0f || (std::isfinite(s.max) && s.max > 0.0f && s.max <= kBstHealthMax);
    return h && m;
}
}  // namespace detail
// 0 when it does not encode (n over 8, flags beyond kBstFlagsKnown, a share mask ShareMaskOk refuses, an entry that would not
// decode, cap short).
inline std::size_t EncodeStatus(const StatusMsg& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || m.n > kBstMax || (m.flags & ~kBstFlagsKnown) || !ShareMaskOk(m.flags, m.share_mask) || !PuppetMaskOk(m.puppet_mask))
        return 0;
    const std::size_t size = kBstHeader + kBstEntry * m.n;
    if (cap < size) return 0;
    for (unsigned i = 0; i < m.n; ++i)
        if (!detail::StatusOk(m.s[i])) return 0;
    std::memset(out, 0, size);
    out[0] = 'B', out[1] = 'S', out[2] = 'T', out[3] = '1';
    out[4] = kBstVersion, out[5] = m.n, out[6] = m.flags, out[7] = m.share_mask;
    detail::Put32(out + 8, m.seq);
    detail::Put32(out + 12, m.sender_ms);
    out[16] = static_cast<std::uint8_t>(m.area), out[17] = static_cast<std::uint8_t>(m.area >> 8);
    out[18] = m.puppet_mask;  // 19 zero
    for (unsigned i = 0; i < m.n; ++i) {
        const Status& s = m.s[i];
        std::uint8_t* p = out + kBstHeader + kBstEntry * i;
        p[0] = static_cast<std::uint8_t>(s.cls), p[1] = s.phase, p[2] = s.gs, p[3] = 0;
        detail::Put32(p + 4, s.actor_id);
        std::memcpy(p + 8, s.guid, 16);
        for (int k = 0; k < 3; ++k) detail::Put32(p + 24 + 4 * k, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(s.pos[k] * 1000.0))));
        std::uint32_t u = 0;
        std::memcpy(&u, &s.health, 4);
        detail::Put32(p + 36, u);
        std::memcpy(&u, &s.max, 4);
        detail::Put32(p + 40, u);
    }
    return size;
}
// Strict: the magic, the version, n 0..8, the flags, byte 7 (the share mask, ShareMaskOk), byte 18 (the puppet mask, PuppetMaskOk),
// byte 19 and each entry's reserved bytes zero, the exact size, every entry as the encoder's rule. One bad entry rejects the message.
inline bool DecodeStatus(const std::uint8_t* d, std::size_t n, StatusMsg& out) noexcept {
    if (!d || n < kBstHeader || d[0] != 'B' || d[1] != 'S' || d[2] != 'T' || d[3] != '1' || d[4] != kBstVersion || !PuppetMaskOk(d[18]) ||
        d[19])
        return false;
    const unsigned count = d[5];
    if (count > kBstMax || (d[6] & ~kBstFlagsKnown) || !ShareMaskOk(d[6], d[7]) || n != kBstHeader + kBstEntry * count) return false;
    StatusMsg m;
    m.n = static_cast<std::uint8_t>(count);
    m.flags = d[6];
    m.share_mask = d[7];
    m.puppet_mask = d[18];
    m.seq = detail::Get32(d + 8);
    m.sender_ms = detail::Get32(d + 12);
    m.area = detail::Get16(d + 16);
    for (unsigned i = 0; i < count; ++i) {
        const std::uint8_t* p = d + kBstHeader + kBstEntry * i;
        if (p[3] || detail::Get32(p + 44)) return false;
        Status& s = m.s[i];
        s.cls = static_cast<Class>(p[0]);
        s.phase = p[1], s.gs = p[2];
        s.actor_id = detail::Get32(p + 4);
        std::memcpy(s.guid, p + 8, 16);
        for (int k = 0; k < 3; ++k) s.pos[k] = static_cast<std::int32_t>(detail::Get32(p + 24 + 4 * k)) / 1000.0;
        std::uint32_t u = detail::Get32(p + 36);
        std::memcpy(&s.health, &u, 4);
        u = detail::Get32(p + 40);
        std::memcpy(&s.max, &u, 4);
        if (!detail::StatusOk(s)) return false;
    }
    out = m;
    return true;
}

// ---------------------------------------------------------------- boss_sync's rules (round 34 F / G; boss_sync.cpp, boss_buff.cpp)
// One boss as a census names it: its class and actor id (in its own world).
struct Ref {
    Class cls = Class::none;
    std::uint32_t id = 0;
};
inline unsigned CountOf(const Ref* r, unsigned n, Class c) noexcept {
    unsigned k = 0;
    for (unsigned i = 0; r && i < n; ++i) k += r[i].cls == c ? 1u : 0u;
    return k;
}
// The guest's boss that host boss h[i] is (the identity): the same class and actor id, else the only one of its class in both
// worlds; -1 none.
inline int PairOf(const Ref* h, unsigned nh, unsigned i, const Ref* g, unsigned ng) noexcept {
    if (!h || i >= nh || !g) return -1;
    for (unsigned j = 0; j < ng; ++j)
        if (g[j].cls == h[i].cls && g[j].id == h[i].id) return static_cast<int>(j);
    if (CountOf(h, nh, h[i].cls) != 1 || CountOf(g, ng, h[i].cls) != 1) return -1;
    for (unsigned j = 0; j < ng; ++j)
        if (g[j].cls == h[i].cls) return static_cast<int>(j);
    return -1;
}
// Host boss h[i]'s mode (Decide over both censuses; shared_mask: boss_shared_classes; puppet_mask: PuppetMask's classes).
inline Mode HostMode(const Ref* h, unsigned nh, unsigned i, const Ref* g, unsigned ng, std::uint32_t shared_mask,
                     std::uint32_t puppet_mask = 0) noexcept {
    if (!h || i >= nh) return Mode::none;
    const unsigned cg = CountOf(g, ng, h[i].cls);
    return Decide(true, cg > 0, PairOf(h, nh, i, g, ng) >= 0, cg, (shared_mask & Bit(h[i].cls)) != 0, (puppet_mask & Bit(h[i].cls)) != 0);
}
// Round 35 puppet phase 2: the classes puppet_ok holds for, the same rule on both games: this game's boss_puppet_classes, its own
// capability (the host: can feed; the guest: can show, with bpup::ShowMask's hysteresis), the partner's BST1 byte 18 and that BST1
// fresh (< 12 s, kPeerStatusMs). Boss classes only.
inline constexpr std::uint32_t PuppetMask(std::uint32_t config, std::uint32_t own_cap, std::uint32_t peer_mask, bool peer_fresh) noexcept {
    return peer_fresh ? (config & own_cap & peer_mask & kBstPuppetMaskKnown) : 0u;
}
// This game's BST1 byte 18 (its own puppet capability as sent; review fixes): 0 unless boss_puppet_classes is set (config 0: an
// older peer's strict decoder drops a BST1 with byte 18 set); a class with a boss the watchdog forced local (F2: forced_classes)
// left out, so the partner drops to host_only too; the guest's only for the classes the host's fresh BST1 already offers (an
// older host, which never sets byte 18, never sees hers, and his shared Cliff keeps her BST1).
inline constexpr std::uint8_t PuppetCap(std::uint32_t config, bool guest, std::uint32_t cap, std::uint32_t peer_mask, bool peer_fresh,
                                        std::uint32_t forced_classes) noexcept {
    return static_cast<std::uint8_t>(config ? (cap & config & kBstPuppetMaskKnown & ~forced_classes & (guest ? (peer_fresh ? peer_mask : 0u) : ~0u)) : 0u);
}
// The guest's boss g[j]: its host pair's mode; unpaired: local while the host has its class (each world its own), else none.
inline Mode GuestMode(const Ref* g, unsigned ng, unsigned j, const Ref* h, unsigned nh, std::uint32_t shared_mask) noexcept {
    if (!g || j >= ng) return Mode::none;
    for (unsigned i = 0; i < nh; ++i)
        if (PairOf(h, nh, i, g, ng) == static_cast<int>(j)) return HostMode(h, nh, i, g, ng, shared_mask);
    return CountOf(h, nh, g[j].cls) ? Mode::local : Mode::none;
}
// A boss pinned local (bosssync::ForceLocal, the watchdog's F2) until the next section edge: any mode but none becomes local.
inline constexpr Mode Forced(Mode m, bool forced) noexcept { return forced && m != Mode::none ? Mode::local : m; }
// Whether this game's own copy of a boss is the authoritative one: shared and host_only bosses are the host's; in local mode (and
// none) each world runs, and so owns, its own copy. A puppet's boss is the host's (her world has none).
inline constexpr bool Authoritative(Mode m, bool is_host) noexcept {
    return m == Mode::shared || m == Mode::host_only || m == Mode::puppet ? is_host : true;
}
// The partner is present for the buff: the link up, the partner's world ready (its BST1, sent only in a ready world, < 12 s old),
// both in the same known area, its SEH1 beacon < 20 s old (age -1: none).
inline constexpr double kPeerStatusMs = 12000.0, kPartnerBeaconMs = 20000.0;
inline constexpr bool PartnerPresent(bool link_up, bool peer_ready, int our_area, int peer_area, double beacon_age_ms) noexcept {
    return link_up && peer_ready && our_area >= 0 && our_area != kBstAreaUnknown && our_area == peer_area && beacon_age_ms >= 0.0 &&
           beacon_age_ms < kPartnerBeaconMs;
}
// boss_buff_when=2 with the dev key boss_buff_test_partner=1 (hidden runs / dev_tools only): a partner counts as present.
inline constexpr bool PartnerForBuff(bool present, int when, bool test_partner) noexcept { return present || (when == 2 && test_partner); }

// A boss's life (round 35): the first meter of BossActor::m, Cliff's +0x160 (not +0x168, which is his endurance, 1000) and
// Higgs' +0x158. The max is Cliff's config value (DSCliffConfig +0x20, 14000 in WW1) when it was read (> 0), else the highest
// life seen (seen_max, kept by the caller per boss and raised here). Never below the life itself. -1 = unknown.
inline constexpr int kLifeMeter = 0;
struct Life {
    float health = -1.0f, max = -1.0f;
};
inline Life LifeOf(float m0, bool ok, float cfg_max, float& seen_max) noexcept {
    Life l;
    if (!ok || !std::isfinite(m0) || m0 < 0.0f) return l;
    l.health = m0;
    if (!(seen_max >= m0)) seen_max = m0;
    if (std::isfinite(cfg_max) && cfg_max > 0.0f) l.max = cfg_max > m0 ? cfg_max : m0;
    else l.max = seen_max > 0.0f ? seen_max : -1.0f;
    return l;
}

// The host's boss health on the guest (boss_status_banner): a whole percent, 0 only at 0 (-1 unknown).
inline int HealthPct(float health, float max) noexcept {
    if (!std::isfinite(health) || !std::isfinite(max) || !(max > 0.0f) || health < 0.0f) return -1;
    const double p = 100.0 * static_cast<double>(health) / static_cast<double>(max);
    int k = static_cast<int>(p + 0.5);
    if (k > 100) k = 100;
    if (k == 0 && health > 0.0f) k = 1;
    return k;
}
// The banner's pace: the first known value at once; then a change of 20 points or more (or reaching 0) after 3 s, any other
// change after 20 s; never the same percent twice in a row.
inline constexpr double kBannerGapMs = 20000.0, kBannerBigGapMs = 3000.0;
inline constexpr int kBannerBigPct = 20;
class BannerGate {
public:
    bool Step(double now, int pct) noexcept {
        if (pct < 0 || pct == last_pct_) return false;
        const int d = last_pct_ < 0 ? 100 : (pct > last_pct_ ? pct - last_pct_ : last_pct_ - pct);
        const bool big = last_pct_ < 0 || d >= kBannerBigPct || pct == 0;
        if (!(now - last_ms_ >= (big ? kBannerBigGapMs : kBannerGapMs))) return false;
        last_ms_ = now, last_pct_ = pct;
        return true;
    }
    void Reset() noexcept { last_ms_ = -1e18, last_pct_ = -1; }

private:
    double last_ms_ = -1e18;
    int last_pct_ = -1;
};

}  // namespace st::boss
