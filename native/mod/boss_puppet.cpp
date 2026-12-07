// Round 35: the puppet Higgs, probe 1, Build 1 (the solo loopback puppet) and phase 2 (the puppet over the link, show only). See
// boss_puppet.hpp and docs/enemy-sync.md section 33.
#include "boss_puppet.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "automation.hpp"
#include "body_table.hpp"
#include "boss_puppet_rules.hpp"
#include "boss_share.hpp"
#include "boss_share_rules.hpp"
#include "boss_rules.hpp"
#include "boss_sync.hpp"
#include "boss_watch.hpp"
#include "bt_tar.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "enemy_census.hpp"
#include "enemy_combat.hpp"
#include "enemy_phit.hpp"
#include "enemy_phit_rules.hpp"
#include "enemy_rules.hpp"
#include "enemy_sync.hpp"
#include "enemy_wire.hpp"
#include "entity_remove_hook.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "notice_rules.hpp"
#include "partner_holo.hpp"
#include "partner_source.hpp"
#include "pose_wire.hpp"
#include "real_body.hpp"
#include "scene_sync.hpp"
#include "seh_guard.hpp"

namespace st::bpuppet {
namespace {

namespace mem = partner::mem;
namespace R = st::bpup;

int g_role = 0;  // st::Role as int (0 none, 1 host, 2 guest, 3 echo, 4 solo)

constexpr std::uintptr_t kEntWorld = 0xC8;  // entity +0xC8: the root, 3 doubles (real_body.cpp kEntWorld) [V]

bool Refuse(char* msg, std::size_t cap, const char* why, int op = 0) {
    Log("[bpup] boss_puppet %d refused: %s", op, why);
    std::snprintf(msg, cap, "%s", why);
    return false;
}

// This world's Higgs: the census' (boss_sync, 1 Hz), else the nearest by the census's own walk (boss sync off here).
bool FindHiggs(std::uint32_t* id, std::uintptr_t* entity, const char** from) {
    if (bosssync::AnyBoss(2, id, entity)) {
        *from = "the boss census";
        return true;
    }
    game::Entity* local = nullptr;
    game::WorldTransform xf{};
    if (!game::TryGetLocalPlayer(&local) || !local || !game::TryGetTransform(local, &xf)) return false;
    const double at[3] = {xf.pos.x, xf.pos.y, xf.pos.z};
    enemy::BossActor b;
    double d = 0;
    if (!enemy::NearestBoss(at, 2, &b, &d) || !b.entity) return false;
    *id = b.actor & 0x1FFFFFu;
    *entity = b.entity;
    *from = "the census walk (boss sync off here)";
    return true;
}

bool ModelProbe(char* msg, std::size_t cap) {
    if (const char* why = R::RoleRefusal(g_role)) return Refuse(msg, cap, why);
    std::uint32_t id = 0;
    std::uintptr_t e = 0;
    const char* from = "";
    if (!FindHiggs(&id, &e, &from)) return Refuse(msg, cap, "no Higgs in this world's census");
    // his model, by real_body's rule (read only)
    realbody::ModelJoints his;
    if (!realbody::ReadModelJoints(e, R::kMaxNames, &his)) {
        char why[160];
        std::snprintf(why, sizeof(why), "actor %05X entity %p: %s", id, reinterpret_cast<void*>(e),
                      his.sm ? "his model has no Skeleton (RTTI)" : "no SkinnedModel at +0xB8 (vtable / back pointer)");
        return Refuse(msg, cap, why);
    }
    // our Sam's, the reference
    realbody::ModelJoints sam;
    game::Entity* local = nullptr;
    const bool sam_read = game::TryGetLocalPlayer(&local) && local && realbody::ReadModelJoints(reinterpret_cast<std::uintptr_t>(local), R::kMaxNames, &sam);
    const bool sam_ok = sam_read && sam.count == static_cast<std::int32_t>(R::kSamJoints) && sam.layout == R::kSamLayout;
    R::JointCompare c;
    if (sam_ok && his.skel == sam.skel) {
        c.compared = static_cast<unsigned>(his.names.size());  // Sam's own Skeleton object: the identity
    } else if (sam_ok) {
        c = R::CompareJoints(his.names, sam.names);
    }
    Log("[bpup] his model: actor %05X entity %p sm %p: %d joints, layout %08X, names %s, order %u (%u differ)", id, reinterpret_cast<void*>(e),
        reinterpret_cast<void*>(his.sm), his.count, his.layout, !sam_ok ? "unknown" : c.differ ? "differ" : "match", c.diff_order, c.differ);
    Log("[bpup]   found by %s; his skeleton %p, Sam's %p (%d joints, layout %08X)%s", from, reinterpret_cast<void*>(his.skel),
        reinterpret_cast<void*>(sam.skel), sam.count, sam.layout, sam_ok && his.skel == sam.skel ? " (the same object)" : "");
    if (c.first_differ >= 0 && static_cast<std::size_t>(c.first_differ) < his.names.size())
        Log("[bpup]   his joint %d '%s' is not on Sam's skeleton (the first of %u)", c.first_differ, his.names[static_cast<std::size_t>(c.first_differ)].c_str(),
            c.differ);
    // the ground under his feet (one static-layer ray, dev::GroundUnder: the probe's only game call; read only)
    double root[3] = {NAN, NAN, NAN};
    char gap[96] = "n/a (his root unreadable)";
    if (mem::Read(e + kEntWorld, root, sizeof(root)) && std::isfinite(root[0]) && std::isfinite(root[1]) && std::isfinite(root[2])) {
        double hz = NAN;
        const int hits = dev::GroundUnder(root[0], root[1], root[2] + R::kGroundUpM, root[2] - R::kGroundDownM, &hz);
        R::GroundGapText(hits, root[2], hz, R::kGroundDownM, gap, sizeof(gap));
    }
    Log("[bpup] ground under him: %s", gap);
    const char* bad = R::ModelRefusal(his.count, his.layout, sam_ok, c);
    if (bad) {
        Log("[bpup] model check refused: %s", bad);
        std::snprintf(msg, cap, "Higgs %05X: %d joints, layout %08X: refused (%s)", id, his.count, his.layout, bad);
        return false;
    }
    Log("[bpup] model check: fit for the puppet (77 joints, BE39C83F, names match, order 0: body 12's pose maps by index)");
    std::snprintf(msg, cap, "Higgs %05X: %d joints, layout %08X, names match, order 0; ground %s", id, his.count, his.layout, gap);
    return true;
}

// ================================================================ Build 1: the solo loopback puppet
namespace S = st::bshare;

constexpr std::uintptr_t kEntModel = 0xB8;  // entity +0xB8: its SkinnedModel (real_body.cpp kEntModel) [V]
constexpr std::uintptr_t kSmEntity = 0x48;  // SkinnedModel +0x48: its entity (real_body.cpp kSmEntity) [V]
constexpr std::uint32_t kSpawnTag = 0x50555050u;  // 'PUPP' (logged only)

bool g_tools = false;  // hidden runs or dev_tools
bool g_life_show = false;  // boss_puppet_life_line: the life line on the banner (default off: logs only)
bool g_off = false;    // a fault in a puppet path: no puppet call any more this session
bool g_holo_off = false;  // a holo::Disable seen: no spawn any more this session
// Review fix (c-lifetime 1): true while a puppet tick or op runs (a fault that reaches the mod's EmergencyStop with this set
// faulted inside a puppet path: forgotten; else the puppet is torn down by AfterStop on the game thread)
bool g_in_call = false;
bool g_after_teardown = false;  // EmergencyStop left the puppet for AfterStop
// Review fix (M1): the local area, game::ReadArea's last valid read (kept while an area change runs). esync::AreaNow() is only
// updated by enemy sync's section tick, which does not run in a solo game with enemy_sync off.
std::uint16_t g_area_pup = 0xFFFF;

// the puppet's feed: the SBS1 frames (the loopback's in this build), his place track and his newest poses
struct Feed {
    bool have = false;
    std::uint32_t actor_id = 0;
    erules::SenderClock clock;
    erules::Track track;
    R::JumpGuard jump;
    S::Sbs last;  // the newest frame's fields (pose nullptr)
    double last_rx = -1;
    wire::JointFrame pose[R::kPoseRing];  // oldest first (review fix M2: four, so the render time is always bracketed)
    double pose_t[R::kPoseRing] = {};
    unsigned npose = 0;
    double pose_rx = -1;  // when the newest pose came (our clock; review fix M3: a stale pose hides the puppet)
    std::uint32_t frames = 0, poses = 0;
    void Reset() noexcept {
        have = false, actor_id = 0, clock.Reset(), track.Reset(), jump.Reset(), last = S::Sbs{}, last_rx = -1, npose = 0, pose_rx = -1, frames = 0,
        poses = 0;
    }
} g_f;

// the puppet itself
struct Puppet {
    R::PupState st = R::PupState::idle;
    holo::Spawn spawn{};
    double begin_ms = 0;
    std::uint16_t area = 0xFFFF;
    std::uintptr_t e = 0, e_vt = 0, sm = 0, sm_vt = 0;
    int slot = -1;
    double next_slot_ms = 0;
    bool visible = false, pushed = false, placed = false, watching = false;
    double last_game_ms = 0;
    double set_pos[3] = {};
    bool have_set = false;
    const char* hide_logged = nullptr;
    double hide_log_ms = -1e18;
} g_p;

// Review fix (c-lifetime 5 / L5): a live puppet forgotten at an unload or area change, kept here (its watch kept too): once the
// stop kind is none again, Sam up, in the same area and every alive check still holding (the world did not take it), it is
// hidden and torn down; else dropped (gone with its world). A new spawn waits until it is resolved.
struct Orphan {
    bool on = false;
    holo::Spawn spawn{};
    std::uintptr_t e = 0, e_vt = 0, sm = 0, sm_vt = 0;
    std::uint16_t area = 0xFFFF;
    bool watching = false;
} g_orphan;

struct Counters {
    std::uint32_t applies = 0, sets = 0, pushes = 0, forced = 0, game_drove = 0, faults = 0;
    double err_sum = 0;
    std::uint32_t err_n = 0;
    std::uint64_t absorbed = 0;
    double lag_sum = 0;  // review fix (L7), the loopback only: the set place against his live place moved the offset, while shown
    std::uint32_t lag_n = 0;
} g_c;

R::HoldTimer g_gate;
R::SpawnCap g_cap;
const char* g_wait_logged = nullptr;
double g_sam_asleep_since = -1;
double g_now = 0;

// the loopback source (boss_puppet 1 <dx>): this game's own Higgs encoded as the host's sender would, moved dx sideways
struct Loop {
    bool on = false;
    double dx = 0;
    bossshare::LoopFeed f;
    double next_ms = 0, next_borrow_ms = 0, next_find_ms = 0;
    bool lost_logged = false;
    std::uint32_t built = 0, failed = 0;
} g_l;

// Phase 2: the link (the guest, boss_puppet_classes=higgs). The view's puppet mode, its host id, the guest's show capability (BST1
// byte 18), the life line.
std::uint32_t g_classes = 0;  // boss_puppet_classes (higgs only)
struct Link {
    bool puppet = false;           // bosssync's higgs view is Mode::puppet now
    bool same_area = false;        // ... and her area is the host's (the view's)
    std::uint32_t peer_id = 0;     // the host's Higgs (21 bits)
    double last_puppet_ms = -1e18;
    R::ShowCap show;
    std::uint8_t mask = 0;         // BST1 byte 18 (ShowMask)
    R::LifeLine life;
    st::notice::rules::HealthSteps steps;  // round 40: the info log's 75 / 50 / 25 % and defeated (boss_puppet_life_line=1)
    std::uint32_t fed = 0, filtered = 0, lines = 0;
    char life_text[160] = {};      // the newest life line (LifeText: the section banner shows it in a boss battle)
    bool fight = false;            // round 47 (M13 G109): the host's fistfight (bpup::FightOn, or boss_puppet 5's stand-in)
} g_k;
constexpr std::uint8_t kHiggsBit = 1u << 2;  // boss::Bit(boss::Class::higgs)
bool LinkRole() { return g_role == 2 && g_classes != 0; }

// Phase 3: her hits on the puppet (the guest, boss_puppet_hits=1). ephit's detours test her queries while armed; the tick drains.
struct Hits {
    bool key = false;              // bpup::HitsKeyRefusal passed at Install (the detours' own state: ephit::PuppetHooksIn)
    bool armed = false;
    const char* why = "not armed yet";  // the last disarm reason
    phrules::PhitDedupe dd_hit, dd_miss;
    R::HitMarker marker;
    std::uint32_t drained = 0, dropped = 0, hits = 0, sent = 0, unsent = 0, misses = 0, repeats = 0, stale = 0, landed = 0, refused = 0;
    std::uint32_t arm_lines = 0, hit_lines = 0, miss_lines = 0;
    int test_left = 0, test_n = 0;  // boss_puppet 2
    std::uint16_t test_attack = 0;
    double test_next = 0;
} g_hk;
// Round 47 (M13 G109): the story fight. His phase as read (no phase hides the puppet), the fistfight pair, the tar mirror (bt_tar's
// boss source: bt::tar::BossTar) and boss_puppet 5's test override (hidden runs only: what the puppet reads as his phase / fight).
struct Story {
    bool tar_key = false;           // boss_puppet_tar
    float tar_m = R::kTarRadiusDefM;  // boss_puppet_tar_m
    bool fight_hits = false;        // boss_puppet_fight_hits
    R::PhaseTrack phase;
    bool tar_up = false, tar_refused_logged = false;
    const char* tar_why = "not started";
    double tar_next = 0;
    std::uint32_t tar_ons = 0, fight_ons = 0;
    R::TestOverride ov;
} g_st;
std::uint8_t PhaseNow() { return g_st.ov.phase >= 0 ? static_cast<std::uint8_t>(g_st.ov.phase) : g_f.last.phase; }

// The link still feeds the puppet: puppet mode now, or within kModeGoneMs of it (one late BST1 does not remove it).
bool LinkFeedOn(double now) { return LinkRole() && now - g_k.last_puppet_ms < R::kModeGoneMs; }
bool CensusHasHiggs() { return bosssync::AnyBoss(2, nullptr, nullptr); }
bool HeldBehindHost() { return scene::GetView().hold; }

const char* AliveWhyOf(const holo::Spawn& sp, std::uintptr_t e, std::uintptr_t e_vt, std::uintptr_t sm, std::uintptr_t sm_vt, bool watching) {
    if (!e) return "no entity";
    R::AliveFacts a;
    a.removed = watching && rmhook::Removed(rmhook::kWatchPuppet, e);
    a.spawn_alive = holo::SpawnAlive(sp);
    a.e_vt = mem::Q(e) == e_vt && e_vt != 0;
    a.e_model = mem::Q(e + kEntModel) == sm && sm != 0;
    a.sm_vt = mem::Q(sm) == sm_vt && sm_vt != 0;
    a.sm_back = mem::Q(sm + kSmEntity) == e;
    return R::AliveWhy(a);
}
const char* PuppetAliveWhy() { return AliveWhyOf(g_p.spawn, g_p.e, g_p.e_vt, g_p.sm, g_p.sm_vt, g_p.watching); }

void ResetPuppet() {
    g_p = Puppet{};
    g_gate.Reset();
}

// The slot off then free; the destroy guard no longer watches it.
void ReleaseSlot() {
    if (g_p.slot >= 0) esync::ReturnPuppetSlot(g_p.slot);
    g_p.slot = -1;
}
void ReleaseSlotAndWatch() {
    ReleaseSlot();
    if (g_p.watching) rmhook::Watch(rmhook::kWatchPuppet, 0);
    g_p.watching = false;
}

// Review fix (L1): the entity is gone or being removed by the game: no call on it. With no unload, area change or cutscene
// running, the spawner reference is released (holo::SpawnTeardown with the entity cleared: RemoveSteps "entity already gone",
// as real_body's partner body does); else it is left to the world that is going.
void DropEntity(char* step, std::size_t cap) {
    if (g_p.spawn.sp && esync::BossStopKind() == 0) {
        g_p.spawn.e = nullptr;
        holo::SpawnTeardown(g_p.spawn, "entity gone", step, cap);
        if (!holo::Available()) g_holo_off = true;
    } else {
        std::snprintf(step, cap, "%s", g_p.spawn.sp ? "spawner reference left to the world" : "no spawner");
        g_p.spawn = holo::Spawn{};
    }
}

void LoopStop() {
    if (g_l.f.slot >= 0) esync::ReturnBossSlot(g_l.f.slot);
    g_l.f.slot = -1;
    g_l.on = false;
}

// Round 47 F0 (review lesson 11): the tar mirror's CLEAR when this module stops feeding it while it is up (TarTick no longer runs
// once g_off is set): bt_tar takes a partner's HUNT again at once (its own expiry would end it 3 s later otherwise). Game thread;
// bt_tar's BossTar is its own state only (no game call).
void TarDrop(const char* why) {
    if (!g_st.tar_up) return;
    const double c[3] = {g_f.last.pos[0], g_f.last.pos[1], g_f.last.pos[2]};
    const bool ok = bt::tar::BossTar(false, c, g_st.tar_m, g_now);
    g_st.tar_up = false;
    g_st.tar_why = why;
    Log("[bpup] tar mirror off (#%u): %s%s", g_st.tar_ons, why, ok ? "" : " (bt_tar did not take the CLEAR: its view ends by itself in 3 s)");
}

// Section 8: any fault in a puppet path stops every puppet call for the session; the entity is left as it is (leaked: no
// removal on an entity a faulted call may have left locked).
void Off(const char* why) {
    ++g_c.faults;
    TarDrop("the puppet is off");
    ReleaseSlotAndWatch();
    LoopStop();
    if (g_orphan.on) {  // no call on it either: left to the world
        if (g_orphan.watching) rmhook::Watch(rmhook::kWatchPuppet, 0);
        g_orphan = Orphan{};
    }
    const void* e = reinterpret_cast<void*>(g_p.e);
    g_p.spawn = holo::Spawn{};
    g_p.st = R::PupState::off;
    g_off = true;
    Log("[bpup] puppet off: %s (no puppet call any more this session; entity %p left as it is)", why, e);
}

// Area change / unload: forget without game calls (the slot off, the spawner reference leaked: the world it belonged to is going).
// A live puppet is kept as the orphan (its watch kept) for OrphanTick, in case the world did not take it.
void Forget(const char* why) {
    const void* e = reinterpret_cast<void*>(g_p.e);
    const bool keep = g_p.st == R::PupState::live && g_p.e && !g_orphan.on;
    ReleaseSlot();
    if (keep) {
        g_orphan.on = true, g_orphan.spawn = g_p.spawn, g_orphan.e = g_p.e, g_orphan.e_vt = g_p.e_vt, g_orphan.sm = g_p.sm, g_orphan.sm_vt = g_p.sm_vt;
        g_orphan.area = g_p.area, g_orphan.watching = g_p.watching;
        g_p.watching = false;  // the orphan's now
    } else {
        if (g_p.watching) rmhook::Watch(rmhook::kWatchPuppet, 0);
        g_p.watching = false;
    }
    g_p.spawn = holo::Spawn{};
    Log("[bpup] puppet removed: %s (forgotten without game calls; entity %p%s)", why, e,
        keep ? "; kept as an orphan: hidden and torn down if it is still there once the load is over" : "");
    ResetPuppet();
}

// The orphan (see Orphan): resolved on the first tick with no unload, area change or cutscene and Sam up.
void OrphanTick(bool local_active) {
    if (!g_orphan.on || esync::BossStopKind() != 0 || !local_active) return;
    const void* e = reinterpret_cast<void*>(g_orphan.e);
    const char* bad = g_area_pup == 0xFFFF || g_area_pup != g_orphan.area
                          ? "the area changed"
                          : AliveWhyOf(g_orphan.spawn, g_orphan.e, g_orphan.e_vt, g_orphan.sm, g_orphan.sm_vt, g_orphan.watching);
    if (bad) {
        if (g_orphan.watching) rmhook::Watch(rmhook::kWatchPuppet, 0);
        g_orphan = Orphan{};
        Log("[bpup] orphan %p dropped: %s (gone with its world; nothing called)", e, bad);
        return;
    }
    partner::SetVisible(reinterpret_cast<game::Entity*>(g_orphan.e), false);
    char step[160] = {};
    holo::SpawnTeardown(g_orphan.spawn, "an orphan after a load", step, sizeof(step));
    if (!holo::Available()) g_holo_off = true;
    if (g_orphan.watching) rmhook::Watch(rmhook::kWatchPuppet, 0);
    g_orphan = Orphan{};
    Log("[bpup] orphan %p still there after the load: hidden and torn down (%s)", e, step[0] ? step : "nothing to tear down");
}

// Slot off then free, the alive checks, then SpawnTeardown (a load in flight: cancelled).
void Remove(const char* why) {
    const bool was_live = g_p.st == R::PupState::live;
    const char* dead = was_live ? PuppetAliveWhy() : nullptr;
    ReleaseSlotAndWatch();
    if (dead) {
        char step[160] = {};
        const void* e = reinterpret_cast<void*>(g_p.e);
        DropEntity(step, sizeof(step));
        Log("[bpup] puppet removed: %s (entity %p not removed: %s; %s)", why, e, dead, step);
        ResetPuppet();
        return;
    }
    char step[160] = {};
    holo::SpawnTeardown(g_p.spawn, why, step, sizeof(step));
    if (!holo::Available()) g_holo_off = true;
    Log("[bpup] puppet removed: %s (%s)", why, step[0] ? step : "nothing to tear down");
    ResetPuppet();
}

// ---------------------------------------------------------------- the feed (the puppet's one input path)
void FeedSbs(const S::Sbs& s, const wire::JointFrame* pose, double now) {
    if (g_f.have && s.actor_id != g_f.actor_id) g_f.Reset();
    const double t = g_f.clock.Unwrap(s.sender_ms);
    erules::Sample x;
    x.t = t;
    for (int k = 0; k < 3; ++k) x.pos[k] = s.pos[k], x.vel[k] = s.vel[k];
    x.yaw = s.yaw, x.state = s.state, x.phase = s.phase, x.flags = s.flags;
    if (!g_f.track.Push(x, now)) return;  // older or equal: dropped
    g_f.clock.Note(t, now);
    g_f.jump.Note(s.pos);
    g_f.have = true, g_f.actor_id = s.actor_id;
    g_f.last = s, g_f.last.pose = nullptr;
    g_f.last_rx = now;
    ++g_f.frames;
    if (pose) {
        if (g_f.npose == R::kPoseRing) {
            for (unsigned i = 1; i < R::kPoseRing; ++i) g_f.pose[i - 1] = g_f.pose[i], g_f.pose_t[i - 1] = g_f.pose_t[i];
            --g_f.npose;
        }
        g_f.pose[g_f.npose] = *pose, g_f.pose_t[g_f.npose] = t;
        ++g_f.npose;
        g_f.pose_rx = now;
        ++g_f.poses;
    }
}

// ---------------------------------------------------------------- the loopback source
bool FindHiggsActor(bossshare::LoopFeed* f) {
    game::Entity* local = nullptr;
    game::WorldTransform xf{};
    if (!game::TryGetLocalPlayer(&local) || !local || !game::TryGetTransform(local, &xf)) return false;
    const double at[3] = {xf.pos.x, xf.pos.y, xf.pos.z};
    enemy::BossActor b;
    double d = 0;
    if (!enemy::NearestBoss(at, 2, &b, &d) || !b.entity || !b.obj) return false;
    f->cls = 2;
    f->id = b.actor & 0x1FFFFFu;
    f->actor = b.obj;
    f->entity = b.entity;
    return true;
}

void LoopTick(double now) {
    if (!g_l.on || now < g_l.next_ms) return;
    g_l.next_ms = now + R::kLoopPeriodMs;
    bossshare::LoopFeed& f = g_l.f;
    if (!esync::BossIsRealized(f.actor, f.id, f.entity, 2)) {
        if (!g_l.lost_logged) Log("[bpup] loopback: Higgs %05X is not realized now (no frames; looking for him every 5 s)", f.id);
        g_l.lost_logged = true;
        if (f.slot >= 0) esync::ReturnBossSlot(f.slot), f.slot = -1;
        if (now >= g_l.next_find_ms) {
            g_l.next_find_ms = now + 5000;
            bossshare::LoopFeed n;
            if (FindHiggsActor(&n) && esync::BossIsRealized(n.actor, n.id, n.entity, 2)) {
                Log("[bpup] loopback: Higgs %05X found again (entity %p)", n.id, reinterpret_cast<void*>(n.entity));
                f = n;
                g_l.lost_logged = false;
            }
        }
        return;
    }
    // his pose: one capture slot on his model (kBoss: a free one only, it yields to a MULE; borrowed again at most 1 Hz)
    const std::uintptr_t sm = mem::Q(f.entity + kEntModel);
    if (f.slot >= 0 && !esync::BossSlotHeld(f.slot, sm)) esync::ReturnBossSlot(f.slot), f.slot = -1;  // a no-op when a MULE took it
    if (f.slot < 0 && sm && now >= g_l.next_borrow_ms) {
        g_l.next_borrow_ms = now + 1000;
        f.slot = esync::BorrowBossSlot(sm, true);
        if (f.slot >= 0) Log("[bpup] loopback: his pose captured in enemy pose slot %d", f.slot);
    }
    std::uint8_t buf[S::kSbsMaxSize];
    const std::size_t n = bossshare::EncodeLoopback(f, now, buf, sizeof(buf));
    S::Sbs s;
    if (!n || !R::OffsetSbsSideways(buf, n, g_l.dx) || !S::DecodeSbs(buf, n, s)) {
        if (g_l.failed++ == 0) Log("[bpup] loopback: an SBS1 of Higgs %05X did not build (%s)", f.id, n ? "the offset or the decode" : "his reads");
        return;
    }
    ++g_l.built;
    static wire::JointFrame jf;
    const bool pose = s.pose_len && wire::DecodeJoints(s.pose, s.pose_len, jf);
    FeedSbs(s, pose ? &jf : nullptr, now);
}

// ---------------------------------------------------------------- the puppet's tick
void BeginSpawn(double now, game::Entity* local) {
    const bodies::Body* b = bodies::FindById(R::kPuppetBody);
    std::uint8_t guid[16] = {};
    if (!b || !b->path || !bodies::ParseGuid(b->guid, guid)) {
        Off("body 12 is not in the body table");
        return;
    }
    game::WorldTransform at{};
    if (!local || !game::TryGetTransform(local, &at)) return;
    const erules::Sample* z = g_f.track.Newest();
    if (!z) return;
    at.pos.x = z->pos[0], at.pos.y = z->pos[1], at.pos.z = z->pos[2] - R::kSpawnBelowM;
    const std::uint16_t area = g_area_pup;
    g_cap.Note(area, now);
    char why[200] = {};
    if (!realbody::BeginByPathGuid(b->path, guid, at, kSpawnTag, &g_p.spawn, why, sizeof(why))) {
        if (!holo::Available()) g_holo_off = true;
        Log("[bpup] spawn refused: %s (spawn %u of %u in area %u)", why, g_cap.spawns, R::kSpawnsPerArea, area);
        g_p.spawn = holo::Spawn{};
        g_gate.Reset();
        return;
    }
    g_p.st = R::PupState::loading;
    g_wait_logged = nullptr;
    g_p.begin_ms = now;
    g_p.area = area;
    Log("[bpup] spawning body 12 '%s' %.0f m below his place (%.1f, %.1f, %.1f), hidden (spawn %u of %u in area %u)", b->key, R::kSpawnBelowM,
        z->pos[0], z->pos[1], z->pos[2], g_cap.spawns, R::kSpawnsPerArea, area);
}

// The realized body: CheckBody's facts (reads only), then the pure rule.
const char* CheckRealized(game::Entity* ent, std::uintptr_t* sm_out) {
    const auto e = reinterpret_cast<std::uintptr_t>(ent);
    R::BodyFacts f;
    const std::uintptr_t rtti = mem::RttiOf(e);
    f.rtti_known = rtti != 0;
    f.humanoid = rtti && (mem::DerivesFrom(rtti, "Humanoid") || mem::DerivesFrom(rtti, "DSPlayerEntity"));
    std::uint8_t want[16] = {}, got[16] = {};
    const bodies::Body* b = bodies::FindById(R::kPuppetBody);
    char path[160] = {};
    const char* type = nullptr;
    f.guid_equal = b && bodies::ParseGuid(b->guid, want) && realbody::ResourceIdentity(ent, path, sizeof(path), got, &type) && std::memcmp(want, got, 16) == 0;
    for (const char* bad : {"AIIndividualComponent", "AIBodyComponent", "DSPlayerControllerComponent", "HumanoidController"})
        if (partner::FindComponentByName(ent, bad)) f.ai_components = true;
    realbody::ModelJoints m;
    f.model_ok = realbody::ReadModelJoints(e, R::kMaxNames, &m) && m.sm;
    f.joints = m.count, f.layout = m.layout;
    realbody::ModelJoints sam;
    game::Entity* local = nullptr;
    f.sam_ok = game::TryGetLocalPlayer(&local) && local && realbody::ReadModelJoints(reinterpret_cast<std::uintptr_t>(local), R::kMaxNames, &sam) &&
               sam.count == static_cast<std::int32_t>(R::kSamJoints) && sam.layout == R::kSamLayout;
    if (f.sam_ok && m.skel && m.skel == sam.skel) f.cmp.compared = static_cast<unsigned>(m.names.size());  // Sam's own Skeleton object
    else if (f.sam_ok) f.cmp = R::CompareJoints(m.names, sam.names);
    Log("[bpup]   body 12 entity %p: path '%s', model %p, %d joints, layout %08X, names %s, order %u (%u differ)", ent, path, reinterpret_cast<void*>(m.sm),
        m.count, m.layout, !f.sam_ok ? "unknown" : f.cmp.differ ? "differ" : "match", f.cmp.diff_order, f.cmp.differ);
    *sm_out = m.sm;
    return R::CheckBody(f);
}

void PollSpawn(double now) {
    char w[200] = {};
    switch (holo::SpawnPoll(g_p.spawn, w, sizeof(w))) {
        case holo::SpawnState::loading:
            if (now - g_p.begin_ms > R::kSpawnTimeoutMs) Remove("the load took over 20 s");
            return;
        case holo::SpawnState::cancelled:
            Remove("the game cancelled the load");
            return;
        case holo::SpawnState::failed:
            g_p.spawn = holo::Spawn{};
            if (!holo::Available()) {
                g_holo_off = true;
                Off("the spawner faulted (holo disabled)");
                return;
            }
            Log("[bpup] spawn failed: %s", w);
            ResetPuppet();
            return;
        case holo::SpawnState::realized:
            break;
    }
    game::Entity* ent = g_p.spawn.e;
    if (!ent) {
        Remove("loaded but no entity");
        return;
    }
    std::uintptr_t sm = 0;
    if (const char* bad = CheckRealized(ent, &sm)) {
        Log("[bpup] body 12 refused: %s (held off for this area)", bad);
        g_cap.HoldOff(g_p.area);
        Remove("refused");
        return;
    }
    const auto e = reinterpret_cast<std::uintptr_t>(ent);
    std::uint64_t fl = 0;
    partner::ReadFlags(ent, &fl);
    if (fl & 0x2) partner::SetVisible(ent, false);
    partner::WakeIfAsleep(ent);
    g_p.e = e, g_p.e_vt = mem::Q(e), g_p.sm = sm, g_p.sm_vt = mem::Q(sm);
    rmhook::Install();
    if (rmhook::Ready()) rmhook::Watch(rmhook::kWatchPuppet, e), g_p.watching = true;
    g_p.slot = esync::BorrowPuppetSlot(sm);
    if (g_p.slot >= 0) realbody::TakeEnemySlotGameUpdates(static_cast<unsigned>(g_p.slot)), realbody::GetEnemySlotStats(static_cast<unsigned>(g_p.slot), true);
    g_p.next_slot_ms = now + 1000;
    g_p.last_game_ms = now;
    g_p.st = R::PupState::live;
    g_p.visible = false;
    Log("[bpup] puppet live: body 12 entity %p (spawn %.1f s)", ent, (now - g_p.begin_ms) / 1000.0);
    Log("[bpup]   model %p, pose slot %d, destroy guard %s, hidden until placed and posed", reinterpret_cast<void*>(sm), g_p.slot, rmhook::State());
}

void LogHidden(const char* why, double now, bool force) {
    if (!force && (why == g_p.hide_logged || now - g_p.hide_log_ms < 1000)) return;
    g_p.hide_logged = why, g_p.hide_log_ms = now;
    Log("[bpup] puppet hidden: %s", why);
}

void LiveTick(double now, game::Entity* local, bool local_active, const double (&sam)[3], bool sam_ok) {
    if (realbody::EnemyPoseFaulted()) {
        Off("the enemy pose functions faulted (EnemyPoseFaulted)");
        return;
    }
    // the pose slot (lost to a reset: borrowed again at most 1 Hz)
    if (g_p.slot >= 0 && !esync::PuppetSlotHeld(g_p.slot, g_p.sm)) esync::ReturnPuppetSlot(g_p.slot), g_p.slot = -1;  // no-op when not ours
    if (g_p.slot < 0 && now >= g_p.next_slot_ms) {
        g_p.next_slot_ms = now + 1000;
        g_p.slot = esync::BorrowPuppetSlot(g_p.sm);
        if (g_p.slot >= 0) realbody::TakeEnemySlotGameUpdates(static_cast<unsigned>(g_p.slot)), realbody::GetEnemySlotStats(static_cast<unsigned>(g_p.slot), true);
    }
    if (g_p.slot >= 0) {
        const auto k = static_cast<unsigned>(g_p.slot);
        g_c.applies += realbody::GetEnemySlotStats(k, true).applies;
        if (const std::uint32_t u = realbody::TakeEnemySlotGameUpdates(k)) g_c.game_drove += u, g_p.last_game_ms = now;
    }
    // where it is now (the step since our last set: the place error), its rotation kept
    game::WorldTransform cur{};
    auto* ent = reinterpret_cast<game::Entity*>(g_p.e);
    if (!game::TryGetTransform(ent, &cur)) {
        Off("its transform is unreadable on a live puppet");
        return;
    }
    if (g_p.have_set) {
        const double dx = cur.pos.x - g_p.set_pos[0], dy = cur.pos.y - g_p.set_pos[1], dz = cur.pos.z - g_p.set_pos[2];
        g_c.err_sum += std::sqrt(dx * dx + dy * dy + dz * dz), ++g_c.err_n;
    }
    // his place at the render time, guarded
    const double r = g_f.clock.Render(now, R::kRenderDelayMs);
    double pos[3] = {NAN, NAN, NAN};
    float yaw = 0;
    const erules::Sample* z = g_f.track.Newest();
    const bool have_place = g_f.track.At(r, pos, &yaw);
    const double extrap = z && r > z->t ? r - z->t : 0.0;
    const char* place_why = have_place ? R::PlaceWhy(pos, extrap, sam, sam_ok) : "no place yet";
    R::HideIn h;
    h.sbs_age_ms = g_f.last_rx >= 0 ? now - g_f.last_rx : 1e18;
    h.flags = g_f.last.flags, h.phase = PhaseNow(), h.state = g_f.last.state;
    h.cutscene = esync::CutsceneNow();
    h.local_active = local_active;
    h.jump_held = g_f.jump.held;
    h.place_why = place_why;
    R::GateIn g;
    g.area_unchanged = g_p.area == 0xFFFF || g_area_pup == g_p.area;
    g.stop_none = esync::BossStopKind() == 0;
    g.local_active = local_active;
    if (LinkRole() && !g_l.on) {  // phase 2: the link's inputs (the loopback supplies them as clear)
        g.same_area = g_k.same_area;
        g.not_held = !HeldBehindHost();
        g.census_clear = !CensusHasHiggs();
        g.fight = g_k.fight;  // round 47 (G109): the fistfight pair
        h.host_down = esync::PeerDownNow();
    }
    h.gate_why = R::GateWhy(g);
    h.have_pose = R::PoseFresh(g_f.npose, now - g_f.pose_rx);
    h.slot_ok = g_p.slot >= 0;
    const char* hide = R::HideWhy(h);
    // place: only inside the guard and outside a jump
    if (!place_why && !g_f.jump.held) {
        const game::WorldTransform xf = esync::PlaceWithYaw(cur, pos, yaw);
        if (!game::TrySetTransform(ent, xf)) {
            Off("TrySetTransform failed on a live puppet");
            return;
        }
        ++g_c.sets;
        g_p.placed = true, g_p.have_set = true;
        for (int k = 0; k < 3; ++k) g_p.set_pos[k] = pos[k];
        // review fix (L7), the loopback only: how far the set place is from his live place moved the offset (reads only)
        double his[3] = {};
        float hy = 0;
        if (g_l.on && g_p.visible && esync::BossReadPlace(g_l.f.entity, his, &hy)) {
            const double ex = his[0] + g_l.dx * std::sin(static_cast<double>(hy)) - pos[0];
            const double ey = his[1] - g_l.dx * std::cos(static_cast<double>(hy)) - pos[1], ez = his[2] - pos[2];
            const double d = std::sqrt(ex * ex + ey * ey + ez * ez);
            if (std::isfinite(d)) g_c.lag_sum += d, ++g_c.lag_n;
        }
    }
    // pose: the kept frames at the render time (the pair that brackets it, blended)
    if (g_p.slot >= 0 && g_f.npose) {
        const R::PosePick m = R::PickPose(g_f.pose_t, g_f.npose, r);
        static wire::JointFrame out;
        const wire::JointFrame* f = &g_f.pose[m.a >= 0 ? m.a : 0];
        if (m.a >= 0 && m.b >= 0) wire::BlendJoints(g_f.pose[m.a], g_f.pose[m.b], m.t, out), f = &out;
        if (realbody::PushEnemyFrame(static_cast<unsigned>(g_p.slot), *f)) ++g_c.pushes, g_p.pushed = true;
    }
    // show / hide
    if (!g_p.visible && R::ShowOk(g_p.slot >= 0, g_p.pushed, g_p.placed, hide == nullptr)) {
        if (partner::SetVisible(ent, true)) {
            g_p.visible = true, g_p.hide_logged = nullptr;
            Log("[bpup] puppet shown");
        }
    } else if (g_p.visible && hide) {
        partner::SetVisible(ent, false);
        g_p.visible = false;
        LogHidden(hide, now, true);
    } else if (!g_p.visible && hide) {
        LogHidden(hide, now, false);
    }
    // round 47 (M13 G109): his phase as read, logged at each change with what the puppet does (no phase hides it any more)
    {
        const std::uint8_t prev = g_st.phase.last, ph = PhaseNow();
        if (const int pn = g_st.phase.Note(ph)) {
            char was[16] = "";
            if (pn == 2) std::snprintf(was, sizeof(was), "%u -> ", static_cast<unsigned>(prev));
            Log("[bpup] his phase %s%s (%s #%u%s): the puppet %s%s", was, R::PhaseName(ph), pn == 2 ? "change" : "first frame, change", g_st.phase.changes,
                g_st.ov.phase >= 0 ? ", boss_puppet 5" : "", g_p.visible ? "stays shown" : "hidden: ", g_p.visible ? "" : hide ? hide : "not shown yet");
        }
    }
    // drive: the forced model update only when the game stalled 100 ms, shown, Sam up
    if (g_p.slot >= 0 && R::ForceDue(g_p.visible, local_active, now - g_p.last_game_ms)) {
        const int fr = realbody::ForceEnemySlotUpdate(static_cast<unsigned>(g_p.slot), g_p.e);
        if (fr < 0) {
            Off("the forced model update faulted");
            return;
        }
        if (fr > 0) ++g_c.forced;
    }
    (void)local;
}

void PuppetTick(double now, game::Entity* local, bool local_active) {
    const bool link_on = !g_l.on && LinkFeedOn(now);
    if (g_off || (!g_l.on && !link_on && g_p.st == R::PupState::idle && !g_orphan.on)) return;
    std::uint16_t a = 0;
    if (game::ReadArea(&a)) g_area_pup = a;  // false while an area change runs: the last one kept
    OrphanTick(local_active);
    if (!g_l.on && !link_on && g_p.st == R::PupState::idle) return;
    game::WorldTransform sx{};
    const bool sam_ok = local && game::TryGetTransform(local, &sx);
    const double sam[3] = {sx.pos.x, sx.pos.y, sx.pos.z};
    if (local_active) g_sam_asleep_since = -1;
    else if (g_sam_asleep_since < 0) g_sam_asleep_since = now;
    const double asleep_ms = g_sam_asleep_since < 0 ? 0 : now - g_sam_asleep_since;
    // unload / area change: forget, no game calls
    if (g_p.st == R::PupState::loading || g_p.st == R::PupState::live) {
        if (const char* why = R::ForgetWhy(esync::BossStopKind(), g_area_pup, g_p.area)) {
            Forget(why);
            return;
        }
    }
    // the alive checks, before any call
    if (g_p.st == R::PupState::live) {
        if (const char* dead = PuppetAliveWhy()) {
            ReleaseSlotAndWatch();
            char step[160] = {};
            DropEntity(step, sizeof(step));
            Log("[bpup] puppet removed: the entity is gone (%s; no call on it; %s)", dead, step);
            ResetPuppet();
            return;
        }
    }
    if (g_p.st == R::PupState::loading || g_p.st == R::PupState::live) {
        // phase 2: her census gaining a Higgs removes it at once (never two of him); the mode gone for 2 s too
        if (const char* why = R::LinkRemoveWhy(LinkRole() && !g_l.on, CensusHasHiggs(), now - g_k.last_puppet_ms)) {
            Remove(why);
            return;
        }
        const double age = g_f.last_rx >= 0 ? now - g_f.last_rx : now - g_p.begin_ms;
        if (const char* why = R::RemoveWhy(g_l.on || link_on, age, asleep_ms)) {
            Remove(why);
            return;
        }
    }
    if (g_p.st == R::PupState::idle) {
        if (!g_f.have || g_holo_off) return;
        const erules::Sample* z = g_f.track.Newest();
        R::GateIn g;
        g.stop_none = esync::BossStopKind() == 0;
        g.local_active = local_active;
        if (z && sam_ok) {
            const double dx = z->pos[0] - sam[0], dy = z->pos[1] - sam[1], dz = z->pos[2] - sam[2];
            g.in_reach = dx * dx + dy * dy + dz * dz <= R::kNearM * R::kNearM;
        } else {
            g.in_reach = false;
        }
        if (link_on) {  // phase 2: the link's inputs
            g.same_area = g_k.same_area;
            g.not_held = !HeldBehindHost();
            g.census_clear = !CensusHasHiggs();
            g.fight = g_k.fight;  // round 47 (G109): the fistfight pair
        }
        const char* why = R::GateWhy(g);
        if (!why && link_on && !g_k.puppet) why = "the mode is not puppet";
        if (!why && now - g_f.last_rx >= R::kNoSbsHideMs) why = "no SBS1 for 1 s";
        if (!why && g_orphan.on) why = "the last puppet's orphan is not resolved yet";
        if (!why) why = g_cap.Refusal(g_area_pup, now, holo::Available(), g_holo_off);
        if (why != g_wait_logged && why) Log("[bpup] spawn waits: %s", why);
        g_wait_logged = why;
        if (!g_gate.Update(why == nullptr, now)) return;
        BeginSpawn(now, local);
        return;
    }
    if (g_p.st == R::PupState::loading) {
        PollSpawn(now);
        return;
    }
    if (g_p.st == R::PupState::live) LiveTick(now, local, local_active, sam, sam_ok);
}

// Every puppet tick and op is checked for an absorbed fault (seh_guard's count of THIS thread's absorbed faults moved during it;
// review fix: a fault absorbed on a job or worker thread meanwhile is not the puppet's): the puppet goes off.
template <class F>
void Guarded(F&& f) {
    const std::uint64_t a0 = sehguard::ThreadAbsorbed();
    f();
    const std::uint64_t a1 = sehguard::ThreadAbsorbed();
    if (a1 != a0) {
        g_c.absorbed += a1 - a0;
        if (!g_off) Off("a fault was absorbed in a puppet call");
    }
}

R::PupStatus StatusNow() {
    R::PupStatus s;
    s.state = g_p.st;
    s.visible = g_p.visible;
    s.applies = g_c.applies, s.sets = g_c.sets, s.jumps = g_f.jump.jumps, s.pushes = g_c.pushes, s.forced = g_c.forced;
    s.game_drove = g_c.game_drove, s.faults = g_c.faults, s.absorbed = g_c.absorbed;
    s.place_err_m = g_c.err_n ? g_c.err_sum / g_c.err_n : -1;
    s.slot = g_p.slot;
    return s;
}

bool LoopOn(double dx, char* msg, std::size_t cap) {
    if (g_off) return Refuse(msg, cap, "the puppet is off for this session (a fault; see '[bpup] puppet off')", 1);
    if (const char* why = R::LoopRefusal(g_role, g_tools)) return Refuse(msg, cap, why, 1);
    if (!std::isfinite(dx) || std::fabs(dx) > 50.0) return Refuse(msg, cap, "dx must be within 50 m", 1);
    if (g_l.on) {
        g_l.dx = dx;
        Log("[bpup] loopback: offset now %.1f m sideways", dx);
        std::snprintf(msg, cap, "loopback on, offset %.1f m", dx);
        return true;
    }
    bossshare::LoopFeed f;
    if (!FindHiggsActor(&f) || !esync::BossIsRealized(f.actor, f.id, f.entity, 2)) return Refuse(msg, cap, "no realized Higgs in this world's census", 1);
    g_l = Loop{};
    g_l.f = f;
    g_l.dx = dx;
    g_l.on = true;
    g_l.next_ms = g_now;
    g_f.Reset();
    g_gate.Reset();  // review fix: a hold begun before an idle boss_puppet 3 never carries over
    g_wait_logged = nullptr;
    g_c.lag_sum = 0, g_c.lag_n = 0;
    Log("[bpup] loopback on: Higgs %05X entity %p, his SBS1 encoded and decoded here, %.1f m sideways, at 10 Hz", f.id, reinterpret_cast<void*>(f.entity), dx);
    std::snprintf(msg, cap, "loopback on: Higgs %05X, offset %.1f m", f.id, dx);
    return true;
}

bool LoopOff(char* msg, std::size_t cap) {
    const bool was = g_l.on;
    const bool had = g_p.st == R::PupState::loading || g_p.st == R::PupState::live;
    LoopStop();
    if (g_p.st == R::PupState::loading || g_p.st == R::PupState::live) Remove("boss_puppet 3");
    if (!had) Log("[bpup] puppet removed: boss_puppet 3 (%s)", g_off ? "the puppet is off" : "none was spawned");
    g_f.Reset();
    std::snprintf(msg, cap, "%s%s", was ? "loopback off" : "loopback was off", had ? ", puppet removed" : "");
    return true;
}

bool StatusOp(char* msg, std::size_t cap) {
    char line[320];
    R::StatusText(StatusNow(), line, sizeof(line));
    Log("%s", line);
    if (g_l.on || g_l.built) {
        char lag[32] = "n/a";
        if (g_c.lag_n) std::snprintf(lag, sizeof(lag), "%.2f", g_c.lag_sum / g_c.lag_n);
        Log("[bpup]   loopback %s: %u SBS1 built (%u failed), %u fed (%u with his pose), capture slot %d, offset %.1f m, lag err %s m (%u shown sets: "
            "the set place from his live place moved the offset)",
            g_l.on ? "on" : "off", g_l.built, g_l.failed, g_f.frames, g_f.poses, g_l.f.slot, g_l.dx, lag, g_c.lag_n);
    }
    if (LinkRole())
        Log("[bpup]   link: mode %s (host's Higgs %05X, same area %d), can show %s, %u SBS1 fed, %u filtered, %u life lines", g_k.puppet ? "puppet" : "not puppet",
            g_k.peer_id, g_k.same_area ? 1 : 0, g_k.mask ? "higgs" : "none", g_k.fed, g_k.filtered, g_k.lines);
    if (LinkRole())
        Log("[bpup]   story fight: his phase %s (%u changes), fistfight %s (%u), tar mirror %s (%u on; %s), boss_puppet 5 %s", R::PhaseName(PhaseNow()),
            g_st.phase.changes, g_k.fight ? "on" : "off", g_st.fight_ons, g_st.tar_up ? "UP" : "down", g_st.tar_ons, g_st.tar_up ? "his tar phase" : g_st.tar_why,
            g_st.ov.On() ? "on" : "off");
    if (LinkRole() && g_hk.key) {
        std::uint32_t tested = 0, lost = 0;
        ephit::PuppetCounts(&tested, &lost);
        Log("[bpup]   hits: %s%s%s; %u queries tested (%u lost), %u drained (%u dropped unarmed, %u stale), %u hits (%u sent, %u not), %u misses, "
            "%u repeats; results %u landed, %u refused",
            g_hk.armed ? "armed" : "not armed (", g_hk.armed ? "" : g_hk.why, g_hk.armed ? "" : ")", tested, lost, g_hk.drained, g_hk.dropped, g_hk.stale,
            g_hk.hits, g_hk.sent, g_hk.unsent, g_hk.misses, g_hk.repeats, g_hk.landed, g_hk.refused);
    }
    std::snprintf(msg, cap, "%s", line + 7);
    return true;
}

// ---------------------------------------------------------------- phase 2: the link (the guest)
// Reads only (no game call but the area read): the view's mode, the show capability (BST1 byte 18), the life line.
void LinkTick(double now) {
    bosssync::ShareView v;
    const bool got = bosssync::ClassShare(2, &v, nullptr);
    const bool puppet = got && v.have && v.puppet && v.peer_id != 0;
    if (puppet && !g_k.puppet) {
        // review fix: a new puppet session starts its own feed (no stale track, sender clock or jump guard from an earlier host or
        // link generation; FeedLinkSbs takes frames only in puppet mode, so none is lost)
        if (g_p.st == R::PupState::idle) g_f.Reset();
        g_st.phase.Reset();  // round 47 (G109): his phases counted per puppet session
        Log("[bpup] link: puppet mode on for the host's Higgs %05X (his SBS1 feed the puppet here; %s)", v.peer_id & 0x1FFFFFu,
            g_hk.key ? "her hits on it go to him" : "show only");
    } else if (!puppet && g_k.puppet)
        Log("[bpup] link: puppet mode off (%s; %u SBS1 fed, %u filtered)", got && v.have ? "the mode changed" : "no Higgs of the host's in view", g_k.fed,
            g_k.filtered);
    if (puppet) {
        // another Higgs of his: its own track (FeedSbs starts one on his first frame; review fix: a puppet that exists keeps its feed's
        // age until then, so it is not removed at once as "no SBS1 for 10 s")
        if (g_k.peer_id && (v.peer_id & 0x1FFFFFu) != g_k.peer_id && g_p.st == R::PupState::idle) g_f.Reset();
        g_k.last_puppet_ms = now, g_k.peer_id = v.peer_id & 0x1FFFFFu, g_k.same_area = v.same_area;
    } else {
        g_k.same_area = false;
        g_k.life.Reset();
        g_k.steps.Reset();
        g_k.life_text[0] = 0;
    }
    g_k.puppet = puppet;
    // round 47 (M13 G109): the fistfight, his HiggsFight bit (gs 34) in his BST1 entry for the view's Higgs (boss_puppet 5 can stand in)
    const bool fight = g_st.ov.fight >= 0 ? (puppet && g_st.ov.fight == 1) : R::FightOn(puppet, got && v.peer_gs_ok, v.peer_gs);
    if (fight && !g_k.fight) {
        ++g_st.fight_ons;
        Log("[bpup] fistfight on (#%u): the host's HiggsFight%s: the puppet stays shown beside his body (the pair; her hold behind his cutscene does "
            "not hide it); her hits %s; the partner body %s",
            g_st.fight_ons, g_st.ov.fight >= 0 ? " (boss_puppet 5's stand-in)" : " (gs bit 34 in his BST1)",
            g_st.fight_hits ? "armed as before (boss_puppet_fight_hits=1)" : "not armed (show only: boss_puppet_fight_hits=0)", realbody::PhaseName());
    } else if (!fight && g_k.fight) {
        Log("[bpup] fistfight over (#%u)%s", g_st.fight_ons, puppet ? "" : ": the mode is not puppet");
    }
    g_k.fight = fight;
    // the show capability: configured, the spawner and the pose functions usable, body 12 not refused in this area; 2 s stable,
    // held while a puppet exists
    std::uint16_t a = 0;
    if (game::ReadArea(&a)) g_area_pup = a;
    const bool held = g_p.st == R::PupState::loading || g_p.st == R::PupState::live;
    const bool refused_here = g_cap.held_off && g_cap.area == g_area_pup;
    // review fix: and boss_share drains the host's SBS1 into FeedLinkSbs (boss_share=1, not stopped), else nothing would feed it
    const bool drain = bossshare::PuppetDrainOn();
    const bool raw = (g_classes & kHiggsBit) && drain && !g_off && !g_holo_off && holo::Available() && !realbody::EnemyPoseFaulted() && !refused_here;
    const std::uint8_t mask = g_k.show.Step(now, raw, held && !g_off) ? kHiggsBit : std::uint8_t{0};
    if (mask != g_k.mask)
        Log("[bpup] link: can show %s (%s)", mask ? "higgs" : "none",
            mask ? (held ? "a puppet exists" : "2 s stable")
                 : g_off ? "the puppet is off" : !(g_classes & kHiggsBit) ? "not configured" : !drain ? "boss_share does not drain SBS1 (boss_share=0 or stopped)"
                 : g_holo_off || !holo::Available() ? "the spawner is off" : realbody::EnemyPoseFaulted() ? "the pose functions faulted"
                 : refused_here ? "body 12 was refused in this area" : "not configured");
    g_k.mask = mask;
    // the life line: his SBS1 life / max (and the phase-2 latch), through the banner's notice; never over the watchdog's banner
    if (!puppet || !g_f.have || (g_f.actor_id & 0x1FFFFFu) != g_k.peer_id || now - g_f.last_rx >= R::kNoSbsHideMs) return;
    if (now < bosswatch::BannerUntil()) return;
    const int pct = boss::HealthPct(g_f.last.life, g_f.last.max);
    const bool down = R::HiggsDownLatch(g_f.last.stamina);
    const bool hit = g_hk.marker.On(now);  // phase 3: " - hit" after one of her puppet hits landed
    if (!g_k.life.Step(now, pct, down, hit)) return;
    char name[64] = {};
    std::uint32_t gen = 0;
    bool from_host = false;
    if (!link::PeerName(name, sizeof(name), &gen, &from_host) || !name[0]) std::snprintf(name, sizeof(name), "Host");
    // Round 40 (native UI): with the life line asked for, the player's lines are the game's info log at the health steps only
    // (75 / 50 / 25 % and defeated); the banner's every-change line is the developer view (overlay_banners=1).
    if (const int step = g_life_show ? g_k.steps.Step(pct) : -1; step >= 0) {
        char line[160];
        st::notice::rules::HealthStepText(name, "Higgs", step, line, sizeof(line));
        const bool queued = nativeui::Post(line);
        Log("[bpup] life line step %d%%: \"%s\"%s", step, line, queued ? " (to the info log)" : " (log only: the native notices are off)");
    }
    char text[160];
    R::LifeLineText(name, pct, down, text, sizeof(text), hit);
    // boss_puppet_life_line=0 (the default): logs only; the banner keeps "<host> is in a boss battle"
    if (g_life_show) {
        coop::SetVehicleNotice(text, false, now + 6000.0);
        std::snprintf(g_k.life_text, sizeof(g_k.life_text), "%s", text);
    }
    ++g_k.lines;
    Log("[bpup] life line: %s%s", text, g_life_show ? "" : " (not shown: boss_puppet_life_line=0)");
}

// ---------------------------------------------------------------- phase 3: her hits on the puppet (the guest)
bool BoundedLine(std::uint32_t& n) { return ++n <= 20 || n % 50 == 0; }

// One hit on the host's Higgs from the puppet: BHT1 through boss_share (point world; root the puppet's place it was tested at).
bool SendOne(std::uint16_t attack, const double (&point)[3], const double (&root)[3], bool test) {
    ecombat::BossHit c;
    c.id = g_k.peer_id;
    c.attack = attack;
    c.kind = test ? ewire::kKindTest : ewire::kKindJob;
    c.have_point = true;
    for (int k = 0; k < 3; ++k) c.point[k] = point[k];
    c.v184 = 0x3F800000u;
    c.amount = 0.0f, c.mult = 1.0f, c.a20 = 1.0f;
    c.part = 0xFFFFFFFFu;
    const bool ok = bossshare::SendPuppetHit(c, root, g_k.peer_id, test);
    if (ok) ++g_hk.sent;
    else ++g_hk.unsent;
    return ok;
}

const char* TestRefusal(std::uint16_t attack) {
    return R::HitTestRefusal(g_role, g_tools, g_hk.key && ephit::PuppetHooksIn(), attack, FeedLive(g_now), g_p.st == R::PupState::live,
                             g_p.visible);
}

// Every tick on the guest with the key: arm or disarm the detours, drain her queries, pace the test op's hits. Reads only (her
// Sam's transform), plus the BHT1 sends.
void HitsTick(double now, game::Entity* local) {
    R::ArmIn a;
    a.key = g_hk.key;
    a.hooks = ephit::PuppetHooksIn();
    a.stopped = g_off;
    a.puppet_mode = FeedLive(now);
    a.live = g_p.st == R::PupState::live;
    a.visible = g_p.visible && g_p.have_set;
    a.fight = g_k.fight, a.fight_hits = g_st.fight_hits;  // round 47 (G109): show only in his fistfight unless boss_puppet_fight_hits=1
    game::WorldTransform sx{};
    a.sam_ok = local && game::TryGetTransform(local, &sx);
    if (a.sam_ok) {
        const double dx = sx.pos.x - g_p.set_pos[0], dy = sx.pos.y - g_p.set_pos[1], dz = sx.pos.z - g_p.set_pos[2];
        a.dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    const char* why = R::ArmWhy(a, g_hk.armed);
    const bool armed = why == nullptr;
    if (armed && !g_hk.armed) {
        if (BoundedLine(g_hk.arm_lines)) Log("[bpup] hits armed (the puppet %.1f m away; her queries tested against it)", a.dist_m);
    } else if (!armed && g_hk.armed) {
        if (BoundedLine(g_hk.arm_lines)) Log("[bpup] hits disarmed: %s", why);
    }
    if (why) g_hk.why = why;
    g_hk.armed = armed;
    ephit::SetPuppetTarget(armed, reinterpret_cast<std::uintptr_t>(local), g_p.set_pos);
    // her queries: one hit per attack within 300 ms; a miss logged once per swing (with its gap)
    ephit::PuppetCand pc;
    while (ephit::PopPuppetCand(&pc)) {
        ++g_hk.drained;
        if (!armed || !g_k.peer_id) {
            ++g_hk.dropped;
            continue;
        }
        const R::HitV hv = R::HitVerdict(pc.age_ms, pc.gap, g_k.peer_id, pc.attack, now, g_hk.dd_hit, g_hk.dd_miss);
        const char* shape = pc.capsule ? "capsule" : "sphere";
        if (hv == R::HitV::hit) {
            ++g_hk.hits;
            const bool ok = SendOne(pc.attack, pc.contact, pc.root, false);
            if (BoundedLine(g_hk.hit_lines))
                Log("[bpup] her hit on the puppet: attack 0x%X (%s r %.2f, gap %.2f m): %s", static_cast<unsigned>(pc.attack), shape,
                    static_cast<double>(pc.radius), pc.gap, ok ? "sent" : "NOT sent (see the [boss] line)");
        } else if (hv == R::HitV::miss) {
            ++g_hk.misses;
            if (BoundedLine(g_hk.miss_lines))
                Log("[bpup] her swing missed the puppet: attack 0x%X (%s r %.2f, gap %.2f m)", static_cast<unsigned>(pc.attack), shape,
                    static_cast<double>(pc.radius), pc.gap);
        } else if (hv == R::HitV::repeat) {
            ++g_hk.repeats;
        } else {
            ++g_hk.stale;
        }
    }
    // boss_puppet 2: one test hit per 400 ms at the puppet's chest while it stays allowed
    if (g_hk.test_left > 0 && now >= g_hk.test_next) {
        if (const char* no = TestRefusal(g_hk.test_attack)) {
            Log("[bpup] hits test stopped after %d of %d: %s", g_hk.test_n - g_hk.test_left, g_hk.test_n, no);
            g_hk.test_left = 0;
        } else {
            const double chest[3] = {g_p.set_pos[0], g_p.set_pos[1], g_p.set_pos[2] + R::kHitChestDz};
            const bool ok = SendOne(g_hk.test_attack, chest, g_p.set_pos, true);
            --g_hk.test_left;
            g_hk.test_next = now + R::kHitTestGapMs;
            Log("[bpup] hits test %d/%d: attack 0x%X at the puppet's chest: %s", g_hk.test_n - g_hk.test_left, g_hk.test_n,
                static_cast<unsigned>(g_hk.test_attack), ok ? "sent" : "NOT sent (see the [boss] line)");
        }
    }
}

// ---------------------------------------------------------------- round 47 (M13 G109): the tar mirror (the guest)
// Every tick on the guest: while his Higgs is in his tar phase (bpup::TarWhy), bt_tar's boss source is fed his newest place every
// 250 ms (a tar disc of boss_puppet_tar_m at his place: her Sam wades in it as his does); its CLEAR when that ends. bt_tar's own
// gate decides the record (never on her own real save). Nothing else is written.
void TarTick(double now) {
    R::TarIn t;
    t.key = g_st.tar_key;
    t.linked = FeedLive(now);
    t.sbs_age_ms = g_f.last_rx >= 0 ? now - g_f.last_rx : 1e18;
    t.phase = PhaseNow();
    t.flags = g_f.last.flags, t.state = g_f.last.state;
    t.fight = g_k.fight;
    const double c[3] = {g_f.last.pos[0], g_f.last.pos[1], g_f.last.pos[2]};
    t.place_ok = g_f.have && std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2]) && std::fabs(c[0]) < R::kCoordMax &&
                 std::fabs(c[1]) < R::kCoordMax;
    t.was_up = g_st.tar_up;
    const char* why = R::TarWhy(t);
    if (why) {
        g_st.tar_refused_logged = false;
        if (g_st.tar_up) {
            bt::tar::BossTar(false, c, g_st.tar_m, now);
            g_st.tar_up = false;
            Log("[bpup] tar mirror off (#%u): %s", g_st.tar_ons, why);
        }
        g_st.tar_why = why;
        return;
    }
    if (now < g_st.tar_next) return;
    g_st.tar_next = now + R::kTarFeedMs;
    const bool took = bt::tar::BossTar(true, c, g_st.tar_m, now);
    if (took && !g_st.tar_up) {
        ++g_st.tar_ons;
        Log("[bpup] tar mirror on (#%u): his phase %s%s: a tar disc r %.0f m at his place (%.1f, %.1f, %.1f) in her world (bt_tar's record, its gate)",
            g_st.tar_ons, R::PhaseName(t.phase), g_st.ov.phase >= 0 ? " (boss_puppet 5)" : "", static_cast<double>(g_st.tar_m), c[0], c[1], c[2]);
    } else if (!took && g_st.tar_up) {
        Log("[bpup] tar mirror dropped (#%u): bt_tar no longer takes it (stopped, or another hunt holds its view)", g_st.tar_ons);
    } else if (!took && !g_st.tar_refused_logged) {
        g_st.tar_refused_logged = true;
        Log("[bpup] tar mirror not taken by bt_tar (bt_tar=0, stopped, or a partner's hunt or the bt_sync 12 test holds its view)");
    }
    g_st.tar_up = took;
    g_st.tar_why = took ? "his tar phase" : "bt_tar did not take it";
}

// boss_puppet 5 <phase> <fight> (the guest, hidden runs only): what her puppet reads as his phase and his HiggsFight bit. A test of
// the story-fight rules with his real frames; 9 9 ends it.
bool OverrideOp(double p, double f, char* msg, std::size_t cap) {
    if (g_role != 2) return Refuse(msg, cap, "the guest only (what her puppet reads)", 5);
    if (!automation::Enabled()) return Refuse(msg, cap, "hidden runs only", 5);
    if (!LinkRole()) return Refuse(msg, cap, "the puppet is off here (boss_puppet_classes)", 5);
    R::TestOverride o;
    if (!R::OverrideArgs(p, f, &o)) return Refuse(msg, cap, "boss_puppet 5 <phase 0..3 | 9 his own> <fight 0 | 1 | 9 his own>", 5);
    g_st.ov = o;
    char ph[16] = "his own", fi[16] = "his own";
    if (o.phase >= 0) std::snprintf(ph, sizeof(ph), "%d", o.phase);
    if (o.fight >= 0) std::snprintf(fi, sizeof(fi), "%d", o.fight);
    Log("[bpup] boss_puppet 5: the puppet reads his phase %s and his fistfight %s (a test: his real frames otherwise)", ph, fi);
    std::snprintf(msg, cap, "phase %s, fistfight %s", ph, fi);
    return true;
}

bool HitTestOp(double attack_v, double n_v, char* msg, std::size_t cap) {
    if (!std::isfinite(attack_v) || attack_v < 1 || attack_v > 0xFFFF) return Refuse(msg, cap, "the attack must be 0x1..0xFFFF", 2);
    const auto attack = static_cast<std::uint16_t>(attack_v);
    if (const char* why = TestRefusal(attack)) return Refuse(msg, cap, why, 2);
    g_hk.test_n = R::HitTestCount(n_v);
    g_hk.test_left = g_hk.test_n, g_hk.test_attack = attack, g_hk.test_next = g_now;
    Log("[bpup] hits test: %d hit(s) of attack 0x%X at the puppet's chest (BHT1 kind 4 to the host's Higgs %05X, one per %.0f ms)", g_hk.test_n,
        static_cast<unsigned>(attack), g_k.peer_id, R::kHitTestGapMs);
    std::snprintf(msg, cap, "%d test hit(s) of attack 0x%X on the puppet", g_hk.test_n, static_cast<unsigned>(attack));
    return true;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = static_cast<int>(cfg.role);
    g_tools = automation::Enabled() || cfg.dev_tools;
    g_classes = cfg.role == Role::guest ? (cfg.boss_puppet_classes & kHiggsBit) : 0u;
    g_life_show = cfg.boss_puppet_life_line;
    g_st.tar_key = cfg.boss_puppet_tar && cfg.bt_tar >= 1;
    g_st.tar_m = R::TarRadius(cfg.boss_puppet_tar_m);
    g_st.fight_hits = cfg.boss_puppet_fight_hits;
    g_hk.key = g_classes && !R::HitsKeyRefusal(g_role, cfg.boss_puppet_classes, cfg.boss_puppet_hits, cfg.boss_share && cfg.boss_sync);
    if (g_classes)
        Log("[bpup] phase 2 on (the guest): higgs is in boss_puppet_classes; the host's Higgs is shown as a puppet here in puppet mode (%s)",
            g_hk.key ? "phase 3: her hits on it go to him, boss_puppet_hits=1" : "show only");
    if (g_classes)
        Log("[bpup] story fight (round 47): no phase hides the puppet; tar mirror %s (r %.0f m, his tar phase 2); in his fistfight the puppet stays "
            "shown beside his body, her hits %s",
            g_st.tar_key ? "on" : cfg.boss_puppet_tar ? "off (bt_tar=0)" : "off (boss_puppet_tar=0)", static_cast<double>(g_st.tar_m),
            g_st.fight_hits ? "armed (boss_puppet_fight_hits=1)" : "not armed (show only)");
}

void FeedLinkSbs(const bshare::Sbs& s, double now_ms) noexcept {
    if (!LinkRole() || g_off || g_l.on) return;
    if (!R::PuppetFeedOk(g_k.puppet, g_k.peer_id, 2, s.actor_id, static_cast<int>(s.cls))) {
        ++g_k.filtered;
        return;
    }
    static wire::JointFrame jf;
    const bool pose = (s.flags & bshare::kSbsPose) && s.pose && s.pose_len && wire::DecodeJoints(s.pose, s.pose_len, jf);
    FeedSbs(s, pose ? &jf : nullptr, now_ms);
    ++g_k.fed;
}

std::uint8_t ShowMask() noexcept { return LinkRole() ? g_k.mask : std::uint8_t{0}; }

bool LifeText(double now_ms, char* out, std::size_t cap) noexcept {
    if (!out || !cap || !FeedLive(now_ms) || !g_k.life_text[0]) return false;
    std::snprintf(out, cap, "%s", g_k.life_text);
    return true;
}

void OnHitResult(bool landed, double now_ms) noexcept {
    if (!LinkRole()) return;
    if (landed) ++g_hk.landed, g_hk.marker.Note(now_ms);
    else ++g_hk.refused;
}

bool FeedLive(double now_ms) noexcept {
    return LinkRole() && !g_off && g_k.puppet && g_f.have && (g_f.actor_id & 0x1FFFFFu) == g_k.peer_id && g_f.last_rx >= 0 &&
           now_ms - g_f.last_rx < R::kNoSbsHideMs;
}

void Tick(double now_ms, game::Entity* local, bool local_active) noexcept {
    g_now = now_ms;
    if (LinkRole()) {
        g_in_call = true;
        Guarded([&] { LinkTick(now_ms); });
        g_in_call = false;
    }
    if (!(g_off || (!g_l.on && !LinkFeedOn(now_ms) && g_p.st == R::PupState::idle && !g_orphan.on))) {
        g_in_call = true;
        Guarded([&] { LoopTick(now_ms); });
        if (!g_off) Guarded([&] { PuppetTick(now_ms, local, local_active); });  // review fix: a fault in the loopback stops this tick's puppet calls
        g_in_call = false;
    }
    // round 47 (M13 G109): the tar mirror (every tick on the guest: its CLEAR when the feed goes)
    if (LinkRole() && !g_off) {
        g_in_call = true;
        Guarded([&] { TarTick(now_ms); });
        g_in_call = false;
    }
    // phase 3: after the puppet's place is set this tick (and every tick, so a hidden or gone puppet disarms the detours)
    if (LinkRole() && g_hk.key) {
        g_in_call = true;
        Guarded([&] { HitsTick(now_ms, local); });
        g_in_call = false;
    }
}

void EmergencyStop() noexcept {
    // After a fault in the mod's tick. The slot off and free, the loopback off, nothing more this session. A fault inside a puppet
    // tick or op (g_in_call): forgotten without game calls (the entity and its spawner reference leaked: the faulted call may have
    // left a game lock held). A fault elsewhere: the puppet is left for AfterStop, which tears it down on the game thread once
    // the game is up (review fix c-lifetime 1: no shown puppet left standing for the rest of the session).
    if (g_orphan.on) {
        if (g_orphan.watching) rmhook::Watch(rmhook::kWatchPuppet, 0);
        g_orphan = Orphan{};
    }
    // phase 3: her queries no longer tested, no test hit more
    const double none[3] = {};
    ephit::SetPuppetTarget(false, 0, none);
    g_hk.armed = false, g_hk.test_left = 0;
    // round 47 F0: the tar mirror is forgotten without a call (any thread; bt_tar stops in the same emergency stop and its view expires)
    g_st.tar_up = false;
    if (g_off || (g_p.st == R::PupState::idle && !g_l.on)) return;
    LoopStop();
    ReleaseSlot();
    const bool live_or_loading = g_p.st == R::PupState::loading || g_p.st == R::PupState::live;
    g_p.st = R::PupState::off;
    g_off = true;
    if (g_in_call || !live_or_loading) {
        if (g_p.watching) rmhook::Watch(rmhook::kWatchPuppet, 0);
        g_p.watching = false;
        g_p.spawn = holo::Spawn{};
        Log("[bpup] puppet off: the mod's tick stopped%s", live_or_loading ? " in a puppet call (forgotten without game calls)" : "");
        return;
    }
    g_after_teardown = true;
    Log("[bpup] puppet off: the mod's tick stopped outside the puppet (entity %p: torn down after the stop, on the game thread)",
        reinterpret_cast<void*>(g_p.e));
}

void AfterStop() noexcept {
    // Once (the flag cleared first: a call that faults is not made again; dllmain's GuardedStop catches it). Waits through a
    // cutscene; an unload or area change, or an alive check that fails: forgotten.
    if (!g_after_teardown) return;
    const int stop = esync::BossStopKind();
    if (stop == 3) return;  // a cutscene: the world stays; again next frame
    g_after_teardown = false;
    const bool live = g_p.e != 0;
    const void* e = reinterpret_cast<void*>(g_p.e);
    const char* bad = stop != 0 ? "an unload or area change" : live ? PuppetAliveWhy() : nullptr;
    if (g_p.watching) rmhook::Watch(rmhook::kWatchPuppet, 0);
    g_p.watching = false;
    if (bad) {
        g_p.spawn = holo::Spawn{};
        Log("[bpup] after the stop: the puppet forgotten (%s; entity %p)", bad, e);
        return;
    }
    if (live && g_p.visible) partner::SetVisible(reinterpret_cast<game::Entity*>(g_p.e), false);
    g_p.visible = false;
    char step[160] = {};
    holo::SpawnTeardown(g_p.spawn, "the mod stopped", step, sizeof(step));
    Log("[bpup] after the stop: the puppet torn down (entity %p: %s)", e, step[0] ? step : "nothing to tear down");
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    try {
        const double op = v[0];
        if (op != 0 && op != 1 && op != 2 && op != 3 && op != 4 && op != 5) {
            Log("[bpup] boss_puppet %.0f refused: no such op (0 the model probe, 1 the loopback, 2 test hits, 3 off, 4 status, 5 the story-fight override)", op);
            std::snprintf(msg, cap, "op %.0f: no such op (0, 1, 2, 3, 4 or 5)", op);
            return false;
        }
        bool ok = false;
        g_in_call = true;
        Guarded([&] {
            if (op == 0) ok = ModelProbe(msg, cap);
            else if (op == 1) ok = LoopOn(v[1], msg, cap);
            else if (op == 2) ok = HitTestOp(v[1], v[2], msg, cap);
            else if (op == 3) ok = LoopOff(msg, cap);
            else if (op == 5) ok = OverrideOp(v[1], v[2], msg, cap);
            else ok = StatusOp(msg, cap);
        });
        g_in_call = false;
        return ok;
    } catch (...) {
        g_in_call = false;
        std::snprintf(msg, cap, "boss_puppet failed (out of memory?)");
        return false;
    }
}

}  // namespace st::bpuppet
