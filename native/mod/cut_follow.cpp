// Round 33 S3: the guest plays the host's cutscenes. See cut_follow.hpp and docs/coop-session.md "Cutscenes together".
#include "cut_follow.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "coop_session.hpp"
#include "cut_diff.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "online_gate.hpp"
#include "partner_source.hpp"
#include "player_sync.hpp"
#include "ride_together.hpp"
#include "scene_sync.hpp"
#include "story_catalogue.hpp"
#include "story_jump.hpp"
#include "story_state.hpp"

namespace st::cutfollow {
namespace {
namespace mem = partner::mem;
namespace R = scenerules;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe, Director's Cut)
// The same prologues story_jump.cpp checks (kSites) before it calls them. DSNotifyStartSequence(obj, u32 flags): the gs 0x40
// request (obj null: the id 0xDEADBEEF). The SequenceNetwork Start(inst): only an idle network ([+0x68] i32, [+0xD8], [+0xE0]
// all zero) is started: +0x1A7 = 1, +0x1F1 = 0, then its entity (+0xC8) woken (a tail jump to 0x14235BF60).
constexpr std::uintptr_t kNotifyStart = 0x1433CA200;
constexpr std::uintptr_t kNetStart = 0x1424E8520;
constexpr char kNotifySig[] = "48 8B 05 ?? ?? ?? ?? 48 85 C9 74 06 44 8B 49 20 EB 08 33 D2 41 B9 EF BE AD DE 48 8B 48 08 44 8B C2 48 83 C1 70";
constexpr char kNetStartSig[] = "48 85 C9 74 3B 83 79 68 00 75 35 48 83 B9 D8 00 00 00 00 75 2B 48 83 B9 E0 00 00 00 00 75 21 C6 81 A7 01 00 00 01 C6 81 F1 01 00 00 00";
constexpr std::uintptr_t kNetRes = 0x50, kNetResGuid = 0x8, kNetBusyA = 0x68, kNetBusyB = 0xD8, kNetBusyC = 0xE0;
constexpr std::uintptr_t kEntPos = 0xC8;  // the local player's WorldTransform (position doubles)
// Character choice D5 i: how long a pull or a follow start counts as a cutscene before the game's own flags take over (they
// rose 0.03-0.11 s after it in the runs); a trigger that never fires gives the player's character back after this and the hold.
constexpr double kForceCutMs = 1500;
// GitHub issue #2: the FactDatabase bool set (db, ctx GUID*, fact, u8), the guest's relay detour; story_jump checks the same
// prologue (kFCutFact) and calls it for its own sets. Its first 10 bytes (push rbx / rbp / rsi / r14, sub rsp 0x58) hold no
// rip-relative operand, so the trampoline is a plain copy.
constexpr std::uintptr_t kBoolSet = 0x141AFD260;
constexpr char kBoolSetSig[] = "40 53 55 56 41 56 48 83 EC 58 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 48 8D 59 18 44 88 4C 24 38";

// Both pass every argument register through (a void function's rax is ignored by its callers).
using Pass4 = std::uint64_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t);
Pass4 o_notify = nullptr, o_start = nullptr;

struct Cfg {
    int role = 0;          // 1 host, 2 guest, 0 other
    bool on = false;       // cut_follow for this role (host_save=1, cutscene_sync=1, cut_follow=1)
    bool host_hooks = false;
    bool relay = false;    // issue #2: cut_relay=1
    int relay_wait_s = 120;
    bool pull = false;     // issue #2, the pull: cut_pull=1 (both roles)
    int pull_fire_s = 5;
    double pull_lead_m = 0.75, pull_max_m = 0;
    int stream_s = 15;     // cut_follow_stream_s
} g_cfg;
bool g_installed = false;

// ---------------------------------------------------------------- the host's detours (any thread): a locked queue
// Review fix: every event is stamped where it happens (link::NowMsPrecise, the tick's own clock), and story_cut's play fact
// start comes through the same queue, so the plan sees the starts in the order they happened.
enum class EvType : std::uint8_t { start, notify, fact };
struct HookEv {
    EvType type = EvType::start;
    double at = 0;           // link::NowMsPrecise when it happened
    std::uintptr_t obj = 0;  // the network instance (start, fact) / the notice's object (notify)
    bool idle = false;       // start: the network was idle (the Start starts it)
    std::uint8_t guid[16] = {};
    std::uint8_t play[16] = {};  // fact: the play fact
};
SRWLOCK g_ev_lock = SRWLOCK_INIT;
HookEv g_ev[16];
int g_ev_n = 0;
volatile LONG g_ev_lost = 0;
void PushEv(const HookEv& e) noexcept {
    AcquireSRWLockExclusive(&g_ev_lock);
    if (g_ev_n < 16) g_ev[g_ev_n++] = e;
    else InterlockedIncrement(&g_ev_lost);
    ReleaseSRWLockExclusive(&g_ev_lock);
}
int TakeEv(HookEv (&out)[16]) noexcept {
    AcquireSRWLockExclusive(&g_ev_lock);
    const int n = g_ev_n;
    for (int i = 0; i < n; ++i) out[i] = g_ev[i];
    g_ev_n = 0;
    ReleaseSRWLockExclusive(&g_ev_lock);
    return n;
}

std::uint64_t H_notify(std::uintptr_t obj, std::uintptr_t flags, std::uintptr_t a3, std::uintptr_t a4) {
    const std::uint64_t r = o_notify(obj, flags, a3, a4);
    HookEv e;
    e.type = EvType::notify;
    e.at = link::NowMsPrecise();
    e.obj = obj;
    PushEv(e);
    return r;
}
std::uint64_t H_start(std::uintptr_t inst, std::uintptr_t a2, std::uintptr_t a3, std::uintptr_t a4) {
    // the reads are fault-free (ReadProcessMemory): a bad instance is the original's business
    HookEv e;
    e.type = EvType::start;
    e.at = link::NowMsPrecise();
    e.obj = inst;
    std::int32_t busy_a = 1;
    std::uint64_t busy_b = 1, busy_c = 1, res = 0;
    if (inst && mem::Rd(inst + kNetBusyA, busy_a) && mem::Rd(inst + kNetBusyB, busy_b) && mem::Rd(inst + kNetBusyC, busy_c))
        e.idle = busy_a == 0 && busy_b == 0 && busy_c == 0;
    if (inst && mem::Rd(inst + kNetRes, res) && res) mem::Read(res + kNetResGuid, e.guid, 16);
    const std::uint64_t r = o_start(inst, a2, a3, a4);
    PushEv(e);
    return r;
}

// ---------------------------------------------------------------- the host's plan (game thread)
// The starts seen lately (review fix: a list, not the last one; PickPlanStart chooses the one that names the cutscene).
struct HostStart {
    R::PlanCand c;  // at, kind, catalogue row, still running
    std::uintptr_t inst = 0;
    std::uint8_t net[16] = {}, play[16] = {};
};
constexpr int kStarts = 8;
struct HostState {
    HostStart starts[kStarts];  // oldest first
    int n = 0;
    std::uint32_t cut_no = 0;   // the local cutscene being decided / decided
    double begin_ms = 0;
    bool decided = true;
    std::uint32_t notices = 0;  // DSNotifyStartSequence calls since the last plan (the log of a cutscene with no start)
    std::uint32_t plan_cut_no = 0;  // the local cutscene a plan was sent for (its linked window is kFollowLinkWindowMs)
    std::uint32_t plans = 0;
    // issue #2 (scenerules::PlanReopen): the decision's time and demo segment, this cut's re-open, its sent plan, a failed send
    double decided_ms = 0;
    std::uint32_t decided_seg = 0, reopen_seg = 0;
    bool reopened = false, plan_sent = false, send_failed = false, retried = false;
    // issue #2 (3e): the catalogue rows this cut's plans named (at most one plan per network per cut)
    int planned[4] = {-1, -1, -1, -1};
    int planned_n = 0;
} g_host;
bool PlannedThisCut(int row) noexcept {
    for (int i = 0; i < g_host.planned_n; ++i)
        if (g_host.planned[i] == row) return true;
    return false;
}

void Guid(const std::uint8_t (&g)[16], char* out, std::size_t cap) noexcept { R::GuidText(g, out, cap); }

bool LocalPos(double out[3]) noexcept {
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return false;
    return mem::Read(reinterpret_cast<std::uintptr_t>(e) + kEntPos, out, 3 * sizeof(double));
}

void AddStart(const HostStart& s) noexcept {
    if (g_host.n == kStarts) {
        for (int i = 1; i < kStarts; ++i) g_host.starts[i - 1] = g_host.starts[i];
        --g_host.n;
    }
    g_host.starts[g_host.n++] = s;
}
// Drops the starts no cutscene can take any more (older than the play fact window and the late window), and those at or
// before `upto` (a plan was made of them; upto 0: none).
void DropStarts(double now, double upto) noexcept {
    int k = 0;
    for (int i = 0; i < g_host.n; ++i) {
        const HostStart& s = g_host.starts[i];
        if (s.c.at < now - R::kCutPlanMatchMs - R::kCutPlanLateMs || (upto > 0 && s.c.at <= upto)) continue;
        g_host.starts[k++] = s;
    }
    g_host.n = k;
}
// An idle start's network still runs: its instance holds the same network and is no longer idle.
bool StillRuns(const HostStart& s) noexcept {
    std::int32_t a = 0;
    std::uint64_t b = 0, c = 0, res = 0;
    std::uint8_t g[16] = {};
    if (!s.inst || !mem::Rd(s.inst + kNetRes, res) || !res || !mem::Read(res + kNetResGuid, g, 16) || std::memcmp(g, s.net, 16) != 0) return false;
    if (!mem::Rd(s.inst + kNetBusyA, a) || !mem::Rd(s.inst + kNetBusyB, b) || !mem::Rd(s.inst + kNetBusyC, c)) return false;
    return !(a == 0 && b == 0 && c == 0);
}

void HostTick(double now) noexcept {
    HookEv ev[16];
    const int n = TakeEv(ev);
    for (int i = 0; i < n; ++i) {
        if (ev[i].type == EvType::notify) {
            ++g_host.notices;
            continue;
        }
        if (ev[i].type == EvType::start && (!ev[i].idle || R::GuidZero(ev[i].guid))) continue;  // a busy network's Start does nothing
        HostStart s;
        s.c.at = ev[i].at > 0 ? ev[i].at : now;
        s.c.kind = ev[i].type == EvType::fact ? R::kPlanFact : R::kPlanIdle;
        s.inst = ev[i].obj;
        std::memcpy(s.net, ev[i].guid, 16);
        std::memcpy(s.play, ev[i].play, 16);
        s.c.row = storycat::FindDemoNet(s.net, s.c.kind == R::kPlanFact ? s.play : nullptr);
        AddStart(s);
    }
    if (const LONG lost = InterlockedExchange(&g_ev_lost, 0)) Log("[scene] cut follow: %ld detour events dropped (queue full)", lost);
    const scene::CutSync cs = scene::GetCutSync();
    if (cs.kind != 0 && cs.cut_no != g_host.cut_no) {
        g_host.cut_no = cs.cut_no;
        g_host.begin_ms = cs.begin_ms > 0 ? cs.begin_ms : now;
        g_host.decided = false;
        g_host.decided_seg = cs.seg_no;
        g_host.reopened = g_host.plan_sent = g_host.send_failed = g_host.retried = false;
        g_host.planned_n = 0;
    }
    if (g_host.decided) {
        // issue #2: an in-game cutscene that ran on into its demo (one cut), or a catalogued play fact after the decision
        R::PlanReopenIn ri;
        ri.decided = true;
        ri.cut_on = cs.kind != 0 && cs.cut_no == g_host.cut_no;
        ri.plan_sent = g_host.plan_sent;
        ri.seg_no = cs.seg_no;
        ri.decided_seg = g_host.decided_seg;
        ri.reopen_seg = g_host.reopen_seg;
        ri.reopened = g_host.reopened;
        ri.seg_ms = cs.seg_ms;
        // 3e: once a plan went out, only a start of a network no plan of this cut named counts
        for (int i = 0; i < g_host.n; ++i) {
            const R::PlanCand& c = g_host.starts[i].c;
            if (c.kind != R::kPlanFact || c.row < 0 || c.at <= ri.fact_at || (g_host.plan_sent && PlannedThisCut(c.row))) continue;
            ri.fact_at = c.at;
        }
        ri.fact_new_net = g_host.plan_sent && ri.fact_at > 0;
        ri.decided_ms = g_host.decided_ms;
        ri.begin_ms = g_host.begin_ms;
        ri.send_failed = g_host.send_failed && now - g_host.decided_ms > 1000;  // the link a second later
        ri.retried = g_host.retried;
        const R::PlanReopenOut ro = R::PlanReopen(ri);
        if (ro.why == R::Reopen::none) return DropStarts(now, 0);
        if (ro.why == R::Reopen::retry) {
            g_host.retried = true;
            Log("[scene] cut follow: host cut #%u re-opened (the last CUTPLAN was not sent; one retry)", g_host.cut_no);
        } else {
            g_host.reopened = true;
            g_host.reopen_seg = cs.seg_no;
            Log("[scene] cut follow: host cut #%u re-opened (%s %.1f s after the %s)", g_host.cut_no, R::ReopenName(ro.why), ro.after_s,
                ro.why == R::Reopen::segment ? "cut" : "decision");
        }
        g_host.send_failed = false;
        g_host.begin_ms = ro.begin_ms;
        g_host.decided = false;
    }
    R::PlanCand c[kStarts];
    for (int i = 0; i < g_host.n; ++i) {
        HostStart& s = g_host.starts[i];
        if (s.c.kind == R::kPlanIdle) s.c.running = StillRuns(s);
        c[i] = s.c;
    }
    const R::PlanPick pick = R::PickPlanStart(c, g_host.n, g_host.begin_ms);
    const bool late = now - g_host.begin_ms > R::kCutPlanLateMs;
    if (pick.index >= 0) {
        const HostStart s = g_host.starts[pick.index];
        R::CutPlanMsg m;
        m.cut_no = g_host.cut_no;
        m.kind = s.c.kind;
        m.area = cs.area;
        std::memcpy(m.net, s.net, 16);
        std::memcpy(m.play, s.play, 16);
        double p[3] = {};
        const bool have_pos = LocalPos(p);
        if (have_pos)
            for (int k = 0; k < 3; ++k) m.pos[k] = static_cast<float>(p[k]);
        if (!have_pos && !late) return;  // the cutscene's player swap: read again next tick
        char nt[40], pt[40], how[64];
        Guid(m.net, nt, sizeof(nt));
        Guid(m.play, pt, sizeof(pt));
        if (m.kind == R::kPlanFact) std::snprintf(how, sizeof(how), "play fact %s", pt);
        else std::snprintf(how, sizeof(how), "idle start");
        const char* name = storycat::CutName(cs.guid);
        const storycat::DemoRow* d = storycat::Demo(s.c.row);
        const char* why = nullptr;
        bool sent = false;
        if (!have_pos) why = "the host's position is not known";
        else if (!R::CutPlanOk(m)) why = "the plan is not valid";
        else sent = scene::SendCutPlan(m, &why);
        if (sent) {
            g_host.plan_cut_no = m.cut_no;
            ++g_host.plans;
            g_host.plan_sent = true;
            if (g_host.planned_n < 4) g_host.planned[g_host.planned_n++] = s.c.row;
        } else if (have_pos && R::CutPlanOk(m)) {
            g_host.send_failed = true;  // the link: one retry while the cut is on (PlanReopen)
        }
        Log("[scene] cut follow: host started network %s (%s) cut #%u: CUTPLAN %s%s%s; demo scene %s (row %d); root %s; area %u; Sam at %.1f %.1f %.1f", nt, how,
            m.cut_no, sent ? "sent" : "not sent (", sent ? "" : (why ? why : "?"), sent ? "" : ")", d ? d->name : "?", s.c.row, name ? name : "(not in the catalogue)",
            static_cast<unsigned>(m.area), m.pos[0], m.pos[1], m.pos[2]);
        DropStarts(now, s.c.at);
        g_host.notices = 0;
        g_host.decided = true;
        g_host.decided_ms = now;
        g_host.decided_seg = cs.seg_no;
        return;
    }
    if (late) {
        const char* name = storycat::CutName(cs.guid);
        Log("[scene] cut follow: host cutscene #%u (root %s): no CUTPLAN: %s (%d starts seen, %u sequence notices; the mission's own play facts are not seen)",
            g_host.cut_no, name ? name : "(not in the catalogue)", pick.why, g_host.n, g_host.notices);
        g_host.notices = 0;
        g_host.decided = true;
        g_host.decided_ms = now;
        g_host.decided_seg = cs.seg_no;
        DropStarts(now, 0);
    }
}

// ---------------------------------------------------------------- issue #2: the guest's held trigger (the bool set detour)
// The detour (any thread; maybe inside another set's listener, the FactDatabase's critical section held): only atomics, the
// armed table's pointer compares and our own slot lock; no game memory read and no FactDatabase call. One slot: a second
// distinct fact passes through; the same fact again while held is kept back too (it is set to the same value later).
Pass4 o_boolset = nullptr;
std::atomic<bool> g_hold_open{false};
// The context is a GUID pointer that the database hashes by value, and callers may pass a copy of the Global GUID on their
// stack. Run 20261207-094552 kept the caller's pointer and replayed through it 32 s later: the fact read 0 after the replay and
// the network never left its wait loop. Run 20261207-095026 held only sets whose pointer was the static Global GUID and held
// nothing (the demo's set came through another pointer). So the detour compares the GUID's value (the callee reads those 16
// bytes anyway) and the replay always passes the static Global GUID. Read once before the detour goes in.
std::uint8_t g_global_guid[16] = {};
bool g_global_ok = false;
bool GlobalCtxArg(std::uintptr_t ctx) noexcept {
    return g_global_ok && ctx && std::memcmp(reinterpret_cast<const void*>(ctx), g_global_guid, 16) == 0;
}
struct HeldSlot {
    bool full = false;
    std::uintptr_t db = 0, ctx = 0, fact = 0;
    std::uint32_t again = 0;
};
SRWLOCK g_slot_lock = SRWLOCK_INIT;
HeldSlot g_slot;
std::uint64_t H_boolset(std::uintptr_t db, std::uintptr_t ctx, std::uintptr_t fact, std::uintptr_t v) {
    if ((v & 0xFF) == 1 && g_hold_open.load(std::memory_order_acquire) && !storyjump::ModSetting() && storyjump::PlayFactArmed(fact) &&
        GlobalCtxArg(ctx)) {
        bool kept = false;
        AcquireSRWLockExclusive(&g_slot_lock);
        if (!g_slot.full) {
            g_slot.full = true;
            g_slot.db = db, g_slot.ctx = ctx, g_slot.fact = fact, g_slot.again = 0;
            kept = true;
        } else if (g_slot.fact == fact) {
            ++g_slot.again;
            kept = true;
        }
        ReleaseSRWLockExclusive(&g_slot_lock);
        if (kept) return 0;  // a void function: its callers ignore rax
    }
    return o_boolset(db, ctx, fact, v);
}
HeldSlot PeekSlot() noexcept {
    AcquireSRWLockExclusive(&g_slot_lock);
    const HeldSlot s = g_slot;
    ReleaseSRWLockExclusive(&g_slot_lock);
    return s;
}
void ClearSlot() noexcept {
    AcquireSRWLockExclusive(&g_slot_lock);
    g_slot = HeldSlot{};
    ReleaseSRWLockExclusive(&g_slot_lock);
}
void CallOriginalSet(std::uintptr_t db, std::uintptr_t ctx, std::uintptr_t fact, std::uint8_t v) { o_boolset(db, ctx, fact, v); }

struct RelayState {
    bool hooked = false;  // the detour is in
    bool held = false;
    storyjump::HeldSet set;
    int row = -1;
    std::uint8_t net[16] = {}, play[16] = {};
    double held_at = 0;
    std::uint32_t ask_no = 0, world = 0;
    bool refused = false, answered = false;
    const char* plan_failed = nullptr;  // the host's plan for it could not start here (its hold reason)
    std::uint8_t here = 3, reason = 0;
    const char* gate_why = nullptr;  // the hold gate's last reason (its changes are logged)
    bool extended = false;           // 3c: kept past cut_relay_wait_s while the host's cutscene runs (logged once)
} g_relay;
// issue #2 (3d): the networks she followed with the host, per world: her own later set of one of them is dropped
R::FollowedNets g_followed;
std::uint32_t g_asks = 0;

const char* RowName(int row) noexcept {
    const storycat::DemoRow* d = storycat::Demo(row);
    return d ? d->name : "?";
}
// The held set is done with (made or dropped): out of the armed table first, so a set of the same fact in between passes.
void EndHold() noexcept {
    storyjump::DisarmFact(g_relay.set.fact);
    ClearSlot();
    g_relay.held = false;
}
void ReleaseHeld(const char* why) noexcept {
    // inst 0: the fact left the watch between the detour and this tick; the set is still the one her mission just made
    const bool here = g_relay.world == coop::LocalWorldSerial() && (!g_relay.set.inst || storyjump::NetInRegistry(g_relay.set.inst));
    const storyjump::HeldSet h = g_relay.set;
    EndHold();
    int before = -1, after = -1;
    bool global_too = false;
    const bool ok = here && storyjump::MakeHeldSet(h, &before, &after, &global_too);
    // review fix (D5 i): this is the mod starting her cutscene too (her mission's set made now), as the follow start and the
    // pull: the game's flags rise later, so Sam is shown and a partner body hidden from this frame
    if (ok) sync::ForceCutscene(kForceCutMs, "the release of her held cutscene (she plays it alone)");
    Log("[scene] cut relay: released: %s; she plays %s (row %d) alone (her mission's play fact set %s; the fact read %d before, %d after%s)", why,
        RowName(g_relay.row), g_relay.row, ok ? "made now" : here ? "FAULTED" : "not made: its network is gone", before, after,
        global_too ? "; the mod's own Global set made too" : "");
}
void DropHeld(const char* why) noexcept {
    EndHold();
    Log("[scene] cut relay: dropped: %s (her mission's play fact set of %s, row %d, is not made)", why, RowName(g_relay.row), g_relay.row);
}
bool PlanForHeldPending() noexcept;  // below: a host plan for the held network is being followed
bool MergeHeldIntoPlan(const storycat::DemoRow& d, int row, double now, const char* how) noexcept;  // below (3a)
std::uint32_t PullFiredFor() noexcept;                                              // below: the partner's cut a pull fired for

void NewHold(const HeldSlot& sl, const scene::CutSync& cs, double now) noexcept {
    std::uintptr_t inst = 0;
    int row = -1;
    const storycat::DemoRow* d = storyjump::ArmedFactOf(sl.fact, &inst, &row) ? storycat::Demo(row) : nullptr;
    g_relay.held = true;
    // the static Global GUID, never the caller's pointer (it may have been a stack copy, gone by the release)
    g_relay.set.db = sl.db, g_relay.set.ctx = storyjump::GlobalFactCtx(), g_relay.set.fact = sl.fact, g_relay.set.inst = inst;
    g_relay.set.call = &CallOriginalSet;
    g_relay.row = row;
    g_relay.held_at = now;
    g_relay.world = coop::LocalWorldSerial();
    g_relay.refused = g_relay.answered = false;
    g_relay.plan_failed = nullptr;
    g_relay.here = 3, g_relay.reason = 0;
    g_relay.extended = false;
    if (!d) return ReleaseHeld("its play fact is not watched any more");
    std::memcpy(g_relay.net, d->net, 16);
    std::memcpy(g_relay.play, d->play, 16);
    // issue #2 (3d): her own later set of a network she followed with the host in this world (her pulled trigger's own copy,
    // or her mission coming to it again): never made, nothing asked
    if (g_followed.Has(row, g_relay.world)) return DropHeld("she already watched it with the host in this world");
    if (MergeHeldIntoPlan(*d, row, now, "no CUTASK")) return;  // issue #2 (3a): the host's plan for it is here: no CUTASK
    // issue #2: the pull put her into the host's running cut (his own trigger fired first): his plan for it follows (3a at its
    // arrival, OnPlan): no CUTASK and no waiting line (he is in it already)
    const std::uint32_t pulled_for = PullFiredFor();
    if (pulled_for != 0 && cs.partner_cut && cs.partner_cut_no == pulled_for) {
        g_relay.ask_no = 0;
        g_relay.answered = true;
        Log("[scene] cut relay: her mission set the play fact of %s (row %d): held here for the host's plan (the pull put her into his cut #%u: he "
            "leads; no CUTASK)",
            d->name, row, pulled_for);
        return;
    }
    R::CutAskMsg m;
    m.ask_no = g_relay.ask_no = ++g_asks;
    m.row = static_cast<std::int16_t>(row);
    m.area = cs.area;
    std::memcpy(m.net, d->net, 16);
    std::memcpy(m.play, d->play, 16);
    double p[3] = {};
    if (LocalPos(p))
        for (int k = 0; k < 3; ++k) m.pos[k] = static_cast<float>(p[k]);
    const char* why = nullptr;
    const bool sent = scene::SendCutAsk(m, &why);
    Log("[scene] cut relay: her mission set the play fact of %s (row %d): held here; CUTASK #%u %s%s%s", d->name, row, m.ask_no,
        sent ? "sent to the host" : "not sent (", sent ? "" : (why ? why : "?"), sent ? "" : ")");
    const bool q = nativeui::Post("Waiting for your partner to reach this cutscene");
    Log("[scene] cut relay: the waiting line %s", q ? "is queued for the info log" : nativeui::Enabled() ? "was NOT queued (the queue is full)" : "is log only (the native notices are off)");
}

void RelayTick(double now) noexcept {
    const scene::CutSync cs = scene::GetCutSync();
    R::CutRelayHoldIn hi;
    hi.enabled = g_cfg.on && g_cfg.relay && g_relay.hooked;
    hi.local_guest = g_cfg.role == 2;
    hi.session = coop::Active() && coop::SessionRole() == 2;
    hi.link_up = cs.link_up;
    hi.peer_cap = cs.peer_relay;
    hi.in_world = hi.session && coop::WorldReady(nullptr);
    hi.area_change = storyjump::FollowBusy() || coop::HostSaveIncoming() != nullptr;
    hi.following = storyjump::FollowCutsceneRunning();
    hi.fact_ok = storyjump::PlayFactStepOk();
    const R::CutFollowVerdict gv = R::CutRelayHoldGate(hi);
    const bool open = gv.step == R::CutFollowStep::start;
    if (gv.why != g_relay.gate_why) {
        g_relay.gate_why = gv.why;
        Log("[scene] cut relay: her own demo triggers %s (%s)", open ? "are held for the host" : "play alone", gv.why);
    }
    storyjump::GuestWatchPlayFacts(now, open);
    g_hold_open.store(open, std::memory_order_release);
    const HeldSlot sl = PeekSlot();
    if (sl.full && !g_relay.held) NewHold(sl, cs, now);
    if (!g_relay.held) return;
    R::CutRelayReleaseIn ri;
    ri.now = now;
    ri.held_at = g_relay.held_at;
    ri.wait_s = g_cfg.relay_wait_s;
    ri.session = hi.session;
    ri.world_changed = coop::LocalWorldSerial() != g_relay.world;
    ri.host_save_coming = coop::HostSaveIncoming() != nullptr;
    ri.link_up = cs.link_up;
    ri.refused = g_relay.refused || g_relay.plan_failed != nullptr;
    ri.host_down = cs.host_down;
    ri.host_area = cs.host_area == R::kNoArea ? -1 : cs.host_area;
    ri.local_area = cs.area == R::kNoArea ? -1 : cs.area;
    // issue #2 (3c): the host's cutscene runs (his lead-in after a late pull, say): the timeout waits for it, 60 s more at most
    ri.host_cut = cs.partner_cut && cs.partner_kind != 0 && (ri.host_area < 0 || ri.local_area < 0 || ri.host_area == ri.local_area);
    ri.extra_s = 60;
    ri.followed_here = g_followed.Has(g_relay.row, g_relay.world);
    // the host's plan for it is being followed: its own 3 s window decides (a hold there releases it below)
    if (PlanForHeldPending()) ri.wait_s = 0;
    const R::RelayOut ro = R::CutRelayRelease(ri);
    if (ro.act == R::RelayAct::keep) {
        if (ri.wait_s > 0 && ri.host_cut && !g_relay.extended && now - g_relay.held_at > ri.wait_s * 1000.0) {
            g_relay.extended = true;
            Log("[scene] cut relay: the host's cutscene runs (his cut #%u): the hold of %s is kept past cut_relay_wait_s (%d s), up to %d s more",
                cs.partner_cut_no, RowName(g_relay.row), ri.wait_s, ri.extra_s);
        }
        return;
    }
    char why[300];
    if (g_relay.plan_failed) std::snprintf(why, sizeof(why), "the host's plan for it could not start here (%s)", g_relay.plan_failed);
    else if (g_relay.refused) std::snprintf(why, sizeof(why), "the host refused: %s", R::CutAnsReasonText(g_relay.reason));
    else std::snprintf(why, sizeof(why), "%s", ro.why);
    if (ro.act == R::RelayAct::drop) return DropHeld(why);
    ReleaseHeld(why);
}

// ---------------------------------------------------------------- issue #2: the pull's state (both roles, game thread)
// A ring of the partner's newest poses (sync::PartnerNewestPose: new arrivals only, at most 20 Hz, about 4.8 s) gives where the
// partner's Sam stood when its cutscene began: its trigger's edge, to about one pose interval. Its CUT and its poses both
// arrive over the link, so the begin (its CUT's kind_ms taken off) and the poses' arrival times carry the same delay.
struct PoseSample {
    double rx = 0;
    double p[3] = {};
    float yaw = 0;
};
constexpr int kTrail = 96;
enum class PullSt : std::uint8_t { idle, gating, placed, going_back };
struct PullState {
    PoseSample trail[kTrail];
    int n = 0, head = 0;
    double last_rx = 0, next_sample = 0;
    // the partner's cut as seen here
    bool partner_on = false;
    std::uint32_t partner_cut = 0;
    int partner_kind = 0;
    double partner_begin = 0, partner_end = 0;
    bool place_ok = false;
    R::CutPullPlaceOut place;
    // this game's own cut
    int own_kind = 0;
    std::uint32_t own_cut = 0;
    double own_begin = 0, own_end = 0;
    // the pull under way
    PullSt st = PullSt::idle;
    bool from_ask = false;
    std::uint32_t ask_no = 0, for_cut = 0;  // the CUTASK (the host's fallback) / the partner's cut it is for
    int ask_row = -1, ask_area = -1;
    double gate_from = 0, give_up_ms = R::kCutPullRetryMs, next_try = 0;
    const char* last_why = nullptr;
    R::CutPullPlaceOut target;
    const char* target_src = "";
    double dist_m = -1;
    double saved[3] = {}, saved_face[2] = {0, 1};
    bool saved_ok = false;
    double placed_ms = 0, land_check_ms = 0;
    int land_tries = 0;
    std::uint32_t world = 0;
    int back_tries = 0;
    double back_next = 0;
    // a pull fired for the partner's cut fired_for (its own lead-in runs here: a plan for that cut waits for her own set)
    std::uint32_t fired_for = 0, fired_own_cut = 0;  // ... and this game's own cut it fired (3b: the host leads while it runs)
    double fired_ms = 0;
    std::uint32_t pulls = 0, fired = 0, backs = 0;
} g_pull;

std::uint32_t PullFiredFor() noexcept { return g_pull.fired_for; }

// ---------------------------------------------------------------- the guest's follow (game thread)
struct GuestState {
    bool on = false;  // a plan is being followed (pending or started)
    R::CutPlanMsg plan;
    double rx_ms = 0, tp_ms = 0, next_try = 0;
    bool tp_tried = false;
    bool started = false;
    double started_ms = 0, last_drift_ms = 0;
    std::uint32_t drift_logs = 0, max_behind = 0;
    bool watched = false;  // storyjump's watch was seen running
    const char* wait_why = "";
    char wait_msg[220] = {};
    std::uint32_t started_cut_no = 0;  // the host's cut number of the last started follow (the linked window)
    bool gate_counts = false;          // the online gate is in: its OTGC write requests are counted over the followed run
    std::uint32_t otgc_write0 = 0;
    // issue #2: the teleport's landing check (step 1: place mode at a known height, checked, placed again once)
    double tp_target[3] = {};
    double tp_check_ms = 0;
    int tp_tries = 0;
    bool chain = false;                // a plan for another network of a cut this game already follows (3e)
    bool merged = false;               // her held set was made into this plan at once (3a)
} g_guest;
// issue #2 (3a): the host's newest plan and when it arrived (it stays open cut_follow_stream_s for her own held set)
struct LastPlan {
    bool have = false;
    R::CutPlanMsg m;
    double rx_ms = 0;
} g_lastplan;

// issue #2: the plan being followed is for the network her held set waits on
bool PlanIsHeld() noexcept {
    return g_relay.held && std::memcmp(g_guest.plan.net, g_relay.net, 16) == 0 && std::memcmp(g_guest.plan.play, g_relay.play, 16) == 0;
}
bool PlanForHeldPending() noexcept { return g_guest.on && PlanIsHeld(); }
// issue #2 (3a): her mission's set of a demo's play fact while the host's plan for that network is open (it arrived within
// cut_follow_stream_s and is not started here): made into that follow at once, no CUTASK and no waiting line. GuestStartTick
// then starts the network with the held set (her own copy, its play fact released at his plan): both play it linked. This is
// the host-first path after the pull: his CUTPLAN comes at his demo, her own set a second or two later.
bool MergeHeldIntoPlan(const storycat::DemoRow& d, int row, double now, const char* how) noexcept {
    if (!g_lastplan.have) return false;
    const scene::CutSync cs = scene::GetCutSync();
    const bool same_follow = g_guest.on && g_guest.plan.cut_no == g_lastplan.m.cut_no && std::memcmp(g_guest.plan.net, d.net, 16) == 0;
    R::CutRelayMergeIn mi;
    mi.plan = true;
    mi.same_net = std::memcmp(g_lastplan.m.net, d.net, 16) == 0 && std::memcmp(g_lastplan.m.play, d.play, 16) == 0;
    mi.started = same_follow && g_guest.started;
    mi.plan_rx_ms = g_lastplan.rx_ms;
    mi.now = now;
    mi.stream_s = g_cfg.stream_s;
    // 3b: his cut of that plan still runs (his answer 'he leads' to a CUTASK of hers): the plan is open whatever its age
    mi.plan_cut_on = cs.partner_cut && cs.partner_cut_no == g_lastplan.m.cut_no;
    if (!R::CutRelayMerge(mi)) return false;
    g_relay.ask_no = 0;  // no CUTASK: a late answer to an older one is not this hold's
    g_relay.answered = true;
    if (!same_follow) {  // its follow was held meanwhile (not startable in time) or replaced: opened again for the held set
        const R::CutPlanMsg m = g_lastplan.m;
        g_guest = GuestState{};
        g_guest.on = true;
        g_guest.plan = m;
    }
    g_guest.rx_ms = now;
    g_guest.next_try = 0;
    g_guest.merged = true;
    Log("[scene] cut relay: her mission set the play fact of %s (row %d): the host's plan for it (his cut #%u, %.1f s old) is here: made into his plan "
        "at once (%s)",
        d.name, row, g_lastplan.m.cut_no, (now - g_lastplan.rx_ms) / 1000.0, how);
    return true;
}
void Hold(const char* why) noexcept {
    char nt[40];
    Guid(g_guest.plan.net, nt, sizeof(nt));
    Log("[scene] cut follow: held: %s (network %s, host cut #%u; this game waits behind the host's cutscene as before)", why, nt, g_guest.plan.cut_no);
    if (PlanIsHeld()) {  // issue #2: her held set is made alone (RelayTick)
        static char s_why[220];
        std::snprintf(s_why, sizeof(s_why), "%s", why);
        g_relay.plan_failed = s_why;
    }
    g_guest.on = false;
}

R::CutNetHere HereOf(storyjump::CutHere h) noexcept {
    switch (h) {
        case storyjump::CutHere::present: return R::CutNetHere::present;
        case storyjump::CutHere::absent: return R::CutNetHere::absent;
        case storyjump::CutHere::never: return R::CutNetHere::never;
        case storyjump::CutHere::unknown: break;
    }
    return R::CutNetHere::unknown;
}

void GuestStartTick(double now) noexcept {
    if (now < g_guest.next_try) return;
    g_guest.next_try = now + R::kCutFollowRetryMs;
    // issue #2 (step 1): the teleport's landing, 0.6 s after it (run 20261207-093814's snap left her at z 502.59 and said ok)
    if (g_guest.tp_check_ms > 0 && now >= g_guest.tp_check_ms) {
        g_guest.tp_check_ms = 0;
        double p[3] = {};
        if (LocalPos(p) && !R::LandedOk(g_guest.tp_target[2], p[2])) {
            const double dz = p[2] - g_guest.tp_target[2];
            if (g_guest.tp_tries < 2) {
                ++g_guest.tp_tries;
                char m[200] = {};
                const bool ok = game::TeleportLocalPlayer(g_guest.tp_target[0], g_guest.tp_target[1], g_guest.tp_target[2], game::TeleportMode::place, m, sizeof(m));
                g_guest.tp_ms = now;
                g_guest.tp_check_ms = now + 600;
                Log("[scene] cut follow: the teleport left Sam at z %.2f (dz %.1f from the place's height): placed again: %s", p[2], dz, ok ? "ok" : m[0] ? m : "refused");
                return;
            }
            char b[160];
            std::snprintf(b, sizeof(b), "the teleport left Sam in the air (dz %.1f after %d placements)", dz, g_guest.tp_tries);
            return Hold(b);
        }
    }
    const scene::CutSync cs = scene::GetCutSync();
    R::CutFollowIn in;
    in.enabled = g_cfg.on;
    in.local_guest = g_cfg.role == 2;
    in.host_save = true;  // g_cfg.on needs it
    in.session = coop::Active() && coop::SessionRole() == 2;
    in.catalogued = storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play) >= 0;
    in.in_world = in.session && coop::WorldReady(nullptr);
    in.area_change = storyjump::FollowBusy() || coop::HostSaveIncoming() != nullptr;
    in.host_area = g_guest.plan.area == R::kNoArea ? -1 : g_guest.plan.area;
    in.local_area = cs.area == R::kNoArea ? -1 : cs.area;
    // issue #2: her own in-game cutscene before the held demo does not stop the host's plan for it; nor her own copy's lead-in
    // after the pull fired for the host's cut (her set is made into this plan when her mission comes to it: lead_in waits for
    // it), nor the cut she follows already (chain: a plan for the next network of that cut, 3e)
    const bool relay = PlanIsHeld();
    const bool lead_in = !relay && g_pull.fired_for != 0 && g_pull.fired_for == g_guest.plan.cut_no;
    in.local_cut = cs.kind != 0 && !relay && !lead_in && !g_guest.chain;
    const R::CutFollowVerdict v = R::CutFollowGate(in);
    if (v.step == R::CutFollowStep::held) return Hold(v.why);
    // round 35 puppet phase 2 (design-final 4.2): the host's boss-fight cutscene (missions 615 / 20615 / 20610) is never followed
    // here, in any boss mode: its network would set the mission's facts in her world. Held before anything moves Sam.
    if (const storycat::DemoRow* d = storycat::Demo(storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play))) {
        if (const int mission = R::BossFightCutMission(d->play_name)) {
            char t[200], b[260];
            R::BossFightCutText(d->name, mission, t, sizeof(t));
            std::snprintf(b, sizeof(b), "refused: %s", t);
            return Hold(b);
        }
    }
    // issue #2: cut_follow_stream_s while her own copy's lead-in runs or after a teleport (its scene streams in), else 3 s
    const double window_ms = lead_in || g_guest.tp_tried ? g_cfg.stream_s * 1000.0 : R::kCutFollowStartMs;
    const bool expired = R::CutFollowExpired(g_guest.rx_ms, g_guest.tp_ms, now, window_ms);
    auto wait = [&](const char* why) {
        if (expired) {
            char b[300];
            std::snprintf(b, sizeof(b), "not startable within %.0f s: %s", window_ms / 1000.0, why);
            return Hold(b);
        }
        std::snprintf(g_guest.wait_msg, sizeof(g_guest.wait_msg), "%s", why);
    };
    if (v.step == R::CutFollowStep::wait) {
        g_guest.wait_why = v.why;
        return wait(v.why);
    }
    if (lead_in) return wait("this game's own copy runs its lead-in (the pull fired for this cut): her mission's play fact set is made into this plan");
    // review fix: this game's own registry first (read only): nothing moves Sam or starts anything for a plan it cannot take
    char hmsg[220] = {}, smsg[200] = {};
    R::CutGoIn gi;
    gi.here = HereOf(storyjump::FollowCutsceneHere(g_guest.plan.net, g_guest.plan.play, hmsg, sizeof(hmsg)));
    gi.tried = g_guest.tp_tried;
    double org[3] = {};
    if (gi.here == R::CutNetHere::absent) {
        gi.scene_known = storyjump::FollowCutsceneScene(g_guest.plan.net, g_guest.plan.play, org, &gi.radius_m, smsg, sizeof(smsg));
        double p[3] = {};
        if (gi.scene_known && LocalPos(p)) gi.dist_m = std::hypot(p[0] - org[0], p[1] - org[1]);
    }
    const R::CutGoOut go = R::CutFollowNext(gi);
    char b[460];
    switch (go.go) {
        case R::CutGo::hold:
            // issue #2: her own copy of it runs already (her trigger, the pull, a chained demo of her own): nothing to start
            if (gi.here == R::CutNetHere::never && (g_guest.chain || cs.kind != 0)) {
                const storycat::DemoRow* dr = storycat::Demo(storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play));
                Log("[scene] cut follow: the host's plan for his cut #%u names %s, which this game already plays (its own copy): nothing to start (%s)",
                    g_guest.plan.cut_no, dr ? dr->name : "?", hmsg);
                g_guest.on = false;
                return;
            }
            std::snprintf(b, sizeof(b), "%s: %s%s%s", go.why, hmsg, smsg[0] ? "; " : "", smsg);
            return Hold(b);
        case R::CutGo::wait:
            std::snprintf(b, sizeof(b), "%s: %s", go.why, hmsg);
            return wait(b);
        case R::CutGo::teleport: {
            // issue #2 (step 1): place mode at a known height, never the snap from z 500 (run 20261207-093814 left her in the air at
            // z 502.59). Near the host where his cutscene began: 4 m back from his trigger place along his heading (outside its
            // edge: her own trigger is the pull's business), else his position in the plan; never his in-cutscene Sam's later moves.
            // The game streams the scene in around it.
            g_guest.tp_tried = true;
            const char* src = "the host's position in his plan";
            for (int k = 0; k < 3; ++k) g_guest.tp_target[k] = g_guest.plan.pos[k];
            if (g_pull.place_ok && g_pull.partner_cut == g_guest.plan.cut_no) {
                const R::CutPullPlaceOut& pl = g_pull.place;
                g_guest.tp_target[0] = pl.pos[0] - pl.face[0] * 4.0;
                g_guest.tp_target[1] = pl.pos[1] - pl.face[1] * 4.0;
                g_guest.tp_target[2] = pl.pos[2];
                src = "4 m behind the host's trigger place";
            }
            char m[200] = {};
            const bool ok = game::TeleportLocalPlayer(g_guest.tp_target[0], g_guest.tp_target[1], g_guest.tp_target[2], game::TeleportMode::place, m, sizeof(m));
            g_guest.tp_ms = now;
            g_guest.next_try = now + 500;
            g_guest.tp_tries = 1;
            g_guest.tp_check_ms = ok ? now + 600 : 0;
            Log("[scene] cut follow: teleported %s (%.1f %.1f %.1f; the scene of the host's cutscene: %s; %.0f m away) for it to stream in: %s", src,
                g_guest.tp_target[0], g_guest.tp_target[1], g_guest.tp_target[2], smsg, gi.dist_m, ok ? "ok" : m[0] ? m : "refused");
            return;
        }
        case R::CutGo::start: break;
    }
    char how[96] = {}, msg[260] = {};
    cutdiff::BeforeStart(now, g_guest.plan.cut_no);  // round 39 G47: her game before the scene (once per cut)
    const storyjump::CutStart r =
        storyjump::FollowCutscene(now, g_guest.plan.net, g_guest.plan.play, how, sizeof(how), msg, sizeof(msg), relay ? &g_relay.set : nullptr);
    char nt[40];
    Guid(g_guest.plan.net, nt, sizeof(nt));
    if (r == storyjump::CutStart::started) {
        // D5 i: the network runs from now; the game's flags rise ~30 ms later (run 20261207-153649). Sam from this frame.
        sync::ForceCutscene(kForceCutMs, "the follow start of the host's cutscene");
        if (relay) EndHold();  // her set is made (FollowCutscene); out of the armed table
        g_followed.Add(storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play), coop::LocalWorldSerial());  // 3d
        g_guest.started = true;
        g_guest.started_ms = now;
        g_guest.started_cut_no = g_guest.plan.cut_no;
        g_guest.gate_counts = gate::Ok();
        g_guest.otgc_write0 = g_guest.gate_counts ? gate::GetCounts().otgc_write : 0;
        Log("[scene] cut follow: this game starts the same network %s (%s): %s", nt, how, msg);
        const storycat::DemoRow* dr = storycat::Demo(storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play));
        cutdiff::Started(now, g_guest.plan.cut_no, dr ? dr->name : nullptr);
        return;
    }
    if (r == storyjump::CutStart::refused) return Hold(msg);
    wait(msg);
}

