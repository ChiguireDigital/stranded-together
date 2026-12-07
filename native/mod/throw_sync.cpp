// Round 46 (M12 G101): throwables seen on the other screen. See throw_sync.hpp; the pure part is throw_rules.hpp, unit-tested in
// tests/throw_rules_tests.cpp.
#include "throw_sync.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "dev_tools.hpp"
#include "enemy_rules.hpp"
#include "enemy_sync.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_gear.hpp"
#include "partner_holo.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "throw_rules.hpp"
#include "vehicle_sync.hpp"
#include "war_gimmicks.hpp"
#include "world_cargo_rules.hpp"

namespace st::throws {
namespace {
namespace R = throwrules;
namespace mem = partner::mem;
using game::WorldTransform;

// ---------------------------------------------------------------- ds.exe (RVAs at base 0x140000000; docs/coop-session.md "Throws")
// DSThrowable's MsgEntityInit handler (this, msg): the class's message table (0x144BDF3B0: MsgEntityInit's RTTI 0x144B03420, then
// the thunk 0x14294E5A0: jmp 0x14292CB20). DSJavelin (a MULE's spear, a DSThrowable) runs its own (0x142DFB830, table 0x144C720B0)
// and calls this one at 0x142DFB849, so the one detour sees both.
constexpr std::uintptr_t kInit = 0x292CB20;
constexpr const char* kInitSig =
    "48 8B C4 53 57 41 56 48 83 EC 50 48 89 70 18 48 8B F9 4C 89 60 20 48 83 C1 58 4C 89 68 E0 48 8B F2 4C 89 78 D8 E8";
constexpr std::uintptr_t kInitEntry = 0x4BDF3B0, kInitThunk = 0x294E5A0, kMsgEntityInitRtti = 0x4B03420;
constexpr std::uintptr_t kJavEntry = 0x4C720B0, kJavThunk = 0x2E005B0, kJavCall = 0x2DFB849;
// The ejector 0x14291A750 writes the weapon id and the ammo byte: movzx eax,[rdi+0x12]; mov edx,0x58; mov [rbx+0x430],al; movzx eax,
// [r15+rdi+0x20]; mov [rbx+0x431],al. GetThrower 0x1435FCDB0: [this+0x358] - 0x20 (0 stays 0).
constexpr std::uintptr_t kEjectWrite = 0x291A85F;
constexpr const char* kEjectWriteSig = "0F B6 47 12 BA 58 00 00 00 88 83 30 04 00 00 41 0F B6 44 3F 20 88 83 31 04 00 00";
constexpr std::uintptr_t kGetThrower = 0x35FCDB0;
constexpr const char* kGetThrowerSig = "33 D2 48 85 C9 75 03 8B C2 C3 48 8B 89 58 03 00 00 48 85 C9 48 8D 41 E0 48 0F 44 C2 C3";
constexpr std::uintptr_t kOffWeapon = 0x430, kOffAmmo = 0x431, kOffThrower = 0x358;
constexpr std::uintptr_t kOffFlags = 0x88, kOffPos = 0xC8, kOffRot = 0xE0;
constexpr std::uint64_t kFlagRemoving = 0x80000000ull;
// Round 47 (M13 G111): DSShell's MsgEntityInit handler 0x142DFB8E0 (DSShell, a Throwable of its own: the war sections' launcher
// shells, the airplanes' bombs; DSMortarShell and DSPoisonGasShell run it too: their message tables do not override MsgEntityInit).
// The class's message table 0x144C72370: MsgEntityInit's RTTI, then the thunk 0x142E00610 (jmp 0x142DFB8E0). The class's GetRTTI
// getter 0x142DED970 (vtable 0x143E01778).
constexpr std::uintptr_t kShellInit = 0x2DFB8E0;
constexpr const char* kShellInitSig = "48 89 5C 24 18 57 48 83 EC 50 48 8B D9 E8 ?? ?? ?? ?? 8B 83 10 04 00 00";
constexpr std::uintptr_t kShellEntry = 0x4C72370, kShellThunk = 0x2E00610, kShellVt = 0x3E01778, kShellGetter = 0x2DED970, kShellRtti = 0x4C72110;

int g_role = 0;
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false, g_hooked = false;
const char* g_off = "not installed";
bool g_war = false, g_shell_hooked = false;  // round 47 (M13 G111): war_gimmicks=1; DSShell's init watched
const char* g_shell_off = "not installed";
std::uintptr_t g_base = 0;

// ---------------------------------------------------------------- the detour's ring (any thread -> the game thread)
struct Seen {
    std::atomic<std::uint32_t> ready{0};
    std::uintptr_t obj = 0;
    double ms = 0;
    bool shell = false;         // round 47 (M13 G111): a DSShell (its own init)
    std::uintptr_t launcher = 0;  // ... made by this launcher's fire (war::FiringLauncher), 0 unknown
};
constexpr unsigned kRing = 32;
Seen g_ring[kRing];
std::atomic<std::uint32_t> g_wr{0};
std::uint32_t g_rd = 0;
unsigned g_lost = 0;

using InitFn = std::uintptr_t (*)(void*, void*);
InitFn o_init = nullptr;
// Calls the original first; then only notes the object (no reads here: the game thread reads it).
std::uintptr_t H_Init(void* self, void* msg) {
    const std::uintptr_t r = o_init(self, msg);
    const std::uint32_t i = g_wr.fetch_add(1, std::memory_order_acq_rel);
    Seen& s = g_ring[i % kRing];
    s.ready.store(0, std::memory_order_relaxed);
    s.obj = reinterpret_cast<std::uintptr_t>(self);
    s.ms = link::NowMsPrecise();
    s.shell = false;
    s.launcher = 0;
    s.ready.store(i + 1, std::memory_order_release);
    return r;
}

// Round 47 (M13 G111): DSShell's init: the same ring, marked a shell, with the launcher whose fire runs on this thread (if any).
InitFn o_shell_init = nullptr;
std::uintptr_t H_ShellInit(void* self, void* msg) {
    const std::uintptr_t r = o_shell_init(self, msg);
    const std::uint32_t i = g_wr.fetch_add(1, std::memory_order_acq_rel);
    Seen& s = g_ring[i % kRing];
    s.ready.store(0, std::memory_order_relaxed);
    s.obj = reinterpret_cast<std::uintptr_t>(self);
    s.ms = link::NowMsPrecise();
    s.shell = true;
    s.launcher = war::FiringLauncher();
    s.ready.store(i + 1, std::memory_order_release);
    return r;
}

bool Hook(std::uintptr_t rva, void* detour, void** orig, const char** why) {
    void* const at = reinterpret_cast<void*>(g_base + rva);
    const MH_STATUS s = MH_CreateHook(at, detour, orig);
    const MH_STATUS e = s == MH_OK ? MH_EnableHook(at) : s;
    if (e != MH_OK) {
        if (s == MH_OK) MH_RemoveHook(at);
        *why = MH_StatusToString(e);
        return false;
    }
    return true;
}

void InstallHook() {
    g_base = mem::Base();
    const std::uintptr_t b = g_base;
    const char* why = nullptr;
    if (!mem::CodeMatches(b + kInit, kInitSig)) why = "DSThrowable's MsgEntityInit handler 0x14292CB20 differs";
    else if (mem::Q(b + kInitEntry) != b + kMsgEntityInitRtti || mem::Q(b + kInitEntry + 8) != b + kInitThunk ||
             !mem::CodeMatches(b + kInitThunk, "E9") || mem::RipTarget(b + kInitThunk, 1, 5) != b + kInit)
        why = "DSThrowable's message table entry 0x144BDF3B0 (MsgEntityInit -> 0x14294E5A0 -> 0x14292CB20) differs";
    else if (mem::Q(b + kJavEntry) != b + kMsgEntityInitRtti || mem::Q(b + kJavEntry + 8) != b + kJavThunk ||
             !mem::CodeMatches(b + kJavCall, "E8") || mem::RipTarget(b + kJavCall, 1, 5) != b + kInit)
        why = "DSJavelin's init (0x144C720B0 -> 0x142E005B0, its call of 0x14292CB20 at 0x142DFB849) differs";
    else if (!mem::CodeMatches(b + kEjectWrite, kEjectWriteSig)) why = "the ejector's weapon id write at 0x14291A85F (+0x430 / +0x431) differs";
    else if (!mem::CodeMatches(b + kGetThrower, kGetThrowerSig)) why = "GetThrower 0x1435FCDB0 (+0x358 - 0x20) differs";
    if (!why) g_hooked = Hook(kInit, reinterpret_cast<void*>(&H_Init), reinterpret_cast<void**>(&o_init), &why);
    g_off = why ? why : "";
    if (why) Log("[throw] this game's throws are NOT watched: %s (none sent; the partner's are still drawn)", why);
}

// Round 47 (M13 G111): DSShell's init, its own byte checks (a failure turns only the war shells off).
void InstallShellHook() {
    const std::uintptr_t b = g_base ? g_base : (g_base = mem::Base());
    const char* why = nullptr;
    if (!mem::CodeMatches(b + kShellInit, kShellInitSig)) why = "DSShell's MsgEntityInit handler 0x142DFB8E0 differs";
    else if (mem::Q(b + kShellEntry) != b + kMsgEntityInitRtti || mem::Q(b + kShellEntry + 8) != b + kShellThunk ||
             !mem::CodeMatches(b + kShellThunk, "E9") || mem::RipTarget(b + kShellThunk, 1, 5) != b + kShellInit)
        why = "DSShell's message table entry 0x144C72370 (MsgEntityInit -> 0x142E00610 -> 0x142DFB8E0) differs";
    else if (mem::Q(b + kShellVt) != b + kShellGetter || !mem::CodeMatches(b + kShellGetter, "48 8D 05 ?? ?? ?? ?? C3") ||
             mem::RipTarget(b + kShellGetter, 3, 7) != b + kShellRtti || !mem::RttiName(b + kShellRtti) || std::strcmp(mem::RttiName(b + kShellRtti), "DSShell") != 0)
        why = "the class DSShell (vtable 0x143E01778) differs";
    else if (!mem::CodeMatches(b + kGetThrower, kGetThrowerSig)) why = "GetThrower 0x1435FCDB0 (+0x358 - 0x20) differs";
    if (!why) g_shell_hooked = Hook(kShellInit, reinterpret_cast<void*>(&H_ShellInit), reinterpret_cast<void**>(&o_shell_init), &why);
    g_shell_off = why ? why : "";
    if (why) Log("[throw] this game's war shells are NOT watched: %s (none sent; the partner's are still drawn)", why);
}

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
const char* Partner() { return g_role == 1 ? "guest" : "host"; }

double Dist3(const double (&a)[3], const double (&b)[3]) {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
bool SamPos(game::Entity* local, double (&p)[3], float (&rows)[3][3]) {
    WorldTransform x{};
    if (!local || !game::TryGetTransform(local, &x)) return false;
    p[0] = x.pos.x, p[1] = x.pos.y, p[2] = x.pos.z;
    std::memcpy(rows, x.rot.m, sizeof(rows));
    return true;
}

// ---------------------------------------------------------------- her newest throw (OursFor, any thread)
std::atomic<double> g_own_ms{-1.0}, g_own_x{0}, g_own_y{0}, g_own_z{0}, g_own_el_ms{-1.0};
void NoteOwn(const double (&p)[3], bool electric) {
    const double t = link::NowMsPrecise();
    g_own_x.store(p[0], std::memory_order_relaxed);
    g_own_y.store(p[1], std::memory_order_relaxed);
    g_own_z.store(p[2], std::memory_order_relaxed);
    if (electric) g_own_el_ms.store(t, std::memory_order_relaxed);
    g_own_ms.store(t, std::memory_order_release);
}

// ---------------------------------------------------------------- the sender
struct Track {
    bool used = false;
    std::uintptr_t obj = 0;
    std::uintptr_t vt = 0;
    game::Guid guid;
    bool test = false, ours = false, enemy = false, send = false, sent_any = false;
    bool quiet = false;  // round 47 (M13 G111): a war shell within 2 s of the last logged one (not a test burst's): its lines not logged
    R::Kind kind = R::Kind::none;
    std::uint8_t weapon = 0, ammo = 0;
    std::uint16_t id = 0, seq = 0;
    unsigned n = 0;  // the log's number
    double start_ms = 0, last_send_ms = -1e18, tick_ms = 0;
    double pos[3] = {}, tick_pos[3] = {}, sent_pos[3] = {};
    float q[4] = {0, 0, 0, 1};
    float vel[3] = {};
    // the test throw
    double from[3] = {}, dir[2] = {1, 0}, speed = 0, up = 0;
};
Track g_tr[R::kLiveMax];
// A throwable noted by the detour and not classified yet (its thrower may be written a moment after its init).
struct Pending {
    bool used = false;
    std::uintptr_t obj = 0;
    double ms = 0;
    bool shell = false;           // round 47 (M13 G111)
    std::uintptr_t launcher = 0;
};
constexpr unsigned kPending = 16;
Pending g_pend[kPending];
constexpr double kClassifyWaitMs = 400.0;
std::uint16_t g_next_id = 0;
unsigned g_own_n = 0;  // the log's number of this Sam's throws (real and test)
unsigned g_seen = 0, g_ours = 0, g_enemy = 0, g_tests = 0, g_sent = 0, g_ends = 0, g_not_sent = 0, g_no_peer = 0, g_unsent = 0, g_other = 0,
         g_pend_lost = 0, g_why[6] = {};
unsigned g_other_logged = 0;
// round 47 (M13 G111): the war shells (DSShell) seen, by source, and their verdicts
unsigned g_shells = 0, g_shell_src[3] = {}, g_shell_why[5] = {};
double g_shell_log_ms = -1e18;  // the last war shell logged here (at most one per kShellLogMs, a test burst's always)
constexpr double kShellLogMs = 2000.0;

bool SendMsg(Track& t, R::Type type, std::uint8_t extra_flags, const float (&vel)[3], double now) {
    R::Msg m;
    m.type = type;
    m.kind = t.kind;
    m.flags = static_cast<std::uint8_t>((g_role == 1 ? R::kFromHost : 0) | (t.enemy ? R::kEnemy : 0) | (t.test ? R::kTest : 0) | extra_flags);
    m.weapon = t.weapon, m.ammo = t.ammo;
    m.id = t.id, m.seq = ++t.seq;
    m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise()));
    for (int k = 0; k < 3; ++k) m.pos[k] = static_cast<float>(t.pos[k]), m.vel[k] = vel[k];
    std::memcpy(m.q, t.q, sizeof(m.q));
    m.age_ms = R::AgeOf(now - t.start_ms);
    std::uint8_t b[R::kSize];
    const std::size_t n = R::Encode(m, b, sizeof(b));
    if (!n || !link::SendCombat(b, n)) {
        ++g_unsent;
        if (g_unsent <= 8)
            Log("[throw] %s: #%u (%s) sample NOT sent (%s)", RoleName(), t.n, R::KindName(t.kind), n ? "the link's channel 6 refused it" : "it does not encode");
        return false;
    }
    t.last_send_ms = now;
    std::memcpy(t.sent_pos, t.pos, sizeof(t.sent_pos));
    if (!t.sent_any) {
        t.sent_any = true;
        ++g_sent;
        if (!t.quiet)
        Log("[throw] %s: #%u sent to the %s: THR1 id %u, %s%s%s, at (%.2f, %.2f, %.2f), velocity (%.1f, %.1f, %.1f) m/s", RoleName(), t.n, Partner(), t.id,
            R::KindName(t.kind), t.enemy ? " (an enemy's)" : "", t.test ? " (test)" : "", t.pos[0], t.pos[1], t.pos[2], static_cast<double>(vel[0]),
            static_cast<double>(vel[1]), static_cast<double>(vel[2]));
    }
    return true;
}

void EndTrack(Track& t, bool gone, const char* why, double now) {
    if (t.send && t.sent_any) {
        const float zero[3] = {};
        SendMsg(t, R::Type::end, gone ? R::kGone : 0, zero, now);
    }
    ++g_ends;
    if (!t.quiet)
    Log("[throw] %s: #%u (%s%s) ended %s at (%.2f, %.2f, %.2f) after %.1f s, %u sample(s) sent%s", RoleName(), t.n, R::KindName(t.kind),
        t.test ? ", test" : "", gone ? (t.test ? "(landed: the test arc's end, sent as a burst)" : "(the game removed it: a burst or its life over)") : why, t.pos[0], t.pos[1], t.pos[2], (now - t.start_ms) / 1000.0,
        static_cast<unsigned>(t.seq), t.send ? "" : " (not sent)");
    t = Track{};
}

Track* FreeTrack() {
    for (Track& t : g_tr)
        if (!t.used) return &t;
    return nullptr;
}
unsigned LiveCount() {
    unsigned n = 0;
    for (const Track& t : g_tr) n += t.used ? 1u : 0u;
    return n;
}

bool ReadPlace(std::uintptr_t e, double (&p)[3], float (&q)[4]) {
    float rows[3][3] = {};
    if (!mem::Read(e + kOffPos, p, sizeof(p)) || !mem::Read(e + kOffRot, rows, sizeof(rows))) return false;
    for (double v : p)
        if (!std::isfinite(v) || std::fabs(v) > 1.0e6) return false;
    if (!wcargorules::QuatFromRows(rows, q)) q[0] = q[1] = q[2] = 0, q[3] = 1;
    return true;
}
// Still the same live object: its vtable and GUID as when it was taken, and not being removed.
bool StillThere(const Track& t) {
    std::uintptr_t vt = 0;
    game::Guid g;
    std::uint64_t flags = 0;
    game::Entity* const e = reinterpret_cast<game::Entity*>(t.obj);
    if (!partner::ReadVtable(e, &vt) || vt != t.vt || !partner::ReadGuid(e, &g) || std::memcmp(&g, &t.guid, sizeof(g)) != 0) return false;
    if (mem::Rd(t.obj + kOffFlags, flags) && (flags & kFlagRemoving)) return false;
    return true;
}

// A new throwable: whose, what, and whether it goes out. false: wait (its thrower is not written yet).
bool Classify(std::uintptr_t e, double seen_ms, const TickIn& in, double now) {
    const std::uintptr_t rtti = mem::RttiOf(e);
    if (!rtti || !mem::DerivesFrom(rtti, "DSThrowable")) return true;  // gone already or not one (never expected)
    const char* cls = mem::RttiName(rtti);
    const bool javelin = cls && std::strcmp(cls, "DSJavelin") == 0;
    std::uint8_t weapon = 0, ammo = 0;
    mem::Rd(e + kOffWeapon, weapon);
    mem::Rd(e + kOffAmmo, ammo);
    const std::uintptr_t ref = mem::Q(e + kOffThrower);
    if (!ref && now - seen_ms < kClassifyWaitMs) return false;
    std::uintptr_t thrower = ref ? ref - 0x20 : 0;  // GetThrower 0x1435FCDB0
    const std::uintptr_t local = reinterpret_cast<std::uintptr_t>(in.local);
    R::Thrower who = R::Thrower::unknown;
    bool frozen = false, runs_here = false;
    if (thrower && local && in.local_ok && erules::NearKey(thrower, local)) {
        who = R::Thrower::our_sam;
    } else if (thrower) {
        // An enemy: a Humanoid that is not a player, or an entity with the NPC weapon or MULE component (round 46 runs 040844 /
        // 041133: a MULE's DSJavelin names a DSControlledEntity thrower); the thrower itself, or the holder (+0x300) of the weapon
        // that threw it.
        const std::uintptr_t cands[4] = {thrower, ref, mem::Q(thrower + 0x300), mem::Q(ref + 0x300)};
        for (std::uintptr_t c : cands) {
            const std::uintptr_t trtti = c ? mem::RttiOf(c) : 0;
            if (!trtti) continue;
            const bool hum = mem::DerivesFrom(trtti, "Humanoid");
            if (!hum && !partner::FindComponentByName(reinterpret_cast<game::Entity*>(c), "DSNpcWeaponComponent") &&
                !partner::FindComponentByName(reinterpret_cast<game::Entity*>(c), "DSMuleComponent"))
                continue;
            if (local && in.local_ok && erules::NearKey(c, local)) {
                who = R::Thrower::our_sam, thrower = c;
                break;
            }
            if (mem::DerivesFrom(trtti, "DSPlayerEntity")) break;  // the partner body or another player: not an enemy
            who = R::Thrower::enemy, thrower = c;
            frozen = esync::IsFrozenMirror(c);
            std::uint32_t oid = 0;
            runs_here = g_role == 1 || (g_role == 2 && esync::OwnedIdOf(c, &oid));
            break;
        }
    }
    const char* tcls = thrower ? mem::RttiName(mem::RttiOf(thrower)) : nullptr;
    static bool described = false;  // the first thrower not named: its components once (read-only), for the next round's rules
    if (who == R::Thrower::unknown && thrower && !described) described = true, partner::DescribeEntity(reinterpret_cast<game::Entity*>(thrower), "[throw] an unnamed thrower");
    const R::Kind kind = R::KindOf(weapon, javelin);
    ++g_seen;
    double p[3] = {};
    float q[4] = {0, 0, 0, 1};
    ReadPlace(e, p, q);
    double sp[3] = {};
    float rows[3][3];
    const double dist = in.local_ok && SamPos(in.local, sp, rows) ? Dist3(p, sp) : -1;
    const R::SendWhy w = R::SendVerdict(kind, who, frozen, runs_here, dist, LiveCount(), R::kLiveMax);
    ++g_why[static_cast<int>(w)];
    if (who == R::Thrower::our_sam) ++g_ours, NoteOwn(p, kind == R::Kind::electric);
    if (who == R::Thrower::enemy) ++g_enemy;
    if (w != R::SendWhy::send) {
        ++g_other;
        if (who == R::Thrower::our_sam || g_other_logged < 8) {
            g_other_logged += who == R::Thrower::our_sam ? 0u : 1u;
            Log("[throw] %s: a %s (weapon %u, %s, ammo %u) by %s (thrower %p, a %s) at (%.2f, %.2f, %.2f): %s", RoleName(), cls ? cls : "?", weapon,
                R::KindName(kind), ammo,
                who == R::Thrower::our_sam ? "this game's Sam" : who == R::Thrower::enemy ? (frozen ? "a frozen mirror" : "an enemy") : "someone else",
                reinterpret_cast<void*>(thrower), tcls ? tcls : "?",
                p[0], p[1], p[2], R::SendWhyText(w));
        }
        return true;
    }
    Track* t = FreeTrack();
    if (!t) return true;
    *t = Track{};
    t->used = true, t->obj = e;
    partner::ReadVtable(reinterpret_cast<game::Entity*>(e), &t->vt);
    partner::ReadGuid(reinterpret_cast<game::Entity*>(e), &t->guid);
    t->ours = who == R::Thrower::our_sam, t->enemy = who == R::Thrower::enemy;
    t->kind = kind, t->weapon = weapon, t->ammo = ammo;
    t->id = ++g_next_id;
    t->n = t->ours ? ++g_own_n : g_enemy;
    t->start_ms = now, t->tick_ms = now;
    std::memcpy(t->pos, p, sizeof(p));
    std::memcpy(t->tick_pos, p, sizeof(p));
    std::memcpy(t->q, q, sizeof(q));
    t->send = scene::PeerTakesThrows();
    if (!t->send) ++g_no_peer;
    Log("[throw] %s: %s #%u: a %s (weapon %u, %s, ammo %u; thrown by a %s) at (%.2f, %.2f, %.2f), %.1f m from this Sam%s", RoleName(),
        t->ours ? "ours" : "an enemy's", t->n, cls ? cls : "?", weapon, R::KindName(kind), ammo, tcls ? tcls : "?", p[0], p[1], p[2], dist,
        t->send ? "" : ": NOT sent (the partner does not take THR1: kCap2Throw; an older build, its throw_sync=0 or no link)");
    return true;
}

// Round 47 (M13 G111): a new DSShell: where it came from, and whether it goes out (only the host's, to a guest that takes them).
// Always done at once: its source was noted by the detour, its thrower (an airplane) is written before its init.
bool ClassifyShell(std::uintptr_t e, std::uintptr_t launcher, const TickIn& in, double now) {
    const std::uintptr_t rtti = mem::RttiOf(e);
    if (!rtti || !mem::DerivesFrom(rtti, "DSShell")) return true;  // gone already
    const char* cls = mem::RttiName(rtti);
    const std::uintptr_t ref = mem::Q(e + kOffThrower);
    const std::uintptr_t thrower = ref ? ref - 0x20 : 0;
    const R::ShellSrc src = launcher ? R::ShellSrc::launcher : thrower ? R::ShellSrc::thrower : R::ShellSrc::unknown;
    const char* tcls = thrower ? mem::RttiName(mem::RttiOf(thrower)) : nullptr;
    std::uint32_t lid = 0;
    if (launcher) mem::Rd(launcher + 0x08, lid);  // the launcher actor's id
    ++g_shells;
    ++g_shell_src[static_cast<int>(src)];
    double p[3] = {};
    float q[4] = {0, 0, 0, 1};
    ReadPlace(e, p, q);
    double sp[3] = {};
    float rows[3][3];
    const double dist = in.local_ok && SamPos(in.local, sp, rows) ? Dist3(p, sp) : -1;
    const R::ShellWhy w = R::ShellVerdict(g_role, scene::PeerTakesWarShells(), dist, LiveCount(), R::kLiveMax);
    ++g_shell_why[static_cast<int>(w)];
    char from[96];
    if (src == R::ShellSrc::launcher) std::snprintf(from, sizeof(from), "launcher %05X", lid);
    else if (src == R::ShellSrc::thrower) std::snprintf(from, sizeof(from), "a %s", tcls ? tcls : "?");
    else std::snprintf(from, sizeof(from), "%s", R::ShellSrcText(src));
    if (w != R::ShellWhy::send) {
        if (now - g_shell_log_ms >= kShellLogMs) {
            g_shell_log_ms = now;
            Log("[throw] %s: war shell #%u: a %s from %s at (%.2f, %.2f, %.2f), %.1f m from this Sam: %s", RoleName(), g_shells, cls ? cls : "?", from, p[0], p[1], p[2],
                dist, R::ShellWhyText(w));
        }
        return true;
    }
    Track* t = FreeTrack();
    if (!t) return true;
    *t = Track{};
    t->used = true, t->obj = e;
    partner::ReadVtable(reinterpret_cast<game::Entity*>(e), &t->vt);
    partner::ReadGuid(reinterpret_cast<game::Entity*>(e), &t->guid);
    t->enemy = true, t->send = true;
    t->kind = R::Kind::war_shell;
    t->id = ++g_next_id;
    t->n = g_shells;
    t->start_ms = now, t->tick_ms = now;
    std::memcpy(t->pos, p, sizeof(p));
    std::memcpy(t->tick_pos, p, sizeof(p));
    std::memcpy(t->q, q, sizeof(q));
    const bool burst = launcher && war::IsBurstLauncher(launcher);
    t->quiet = !burst && now - g_shell_log_ms < kShellLogMs;
    if (!t->quiet) {
        g_shell_log_ms = now;
        Log("[throw] %s: war shell #%u: a %s from %s at (%.2f, %.2f, %.2f), %.1f m from this Sam: tracked, sent to the %s%s", RoleName(), g_shells, cls ? cls : "?",
            from, p[0], p[1], p[2], dist, Partner(), burst ? " (the test burst's)" : "");
    }
    return true;
}

void DrainSeen(const TickIn& in, double now) {
    const std::uint32_t w = g_wr.load(std::memory_order_acquire);
    if (w - g_rd > kRing) {
        g_lost += w - g_rd - kRing;
        Log("[throw] %s: %u throwable record(s) overwritten before the game thread read them", RoleName(), w - g_rd - kRing);
        g_rd = w - kRing;
    }
    for (; g_rd != w; ++g_rd) {
        Seen& s = g_ring[g_rd % kRing];
        if (s.ready.load(std::memory_order_acquire) != g_rd + 1) break;
        Pending* slot = nullptr;
        for (Pending& p : g_pend)
            if (!p.used) {
                slot = &p;
                break;
            }
        if (!slot) {
            ++g_pend_lost;
            continue;
        }
        slot->used = true, slot->obj = s.obj, slot->ms = now, slot->shell = s.shell, slot->launcher = s.launcher;
    }
    for (Pending& p : g_pend)
        if (p.used && (p.shell ? ClassifyShell(p.obj, p.launcher, in, now) : Classify(p.obj, p.ms, in, now))) p = Pending{};
}

void TrackTick(const TickIn& in, double now) {
    for (Track& t : g_tr) {
        if (!t.used) continue;
        if (t.test) {
            const double s = (now - t.start_ms) / 1000.0;
            double p[3], v[3];
            R::ArcAt(t.from, t.dir[0], t.dir[1], t.speed, t.up, s, p, v);
            std::memcpy(t.pos, p, sizeof(p));
            NoteOwn(t.pos, t.kind == R::Kind::electric);
            const float vel[3] = {static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])};
            if (R::ArcLanded(t.from, p, s, 1.6)) {
                EndTrack(t, true, "", now);
                continue;
            }
            if (t.send && R::SampleDue(t.last_send_ms, now, Dist3(t.pos, t.sent_pos))) SendMsg(t, R::Type::sample, 0, vel, now);
            continue;
        }
        if (!StillThere(t)) {
            EndTrack(t, true, "", now);
            continue;
        }
        double p[3];
        float q[4];
        if (!ReadPlace(t.obj, p, q)) {
            EndTrack(t, false, "(lost track: its place is unreadable)", now);
            continue;
        }
        if (now - t.start_ms > R::kMaxLifeMs) {
            EndTrack(t, false, "(lost track: tracked for 60 s)", now);
            continue;
        }
        if (now - t.tick_ms > 4.0) {  // the velocity from the last tick's place (a finite difference; kept on a tick too short to tell)
            R::VelFrom(t.tick_pos, t.tick_ms, p, now, t.vel);
            for (float& c : t.vel)
                if (!std::isfinite(c) || std::fabs(c) > R::kMaxSpeed) c = 0;
            std::memcpy(t.tick_pos, p, sizeof(p)), t.tick_ms = now;
        }
        std::memcpy(t.pos, p, sizeof(p));
        std::memcpy(t.q, q, sizeof(q));
        if (t.ours) NoteOwn(t.pos, t.kind == R::Kind::electric);
        if (t.send && R::SampleDue(t.last_send_ms, now, Dist3(t.pos, t.sent_pos))) SendMsg(t, R::Type::sample, 0, t.vel, now);
    }
    (void)in;
}

