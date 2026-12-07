// Round 33 S3: the guest plays the host's cutscenes. See cut_follow.hpp and docs/coop-session.md "Cutscenes together".
#include "cut_follow.hpp"

#include <windows.h>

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
#include "scene_sync.hpp"
#include "story_catalogue.hpp"
#include "story_jump.hpp"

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
} g_host;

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
        for (int i = 0; i < g_host.n; ++i)
            if (g_host.starts[i].c.kind == R::kPlanFact && g_host.starts[i].c.row >= 0 && g_host.starts[i].c.at > ri.fact_at) ri.fact_at = g_host.starts[i].c.at;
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
} g_relay;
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
    Log("[scene] cut relay: released: %s; she plays %s (row %d) alone (her mission's play fact set %s; the fact read %d before, %d after%s)", why,
        RowName(g_relay.row), g_relay.row, ok ? "made now" : here ? "FAULTED" : "not made: its network is gone", before, after,
        global_too ? "; the mod's own Global set made too" : "");
}
void DropHeld(const char* why) noexcept {
    EndHold();
    Log("[scene] cut relay: dropped: %s (her mission's play fact set of %s, row %d, is not made)", why, RowName(g_relay.row), g_relay.row);
}
bool PlanForHeldPending() noexcept;  // below: a host plan for the held network is being followed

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
    if (!d) return ReleaseHeld("its play fact is not watched any more");
    std::memcpy(g_relay.net, d->net, 16);
    std::memcpy(g_relay.play, d->play, 16);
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
    // the host's plan for it is being followed: its own 3 s window decides (a hold there releases it below)
    if (PlanForHeldPending()) ri.wait_s = 0;
    const R::RelayOut ro = R::CutRelayRelease(ri);
    if (ro.act == R::RelayAct::keep) return;
    char why[300];
    if (g_relay.plan_failed) std::snprintf(why, sizeof(why), "the host's plan for it could not start here (%s)", g_relay.plan_failed);
    else if (g_relay.refused) std::snprintf(why, sizeof(why), "the host refused: %s", R::CutAnsReasonText(g_relay.reason));
    else std::snprintf(why, sizeof(why), "%s", ro.why);
    if (ro.act == R::RelayAct::drop) return DropHeld(why);
    ReleaseHeld(why);
}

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
} g_guest;

// issue #2: the plan being followed is for the network her held set waits on
bool PlanIsHeld() noexcept {
    return g_relay.held && std::memcmp(g_guest.plan.net, g_relay.net, 16) == 0 && std::memcmp(g_guest.plan.play, g_relay.play, 16) == 0;
}
bool PlanForHeldPending() noexcept { return g_guest.on && PlanIsHeld(); }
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
    // issue #2: her own in-game cutscene before the held demo does not stop the host's plan for it
    const bool relay = PlanIsHeld();
    in.local_cut = cs.kind != 0 && !relay;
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
    const bool expired = R::CutFollowExpired(g_guest.rx_ms, g_guest.tp_ms, now);
    auto wait = [&](const char* why) {
        if (expired) {
            char b[300];
            std::snprintf(b, sizeof(b), "not startable within 3 s: %s", why);
            return Hold(b);
        }
        std::snprintf(g_guest.wait_msg, sizeof(g_guest.wait_msg), "%s", why);
    };
    if (v.step == R::CutFollowStep::wait) {
        g_guest.wait_why = v.why;
        return wait(v.why);
    }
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
            std::snprintf(b, sizeof(b), "%s: %s%s%s", go.why, hmsg, smsg[0] ? "; " : "", smsg);
            return Hold(b);
        case R::CutGo::wait:
            std::snprintf(b, sizeof(b), "%s: %s", go.why, hmsg);
            return wait(b);
        case R::CutGo::teleport: {
            // to the ground at the scene's origin (the game streams the scene in around it), never to the host's in-cutscene Sam
            g_guest.tp_tried = true;
            char m[200] = {};
            const bool ok = game::TeleportLocalPlayer(org[0], org[1], game::kSnapRayCentreZ, game::TeleportMode::snap_to_ground, m, sizeof(m));
            g_guest.tp_ms = now;
            g_guest.next_try = now + 500;
            Log("[scene] cut follow: teleported to the ground at the scene of the host's cutscene (%s; %.0f m away) for it to stream in: %s", smsg, gi.dist_m,
                ok ? "ok" : m[0] ? m : "refused");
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
        if (relay) EndHold();  // her set is made (FollowCutscene); out of the armed table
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
    if (!g_cfg.on) {
        if (g_cfg.role == 1 || g_cfg.role == 2)
            Log("[scene] cut follow off (%s)", !cfg.host_save ? "host_save=0" : !cfg.cutscene_sync ? "cutscene_sync=0" : "cut_follow=0");
        return;
    }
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
    Log("[scene] cut follow: the host plays network %s (%s%s%s) as its cut #%u in area %u", nt, R::PlanKindName(m.kind), m.kind == R::kPlanFact ? " " : "",
        m.kind == R::kPlanFact ? pt : "", m.cut_no, static_cast<unsigned>(m.area));
    g_guest = GuestState{};
    g_guest.on = true;
    g_guest.plan = m;
    g_guest.rx_ms = now_ms;
}

void OnAsk(const scenerules::CutAskMsg& m, double now_ms) noexcept {
    (void)now_ms;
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
    const R::CutAnsMsg a = R::CutAskVerdict(ai, m.ask_no);
    const char* why = nullptr;
    const bool sent = scene::SendCutAns(a, &why);
    double p[3] = {};
    char dist[48] = "at an unknown distance";
    if (LocalPos(p)) std::snprintf(dist, sizeof(dist), "%.0f m away", std::hypot(p[0] - m.pos[0], p[1] - m.pos[1]));
    Log("[scene] cut relay: the guest waits at %s (row %d) %s: her trigger held (your copy: %s; reply %s: %s)%s%s%s; %s", d ? d->name : "?", row, dist,
        R::CutHereName(a.here), a.verdict == R::kAnsWait ? "wait" : "refused", R::CutAnsReasonText(a.reason), sent ? "" : " (CUTANS not sent: ",
        sent ? "" : (why ? why : "?"), sent ? "" : ")", hmsg[0] ? hmsg : "no registry probe");
    if (a.verdict != R::kAnsWait) return;
    const bool q = nativeui::Post("Your partner is waiting at a cutscene");
    Log("[scene] cut relay: the partner's waiting line %s", q ? "is queued for the info log" : nativeui::Enabled() ? "was NOT queued (the queue is full)" : "is log only (the native notices are off)");
}

void OnAns(const scenerules::CutAnsMsg& m, double now_ms) noexcept {
    (void)now_ms;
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