void GuestPlayTick(double now) noexcept {
    const scene::CutSync cs = scene::GetCutSync();
    const bool running = storyjump::FollowCutsceneRunning();
    if (running) g_guest.watched = true;
    if (!running && cs.kind == 0 && now - g_guest.started_ms > 2000) {
        char w[96];
        if (g_guest.gate_counts) std::snprintf(w, sizeof(w), "%u OTGC write requests while it ran", gate::GetCounts().otgc_write - g_guest.otgc_write0);
        else std::snprintf(w, sizeof(w), "OTGC write requests not counted (the online gate is not in)");
        Log("[scene] cut follow: the followed cutscene is over here (host cut #%u; at most %u frames behind the host; %s); this game stays where it ended",
            g_guest.plan.cut_no, g_guest.max_behind, w);
        g_guest.on = false;
        cutdiff::Ended(now, g_guest.plan.cut_no);  // round 39 G47: the end diff, the wide lock, the 30 s diff
        return;
    }
    if (now - g_guest.started_ms > 600000) {  // a cutscene of ours never outlasts 10 min: stop watching
        Log("[scene] cut follow: no end within 10 min: the follow ends");
        g_guest.on = false;
        cutdiff::Ended(now, g_guest.plan.cut_no);
        return;
    }
    if (!cs.kind || !cs.bound) return;
    R::CatchUpIn c;
    c.linked = cs.linked;
    c.partner_fresh = cs.partner_cut;
    const bool host_paused = (cs.partner_flags & R::kFlagPaused) != 0;
    c.paused = cs.pause_open || host_paused;
    c.now = now;
    c.linked_ms = cs.linked_ms;
    c.last_seek_ms = g_guest.last_drift_ms;
    c.local_frame = cs.frame;
    c.local_stop = cs.stop;
    c.host_frame = R::HostFrameNow(cs.partner_frame, cs.partner_rx_ms, now, host_paused);
    const R::CatchUpOut o = R::CatchUp(c);
    if (!o.seek) return;
    if (o.behind > g_guest.max_behind) g_guest.max_behind = o.behind;
    // review fix: the drift is logged only (every 10 s at most). The seek-all 0x1424AE820 is no frame seek: it runs the event
    // tracks' +0x80 at a frame and never sets the playhead (+0x378), so calling it on a sequence not being skipped is unsafe.
    if (g_guest.last_drift_ms > 0 && now - g_guest.last_drift_ms < R::kCatchUpLogMs) return;
    g_guest.last_drift_ms = now;
    ++g_guest.drift_logs;
    Log("[scene] cut follow: %u frames behind the host (frame %u, host %u): no catch-up (no frame seek is known)", o.behind, cs.frame, c.host_frame);
}