// ---------------------------------------------------------------- the receiver: a pool of props per kind
struct Prop {
    bool used = false, loading = false, live = false, visible = false;
    R::Kind kind = R::Kind::none;
    const char* key = nullptr;
    holo::Spawn sp;
    int rx = -1;  // the RxTable slot drawn, -1 idle (hidden)
    double idle_ms = 0, coll_next_ms = 0;
    unsigned coll_again = 0;
};
constexpr unsigned kPool = 16;  // 16 since the war shells (round 47, M13 G111)
constexpr double kIdleKeepMs = 120000.0;
Prop g_pool[kPool];
bool g_key_refused[R::kKindMax + 1] = {};
unsigned g_key_fails[R::kKindMax + 1] = {};
R::RxTable g_rx;
std::uint32_t g_rx_gen = 0;
bool g_rx_have_gen = false;
bool g_props_off = false;
unsigned g_rx_n = 0, g_rx_bad = 0, g_rx_started = 0, g_rx_ended = 0, g_rx_dup = 0, g_rx_full = 0, g_shown = 0, g_not_shown = 0, g_loads = 0,
         g_load_fails = 0, g_props_removed = 0;
// the log's per-throw facts (by RxTable slot)
struct RxLog {
    bool shown = false;
    double max_dz = 0;
    unsigned placed = 0;
    bool quiet = false;  // round 47 (M13 G111): a war shell within 2 s of the last logged one: counted, not logged
} g_rxlog[R::kRxMax];
unsigned g_rx_war = 0;          // the partner's war shells begun here
double g_rx_war_log_ms = -1e18;  // the last of them logged (at most one per kShellLogMs)

