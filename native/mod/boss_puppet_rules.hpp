// Round 35 (docs/enemy-sync.md section 33 "Round 35: the puppet Higgs"): the pure rules of the puppet Higgs, probe 1. No game, no
// link: unit-tested in tests/boss_puppet_rules_tests.cpp (st_boss_puppet_rules_tests).
//
//   Role          boss_puppet 0 runs on the host or solo only (the guest never reads her own Higgs here: she has none, and the
//                 puppet's tools stay off her side); RoleRefusal says why not.
//   CompareJoints his model's joint names against Sam's 77-joint BE39C83F layout, the same rule as real_body's Validate: a body
//                 joint whose name is not on Sam's skeleton "differs", one found at another index counts in diff_order.
//   ModelRefusal  the puppet's model checks (77 joints, layout BE39C83F, names match, order 0); nullptr when they all hold.
//   GroundGap     his root's height over the topmost ground under him (dev::GroundUnder), text for the log.
//   BossRound     shot_sync's boss-round diag: the first 12 records logged one by one, then a 5 s summary while any came.
//   ZeroAmount    boss_probe_zero_amount (hidden runs only, solo or host, with boss_probe=1): a Higgs round's amount on our
//                 Sam's damage receiver returns 0 (by his attacker id / entity, else by his round's attack 0x58 while the census
//                 has a Higgs); IsSamReceiverSite is the receiver's return-address test.
// Build 1 (the solo loopback puppet, boss_puppet 1 / 3 / 4): the loopback gate, the spawn-and-keep gate and its 2 s hold, the
// spawn cap, CheckBody, the alive checks, forget / remove, the place guard and the jump rule, hide / show, the forced update's
// rule, the pose mix (the four newest poses, PickPose) and its staleness, the loopback's sideways offset and the status line
// (below; PoseAlloc kPuppet in enemy_rules.hpp).
// Phase 2 (the puppet in her world over the link, show only): the guest's show capability and its hysteresis (ShowCap), the SBS1
// id filter (PuppetFeedOk), the link's remove reasons (LinkRemoveWhy), the host-down hide (HideIn::host_down, HostDownNow) and
// the life line (LifeLine, LifeLineText, HiggsDownLatch).
// Phase 3 (her hits on the puppet, boss_puppet_hits): the start-up gate (HitsKeyRefusal), the arming (ArmWhy), her query filter
// (CandidateOk), the gap to the puppet's capsule (PuppetGap, PuppetContact), the drain's verdict and its dedupe (HitVerdict), the
// test op's gate (HitTestRefusal, HitTestCount) and the life line's hit marker (HitMarker, LifeLine's hit).
// Round 47 (M13 G109, the story fight): no phase hides the puppet (PhaseName, PhaseTrack), the tar mirror's rule (TarWhy,
// TarRadius), the fistfight pair (FightOn; GateIn::fight; ArmIn::fight) and boss_puppet 5's test override (OverrideArgs).
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "boss_share_rules.hpp"
#include "enemy_phit_rules.hpp"
#include "enemy_rules.hpp"