// ---------------------------------------------------------------- issue #2: the pull (both roles, game thread)
void TrailTick(double now) noexcept {
    if (now < g_pull.next_sample) return;
    g_pull.next_sample = now + 50;  // at most 20 Hz
    double p[3] = {};
    float yaw = 0;
    bool riding = false;
    double rx = 0;
    if (!sync::PartnerNewestPose(p, &yaw, &riding, &rx) || rx <= g_pull.last_rx) return;
    g_pull.last_rx = rx;
    PoseSample& s = g_pull.trail[g_pull.head];
    s.rx = rx;
    for (int k = 0; k < 3; ++k) s.p[k] = p[k];
    s.yaw = yaw;
    g_pull.head = (g_pull.head + 1) % kTrail;
    if (g_pull.n < kTrail) ++g_pull.n;
}
// The newest sample that arrived at or before `at` (nullptr: none).
const PoseSample* TrailAt(double at) noexcept {
    const PoseSample* best = nullptr;
    for (int i = 0; i < g_pull.n; ++i) {
        const PoseSample& s = g_pull.trail[i];
        if (s.rx <= at && (!best || s.rx > best->rx)) best = &s;
    }
    return best;
}
const char* PartnerWord() noexcept { return g_cfg.role == 1 ? "the guest" : "the host"; }
// What the pull is for, for its lines: "the host's cut #3" / "CUTASK #1 (cs00_s00200, row 1)".
const char* PullWhat() noexcept {
    static char s[120];
    if (g_pull.from_ask) std::snprintf(s, sizeof(s), "CUTASK #%u (%s, row %d)", g_pull.ask_no, RowName(g_pull.ask_row), g_pull.ask_row);
    else std::snprintf(s, sizeof(s), "%s's cut #%u", g_cfg.role == 1 ? "the guest" : "the host", g_pull.for_cut);
    return s;
}
// Sam's position and facing (his forward row) now, for the way back.
bool LocalPose(double (&pos)[3], double (&face)[2]) noexcept {
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return false;
    float rot[3][3] = {};
    if (!mem::Read(reinterpret_cast<std::uintptr_t>(e) + kEntPos, pos, 3 * sizeof(double)) ||
        !mem::Read(reinterpret_cast<std::uintptr_t>(e) + game::entity_off::kRotation, rot, sizeof(rot)))
        return false;
    const double n = std::hypot(static_cast<double>(rot[1][0]), static_cast<double>(rot[1][1]));
    face[0] = n > 1e-3 ? rot[1][0] / n : 0;
    face[1] = n > 1e-3 ? rot[1][1] / n : 1;
    return true;
}