void RemoveProp(Prop& p, const char* why) {
    if (!p.used) return;
    char step[96] = {};
    if (p.sp.e || p.sp.sp) holo::SpawnTeardown(p.sp, why, step, sizeof(step));
    ++g_props_removed;
    if (g_props_removed <= 16) Log("[throw] %s: prop '%s' removed: %s", RoleName(), p.key ? p.key : "?", why);
    p = Prop{};
}
void PropsOff(const char* why) {
    g_props_off = true;
    Log("[throw] %s: props of the %s's throws off for this game run: %s", RoleName(), Partner(), why);
    for (Prop& p : g_pool) RemoveProp(p, "props off");
}

// Starts loading a prop of `k` (hidden 30 m under `around`). false: none started.
bool BeginLoad(R::Kind k, const double (&around)[3]) {
    if (g_props_off || g_key_refused[static_cast<int>(k)]) return false;
    bool exact = true;
    const char* key = R::PropKeyOf(k, &exact);
    if (!key) return false;
    Prop* slot = nullptr;
    for (Prop& p : g_pool)
        if (!p.used) {
            slot = &p;
            break;
        }
    if (!slot) return false;
    WorldTransform at{};
    at.pos.x = around[0], at.pos.y = around[1], at.pos.z = around[2] - 30.0;
    at.rot.m[0][0] = at.rot.m[1][1] = at.rot.m[2][2] = 1.0f;
    char why[200] = {};
    Prop& p = *slot;
    p = Prop{};
    if (!gear::BeginPropByKey(key, at, 0x7E700000u + static_cast<std::uint32_t>(k), &p.sp, why, sizeof(why))) {
        p = Prop{};
        ++g_load_fails;
        if (++g_key_fails[static_cast<int>(k)] >= 3) g_key_refused[static_cast<int>(k)] = true;
        Log("[throw] %s: prop '%s' (%s) NOT started: %s%s", RoleName(), key, R::KindName(k), why,
            g_key_refused[static_cast<int>(k)] ? " (that prop is not tried again this game run)" : "");
        return false;
    }
    p.used = true, p.loading = true, p.kind = k, p.key = key;
    ++g_loads;
    Log("[throw] %s: prop '%s' loading for the %s's %s%s", RoleName(), key, Partner(), R::KindName(k), exact ? "" : " (its own model has no prop: a stand-in)");
    return true;
}