namespace st::bpup {

inline constexpr unsigned kSamJoints = 77;                 // the shared human layout (real_body.cpp kJ)
inline constexpr std::uint32_t kSamLayout = 0xBE39C83Fu;   // wire::kSamLayoutHash
inline constexpr unsigned kMaxNames = 128;                 // names read per model (a bigger skeleton is still compared on these)

// ---------------------------------------------------------------- role
// role: 0 none, 1 host, 2 guest, 3 echo, 4 solo (st::Role's order). nullptr: allowed.
inline const char* RoleRefusal(int role) noexcept {
    if (role == 1 || role == 4) return nullptr;
    if (role == 2) return "never on the guest (the host's or a solo game only)";
    return "the host or solo only (no co-op role here)";
}

// ---------------------------------------------------------------- joints
struct JointCompare {
    unsigned compared = 0;    // body joints looked up (min(body, kMaxNames))
    unsigned differ = 0;      // body joints whose name is not on Sam's skeleton (an empty name too), plus the count difference
    unsigned diff_order = 0;  // body joints found on Sam's skeleton at another index
    int first_differ = -1;    // the first differing body joint (-1 none)
};
inline JointCompare CompareJoints(const std::vector<std::string>& body, const std::vector<std::string>& sam) {
    JointCompare c;
    const std::size_t n = body.size() < kMaxNames ? body.size() : kMaxNames;
    c.compared = static_cast<unsigned>(n);
    for (std::size_t j = 0; j < n; ++j) {
        int found = -1;
        if (!body[j].empty())
            for (std::size_t k = 0; k < sam.size() && found < 0; ++k)
                if (sam[k] == body[j]) found = static_cast<int>(k);
        if (found < 0) {
            ++c.differ;
            if (c.first_differ < 0) c.first_differ = static_cast<int>(j);
            continue;
        }
        if (found != static_cast<int>(j)) ++c.diff_order;
    }
    // a skeleton with fewer joints than Sam's misses the rest of his
    if (sam.size() > body.size()) c.differ += static_cast<unsigned>(sam.size() - body.size());
    return c;
}

// The puppet's model checks, in the order the log names them. nullptr: fit (77 joints, BE39C83F, names match, order 0).
inline const char* ModelRefusal(std::int32_t joints, std::uint32_t layout, bool sam_ok, const JointCompare& c) noexcept {
    if (joints != static_cast<std::int32_t>(kSamJoints)) return "his skeleton is not a 77-joint skeleton";
    if (layout != kSamLayout) return "his skeleton layout is not BE39C83F";
    if (!sam_ok) return "Sam's skeleton is not available (77 joints, BE39C83F)";
    if (c.differ) return "his joint names differ from Sam's";
    if (c.diff_order) return "his joints are in another order than Sam's (the pose is written by index)";
    return nullptr;
}

// ---------------------------------------------------------------- ground
// The ray's result: hits (0 none, < 0 not cast), the hit's z. The text: "<gap> m" (his root over the ground: + above, - below),
// "n/a (no ground within <down> m below)" or "n/a (the ray was not cast)".
inline void GroundGapText(int hits, double root_z, double hit_z, double down_m, char* out, std::size_t cap) {
    if (!out || !cap) return;
    if (hits < 0) {
        std::snprintf(out, cap, "n/a (the ray was not cast)");
        return;
    }
    if (hits == 0 || !std::isfinite(hit_z) || !std::isfinite(root_z)) {
        std::snprintf(out, cap, "n/a (no ground within %.0f m below)", down_m);
        return;
    }
    std::snprintf(out, cap, "%.2f m", root_z - hit_z);
}
inline constexpr double kGroundUpM = 3.0;      // the ray starts this far above his root (his own body is not on the static layer)
inline constexpr double kGroundDownM = 200.0;  // ... and ends this far below

// ---------------------------------------------------------------- the boss-round diag (shot_sync's Enqueue hook)
inline constexpr unsigned kBossRoundLines = 12;          // records logged one by one
inline constexpr double kBossRoundSummaryMs = 5000.0;    // then a summary this often while any came
// nth: 1-based count of boss records seen. True: log this one.
inline constexpr bool BossRoundLogged(unsigned nth) noexcept { return nth >= 1 && nth <= kBossRoundLines; }
// The summary is due: the window has records and the period ran out.
inline constexpr bool BossRoundSummaryDue(unsigned window, double now_ms, double next_ms) noexcept { return window > 0 && now_ms >= next_ms; }
// The record's speed (|velocity +0x70|) and the origin (+0x60) to the owner's root (entity +0xC8), m; NaN when not finite.
inline double Norm3(double x, double y, double z) noexcept {
    const double d = std::sqrt(x * x + y * y + z * z);
    return std::isfinite(d) ? d : NAN;
}

// ---------------------------------------------------------------- the zero amount (boss_probe's amount detour)
inline constexpr std::uint64_t kSamReceiverSite = 0x14271C0A1ull;  // the amount call's return inside Sam's damage receiver [V c3]
inline constexpr std::uint16_t kHiggsRoundAttack = 0x58;            // his round's attack (80 a hit, solo run :6162) [D, strong]
inline constexpr std::uint64_t kImageBase = 0x140000000ull;         // ds.exe's preferred base (the VAs above)
// ret: the amount call's runtime return address; base: ds.exe's runtime base (0 unknown). True: the call is Sam's receiver's.
inline constexpr bool IsSamReceiverSite(std::uint64_t ret, std::uint64_t base) noexcept {
    return base != 0 && ret >= base && ret - base + kImageBase == kSamReceiverSite;
}
// The key's gate: boss_probe_zero_amount=1, boss_probe=1, role host or solo, a hidden run (never dev_tools alone: the zero is
// for test sessions). nullptr: on.
inline const char* ZeroGateRefusal(bool key, bool probe, int role, bool hidden) noexcept {
    if (!key) return "off";
    if (!probe) return "it needs boss_probe=1";
    if (!hidden) return "hidden runs only";
    if (role != 1 && role != 4) return "the host or solo only";
    return nullptr;
}
enum class Zero : int { no = 0, by_attacker = 1, by_attack = 2 };
// on: the gate held; sam_site: the call's return is kSamReceiverSite; attacker_higgs: the DamageInfo's attacker id or entity is a
// census Higgs; higgs_known: the census has a Higgs now.
inline constexpr Zero ZeroAmountFor(bool on, bool sam_site, bool attacker_higgs, std::uint16_t attack, bool higgs_known) noexcept {
    return !on || !sam_site ? Zero::no
           : attacker_higgs ? Zero::by_attacker
           : higgs_known && attack == kHiggsRoundAttack ? Zero::by_attack
                                                        : Zero::no;
}
inline constexpr const char* ZeroName(Zero z) noexcept {
    return z == Zero::by_attacker ? "his attacker id or entity" : z == Zero::by_attack ? "his round's attack, a Higgs in the census" : "no";
}
inline constexpr unsigned kZeroLines = 8;  // zeroed calls logged one by one (worker threads), then the 10 s summary only

// ================================================================ Build 1: the solo loopback puppet (boss_puppet 1 / 3 / 4)
// docs/enemy-sync.md section 33 "Build 1". The puppet is body 12 (demo_hgs_body_def_new) spawned hidden below his first place,
// placed on his SBS1 track, posed from his SBS1 pose and shown once all of that holds. Build 1 feeds it from this game's own
// Higgs through the SBS1 codec (the loopback); the link-only inputs (her area vs the host's, the host's cutscene hold, her own
// census) are supplied as "clear" by the loopback and come with phase 2.
inline constexpr std::uint8_t kPuppetBody = 12;            // bodies::FindById: demo_hgs_body_def_new
inline constexpr double kGateHoldMs = 2000.0;              // the spawn-and-keep gate holds this long before a spawn
inline constexpr double kNearM = 200.0;                    // his place within this of our Sam (the gate, the place guard)
inline constexpr double kPlaceExtrapMs = 300.0;            // the place guard: extrapolated at most this far past his newest frame
inline constexpr double kJumpM = 10.0;                     // a frame this far from the last one: a jump (hidden)
inline constexpr double kJumpAgreeM = 5.0;                 // ... until kJumpAgreeFrames frames each within this of the one before
inline constexpr unsigned kJumpAgreeFrames = 2;
inline constexpr double kRenderDelayMs = 150.0;            // the place and the pose shown this far behind his newest frame
inline constexpr double kNoSbsHideMs = 1000.0;             // no SBS1 this long: hidden
inline constexpr double kNoSbsRemoveMs = 10000.0;          // ... this long: removed
inline constexpr double kSamAsleepRemoveMs = 1000.0;       // our Sam asleep or down this long: removed
inline constexpr double kDriveStallMs = 100.0;             // no game update of its model this long: the forced update (shown only)
inline constexpr unsigned kSpawnsPerArea = 3;              // spawns per area, then
inline constexpr double kBackoffMs = 60000.0;              // ... this long before the next
inline constexpr double kSpawnTimeoutMs = 20000.0;         // a load this long: torn down (counts as a spawn)
inline constexpr double kSpawnBelowM = 30.0;               // the spawn place: this far below his first place
inline constexpr double kLoopPeriodMs = 100.0;             // the loopback's SBS1 rate (the host's 10 Hz)
inline constexpr double kCoordMax = 2.0e6;                 // bshare::kSbsCoordMax

// ---------------------------------------------------------------- the loopback op's gate
// boss_puppet 1 <dx>: solo only (st::Role 4: this game's own Higgs feeds its own puppet; never the host, never the guest), and
// hidden runs or dev_tools only. nullptr: allowed.
inline const char* LoopRefusal(int role, bool tools) noexcept {
    if (role != 4) return role == 2 ? "never on the guest (solo only in this build)" : "solo only in this build (the loopback feeds this game's own Higgs)";
    if (!tools) return "hidden runs or dev_tools only";
    return nullptr;
}

// ---------------------------------------------------------------- the spawn-and-keep gate (design 4.1)
struct GateIn {
    bool same_area = true;       // link: her area is the host's (the loopback: true)
    bool area_unchanged = true;  // her area since the spawn began
    bool stop_none = true;       // esync::BossStopKind() == 0 (no unload, area change or cutscene)
    bool local_active = true;    // her Sam up
    bool in_reach = true;        // his place within kNearM of her Sam
    bool not_held = true;        // link: not held behind the host's cutscene (the loopback: true)
    bool census_clear = true;    // link: her own census has no Higgs (the loopback: true; its Higgs is the source)
    bool fight = false;          // round 47 (G109): the host's fistfight (FightOn): her hold behind his cutscene does not hide it
};
inline const char* GateWhy(const GateIn& g) noexcept {
    if (!g.same_area) return "not in the host's area";
    if (!g.area_unchanged) return "the area changed";
    if (!g.stop_none) return "an unload, area change or cutscene";
    if (!g.local_active) return "Sam is asleep or down";
    if (!g.in_reach) return "he is more than 200 m from Sam";
    if (!g.not_held && !g.fight) return "held behind the host's cutscene";
    if (!g.census_clear) return "this world's census has a Higgs";
    return nullptr;
}
// The gate held for kGateHoldMs without a break.
struct HoldTimer {
    double since = -1;
    void Reset() noexcept { since = -1; }
    bool Update(bool ok, double now, double hold_ms = kGateHoldMs) noexcept {
        if (!ok) return since = -1, false;
        if (since < 0) since = now;
        return now - since >= hold_ms;
    }
};

// ---------------------------------------------------------------- the spawn cap (c1 M5, M4)
// At most kSpawnsPerArea spawns (begun, failed or timed out) in one area; the next waits kBackoffMs after the last of them, then
// the count starts again. A body refused by CheckBody holds the area off until the area changes. A holo::Disable (its spawner
// faulted somewhere) ends spawning for the session.
struct SpawnCap {
    std::uint16_t area = 0xFFFF;
    unsigned spawns = 0;
    double last_ms = -1e18;
    bool held_off = false;
    void Area(std::uint16_t a) noexcept {
        if (a != area) area = a, spawns = 0, last_ms = -1e18, held_off = false;
    }
    void Note(std::uint16_t a, double now) noexcept {
        Area(a);
        ++spawns;
        last_ms = now;
    }
    void HoldOff(std::uint16_t a) noexcept { Area(a), held_off = true; }
    // nullptr: a spawn may begin now in area a.
    const char* Refusal(std::uint16_t a, double now, bool holo_ok, bool disabled_seen) noexcept {
        if (disabled_seen || !holo_ok) return "the spawner is off for this session (holo disabled)";
        Area(a);
        if (held_off) return "body 12 was refused in this area";
        if (spawns >= kSpawnsPerArea) {
            if (now - last_ms < kBackoffMs) return "3 spawns in this area: 60 s backoff";
            spawns = 0;
        }
        return nullptr;
    }
};

// ---------------------------------------------------------------- the body check (CheckBody; real_body's Validate unchanged)
struct BodyFacts {
    bool rtti_known = false;
    bool humanoid = false;       // derives from Humanoid / DSPlayerEntity
    bool guid_equal = false;     // its resource GUID is body 12's
    bool ai_components = false;  // AIIndividualComponent / AIBodyComponent / DSPlayerControllerComponent / HumanoidController
    bool model_ok = false;       // ModelOf: a SkinnedModel at +0xB8 (vtable, back pointer) with a Skeleton
    std::int32_t joints = -1;
    std::uint32_t layout = 0;
    bool sam_ok = false;         // our Sam's skeleton read: 77 joints, BE39C83F
    JointCompare cmp;            // the body's joint names against Sam's (differ, diff_order)
};
inline const char* CheckBody(const BodyFacts& f) noexcept {
    if (!f.rtti_known) return "entity type unknown";
    if (f.humanoid) return "a Humanoid / player entity";
    if (!f.guid_equal) return "entity resource GUID differs from body 12";
    if (f.ai_components) return "carries AI / controller components";
    if (!f.model_ok) return "no SkinnedModel at +0xB8 (vtable / back pointer / Skeleton)";
    return ModelRefusal(f.joints, f.layout, f.sam_ok, f.cmp);
}

// ---------------------------------------------------------------- the alive checks (c1 H2), every tick before any call
struct AliveFacts {
    bool spawn_alive = false;  // holo::SpawnAlive (vtable + GUID)
    bool e_vt = false;         // Q(e) == the vtable read at live
    bool e_model = false;      // Q(e + 0xB8) == sm
    bool sm_vt = false;        // Q(sm) == the model's vtable read at live
    bool sm_back = false;      // Q(sm + 0x48) == e
    bool removed = false;      // rmhook::Removed(kWatchPuppet, e)
};
inline const char* AliveWhy(const AliveFacts& a) noexcept {
    if (a.removed) return "the game began removing it";
    if (!a.spawn_alive) return "its spawn is no longer the same entity";
    if (!a.e_vt) return "its vtable changed";
    if (!a.e_model) return "its model pointer changed";
    if (!a.sm_vt) return "its model's vtable changed";
    if (!a.sm_back) return "its model no longer points back at it";
    return nullptr;
}

// ---------------------------------------------------------------- forget (no game calls) / remove
// stop_kind: esync::BossStopKind (0 none, 1 unload, 2 area, 3 cutscene); area_now / spawn_area: 0xFFFF unknown.
inline const char* ForgetWhy(int stop_kind, std::uint16_t area_now, std::uint16_t spawn_area) noexcept {
    if (stop_kind == 1) return "an unload";
    if (stop_kind == 2) return "an area change";
    if (area_now != 0xFFFF && spawn_area != 0xFFFF && area_now != spawn_area) return "an area change";
    return nullptr;
}
// feed_on: the source still runs (the loopback); sbs_age_ms: since the newest SBS1 (< 0: none yet, counted from the spawn);
// sam_asleep_ms: our Sam asleep or down this long (0 up). nullptr: keep.
inline const char* RemoveWhy(bool feed_on, double sbs_age_ms, double sam_asleep_ms) noexcept {
    if (!feed_on) return "the feed stopped";
    if (sbs_age_ms >= kNoSbsRemoveMs) return "no SBS1 for 10 s";
    if (sam_asleep_ms >= kSamAsleepRemoveMs) return "Sam asleep or down for 1 s";
    return nullptr;
}

// ---------------------------------------------------------------- the place guard (c1 M7) and the jump rule
// pos: the rendered place; extrap_ms: how far past his newest frame it was extrapolated (0 none); sam: our Sam's place.
inline const char* PlaceWhy(const double (&pos)[3], double extrap_ms, const double (&sam)[3], bool sam_ok) noexcept {
    for (double v : pos)
        if (!std::isfinite(v)) return "his place is not finite";
    if (std::fabs(pos[0]) >= kCoordMax || std::fabs(pos[1]) >= kCoordMax) return "his place is out of range";
    if (!(extrap_ms <= kPlaceExtrapMs)) return "his place is extrapolated past 300 ms";
    if (!sam_ok) return "Sam's place is unknown";
    const double dx = pos[0] - sam[0], dy = pos[1] - sam[1], dz = pos[2] - sam[2];
    if (!(dx * dx + dy * dy + dz * dz <= kNearM * kNearM)) return "his place is more than 200 m from Sam";
    return nullptr;
}
// One call per new frame: true while the frame is hidden by the jump rule (a step of kJumpM or more; then until kJumpAgreeFrames
// frames each within kJumpAgreeM of the one before).
struct JumpGuard {
    bool have = false, held = false;
    double last[3] = {};
    unsigned agree = 0, jumps = 0;
    void Reset() noexcept { *this = JumpGuard{}; }
    bool Note(const double (&p)[3]) noexcept {
        if (!have) {
            for (int k = 0; k < 3; ++k) last[k] = p[k];
            return have = true, false;
        }
        const double dx = p[0] - last[0], dy = p[1] - last[1], dz = p[2] - last[2];
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        for (int k = 0; k < 3; ++k) last[k] = p[k];
        if (!(d < kJumpM)) {
            ++jumps;
            agree = 0;
            return held = true;
        }
        if (held) {
            if (d <= kJumpAgreeM) ++agree;
            else agree = 0;
            if (agree >= kJumpAgreeFrames) held = false, agree = 0;
        }
        return held;
    }
};

// ---------------------------------------------------------------- hide / show (the rules that apply in solo)
struct HideIn {
    double sbs_age_ms = 1e18;    // since the newest SBS1
    std::uint8_t flags = 0;      // its bshare flags (kSbsDead 2, kSbsAsleep 4, kSbsHidden 8)
    std::uint8_t phase = 0xFF;   // his phase (round 47 G109: logged only; no phase hides the puppet, PhaseName)
    std::uint8_t state = 0;      // his state (2 dead)
    bool cutscene = false;       // a cutscene in this world
    bool local_active = true;    // our Sam up
    bool jump_held = false;      // the jump rule
    const char* place_why = nullptr;  // the place guard
    const char* gate_why = nullptr;   // the gate (stop kind, near)
    bool have_pose = true;       // a pose frame came within kPoseStaleMs (PoseFresh: SBS1 without his pose keeps it hidden)
    bool slot_ok = true;         // a pose slot is held
    bool host_down = false;      // phase 2: the host's player is down (esync::PeerDownNow); his kSbsHidden then reads "host down"
};
inline const char* HideWhy(const HideIn& h) noexcept {
    if (!(h.sbs_age_ms < kNoSbsHideMs)) return "no SBS1 for 1 s";
    if (h.flags & bshare::kSbsHidden) return h.host_down ? "host down" : "he is hidden";
    if (h.flags & bshare::kSbsAsleep) return "he is asleep";
    if ((h.flags & bshare::kSbsDead) || h.state == 2) return "he is dead";
    if (h.cutscene) return "a cutscene";
    if (!h.local_active) return "Sam is asleep or down";
    if (h.jump_held) return "a jump of 10 m (until 2 frames agree)";
    if (h.place_why) return h.place_why;
    if (h.gate_why) return h.gate_why;
    if (!h.slot_ok) return "no free pose slot";
    if (!h.have_pose) return "no pose in his SBS1";
    return nullptr;
}
// Visible once the slot is held, a frame was pushed and the puppet was placed, with no hide reason.
inline constexpr bool ShowOk(bool slot_held, bool pushed, bool placed, bool no_hide) noexcept { return slot_held && pushed && placed && no_hide; }
// The forced model update: only while shown, our Sam up, and no game update of its model for kDriveStallMs.
inline constexpr bool ForceDue(bool shown, bool local_active, double since_game_update_ms) noexcept {
    return shown && local_active && since_game_update_ms >= kDriveStallMs;
}

// ---------------------------------------------------------------- the pose feed: the newest frames, rendered behind
// ta / tb: the older and the newer frame's sender time; r: the render time. use: 0 none, 1 a only, 2 b only, 3 blend a->b at t.
struct PoseMix {
    int use = 0;
    float t = 0;
};
inline PoseMix PoseAt(bool have_a, double ta, bool have_b, double tb, double r) noexcept {
    PoseMix m;
    if (!have_b) return m;
    if (!have_a || r >= tb || !(tb > ta)) return m.use = 2, m;
    if (r <= ta) return m.use = 1, m;
    m.use = 3;
    m.t = static_cast<float>((r - ta) / (tb - ta));
    return m;
}
// Review fix (M2): the puppet keeps his kPoseRing newest poses (10 Hz frames rendered 150 ms behind fall between the second and
// third newest; two frames only held the older one half the time and jumped at every frame). ts: their sender times, oldest
// first, n of them. The pick: a alone (b < 0), or a blended toward b at t, the pair that brackets r; before the oldest the oldest,
// past the newest the newest.
inline constexpr unsigned kPoseRing = 4;
struct PosePick {
    int a = -1, b = -1;
    float t = 0;
};
inline PosePick PickPose(const double* ts, unsigned n, double r) noexcept {
    PosePick p;
    if (!ts || !n) return p;
    if (!(r > ts[0])) return p.a = 0, p;
    if (r >= ts[n - 1]) return p.a = static_cast<int>(n - 1), p;
    unsigned i = 0;
    while (i + 1 < n && ts[i + 1] <= r) ++i;  // ts[i] <= r < ts[i + 1]
    const PoseMix m = PoseAt(true, ts[i], true, ts[i + 1], r);
    if (m.use == 3) p.a = static_cast<int>(i), p.b = static_cast<int>(i + 1), p.t = m.t;
    else p.a = static_cast<int>(m.use == 1 ? i : i + 1);
    return p;
}
// Review fix (M3): a pose older than this (our clock, since it came) keeps the puppet hidden ("no pose in his SBS1"): his frames
// coming without his pose (his capture slot lost) never leave it shown in a frozen pose.
inline constexpr double kPoseStaleMs = 500.0;
inline constexpr bool PoseFresh(unsigned npose, double pose_age_ms) noexcept { return npose > 0 && pose_age_ms < kPoseStaleMs; }

// ---------------------------------------------------------------- the loopback's offset
// One encoded SBS1 frame (bshare's layout) moved dx metres sideways of his facing (yaw: forward (cos, sin), sideways (sin, -cos)),
// in place: its place floats rewritten. False (frame untouched) when it does not decode or the new place is not valid.
inline bool OffsetSbsSideways(std::uint8_t* frame, std::size_t n, double dx) noexcept {
    bshare::Sbs s;
    if (!bshare::DecodeSbs(frame, n, s)) return false;
    const double x = s.pos[0] + dx * std::sin(static_cast<double>(s.yaw)), y = s.pos[1] - dx * std::cos(static_cast<double>(s.yaw));
    if (!std::isfinite(x) || !std::isfinite(y) || std::fabs(x) >= kCoordMax || std::fabs(y) >= kCoordMax) return false;
    bshare::detail::PutF(frame + 20, static_cast<float>(x));
    bshare::detail::PutF(frame + 24, static_cast<float>(y));
    return true;
}

// ================================================================ phase 2: the puppet over the link (Mode::puppet, show only)
// docs/enemy-sync.md section 33 "Phase 2".
// The guest's show capability (BST1 byte 18, boss::PuppetMask): raw_ok (the class configured, the spawner and the pose functions
// usable, boss_share's SBS1 drain on, not refused in this area; no free pose slot pre-check) must hold kShowStableMs before the
// bit goes up; once a puppet exists (held: loading or live) it stays up until that puppet is gone (design-final 5.1: no flicker of
// the mode while the slot is in use). A raw_ok drop while held still restarts the 2 s (review fix: no skipped wait after it).
inline constexpr double kShowStableMs = 2000.0;
struct ShowCap {
    double since = -1;
    void Reset() noexcept { since = -1; }
    bool Step(double now, bool raw_ok, bool held) noexcept {
        if (!raw_ok) since = -1;
        if (held) return true;
        if (!raw_ok) return false;
        if (since < 0) since = now;
        return now - since >= kShowStableMs;
    }
};
// The SBS1 id filter on the guest (c2 P10): a frame feeds the puppet only in puppet mode, from the host's boss the view names
// (actor id, 21 bits) and of its class, and only a class that can be a puppet (higgs).
inline constexpr bool PuppetFeedOk(bool puppet_view, std::uint32_t view_peer_id, int view_cls, std::uint32_t frame_id, int frame_cls) noexcept {
    return puppet_view && view_peer_id != 0 && view_cls == 2 && frame_cls == view_cls && (frame_id & 0x1FFFFFu) == (view_peer_id & 0x1FFFFFu);
}
// The link's remove reasons, before RemoveWhy: her own census gains a Higgs (at once: never two of him), the mode not puppet for
// kModeGoneMs (a short drop, e.g. one late BST1, keeps it). linked false (the loopback): none.
inline constexpr double kModeGoneMs = 2000.0;
inline const char* LinkRemoveWhy(bool linked, bool census_has, double not_puppet_ms) noexcept {
    if (!linked) return nullptr;
    if (census_has) return "her census gains a Higgs";
    if (not_puppet_ms >= kModeGoneMs) return "the mode is not puppet for 2 s";
    return nullptr;
}
// The host's side (boss_share's sender, puppet mode only): his player down (esync::OurDownNow, the latched GameOver / KnotSpace) or
// the game state's bit 42 (PlayerDied): his SBS1 goes out with kSbsHidden, so her puppet hides ("host down").
inline constexpr bool HostDownNow(bool our_down, std::uint64_t gs_flags) noexcept { return our_down || ((gs_flags >> 42) & 1u) != 0; }
// The phase-2 "down" latch (Higgs' u8 +0x174, carried in SBS1 stamina as 0 / 1).
inline bool HiggsDownLatch(float stamina) noexcept { return std::isfinite(stamina) && stamina >= 0.5f; }
// The life line ("<peer>'s Higgs: N%" / "<peer>'s Higgs: down") through the banner's notice: the first known value at once, then
// at most once a second on any 1 % change or a change of the latch; never the same text twice in a row. pct -1: unknown.
// Phase 3: hit (the marker is on) adds " - hit"; a marker that turns on shows at once, its end waits for the 1 s like a change.
inline constexpr double kLifeLineMs = 1000.0;
struct LifeLine {
    double last_ms = -1e18;
    int last_pct = -1;
    bool last_down = false, last_hit = false, shown = false;
    void Reset() noexcept { *this = LifeLine{}; }
    bool Step(double now, int pct, bool down, bool hit = false) noexcept {
        if (!down && pct < 0) return false;
        if (shown && down == last_down && (down || pct == last_pct) && hit == last_hit) return false;
        if (!(hit && !last_hit) && now - last_ms < kLifeLineMs) return false;
        last_ms = now, last_pct = pct, last_down = down, last_hit = hit, shown = true;
        return true;
    }
};
inline void LifeLineText(const char* peer, int pct, bool down, char* out, std::size_t cap, bool hit = false) noexcept {
    if (!out || !cap) return;
    const char* who = peer && peer[0] ? peer : "Host";
    if (down) std::snprintf(out, cap, "%s's Higgs: down%s", who, hit ? " - hit" : "");
    else std::snprintf(out, cap, "%s's Higgs: %d%%%s", who, pct, hit ? " - hit" : "");
}

// ================================================================ phase 3: her hits on the puppet (boss_puppet_hits)
// docs/enemy-sync.md section 33 "Phase 3". Her own melee queries (enemy_phit.cpp's attack sphere / capsule detours, put in on the
// guest at start-up) are tested against a capsule standing at the puppet's rendered root; a query that reaches it is one hit on
// the host's Higgs (BHT1, boss_share's relay; the host applies it through his Higgs path). Probe 3 (run 20261129-194405): her
// punch is pad X, attack 0x117 (PlayerComboA_0), a sphere r 0.20 from a player-state site on a worker thread, attacker id 0 (so
// the owner, ctx+0x68, names her Sam), reach at most 0.75 m, and a punch at the air queries too (the gap decides).
inline constexpr double kHitRadiusM = 0.45;     // the puppet's hit capsule: radius [U: a guess, tuned by play]
inline constexpr double kHitHeightM = 1.90;     // ... feet to the top of his head [U]
inline constexpr double kHitArmM = 30.0;        // armed while the shown puppet is within this of her Sam
inline constexpr double kHitArmHystM = 2.0;     // ... and disarmed only this much further (no flapping at the edge)
inline constexpr double kHitStaleMs = 1000.0;   // a query drained this long after it ran: dropped
inline constexpr double kHitTestGapMs = 400.0;  // boss_puppet 2's hits: one per this (beyond the 300 ms dedupe)
inline constexpr int kHitTestMax = 20;          // ... at most this many per op
inline constexpr double kHitMarkerMs = 1500.0;  // the life line's " - hit" after a BHT1 result that landed
inline constexpr double kHitChestDz = 1.2;      // the test hit's point: the puppet's root + this (his chest)

// The start-up gate of the detours (enemy_phit Install) and of the hit path: the guest (st::Role 2), higgs in
// boss_puppet_classes, boss_puppet_hits=1, boss_share and boss_sync on. nullptr: on.
inline const char* HitsKeyRefusal(int role, std::uint32_t puppet_classes, bool hits_key, bool share_on) noexcept {
    if (role != 2) return "not the guest";
    if (!(puppet_classes & boss::Bit(boss::Class::higgs))) return "higgs is not in boss_puppet_classes";
    if (!hits_key) return "boss_puppet_hits=0";
    if (!share_on) return "boss_share or boss_sync is off";
    return nullptr;
}
// Armed (the detours test her queries) only while all of this holds. was_armed: the disarm distance is kHitArmM + kHitArmHystM.
struct ArmIn {
    bool key = false;          // HitsKeyRefusal passed
    bool hooks = false;        // the sphere or the capsule detour is in
    bool stopped = false;      // the puppet is off for the session, or the detours stopped
    bool puppet_mode = false;  // puppet mode with his SBS1 feed live
    bool live = false;         // the puppet is live
    bool visible = false;      // ... and shown
    bool sam_ok = false;       // her Sam's place read
    double dist_m = 1e18;      // her Sam to the puppet's rendered root
    bool fight = false;        // round 47 (G109): the host's fistfight (FightOn)
    bool fight_hits = false;   // ... boss_puppet_fight_hits=1: her hits armed in it too
};
inline const char* ArmWhy(const ArmIn& a, bool was_armed) noexcept {
    if (!a.key) return "off (boss_puppet_hits)";
    if (!a.hooks) return "no query detour";
    if (a.stopped) return "stopped";
    if (!a.puppet_mode) return "not in puppet mode";
    if (!a.live) return "no puppet";
    if (!a.visible) return "the puppet is hidden";
    if (a.fight && !a.fight_hits) return "the host's fistfight (show only: boss_puppet_fight_hits=0)";
    if (!a.sam_ok) return "Sam's place is unknown";
    const double lim = was_armed ? kHitArmM + kHitArmHystM : kHitArmM;
    if (!(a.dist_m <= lim)) return "the puppet is more than 30 m away";
    return nullptr;
}
// The detour's filter (any thread): not the mod's own query, her Sam the owner (ctx+0x68 == her entity + 0x20: her attacker id
// is 0), an attack Higgs takes (his handler's allow-list) that a hit can carry.
inline constexpr bool CandidateOk(bool mod_call, bool owner_is_sam, std::uint16_t attack) noexcept {
    return !mod_call && owner_is_sam && bshare::HiggsAttackOk(attack) && erules::AttackOk(attack);
}
// The gap (m) from her query (a sphere at qa, or a capsule qa..qb, radius r) to the puppet's capsule standing at root: <= 0 hits.
inline double PuppetGap(bool capsule, const phrules::V3& qa, const phrules::V3& qb, double r, const phrules::V3& root) noexcept {
    return capsule ? phrules::CapsuleGapR(qa, qb, r, root, kHitRadiusM, kHitHeightM)
                   : phrules::SphereGapR(qa, r, root, kHitRadiusM, kHitHeightM);
}
// The contact point: the sphere's centre; on a capsule the axis point nearest the puppet's mid axis.
inline phrules::V3 PuppetContact(bool capsule, const phrules::V3& qa, const phrules::V3& qb, const phrules::V3& root) noexcept {
    if (!capsule) return qa;
    return phrules::ClosestOnSeg({root.x, root.y, root.z + kHitHeightM * 0.5}, qa, qb);
}
// The drain's verdict for one query (game thread). age_ms: since it ran; gap: PuppetGap; t_ms: the drain's clock; id: the host's
// Higgs. One hit per attack within the dedupe window (phrules::PhitDedupe, 300 ms, sliding); a hit also marks the swing in the
// miss table, so its later misses are not logged; a miss is logged once per swing.
enum class HitV : int { hit = 0, miss, repeat, stale };
inline HitV HitVerdict(double age_ms, double gap, std::uint32_t id, std::uint16_t attack, double t_ms, phrules::PhitDedupe& hits,
                       phrules::PhitDedupe& misses) noexcept {
    if (!(age_ms >= 0.0 && age_ms <= kHitStaleMs)) return HitV::stale;
    if (phrules::Overlaps(gap)) {
        if (!hits.Take(id, attack, t_ms)) return HitV::repeat;
        misses.Take(id, attack, t_ms);
        return HitV::hit;
    }
    return misses.Take(id, attack, t_ms) ? HitV::miss : HitV::repeat;
}
// boss_puppet 2 <attack> [n] (the test hits). nullptr: allowed.
inline const char* HitTestRefusal(int role, bool tools, bool key, std::uint16_t attack, bool puppet_mode, bool live,
                                  bool visible) noexcept {
    if (role != 2) return "the guest only (her hits on the host's Higgs)";
    if (!tools) return "hidden runs or dev_tools only";
    if (!key) return "her hits are off here (boss_puppet_classes=higgs, boss_puppet_hits=1, boss_share=1 needed)";
    if (!CandidateOk(false, true, attack)) return "not an attack Higgs takes";
    if (!puppet_mode) return "not in puppet mode (no live SBS1 feed)";
    if (!live) return "no live puppet";
    if (!visible) return "the puppet is hidden";
    return nullptr;
}
inline int HitTestCount(double v) noexcept {
    if (!(v >= 1.0)) return 1;
    return v > kHitTestMax ? kHitTestMax : static_cast<int>(v);
}
// The life line's " - hit": on for kHitMarkerMs after a BHT1 result that landed (applied or no change).
struct HitMarker {
    double until = -1e18;
    void Note(double now) noexcept { until = now + kHitMarkerMs; }
    bool On(double now) const noexcept { return now < until; }
};

// ================================================================ round 47 (M13 G109): the story fight's phases, tar and fistfight
// docs/enemy-sync.md section 33 "Round 47: the story fight". RE (round 47): Higgs' u8 +0x154 holds 0..2 through the fight; 3 is
// the pending value his actor update 0x142FF0010 replaces on its next run with the mission's initial phase (the script export
// Higgs_SetInitialPhase 0x142FF1620 writes [0x147BFF310]; SetPhase 0x142FE3320; the AI's 0x142FEE350 sets 2). So a frame with
// phase 3 is one update of a reset, never a phase to hide in. The tar phase is phase 2 [I, strong]: only there his applier
// 0x142FEA2E0 takes the tar's type-6 damage (life 0) and clamps every other hit at 1 (the down latch), and the mission's
// "M00615_vs_higgs_phase3" enemy layer (its third phase, counted from 1) is the one that handles higgs_is_in_tar / sam_is_in_tar.
inline constexpr std::uint8_t kTarPhase = 2;
inline constexpr std::uint8_t kResetPhase = 3;
inline const char* PhaseName(std::uint8_t p) noexcept {
    switch (p) {
        case 0: return "0 (the first phase)";
        case 1: return "1";
        case 2: return "2 (the tar phase)";
        case 3: return "3 (his update resets it to the mission's initial phase)";
        default: return "unknown";
    }
}
// His phase as her puppet reads it, frame by frame: Note gives 0 (the same), 1 (the first one seen), 2 (a change; changes counts).
struct PhaseTrack {
    bool have = false;
    std::uint8_t last = 0xFF;
    std::uint32_t changes = 0;
    void Reset() noexcept { *this = PhaseTrack{}; }
    int Note(std::uint8_t p) noexcept {
        if (have && p == last) return 0;
        const bool first = !have;
        have = true, last = p;
        if (first) return 1;
        ++changes;
        return 2;
    }
};
// The tar mirror (boss_puppet_tar, the guest; bt_tar's one record, its FeelGate: never on her own real save): while the host's
// Higgs is in his tar phase, a tar disc of boss_puppet_tar_m metres at his place in her world, so her Sam wades in it as his
// does. Not in the fistfight. A reset frame (phase 3) keeps a tar that is up. nullptr: up.
inline constexpr float kTarRadiusDefM = 30.0f, kTarRadiusMinM = 5.0f, kTarRadiusMaxM = 100.0f;
inline constexpr double kTarFeedMs = 250.0;  // bt_tar's view fed this often while up (its own quiet rule ends it after 3 s)
inline float TarRadius(double v) noexcept {
    if (!std::isfinite(v) || v <= 0) return kTarRadiusDefM;
    if (v < kTarRadiusMinM) return kTarRadiusMinM;
    if (v > kTarRadiusMaxM) return kTarRadiusMaxM;
    return static_cast<float>(v);
}
struct TarIn {
    bool key = false;           // boss_puppet_tar=1 (and bt_tar on: bt_tar's own gate)
    bool linked = false;        // puppet mode with his SBS1 feed live (FeedLive)
    double sbs_age_ms = 1e18;   // since his newest SBS1
    std::uint8_t phase = 0xFF;  // his phase (or boss_puppet 5's)
    std::uint8_t flags = 0;     // his SBS1 flags
    std::uint8_t state = 0;     // his state (2 dead)
    bool fight = false;         // the fistfight (no tar)
    bool place_ok = false;      // his newest place is finite and in range
    bool was_up = false;
};
inline const char* TarWhy(const TarIn& t) noexcept {
    if (!t.key) return "off (boss_puppet_tar=0)";
    if (!t.linked) return "not in puppet mode (no live SBS1 feed)";
    if (!(t.sbs_age_ms < kNoSbsHideMs)) return "no SBS1 for 1 s";
    if ((t.flags & bshare::kSbsDead) || t.state == 2) return "he is dead";
    if (t.fight) return "the fistfight (no tar)";
    if (!t.place_ok) return "his place is not known";
    if (t.phase == kTarPhase) return nullptr;
    if (t.phase == kResetPhase && t.was_up) return nullptr;  // one update of his reset: the tar stays
    return "not his tar phase (2)";
}
// The fistfight: the host's HiggsFight (DSGameState bit 34, boss::kGsHiggsFight in his BST1 entry for the view's Higgs) while the
// view is puppet. Her puppet then stays shown beside his body (the pair) through her hold behind his cutscene; her hits on it are
// not armed unless boss_puppet_fight_hits=1.
inline constexpr bool FightOn(bool puppet_view, bool peer_gs_ok, std::uint8_t peer_gs) noexcept {
    return puppet_view && peer_gs_ok && (peer_gs & boss::kGsHiggsFight) != 0;
}
// boss_puppet 5 <phase> <fight> (the guest, hidden runs only): what her puppet reads as his phase (0..3; 9 his own) and his
// HiggsFight bit (0 / 1; 9 his own), a test of the rules above with his real frames. False: bad arguments.
struct TestOverride {
    int phase = -1, fight = -1;  // -1: his own
    bool On() const noexcept { return phase >= 0 || fight >= 0; }
};
inline bool OverrideArgs(double p, double f, TestOverride* out) noexcept {
    if (!out || !std::isfinite(p) || !std::isfinite(f)) return false;
    const bool p_ok = p == 9 || (p >= 0 && p <= 3 && p == std::floor(p));
    const bool f_ok = f == 9 || f == 0 || f == 1;
    if (!p_ok || !f_ok) return false;
    out->phase = p == 9 ? -1 : static_cast<int>(p);
    out->fight = f == 9 ? -1 : static_cast<int>(f);
    return true;
}

// ---------------------------------------------------------------- the status line (boss_puppet 4)
enum class PupState : int { idle = 0, loading = 1, live = 2, off = 3 };
inline constexpr const char* PupStateName(PupState s) noexcept {
    return s == PupState::loading ? "loading" : s == PupState::live ? "live" : s == PupState::off ? "off" : "idle";
}
struct PupStatus {
    PupState state = PupState::idle;
    bool visible = false;
    std::uint32_t applies = 0, sets = 0, jumps = 0, pushes = 0, forced = 0, game_drove = 0, faults = 0;
    double place_err_m = -1;  // the mean step from where it was set to where the next tick found it (-1: no set yet)
    int slot = -1;
    std::uint64_t absorbed = 0;
};
inline void StatusText(const PupStatus& s, char* out, std::size_t cap) {
    if (!out || !cap) return;
    char err[32];
    if (s.place_err_m >= 0 && std::isfinite(s.place_err_m)) std::snprintf(err, sizeof(err), "%.2f", s.place_err_m);
    else std::snprintf(err, sizeof(err), "n/a");
    std::snprintf(out, cap,
                  "[bpup] status: state %s visible %d applies %u place err %s m (sets %u, jumps %u) pose slot %d pushes %u forced %u "
                  "game-drove %u faults %u absorbed %llu",
                  PupStateName(s.state), s.visible ? 1 : 0, s.applies, err, s.sets, s.jumps, s.slot, s.pushes, s.forced, s.game_drove,
                  s.faults, static_cast<unsigned long long>(s.absorbed));
}

}  // namespace st::bpup