void PullStartGating(double now, double from, double give_up_ms) noexcept {
    g_pull.st = PullSt::gating;
    g_pull.gate_from = from;
    g_pull.give_up_ms = give_up_ms;
    g_pull.next_try = now;
    g_pull.last_why = nullptr;
    // review fix: the world the pull is for (a fallback pull may wait up to cut_relay_wait_s): a load meanwhile ends it
    g_pull.world = coop::LocalWorldSerial();
}

// The partner's cut began (a new cut number, or its CUT kind 0 -> non-zero): its trigger place from the trail; a pull for it.
void PartnerBegin(const scene::CutSync& cs, double now) noexcept {
    g_pull.partner_cut = cs.partner_cut_no;
    g_pull.partner_kind = cs.partner_kind;
    g_pull.partner_begin = cs.partner_since_ms > 0 && cs.partner_since_ms <= now ? cs.partner_since_ms : now;
    g_pull.partner_end = 0;
    const PoseSample* b = TrailAt(g_pull.partner_begin + 100);
    g_pull.place_ok = b && g_pull.partner_begin - b->rx <= R::kCutPullPoseMs;
    if (g_pull.place_ok) {
        const PoseSample* before = TrailAt(b->rx - R::kCutPullHeadingMs);
        g_pull.place = R::CutPullPlace(b->p, before ? before->p : b->p, before != nullptr, b->yaw, g_cfg.pull_lead_m);
        Log("[scene] cut pull: %s's cut #%u (kind %d) began at %.2f %.2f %.2f, heading %.2f %.2f (%s; its pose %.0f ms before the begin): its trigger "
            "place %.2f %.2f %.2f",
            PartnerWord(), g_pull.partner_cut, g_pull.partner_kind, b->p[0], b->p[1], b->p[2], g_pull.place.face[0], g_pull.place.face[1],
            g_pull.place.from_move ? "its move over the last second" : "its facing", g_pull.partner_begin - b->rx, g_pull.place.pos[0], g_pull.place.pos[1],
            g_pull.place.pos[2]);
    } else {
        Log("[scene] cut pull: %s's cut #%u (kind %d) began; its place is not known (no pose of its within %.1f s of the begin)", PartnerWord(),
            g_pull.partner_cut, g_pull.partner_kind, R::kCutPullPoseMs / 1000.0);
    }
    if (g_pull.st == PullSt::placed || g_pull.st == PullSt::going_back) return;  // a pull under way is not replaced
    g_pull.from_ask = false;
    g_pull.for_cut = g_pull.partner_cut;
    g_pull.target = g_pull.place;
    g_pull.target_src = "its cut's begin";
    PullStartGating(now, g_pull.partner_begin, R::kCutPullRetryMs);
}