void HideProp(Prop& p, double now) {
    // Only a prop the game still has: a world load can free it under us (review M12).
    if (p.live && p.sp.e && p.visible && holo::SpawnAlive(p.sp)) partner::SetVisible(p.sp.e, false);
    p.visible = false;
    p.rx = -1;
    p.idle_ms = now;
}

void PollProps(double now) {
    for (Prop& p : g_pool) {
        if (!p.used) continue;
        if (p.loading) {
            char why[200] = {};
            switch (holo::SpawnPoll(p.sp, why, sizeof(why))) {
                case holo::SpawnState::loading: break;
                case holo::SpawnState::cancelled:
                case holo::SpawnState::failed: {
                    const R::Kind k = p.kind;
                    ++g_load_fails;
                    if (++g_key_fails[static_cast<int>(k)] >= 3) g_key_refused[static_cast<int>(k)] = true;
                    Log("[throw] %s: prop '%s' did not load: %s", RoleName(), p.key, why);
                    RemoveProp(p, "load failed");
                    break;
                }
                case holo::SpawnState::realized: {
                    p.loading = false;
                    char bad[160] = "no entity";
                    if (!p.sp.e || !gear::AdoptLooseProp(p.sp.e, "throw prop", bad, sizeof(bad))) {
                        g_key_refused[static_cast<int>(p.kind)] = true;
                        Log("[throw] %s: prop '%s' refused for this game run: %s", RoleName(), p.key, bad);
                        RemoveProp(p, "refused");
                        break;
                    }
                    partner::ReadVtable(p.sp.e, &p.sp.vt);
                    partner::ReadGuid(p.sp.e, &p.sp.guid);
                    p.live = true, p.rx = -1, p.idle_ms = now, p.coll_next_ms = now + 1000;
                    Log("[throw] %s: prop '%s' ready (hidden, collision off)", RoleName(), p.key);
                    break;
                }
            }
            continue;
        }
        if (!p.live) continue;
        if (!holo::SpawnAlive(p.sp)) {
            p.sp = holo::Spawn{};  // the game removed it: nothing of ours to tear down
            RemoveProp(p, "destroyed by the game");
            continue;
        }
        if (now >= p.coll_next_ms) {
            p.coll_next_ms = now + 1000;
            const int k = vsync::CopyCollisionKeepOff(p.sp.e, "throw prop");
            if (k == 0) ++p.coll_again;
            if (k < 0 || p.coll_again > 3) {
                RemoveProp(p, k < 0 ? "its collision could not be kept off" : "its collision kept coming back");
                PropsOff("a prop's collision would not stay off");
                return;
            }
        }
        if (p.rx < 0 && now - p.idle_ms > kIdleKeepMs) RemoveProp(p, "unused for 120 s");
    }
}

