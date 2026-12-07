// Round 33 S3: the guest plays the host's cutscenes. See cut_follow.hpp and docs/coop-session.md "Cutscenes together".
#include "cut_follow.hpp"

#include <windows.h>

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

// Both pass every argument register through (a void function's rax is ignored by its callers).
using Pass4 = std::uint64_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t);
Pass4 o_notify = nullptr, o_start = nullptr;

struct Cfg {
    int role = 0;          // 1 host, 2 guest, 0 other
    bool on = false;       // cut_follow for this role (host_save=1, cutscene_sync=1, cut_follow=1)
    bool host_hooks = false;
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
    }
    if (g_host.decided) return DropStarts(now, 0);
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
        }
        Log("[scene] cut follow: host started network %s (%s) cut #%u: CUTPLAN %s%s%s; demo scene %s (row %d); root %s; area %u; Sam at %.1f %.1f %.1f", nt, how,
            m.cut_no, sent ? "sent" : "not sent (", sent ? "" : (why ? why : "?"), sent ? "" : ")", d ? d->name : "?", s.c.row, name ? name : "(not in the catalogue)",
            static_cast<unsigned>(m.area), m.pos[0], m.pos[1], m.pos[2]);
        DropStarts(now, s.c.at);
        g_host.notices = 0;
        g_host.decided = true;
        return;
    }
    if (late) {
        const char* name = storycat::CutName(cs.guid);
        Log("[scene] cut follow: host cutscene #%u (root %s): no CUTPLAN: %s (%d starts seen, %u sequence notices; the mission's own play facts are not seen)",
            g_host.cut_no, name ? name : "(not in the catalogue)", pick.why, g_host.n, g_host.notices);
        g_host.notices = 0;
        g_host.decided = true;
        DropStarts(now, 0);
    }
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

void Hold(const char* why) noexcept {
    char nt[40];
    Guid(g_guest.plan.net, nt, sizeof(nt));
    Log("[scene] cut follow: held: %s (network %s, host cut #%u; this game waits behind the host's cutscene as before)", why, nt, g_guest.plan.cut_no);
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
    in.local_cut = cs.kind != 0;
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
    const storyjump::CutStart r = storyjump::FollowCutscene(now, g_guest.plan.net, g_guest.plan.play, how, sizeof(how), msg, sizeof(msg));
    char nt[40];
    Guid(g_guest.plan.net, nt, sizeof(nt));
    if (r == storyjump::CutStart::started) {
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

void Install(const Config& cfg) noexcept {
    if (g_installed) return;
    g_installed = true;
    g_cfg.role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_cfg.on = (g_cfg.role == 1 || g_cfg.role == 2) && cfg.host_save && cfg.cutscene_sync && cfg.cut_follow;
    if (!g_cfg.on) {
        if (g_cfg.role == 1 || g_cfg.role == 2)
            Log("[scene] cut follow off (%s)", !cfg.host_save ? "host_save=0" : !cfg.cutscene_sync ? "cutscene_sync=0" : "cut_follow=0");
        return;
    }
    if (g_cfg.role == 2) {
        Log("[scene] cut follow on (guest: the host's CUTPLAN starts the same network here)");
        cutdiff::Install(cfg);  // round 39 G47 (after storylock::Install: dllmain)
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
    Log("[scene] cut follow on (host: the DSNotifyStartSequence / network Start detours in; a CUTPLAN for each cutscene that a network start begins)");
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