void PullBack(double now) noexcept {
    g_pull.st = PullSt::going_back;
    g_pull.back_tries = 0;
    g_pull.back_next = now;
}

void PullGateTick(const scene::CutSync& cs, double now) noexcept {
    if (now < g_pull.next_try) return;
    g_pull.next_try = now + R::kCutPullTryMs;
    // review fix: its target is a place in the world it began in; after a load (a reload, a death's, another save) it means nothing
    if (coop::LocalWorldSerial() != g_pull.world) {
        Log("[scene] cut pull: not for %s: this game's world changed while it waited (a load)", PullWhat());
        g_pull.st = PullSt::idle;
        return;
    }
    std::uint64_t cur = 0, req = 0;
    game::ReadGameState(&cur, &req);
    const std::uint64_t gs = cur | req;
    constexpr std::uint64_t kDown = R::kGsKnotSpace | R::kGsGameOver | R::kGsFaint | R::kGsSubspace | R::kGsStaySubspace;
    constexpr std::uint64_t kBoss = R::kGsBossBattle | R::kGsHiggsFight;
    R::CutPullIn in;
    in.enabled = true;
    in.session = coop::Active() && coop::SessionRole() == g_cfg.role && coop::WorldReady(nullptr);
    in.link_up = cs.link_up;
    in.from_ask = g_pull.from_ask;
    in.partner_kind = g_pull.partner_kind;
    in.partner_follows = !g_pull.from_ask && g_pull.own_begin > 0 && g_pull.own_begin < g_pull.partner_begin &&
                         (g_pull.own_kind != 0 || g_pull.partner_begin - g_pull.own_end < R::kCutPullFollowMs);
    // the host's fallback: her kind 1 began after the ask (she plays it alone: her hold ended)
    in.released = g_pull.from_ask && cs.partner_cut && cs.partner_kind == 1 && cs.partner_since_ms > g_pull.gate_from;
    in.partner_down = g_cfg.role == 2 ? cs.host_down || (cs.host_gs & kDown) != 0 : cs.guest_down;
    in.partner_boss = g_cfg.role == 2 && (cs.host_gs & kBoss) != 0;
    if (g_pull.from_ask)
        if (const storycat::DemoRow* dr = storycat::Demo(g_pull.ask_row)) in.partner_boss = in.partner_boss || R::BossFightCutMission(dr->play_name) != 0;
    in.partner_room = cs.partner_cut && (cs.partner_flags & R::kFlagInRoom) != 0;
    in.partner_area = R::CutPullPartnerArea(g_cfg.role, cs.host_area, g_pull.from_ask, g_pull.ask_area, cs.guest_area);
    in.local_area = cs.area == R::kNoArea ? -1 : cs.area;
    in.place_ok = g_pull.from_ask || g_pull.place_ok;
    double p[3] = {};
    if (LocalPos(p)) {
        const R::CutPullPlaceOut& t = g_pull.target;
        in.dist_m = std::sqrt((p[0] - t.pos[0]) * (p[0] - t.pos[0]) + (p[1] - t.pos[1]) * (p[1] - t.pos[1]) + (p[2] - t.pos[2]) * (p[2] - t.pos[2]));
    }
    in.max_m = g_cfg.pull_max_m;
    if (g_pull.from_ask) {
        const storycat::DemoRow* dr = storycat::Demo(g_pull.ask_row);
        const storyrules::Summary s = story::GetSummary();
        in.mission = R::MissionInProgress(dr ? R::DemoMissionId(dr->play_name) : 0, s.valid, s.progress_id, s.progress_count, storyrules::Summary::kMaxProgress);
    }
    in.local_cut = cs.kind != 0;
    in.relay_held = g_cfg.role == 2 && (g_relay.held || g_guest.on || storyjump::FollowCutsceneRunning());
    in.local_boss = (gs & kBoss) != 0;
    in.local_down = (gs & kDown) != 0;
    in.area_change = (gs & R::kGsAreaChanging) != 0 || storyjump::FollowBusy() || coop::HostSaveIncoming() != nullptr;
    in.carried = ride::Carried();
    char pg[120] = {};
    in.placement = game::PlacementGate(pg, sizeof(pg));
    in.age_ms = now - g_pull.gate_from;
    in.give_up_ms = g_pull.give_up_ms;
    const R::CutPullVerdict v = R::CutPullGate(in);
    if (v.step == R::PullStep::wait) {
        if (v.why != g_pull.last_why) {
            g_pull.last_why = v.why;
            Log("[scene] cut pull: waiting for %s: %s%s%s", PullWhat(), v.why, pg[0] ? " (" : "", pg[0] ? pg : "");
        }
        return;
    }
    if (v.step == R::PullStep::no) {
        Log("[scene] cut pull: not for %s: %s%s", PullWhat(), v.why,
            g_pull.from_ask ? "; she waits as before" : in.age_ms > in.give_up_ms ? " (given up)" : "");
        g_pull.st = PullSt::idle;
        return;
    }
    // go: where Sam is now, for the way back
    g_pull.saved_ok = LocalPose(g_pull.saved, g_pull.saved_face);
    const R::CutPullPlaceOut& t = g_pull.target;
    char m[200] = {};
    const bool ok = game::TeleportLocalPlayerFacing(t.pos[0], t.pos[1], t.pos[2], t.face[0], t.face[1], game::TeleportMode::place, m, sizeof(m));
    if (!ok) {  // a refusal (the rate limit, a state the gate did not see) is transient: tried again at 1 Hz until given up
        static const char* const kRefused = "the teleport was refused";
        if (g_pull.last_why != kRefused) Log("[scene] cut pull: waiting for %s: the teleport was refused (%s)", PullWhat(), m[0] ? m : "?");
        g_pull.last_why = kRefused;
        if (in.age_ms > in.give_up_ms) {
            Log("[scene] cut pull: not for %s: the teleport was refused (given up)", PullWhat());
            g_pull.st = PullSt::idle;
        }
        return;
    }
    // Character choice D5 i: the game raises its cutscene flags ~0.1 s after the pull (run 20261207-155359); in this frame Sam is
    // already at the trigger place. Either player may be Fragile: Sam shown and the partner body hidden from now.
    sync::ForceCutscene(kForceCutMs, "the pull to the partner's cutscene");
    g_pull.st = PullSt::placed;
    g_pull.placed_ms = now;
    g_pull.land_check_ms = now + 600;
    g_pull.land_tries = 1;
    g_pull.world = coop::LocalWorldSerial();
    g_pull.dist_m = in.dist_m;
    ++g_pull.pulls;
    const bool q = nativeui::Post("Joining your partner's cutscene");
    Log("[scene] cut pull: %s: teleported to its trigger place (%.2f %.2f %.2f, %.0f m from here, heading %.2f %.2f, from %s): %s; the info-log line %s",
        PullWhat(), t.pos[0], t.pos[1], t.pos[2], in.dist_m, t.face[0], t.face[1], g_pull.target_src, m,
        q ? "is queued" : nativeui::Enabled() ? "was NOT queued (the queue is full)" : "is log only (the native notices are off)");
}