Prop* PropFor(int slot) {
    for (Prop& p : g_pool)
        if (p.used && p.live && p.rx == slot) return &p;
    return nullptr;
}
Prop* IdleProp(R::Kind k) {
    for (Prop& p : g_pool)
        if (p.used && p.live && p.rx < 0 && p.kind == k) return &p;
    return nullptr;
}
bool Loading(R::Kind k) {
    for (const Prop& p : g_pool)
        if (p.used && p.loading && p.kind == k) return true;
    return false;
}

void ReleaseAll(double now) {
    for (Prop& p : g_pool)
        if (p.used && p.rx >= 0) HideProp(p, now);
}

void OnEnded(int slot, double now) {
    const R::RxThrow& x = g_rx.t[slot];
    ++g_rx_ended;
    Prop* p = PropFor(slot);
    if (!g_rxlog[slot].quiet)
    Log("[throw] %s: the %s's #%u (%s%s) ended (%s) at (%.2f, %.2f, %.2f) after %.1f s, %u sample(s), drawn at %u place(s), highest %.2f m above its start; %s",
        RoleName(), Partner(), x.id, R::KindName(x.kind), (x.flags & R::kTest) ? ", test" : "", x.gone ? "burst" : "lost", static_cast<double>(x.pos[0]),
        static_cast<double>(x.pos[1]), static_cast<double>(x.pos[2]), (now - x.start_ms) / 1000.0, x.samples, g_rxlog[slot].placed, g_rxlog[slot].max_dz,
        g_rxlog[slot].shown ? "its prop drawn, now hidden (no blast or smoke here: those stay in the thrower's world)" : "never drawn here");
    if (!g_rxlog[slot].shown) ++g_not_shown;
    if (p) HideProp(*p, now);
    g_rxlog[slot] = RxLog{};
    g_rx.Drop(slot);
}