void PullWatchTick(const scene::CutSync& cs, double now) noexcept {
    if (coop::LocalWorldSerial() != g_pull.world || !coop::Active()) {
        Log("[scene] cut pull: %s: this game's world changed under the pull (a load): it ends here, Sam is not put back", PullWhat());
        g_pull.st = PullSt::idle;
        return;
    }
    const R::PullWatch w = R::CutPullWatch(now, g_pull.placed_ms, g_cfg.pull_fire_s, g_pull.dist_m, cs.kind != 0);
    if (w == R::PullWatch::fired) {
        ++g_pull.fired;
        g_pull.fired_for = g_pull.from_ask ? g_pull.partner_cut : g_pull.for_cut;
        g_pull.fired_ms = now;
        g_pull.fired_own_cut = cs.cut_no;
        Log("[scene] cut pull: %s: this game's own trigger fired at its place: cut #%u kind %d after %.1f s", PullWhat(), cs.cut_no, cs.kind,
            (now - g_pull.placed_ms) / 1000.0);
        g_pull.st = PullSt::idle;
        return;
    }
    if (g_pull.land_check_ms > 0 && now >= g_pull.land_check_ms) {
        g_pull.land_check_ms = 0;
        double p[3] = {};
        if (LocalPos(p) && !R::LandedOk(g_pull.target.pos[2], p[2])) {
            const R::CutPullPlaceOut& t = g_pull.target;
            if (g_pull.land_tries < 2) {
                ++g_pull.land_tries;
                char m[200] = {};
                const bool ok = game::TeleportLocalPlayerFacing(t.pos[0], t.pos[1], t.pos[2], t.face[0], t.face[1], game::TeleportMode::place, m, sizeof(m));
                g_pull.land_check_ms = now + 600;
                Log("[scene] cut pull: %s: Sam landed at z %.2f (dz %.1f from the place's height): placed again: %s", PullWhat(), p[2], p[2] - t.pos[2],
                    ok ? "ok" : m[0] ? m : "refused");
                return;
            }
            Log("[scene] cut pull: %s: Sam did not land at the place (z %.2f, dz %.1f after 2 placements): back where he was", PullWhat(), p[2], p[2] - t.pos[2]);
            return PullBack(now);
        }
    }
    if (w == R::PullWatch::back) {
        Log("[scene] cut pull: %s: no cutscene of this game's own began within %.0f s at its place: back where %s was%s", PullWhat(),
            (now - g_pull.placed_ms) / 1000.0, g_cfg.role == 1 ? "he" : "she", g_pull.from_ask ? "; she waits as before" : "");
        PullBack(now);
    }
}

void PullBackTick(const scene::CutSync& cs, double now) noexcept {
    if (now < g_pull.back_next) return;
    if (!g_pull.saved_ok || coop::LocalWorldSerial() != g_pull.world) {
        Log("[scene] cut pull: the place before the pull is not known any more: Sam stays");
        g_pull.st = PullSt::idle;
        return;
    }
    if (cs.kind != 0) {  // a cutscene of its own began meanwhile (late): it is the game's now
        Log("[scene] cut pull: a cutscene began here (cut #%u kind %d) before the way back: Sam stays", cs.cut_no, cs.kind);
        g_pull.st = PullSt::idle;
        return;
    }
    char m[200] = {};
    const bool ok = game::TeleportLocalPlayerFacing(g_pull.saved[0], g_pull.saved[1], g_pull.saved[2], g_pull.saved_face[0], g_pull.saved_face[1],
                                                    game::TeleportMode::place, m, sizeof(m));
    if (ok) {
        ++g_pull.backs;
        Log("[scene] cut pull: back at %.2f %.2f %.2f: %s", g_pull.saved[0], g_pull.saved[1], g_pull.saved[2], m);
        g_pull.st = PullSt::idle;
        return;
    }
    if (++g_pull.back_tries >= 6) {
        Log("[scene] cut pull: the way back was refused %d times (%s): Sam stays at the partner's place", g_pull.back_tries, m[0] ? m : "?");
        g_pull.st = PullSt::idle;
        return;
    }
    g_pull.back_next = now + 1000;
}

// Review fix: cut numbers restart at 1 in a new partner process (the host's game restarted and she joined again), so a cut
// number kept from the last link session could match a new one: NewHold would wait for a plan that never comes (no CUTASK),
// GuestStartTick would take the new cut for the pull's lead-in, MergeHeldIntoPlan would reopen an old plan. On each new link
// session the partner's cut state is forgotten (the counters stay). A pull still waiting for the old partner's cut ends; one
// that placed Sam goes back (its cut belongs to the old session); a way back under way goes on.
void NewLinkSessionTick(double now) noexcept {
    static std::uint32_t s_gen = 0;
    const std::uint32_t gen = link::Generation();
    if (gen == s_gen) return;
    const bool first = s_gen == 0;
    s_gen = gen;
    if (first) return;  // the first session: nothing kept from before
    const bool had = g_pull.fired_for != 0 || g_pull.partner_cut != 0 || g_lastplan.have || g_guest.started_cut_no != 0;
    const PullSt st = g_pull.st;
    g_pull.n = g_pull.head = 0;
    g_pull.last_rx = g_pull.next_sample = 0;
    g_pull.partner_on = false;
    g_pull.partner_cut = 0;
    g_pull.partner_kind = 0;
    g_pull.partner_begin = g_pull.partner_end = 0;
    g_pull.place_ok = false;
    g_pull.fired_for = g_pull.fired_own_cut = 0;
    g_pull.fired_ms = 0;
    g_lastplan = LastPlan{};
    if (!g_guest.on) g_guest.started_cut_no = 0;
    if (had || st != PullSt::idle)
        Log("[scene] cut pull: a new link session: the partner's cut state is forgotten (its cut numbers start again)%s",
            st == PullSt::gating ? "; the pull waiting for its cut ends" : st == PullSt::placed ? "; Sam goes back from the pull's place" : "");
    if (st == PullSt::gating) g_pull.st = PullSt::idle;
    else if (st == PullSt::placed) PullBack(now);
}

void PullTick(double now) noexcept {
    if (!g_cfg.pull) return;
    const scene::CutSync cs = scene::GetCutSync();
    TrailTick(now);
    // this game's own cut
    if (cs.kind != 0 && (g_pull.own_kind == 0 || cs.cut_no != g_pull.own_cut)) {
        g_pull.own_cut = cs.cut_no;
        g_pull.own_begin = cs.begin_ms > 0 ? cs.begin_ms : now;
    }
    if (cs.kind == 0 && g_pull.own_kind != 0) g_pull.own_end = now;
    g_pull.own_kind = cs.kind;
    // the partner's
    if (cs.partner_cut && (!g_pull.partner_on || cs.partner_cut_no != g_pull.partner_cut)) PartnerBegin(cs, now);
    if (!cs.partner_cut && g_pull.partner_on) g_pull.partner_end = now;
    g_pull.partner_on = cs.partner_cut;
    switch (g_pull.st) {
        case PullSt::idle: return;
        case PullSt::gating: return PullGateTick(cs, now);
        case PullSt::placed: return PullWatchTick(cs, now);
        case PullSt::going_back: return PullBackTick(cs, now);
    }
}

// The host's fallback (critique-i2a): her trigger is held (CUTASK, answered wait) and no pull of his ran for her cut: one now,
// at her cut's begin place when the ask belongs to that cut (CutPullLink), else at her position in the ask. Tried until her
// hold could end (cut_relay_wait_s less 15 s).
void PullFromAsk(const R::CutAskMsg& m, int row, double now) noexcept {
    // a pull at her cut's begin still waiting (a menu, say) is taken over: it would give up kCutPullRetryMs after her begin, a few
    // seconds after this ask, while her hold waits up to cut_relay_wait_s
    if (!g_cfg.pull || g_cfg.role != 1 || (g_pull.st != PullSt::idle && g_pull.st != PullSt::gating)) return;
    if (g_pull.fired_for != 0 && g_pull.fired_for == g_pull.partner_cut && now - g_pull.fired_ms < 60000) return;  // fired for her cut already
    if (g_pull.st == PullSt::gating) Log("[scene] cut pull: %s: the pull for it is taken over by CUTASK #%u", PullWhat(), m.ask_no);
    g_pull.from_ask = true;
    g_pull.ask_no = m.ask_no;
    g_pull.ask_row = row;
    g_pull.ask_area = m.area == R::kNoArea ? -1 : m.area;
    const bool link = g_pull.place_ok && R::CutPullLink(now, g_pull.partner_begin, g_pull.partner_end, g_pull.partner_on);
    if (link) {
        g_pull.target = g_pull.place;
        g_pull.target_src = "her cut's begin";
    } else {
        double before[3] = {}, at[3] = {m.pos[0], m.pos[1], m.pos[2]};
        float yaw = 0;
        if (const PoseSample* s = TrailAt(now)) yaw = s->yaw;
        g_pull.target = R::CutPullPlace(at, before, false, yaw, 0);
        g_pull.target_src = "her position at the hold";
    }
    const double give_up = g_cfg.relay_wait_s > 0 ? (std::max)(10000.0, (g_cfg.relay_wait_s - 15) * 1000.0) : 60000.0;
    Log("[scene] cut pull: %s: a pull to %s (%.2f %.2f %.2f)", PullWhat(), g_pull.target_src, g_pull.target.pos[0], g_pull.target.pos[1], g_pull.target.pos[2]);
    PullStartGating(now, now, give_up);
}
}  // namespace

// issue #2: the guest's bool set detour (story_jump's checks first: they read the prologue the detour patches).
void InstallRelay() noexcept {
    if (!g_cfg.relay) {
        Log("[scene] cut relay off (cut_relay=0): her own demo triggers play alone");
        return;
    }
    storyjump::CheckNow();
    if (!storyjump::PlayFactStepOk() || !mem::CodeMatches(A(kBoolSet), kBoolSetSig)) {
        Log("[scene] cut relay off (guest): the FactDatabase bool set 0x141AFD260 byte check failed (or the play fact step is off)");
        return;
    }
    g_global_ok = mem::Read(storyjump::GlobalFactCtx(), g_global_guid, 16);
    if (!g_global_ok) {
        Log("[scene] cut relay off (guest): the Global fact context GUID at 0x1448887B0 is unreadable");
        return;
    }
    void* t = reinterpret_cast<void*>(A(kBoolSet));
    MH_STATUS s = MH_CreateHook(t, reinterpret_cast<void*>(&H_boolset), reinterpret_cast<void**>(&o_boolset));
    if (s == MH_OK) s = MH_EnableHook(t);
    if (s != MH_OK) {
        MH_DisableHook(t);
        MH_RemoveHook(t);
        Log("[scene] cut relay off (guest): the bool set detour did not go in (%s)", MH_StatusToString(s));
        return;
    }
    g_relay.hooked = true;
    Log("[scene] cut relay on (guest: the FactDatabase bool set detour in; her mission's set of a waiting demo network's play fact is "
        "held for the host's CUTPLAN, up to %d s%s)",
        g_cfg.relay_wait_s, g_cfg.relay_wait_s ? "" : ": no timeout");
}

void Install(const Config& cfg) noexcept {
    if (g_installed) return;
    g_installed = true;
    g_cfg.role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_cfg.on = (g_cfg.role == 1 || g_cfg.role == 2) && cfg.host_save && cfg.cutscene_sync && cfg.cut_follow;
    g_cfg.relay = cfg.cut_relay;
    g_cfg.relay_wait_s = cfg.cut_relay_wait_s;
    g_cfg.pull = g_cfg.on && cfg.cut_pull;
    g_cfg.pull_fire_s = cfg.cut_pull_fire_s;
    g_cfg.pull_lead_m = cfg.cut_pull_lead_m;
    g_cfg.pull_max_m = cfg.cut_pull_max_m;
    g_cfg.stream_s = cfg.cut_follow_stream_s;
    if (!g_cfg.on) {
        if (g_cfg.role == 1 || g_cfg.role == 2)
            Log("[scene] cut follow off (%s)", !cfg.host_save ? "host_save=0" : !cfg.cutscene_sync ? "cutscene_sync=0" : "cut_follow=0");
        return;
    }
    // issue #2: the pull (both roles; game memory: the teleport's own checks, the partner's poses and CUTs only)
    if (g_cfg.pull)
        Log("[scene] cut pull on (%s: when %s's story cutscene begins, this game's Sam is put at its trigger place, %.2f m on along its heading, "
            "and its own trigger plays its own copy; back where he was after %d s if none begins%s)",
            g_cfg.role == 1 ? "host" : "guest", g_cfg.role == 1 ? "the guest" : "the host", g_cfg.pull_lead_m, g_cfg.pull_fire_s,
            g_cfg.pull_max_m > 0 ? "; not from farther than cut_pull_max_m" : "");
    else
        Log("[scene] cut pull off (cut_pull=0): nobody is moved for a cutscene");
    if (g_cfg.role == 2) {
        Log("[scene] cut follow on (guest: the host's CUTPLAN starts the same network here)");
        cutdiff::Install(cfg);  // round 39 G47 (after storylock::Install: dllmain)
        InstallRelay();
        return;
    }
    // story_jump checks these two prologues before it calls them: its checks run now, before the detours patch them
    storyjump::CheckNow();
    const char* bad = !mem::CodeMatches(A(kNotifyStart), kNotifySig)  ? "DSNotifyStartSequence 0x1433CA200"
                      : !mem::CodeMatches(A(kNetStart), kNetStartSig) ? "SequenceNetwork Start 0x1424E8520"
                                                                       : nullptr;
    if (bad) {
        Log("[scene] cut follow off (host): %s byte check failed", bad);
        g_cfg.on = false;
        return;
    }
    void* t1 = reinterpret_cast<void*>(A(kNotifyStart));
    void* t2 = reinterpret_cast<void*>(A(kNetStart));
    MH_STATUS s = MH_CreateHook(t1, reinterpret_cast<void*>(&H_notify), reinterpret_cast<void**>(&o_notify));
    if (s == MH_OK) s = MH_CreateHook(t2, reinterpret_cast<void*>(&H_start), reinterpret_cast<void**>(&o_start));
    if (s == MH_OK) s = MH_EnableHook(t1);
    if (s == MH_OK) s = MH_EnableHook(t2);
    if (s != MH_OK) {
        MH_DisableHook(t1);
        MH_DisableHook(t2);
        MH_RemoveHook(t1);
        MH_RemoveHook(t2);
        Log("[scene] cut follow off (host): the detours did not go in (%s)", MH_StatusToString(s));
        g_cfg.on = false;
        return;
    }
    g_cfg.host_hooks = true;
    Log("[scene] cut follow on (host: the DSNotifyStartSequence / network Start detours in; a CUTPLAN for each cutscene that a network start begins; "
        "cut relay %s)",
        g_cfg.relay ? "on: the guest's held triggers are answered, read only" : "off (cut_relay=0)");
}