void DrawTick(const TickIn& in, double now) {
    double sp[3] = {};
    float rows[3][3];
    const bool have_sam = in.local_ok && SamPos(in.local, sp, rows);
    for (int i = 0; i < static_cast<int>(R::kRxMax); ++i) {
        R::RxThrow& x = g_rx.t[i];
        if (!x.used) continue;
        if (x.ended) {
            OnEnded(i, now);
            continue;
        }
        double at[3];
        R::Predict(x.pos, x.vel, (now - x.rx_ms) / 1000.0, at);
        const bool in_range = have_sam && Dist3(at, sp) <= R::kDrawM;
        Prop* p = PropFor(i);
        if (!in_range) {
            if (p) HideProp(*p, now);
            continue;
        }
        if (!p) {
            p = IdleProp(x.kind);
            if (!p) {
                if (!Loading(x.kind)) BeginLoad(x.kind, at);
                continue;
            }
            p->rx = i;
        }
        WorldTransform t{};
        t.pos.x = at[0], t.pos.y = at[1], t.pos.z = at[2];
        wcargorules::RowsFromQuat(x.q, t.rot.m);
        if (!game::TrySetTransform(p->sp.e, t)) {
            RemoveProp(*p, "set transform fault");
            PropsOff("a transform could not be set");
            return;
        }
        ++g_rxlog[i].placed;
        const double dz = at[2] - static_cast<double>(x.first[2]);
        if (dz > g_rxlog[i].max_dz) g_rxlog[i].max_dz = dz;
        if (!p->visible) partner::SetVisible(p->sp.e, true), p->visible = true;
        if (!g_rxlog[i].shown) {
            g_rxlog[i].shown = true;
            ++g_shown;
            if (!g_rxlog[i].quiet)
            Log("[throw] %s: the %s's #%u (%s%s%s): prop '%s' shown at (%.2f, %.2f, %.2f), %.1f m from this Sam, %.0f ms after the throw began here", RoleName(),
                Partner(), x.id, R::KindName(x.kind), (x.flags & R::kEnemy) ? ", an enemy's" : "", (x.flags & R::kTest) ? ", test" : "", p->key, at[0], at[1], at[2],
                Dist3(at, sp), now - x.start_ms);
        }
    }
}

void RxTick(const TickIn& in, double now) {
    std::uint8_t b[link::kThrowMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopThrow(b, sizeof(b), n, gen)) {
        ++g_rx_n;
        R::Msg m;
        if (!R::Decode(b, n, m)) {
            ++g_rx_bad;
            if (g_rx_bad <= 8) Log("[throw] %s: rx: a bad THR1 (%zu B) dropped", RoleName(), n);
            continue;
        }
        if (g_rx_have_gen && gen != g_rx_gen) {
            ReleaseAll(now);
            for (RxLog& l : g_rxlog) l = RxLog{};
            Log("[throw] %s: a new link session: the %s's throws drawn so far are forgotten", RoleName(), Partner());
        }
        g_rx_have_gen = true, g_rx_gen = gen;
        int slot = -1;
        const R::RxEvent ev = g_rx.Apply(m, gen, now, &slot);
        switch (ev) {
            case R::RxEvent::started:
                ++g_rx_started;
                g_rxlog[slot] = RxLog{};
                if (m.kind == R::Kind::war_shell) {
                    ++g_rx_war;
                    g_rxlog[slot].quiet = now - g_rx_war_log_ms < kShellLogMs;
                    if (!g_rxlog[slot].quiet) g_rx_war_log_ms = now;
                }
                if (!g_rxlog[slot].quiet)
                Log("[throw] %s: the %s's #%u began: %s (weapon %u%s%s) at (%.2f, %.2f, %.2f), velocity (%.1f, %.1f, %.1f) m/s", RoleName(), Partner(), m.id,
                    R::KindName(m.kind), m.weapon, (m.flags & R::kEnemy) ? ", an enemy's" : "", (m.flags & R::kTest) ? ", test" : "",
                    static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]), static_cast<double>(m.pos[2]), static_cast<double>(m.vel[0]),
                    static_cast<double>(m.vel[1]), static_cast<double>(m.vel[2]));
                break;
            case R::RxEvent::dup: ++g_rx_dup; break;
            case R::RxEvent::full:
                ++g_rx_full;
                if (g_rx_full <= 4) Log("[throw] %s: the %s's #%u not drawn: %u throws drawn already", RoleName(), Partner(), m.id, R::kRxMax);
                break;
            default: break;
        }
    }
    g_rx.Expire(now);  // their samples stopped: ended (lost) below
    // Liveness first: a prop the game destroyed (a world load, her death reload) is dropped
    // before DrawTick / OnEnded could hide or place it (review M12).
    PollProps(now);
    if (!g_props_off) DrawTick(in, now);
    else
        for (int i = 0; i < static_cast<int>(R::kRxMax); ++i)
            if (g_rx.t[i].used && g_rx.t[i].ended) OnEnded(i, now);
}

// ---------------------------------------------------------------- the test throw
bool TestThrow(const double (&v)[3], char* msg, std::size_t cap) {
    if (!g_on) return std::snprintf(msg, cap, "throw_sync: %s", R::GateText(g_gate)), false;
    if (!automation::Enabled() && (!dev::Enabled() || dev::RealSaveRefusal()))
        return std::snprintf(msg, cap, "throw_sync 1: hidden runs, or dev tools on redirected saves only"), false;
    const int k = static_cast<int>(v[1]);
    if (k < 1 || k > 7) return std::snprintf(msg, cap, "throw_sync 1 <kind 1 grenade .. 7 spear> [speed] [deg up]"), false;
    game::Entity* local = nullptr;
    if (!game::TryGetLocalPlayer(&local) || !local) return std::snprintf(msg, cap, "throw_sync 1: Sam is not there"), false;
    double sp[3];
    float rows[3][3];
    if (!SamPos(local, sp, rows)) return std::snprintf(msg, cap, "throw_sync 1: Sam's place is unreadable"), false;
    Track* t = FreeTrack();
    if (!t) return std::snprintf(msg, cap, "throw_sync 1: %u throws tracked already", R::kLiveMax), false;
    static const std::uint8_t kWeapon[8] = {0, 5, 6, 9, 13, 18, 39, 0};
    *t = Track{};
    t->used = true, t->test = true, t->ours = true;
    t->kind = static_cast<R::Kind>(k);
    t->weapon = kWeapon[k];
    t->id = ++g_next_id;
    t->n = ++g_own_n;
    ++g_tests;
    t->start_ms = link::NowMsPrecise();
    // forward: the rotation's second row, flattened
    double fx = rows[1][0], fy = rows[1][1];
    const double fl = std::sqrt(fx * fx + fy * fy);
    if (fl > 1e-3) fx /= fl, fy /= fl;
    else fx = 1, fy = 0;
    t->dir[0] = fx, t->dir[1] = fy;
    t->from[0] = sp[0] + fx * 0.4, t->from[1] = sp[1] + fy * 0.4, t->from[2] = sp[2] + 1.6;
    t->speed = v[2] > 0 && v[2] <= 60 ? v[2] : 14.0;
    t->up = 35.0;
    std::memcpy(t->pos, t->from, sizeof(t->pos));
    t->send = scene::PeerTakesThrows();
    if (!t->send) ++g_no_peer;
    NoteOwn(t->pos, t->kind == R::Kind::electric);
    Log("[throw] %s: ours #%u: a test throw (no game entity): %s at %.1f m/s, %.0f deg up, from (%.2f, %.2f, %.2f) toward (%.2f, %.2f)%s", RoleName(), t->n,
        R::KindName(t->kind), t->speed, t->up, t->from[0], t->from[1], t->from[2], fx, fy,
        t->send ? "" : ": NOT sent (the partner does not take THR1)");
    return std::snprintf(msg, cap, "test throw #%u: %s%s", t->n, R::KindName(t->kind), t->send ? "" : " (not sent: no partner takes THR1)"), true;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.throw_sync);
    g_on = g_gate == R::Gate::on;
    if (g_role == 0) return;
    if (g_on) InstallHook();
    g_war = g_on && cfg.war_gimmicks;  // round 47 (M13 G111): the war shells (DSShell's init), only the host sends them
    if (g_war) InstallShellHook();
    Log("[throw] %s: throw sync %s; this game's throwables watched (DSThrowable's MsgEntityInit 0x14292CB20): %s%s%s; war shells (DSShell's MsgEntityInit "
        "0x142DFB8E0): %s%s%s", RoleName(), R::GateText(g_gate), g_hooked ? "yes" : "no", g_off[0] ? " - " : "", g_off,
        g_war ? (g_shell_hooked ? "watched" : "NOT watched") : "off (war_gimmicks=0)", g_war && g_shell_off[0] ? " - " : "", g_war ? g_shell_off : "");
}