void Tick(double now_ms) noexcept {
    if (!g_cfg.on) return;
    NewLinkSessionTick(now_ms);  // review fix: the partner's cut numbers of an older link session are forgotten
    PullTick(now_ms);  // issue #2: the pull, both roles
    if (g_cfg.role == 1) {
        if (g_cfg.host_hooks) {
            storyjump::HostWatchPlayFacts(now_ms);  // the mission's own play facts (no Start: the detours never see them)
            HostTick(now_ms);
        }
        return;
    }
    // the followed cutscene's watch (once a frame; scene_sync's section follow may run it too). Review fix: also while a run
    // goes on after its plan was replaced or held (its play fact back, its end), not only while a plan is followed
    if (g_relay.hooked) RelayTick(now_ms);  // issue #2: her held trigger (before the plan's start: it may make the held set)
    if (g_guest.on || storyjump::FollowCutsceneRunning()) storyjump::FollowTick(now_ms);
    cutdiff::Tick(now_ms);  // round 39 G47: the 30 s diff after a followed cutscene, the wide lock's end
    if (!g_guest.on) return;
    if (!g_guest.started) GuestStartTick(now_ms);
    else GuestPlayTick(now_ms);
}

void OnPlan(const scenerules::CutPlanMsg& m, double now_ms) noexcept {
    if (!g_cfg.on || g_cfg.role != 2) return;
    char nt[40], pt[40];
    R::GuidText(m.net, nt, sizeof(nt));
    R::GuidText(m.play, pt, sizeof(pt));
    if (g_guest.on && g_guest.plan.cut_no == m.cut_no && std::memcmp(g_guest.plan.net, m.net, 16) == 0) return;  // a repeat
    if (g_guest.on && !g_guest.started) Log("[scene] cut follow: the host's plan for cut #%u is replaced by its next", g_guest.plan.cut_no);
    // issue #2 (3e): the next network of a cut this game follows already (the host plans each network of a cut once)
    const bool chain = g_guest.started_cut_no == m.cut_no && g_guest.started_cut_no != 0;
    Log("[scene] cut follow: the host plays network %s (%s%s%s) as its cut #%u in area %u%s", nt, R::PlanKindName(m.kind), m.kind == R::kPlanFact ? " " : "",
        m.kind == R::kPlanFact ? pt : "", m.cut_no, static_cast<unsigned>(m.area), chain ? " (the next network of the cut this game follows)" : "");
    g_lastplan.have = true;  // issue #2 (3a): open for her own held set for cut_follow_stream_s
    g_lastplan.m = m;
    g_lastplan.rx_ms = now_ms;
    const std::uint32_t started_cut = g_guest.started_cut_no;
    g_guest = GuestState{};
    g_guest.on = true;
    g_guest.plan = m;
    g_guest.rx_ms = now_ms;
    g_guest.chain = chain;
    if (chain) g_guest.started_cut_no = started_cut;  // the linked window stays the followed cut's
    // issue #2 (3a): her held set already waits on this network (her CUTASK went out before his plan): it is made at its start
    if (g_relay.held && PlanIsHeld()) g_guest.merged = true;
}

void OnAsk(const scenerules::CutAskMsg& m, double now_ms) noexcept {
    if (g_cfg.role != 1) return;
    const scene::CutSync cs = scene::GetCutSync();
    const int row = storycat::FindDemoNet(m.net, m.play);
    const storycat::DemoRow* d = storycat::Demo(row);
    R::CutAskIn ai;
    ai.enabled = g_cfg.on && g_cfg.host_hooks && g_cfg.relay;
    ai.row = row;
    ai.boss = d && R::BossFightCutMission(d->play_name) != 0;
    char hmsg[220] = {};
    // read only: his registry (present: his copy waits for his own trigger; never: it runs or has played)
    if (ai.enabled && d) ai.here = HereOf(storyjump::FollowCutsceneHere(m.net, m.play, hmsg, sizeof(hmsg)));
    ai.host_area = cs.area == R::kNoArea ? -1 : cs.area;
    ai.ask_area = m.area == R::kNoArea ? -1 : m.area;
    // issue #2 (3b): his own cutscene runs for it (his plan for it went out in this cut, a start of it waits for his plan, or the
    // pull put him into her cutscene and his own copy's lead-in runs): he leads, his plan comes; never 'refused (his copy runs)'
    const char* lead_why = nullptr;
    if (ai.enabled && row >= 0 && cs.kind != 0) {
        bool start_seen = false;
        for (int i = 0; i < g_host.n; ++i)
            if (g_host.starts[i].c.row == row) start_seen = true;
        if (cs.cut_no == g_host.cut_no && PlannedThisCut(row)) lead_why = "his plan for it went out in this cut";
        else if (start_seen) lead_why = "a start of it waits for his plan";
        else if (g_pull.fired_for != 0 && cs.cut_no == g_pull.fired_own_cut) lead_why = "the pull put him into her cutscene; his own copy's lead-in runs";
    }
    ai.leads = lead_why != nullptr;
    const R::CutAnsMsg a = R::CutAskVerdict(ai, m.ask_no);
    const char* why = nullptr;
    const bool sent = scene::SendCutAns(a, &why);
    double p[3] = {};
    char dist[48] = "at an unknown distance";
    if (LocalPos(p)) std::snprintf(dist, sizeof(dist), "%.0f m away", std::hypot(p[0] - m.pos[0], p[1] - m.pos[1]));
    Log("[scene] cut relay: the guest waits at %s (row %d) %s: her trigger held (your copy: %s; reply %s: %s%s%s)%s%s%s; %s", d ? d->name : "?", row, dist,
        R::CutHereName(a.here), a.verdict == R::kAnsWait ? "wait" : "refused", R::CutAnsReasonText(a.reason), lead_why ? "; " : "", lead_why ? lead_why : "",
        sent ? "" : " (CUTANS not sent: ", sent ? "" : (why ? why : "?"), sent ? "" : ")", hmsg[0] ? hmsg : "no registry probe");
    if (a.verdict != R::kAnsWait) return;
    if (a.reason == R::kAnsWhyLeads) return;  // he is in his own copy already: no waiting line, no pull
    const bool q = nativeui::Post("Your partner is waiting at a cutscene");
    Log("[scene] cut relay: the partner's waiting line %s", q ? "is queued for the info log" : nativeui::Enabled() ? "was NOT queued (the queue is full)" : "is log only (the native notices are off)");
    PullFromAsk(m, row, now_ms);  // issue #2: the pull's fallback when none ran at her cut's begin
}

void OnAns(const scenerules::CutAnsMsg& m, double now_ms) noexcept {
    if (g_cfg.role != 2) return;
    if (!g_relay.held || m.ask_no != g_relay.ask_no) {
        Log("[scene] cut relay: the host's answer to CUTASK #%u comes after its hold ended (ignored)", m.ask_no);
        return;
    }
    g_relay.answered = true;
    g_relay.here = m.here;
    g_relay.reason = m.reason;
    g_relay.refused = m.verdict == R::kAnsRefused;
    Log("[scene] cut relay: the host answers CUTASK #%u: %s (his copy: %s): %s", m.ask_no, g_relay.refused ? "refused" : "wait", R::CutHereName(m.here),
        R::CutAnsReasonText(m.reason));
    // issue #2 (3b): he leads with a cut that runs: his plan for it may be here already (older than cut_follow_stream_s): made
    // into it now while his cut runs; else his plan, when it comes, takes the held set (OnPlan)
    if (!g_relay.refused && m.reason == R::kAnsWhyLeads && !g_guest.on)
        if (const storycat::DemoRow* d = storycat::Demo(g_relay.row)) {
            char how[64];
            std::snprintf(how, sizeof(how), "after the host's answer to CUTASK #%u", m.ask_no);
            MergeHeldIntoPlan(*d, g_relay.row, now_ms, how);
        }
}

bool TakesRelay() noexcept {
    if (!g_cfg.on || !g_cfg.relay) return false;
    return g_cfg.role == 1 ? g_cfg.host_hooks : g_cfg.role == 2 && g_relay.hooked;
}

void NoteFactStart(std::uintptr_t inst, const std::uint8_t play[16]) noexcept {
    if (!g_cfg.on || g_cfg.role != 1 || !g_cfg.host_hooks || !play) return;
    // review fix: through the detours' queue, stamped now, so the plan sees it in order with the network starts
    HookEv e;
    e.type = EvType::fact;
    e.at = link::NowMsPrecise();
    e.obj = inst;
    std::uint64_t res = 0;
    if (!inst || !mem::Rd(inst + kNetRes, res) || !res || !mem::Read(res + kNetResGuid, e.guid, 16)) return;
    std::memcpy(e.play, play, 16);
    if (R::GuidZero(e.guid) || R::GuidZero(e.play)) return;
    PushEv(e);
}

double LinkWindowMs(std::uint32_t local_cut_no, std::uint32_t partner_cut_no) noexcept {
    if (!g_cfg.on) return R::kLinkWindowMs;
    if (g_cfg.role == 1 && local_cut_no != 0 && local_cut_no == g_host.plan_cut_no) return R::kFollowLinkWindowMs;
    if (g_cfg.role == 2 && partner_cut_no != 0 && partner_cut_no == g_guest.started_cut_no) return R::kFollowLinkWindowMs;
    return R::kLinkWindowMs;
}

}  // namespace st::cutfollow