bool Takes() noexcept { return g_on; }

void Tick(const TickIn& in, double now_ms) noexcept {
    if (!g_on) return;
    (void)now_ms;
    const double now = link::NowMsPrecise();  // one clock for the tracker, the test throws and the receiver
    if (g_hooked || g_shell_hooked) DrainSeen(in, now);
    TrackTick(in, now);
    RxTick(in, now);
}

bool OwnThrowNear(double x, double y, double z, double* ms_since, double* dist_m, bool* electric) noexcept {
    const double t = g_own_ms.load(std::memory_order_acquire);
    if (t < 0) return false;
    const double now = link::NowMsPrecise();
    const double dx = g_own_x.load(std::memory_order_relaxed) - x, dy = g_own_y.load(std::memory_order_relaxed) - y,
                 dz = g_own_z.load(std::memory_order_relaxed) - z;
    const double el = g_own_el_ms.load(std::memory_order_relaxed);
    if (ms_since) *ms_since = now - t;
    if (dist_m) *dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (electric) *electric = el >= 0 && now - el <= R::kBlastOursMs;
    return true;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 1) return TestThrow(v, msg, cap);
    if (op == 2) {
        if (!g_on) return std::snprintf(msg, cap, "throw_sync: %s", R::GateText(g_gate)), false;
        game::Entity* local = nullptr;
        double sp[3];
        float rows[3][3];
        if (!game::TryGetLocalPlayer(&local) || !SamPos(local, sp, rows)) return std::snprintf(msg, cap, "throw_sync 2: Sam is not there"), false;
        const int want = static_cast<int>(v[1]);
        unsigned started = 0;
        for (int k = 1; k <= R::kKindMax; ++k) {
            if (want != 0 && want != k) continue;
            if (want == 0 && k > 7) continue;  // 0: the seven throw kinds (8 / 9 / 10 only by name: 10 the war shells' stand-in)
            const R::Kind kind = static_cast<R::Kind>(k);
            if (IdleProp(kind) || Loading(kind)) continue;
            started += BeginLoad(kind, sp) ? 1u : 0u;
        }
        Log("[throw] %s: %u prop load(s) started for the %s's throws (throw_sync 2 %d)", RoleName(), started, Partner(), want);
        return std::snprintf(msg, cap, "throw_sync 2: %u prop load(s) started", started), true;
    }
    if (op != 0) return std::snprintf(msg, cap, "throw_sync: 0 status (log), 1 <kind> [speed] [deg] a test throw, 2 [kind] load props"), false;
    std::uint64_t rx = 0, dropped = 0;
    link::ThrowCounts(&rx, &dropped);
    unsigned live = 0, ready = 0;
    for (const Prop& p : g_pool) live += p.used ? 1u : 0u, ready += p.used && p.live ? 1u : 0u;
    double ms = -1, d = -1;
    bool el = false;
    const bool own = OwnThrowNear(0, 0, 0, &ms, &d, &el);
    Log("[throw] status (%s): %s; watched: %s%s%s; partner takes THR1: %s; sender: %u throwable(s) seen (%u ours, %u enemies', %u others), %u test throw(s), "
        "%u sent, %u ended, %u not sent for want of a partner, %u sample(s) refused by the link, %u record(s) lost, %u unclassified; verdicts: sent %u, no kind %u, "
        "not ours %u, mirror %u, far %u, full %u; her newest throw: %s (%.1f s ago, electric in 15 s: %d); receiver: %u THR1 (%u bad, %u dup, %u full), %u began, "
        "%u ended, %u drawn, %u never drawn; props: %u (%u ready), %u load(s), %u failed, %u removed%s; link: %llu THR1 received, %llu dropped",
        RoleName(), R::GateText(g_gate), g_hooked ? "yes" : "no", g_off[0] ? " - " : "", g_off, scene::PeerTakesThrows() ? "yes" : "no", g_seen, g_ours, g_enemy,
        g_other, g_tests, g_sent, g_ends, g_no_peer, g_unsent, g_lost, g_pend_lost, g_why[0], g_why[1], g_why[2], g_why[3], g_why[4], g_why[5],
        own ? "yes" : "none", own ? ms / 1000.0 : -1.0, el ? 1 : 0, g_rx_n, g_rx_bad, g_rx_dup, g_rx_full, g_rx_started, g_rx_ended, g_shown, g_not_shown, live,
        ready, g_loads, g_load_fails, g_props_removed, g_props_off ? " (OFF)" : "", static_cast<unsigned long long>(rx), static_cast<unsigned long long>(dropped));
    Log("[throw] status (%s): war shells (DSShell): %s%s%s; partner takes them: %s; %u seen (from a launcher %u, a thrower %u, unknown %u); verdicts: sent %u, "
        "this world's own %u, no partner %u, far %u, full %u",
        RoleName(), g_war ? (g_shell_hooked ? "watched" : "NOT watched") : "off (war_gimmicks=0)", g_war && g_shell_off[0] ? " - " : "", g_war ? g_shell_off : "",
        scene::PeerTakesWarShells() ? "yes" : "no", g_shells, g_shell_src[1], g_shell_src[2], g_shell_src[0], g_shell_why[0], g_shell_why[1], g_shell_why[2],
        g_shell_why[3], g_shell_why[4]);
    return std::snprintf(msg, cap, "throw_sync: %u ours, %u sent, %u of the partner's drawn; %u war shell(s) seen", g_ours + g_tests, g_sent, g_shown, g_shells), true;
}

}  // namespace st::throws
