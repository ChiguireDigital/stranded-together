// Round 47 (M13 G111): the war sections' gimmicks. See war_gimmicks.hpp; the pure part is war_rules.hpp, unit-tested in
// tests/war_rules_tests.cpp.
#include "war_gimmicks.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "MinHook.h"
#include "automation.hpp"
#include "dev_tools.hpp"
#include "enemy_census.hpp"
#include "enemy_rules.hpp"
#include "enemy_sync.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"
#include "throw_sync.hpp"
#include "war_rules.hpp"

namespace st::war {
namespace {
namespace R = warrules;
namespace mem = partner::mem;
using mem::Q;

// ---------------------------------------------------------------- ds.exe (RVAs at base 0x140000000; docs/coop-session.md "War-section gimmicks")
// The shell launcher's fire (actor, double target[3], float scatter[4]): makes the DSShell from the locator's resource, aims it at the
// target and adds it to the world ([0x147BC4E70] vfunc +0x18). Its one caller is the launcher's update 0x142DFEC00
// (DSShellLauncherGameActor vtable 0x143E032E0 slot +0xE8) at 0x142DFEE8B.
constexpr std::uintptr_t kFire = 0x2DF9460;
constexpr const char* kFireSig = "4C 8B DC 53 57 48 81 EC 98 03 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D0 02 00 00 48 8B 59 18";
constexpr std::uintptr_t kFireCall = 0x2DFEE8B;
constexpr std::uintptr_t kUpdate = 0x2DFEC00;
constexpr const char* kUpdateSig = "40 57 48 81 EC A0 00 00 00 C5 F8 29 B4 24 80 00 00 00 48 8B F9 C5 F8 28 F1 E8 ?? ?? ?? ?? 80 BF BC 00 00 00 00 48 8B 4F 18";
// The update's reads of the fields this module reads (and the test burst writes): +0xBD the burst flag, +0xB8 the shots left,
// +0xC4 the target mode, +0xC8 the target entity ref.
constexpr std::uintptr_t kReadBurst = 0x2DFEC33, kReadShots = 0x2DFEC80, kReadMode = 0x2DFECAB, kReadTarget = 0x2DFECF6;
constexpr std::uintptr_t kOffShots = 0xB8, kOffEnabled = 0xBC, kOffBurst = 0xBD, kOffMode = 0xC4, kOffTarget = 0xC8;
// The registry (enemy_census.cpp's byte-checked walk; actor_census.cpp): +0x440 group count, +0x448 groups; a group: +0x40 count,
// +0x48 actors; an actor: +0x08 id, +0x20 in use, +0x28 its transform (3 doubles), vfunc +0x18 the transform getter.
constexpr std::uintptr_t kRegGroupCount = 0x440, kRegGroups = 0x448, kGrpCount = 0x40, kGrpActors = 0x48;
constexpr std::uintptr_t kActId = 0x08, kActInUse = 0x20, kActXf = 0x28;
constexpr std::uintptr_t kActorXf = 0x1A87230;  // GameActor vfunc +0x18: lea rax, [rcx + 0x28]; ret

// The classes, by their exact vtable (nothing derives from them: rtti.json), vt[0] the GetRTTI getter.
struct Cls {
    const char* name;
    std::uintptr_t vt, getter, rtti;
};
constexpr Cls kClasses[] = {
    {"DSShellLauncherGameActor", 0x3E032E0, 0x2DF9160, 0x4C72730},
    {"DSAirplaneGameActor", 0x3E036F0, 0x2DF9110, 0x4C72A80},
    {"DSFixedGunGameActor", 0x3EA6058, 0x32B5E00, 0x4DA91D0},
};
constexpr int kLauncher = 0, kAirplane = 1, kFixedGun = 2, kNCls = 3;

int g_role = 0;
bool g_on = false, g_host_save = false, g_hooked = false, g_checked = false;
bool g_cls_ok[kNCls] = {};
const char* g_off = "not installed";
std::uintptr_t g_base = 0;

std::uintptr_t A(std::uintptr_t rva) { return g_base + rva; }

// ---------------------------------------------------------------- the fire detour (any thread)
std::atomic<bool> g_freeze{false};
std::atomic<std::uint32_t> g_fired{0}, g_held{0};
std::atomic<std::uintptr_t> g_last_fired{0}, g_last_held{0};
thread_local std::uintptr_t t_firing = 0;
// The test burst's launcher (war_gimmicks 1): its fires and holds are counted apart and always logged.
std::atomic<std::uintptr_t> g_burst_actor{0};
std::atomic<std::uint32_t> g_burst_fired{0}, g_burst_held{0};

using FireFn = void (*)(void*, void*, void*);
FireFn o_fire = nullptr;
void H_Fire(void* actor, void* target, void* scatter) {
    const bool burst = actor && reinterpret_cast<std::uintptr_t>(actor) == g_burst_actor.load(std::memory_order_relaxed);
    if (g_freeze.load(std::memory_order_acquire)) {
        if (burst) g_burst_held.fetch_add(1, std::memory_order_acq_rel);
        g_last_held.store(reinterpret_cast<std::uintptr_t>(actor), std::memory_order_relaxed);
        g_held.fetch_add(1, std::memory_order_acq_rel);
        return;  // no shell: the launcher's update goes on (its shots left already counted down)
    }
    if (burst) g_burst_fired.fetch_add(1, std::memory_order_acq_rel);
    g_last_fired.store(reinterpret_cast<std::uintptr_t>(actor), std::memory_order_relaxed);
    g_fired.fetch_add(1, std::memory_order_acq_rel);
    const std::uintptr_t prev = t_firing;
    t_firing = reinterpret_cast<std::uintptr_t>(actor);
    o_fire(actor, target, scatter);
    t_firing = prev;
}

bool ClassOk(const Cls& c) {
    const std::uintptr_t getter = A(c.getter);
    return Q(A(c.vt)) == getter && mem::CodeMatches(getter, "48 8D 05 ?? ?? ?? ?? C3") && mem::RipTarget(getter, 3, 7) == A(c.rtti) &&
           mem::RttiName(A(c.rtti)) && std::strcmp(mem::RttiName(A(c.rtti)), c.name) == 0;
}

void InstallHook() {
    g_base = mem::Base();
    const char* why = nullptr;
    for (int i = 0; i < kNCls; ++i) {
        g_cls_ok[i] = ClassOk(kClasses[i]);
        if (!g_cls_ok[i]) Log("[war] byte check FAILED: the class %s (vtable 0x%llX): left out of the census", kClasses[i].name, 0x140000000ull + kClasses[i].vt);
    }
    g_checked = true;
    if (!g_cls_ok[kLauncher]) why = "the class DSShellLauncherGameActor (vtable 0x143E032E0) differs";
    else if (Q(A(kClasses[kLauncher].vt) + 0xE8) != A(kUpdate) || !mem::CodeMatches(A(kUpdate), kUpdateSig))
        why = "the launcher's update 0x142DFEC00 (vtable +0xE8) differs";
    else if (!mem::CodeMatches(A(kFire), kFireSig)) why = "the launcher's fire 0x142DF9460 differs";
    else if (!mem::CodeMatches(A(kFireCall), "E8") || mem::RipTarget(A(kFireCall), 1, 5) != A(kFire))
        why = "the update's call of the fire at 0x142DFEE8B differs";
    else if (!mem::CodeMatches(A(kReadBurst), "80 BF BD 00 00 00 00") || !mem::CodeMatches(A(kReadShots), "83 BF B8 00 00 00 00 0F 8E") ||
             !mem::CodeMatches(A(kReadMode), "8B 87 C4 00 00 00") || !mem::CodeMatches(A(kReadTarget), "48 8B 9F C8 00 00 00 48 85 DB"))
        why = "the update's reads of +0xBD / +0xB8 / +0xC4 / +0xC8 differ";
    if (!why) {
        void* const at = reinterpret_cast<void*>(A(kFire));
        const MH_STATUS s = MH_CreateHook(at, reinterpret_cast<void*>(&H_Fire), reinterpret_cast<void**>(&o_fire));
        const MH_STATUS e = s == MH_OK ? MH_EnableHook(at) : s;
        if (e != MH_OK) {
            if (s == MH_OK) MH_RemoveHook(at);
            why = MH_StatusToString(e);
        } else g_hooked = true;
    }
    g_off = why ? why : "";
}

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }

// ---------------------------------------------------------------- the census (game thread, reads only)
struct Walk {
    R::Census c;
    std::vector<R::Launcher> launchers;
    std::vector<std::uintptr_t> objs;  // the launchers' actors (by index)
    bool ok = false;
    char why[96] = {};
};
bool SamPos(game::Entity* local, double (&p)[3]) {
    game::WorldTransform x{};
    if (!local || !game::TryGetTransform(local, &x)) return false;
    p[0] = x.pos.x, p[1] = x.pos.y, p[2] = x.pos.z;
    return true;
}
void DoWalk(game::Entity* local, bool local_ok, Walk& w) {
    if (!g_checked) {
        g_base = mem::Base();
        for (int i = 0; i < kNCls; ++i) g_cls_ok[i] = ClassOk(kClasses[i]);
        g_checked = true;
    }
    double sam[3] = {};
    const bool have_sam = local_ok && SamPos(local, sam);
    const std::uintptr_t lk = reinterpret_cast<std::uintptr_t>(local);
    const std::uintptr_t reg = enemy::CensusRegistry();
    std::int32_t ngroups = 0;
    if (!reg) {
        std::snprintf(w.why, sizeof(w.why), "no actor registry (the enemy census's checks, or no world)");
        return;
    }
    if (!mem::Rd(reg + kRegGroupCount, ngroups) || ngroups <= 0 || ngroups > 512) {
        std::snprintf(w.why, sizeof(w.why), "the registry reads %d groups: refused", ngroups);
        return;
    }
    std::uintptr_t vts[kNCls];
    for (int i = 0; i < kNCls; ++i) vts[i] = g_cls_ok[i] ? A(kClasses[i].vt) : 1;  // 1: never a vtable
    const std::uintptr_t garr = Q(reg + kRegGroups);
    std::vector<std::uintptr_t> objs;
    for (std::int32_t gi = 0; gi < ngroups; ++gi) {
        const std::uintptr_t g = Q(garr + 8u * static_cast<std::uintptr_t>(gi));
        std::int32_t cnt = 0;
        if (!g || !mem::Rd(g + kGrpCount, cnt) || cnt <= 0 || cnt > 8192) continue;
        const std::uintptr_t arr = Q(g + kGrpActors);
        if (!arr) continue;
        objs.resize(static_cast<std::size_t>(cnt));
        if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        for (const std::uintptr_t o : objs) {
            if (!o) continue;
            const std::uintptr_t vt = Q(o);
            int ci = -1;
            for (int i = 0; i < kNCls; ++i)
                if (vt == vts[i]) ci = i;
            if (ci < 0) continue;
            std::uint8_t head[0x100] = {};
            if (!mem::Read(o, head, ci == kLauncher ? 0x100 : 0x30) || !head[kActInUse]) continue;
            if (ci == kAirplane) {
                ++w.c.airplanes;
                continue;
            }
            if (ci == kFixedGun) {
                ++w.c.fixed_guns;
                continue;
            }
            R::Launcher l;
            std::memcpy(&l.id, head + kActId, 4);
            if (Q(vt + 0x18) == A(kActorXf)) {
                std::memcpy(l.pos, head + kActXf, sizeof(l.pos));
                l.have_pos = std::isfinite(l.pos[0]) && std::isfinite(l.pos[1]) && std::isfinite(l.pos[2]) && std::fabs(l.pos[0]) < 1e6 &&
                             std::fabs(l.pos[1]) < 1e6 && std::fabs(l.pos[2]) < 1e6;
            }
            if (have_sam && l.have_pos)
                l.dist = std::sqrt((l.pos[0] - sam[0]) * (l.pos[0] - sam[0]) + (l.pos[1] - sam[1]) * (l.pos[1] - sam[1]) + (l.pos[2] - sam[2]) * (l.pos[2] - sam[2]));
            l.enabled = head[kOffEnabled] != 0, l.burst = head[kOffBurst] != 0;
            std::memcpy(&l.shots, head + kOffShots, 4);
            std::memcpy(&l.mode, head + kOffMode, 4);
            std::uintptr_t ref = 0;
            std::memcpy(&ref, head + kOffTarget, 8);
            l.target_entity = l.mode == 0 && ref != 0;
            l.target_us = l.target_entity && lk && erules::NearKey(ref, lk);
            R::Count(w.c, l);
            w.launchers.push_back(l);
            w.objs.push_back(o);
        }
    }
    w.ok = true;
}

void LogCensus(const Walk& w, const char* tag, int area, int max_rows) {
    Log("[war] %s: census%s (%s, area %d): launchers %u (enabled %u, bursting %u, aimed at this Sam %u), airplanes %u, fixed guns %u", RoleName(), tag,
        R::WarName(area), area, w.c.launchers, w.c.enabled, w.c.bursting, w.c.aimed_us, w.c.airplanes, w.c.fixed_guns);
    if (max_rows <= 0) return;
    // the nearest launchers
    std::vector<int> idx;
    for (int i = 0; i < static_cast<int>(w.launchers.size()); ++i) idx.push_back(i);
    for (std::size_t i = 0; i < idx.size(); ++i)
        for (std::size_t j = i + 1; j < idx.size(); ++j) {
            const double a = w.launchers[idx[i]].dist, b = w.launchers[idx[j]].dist;
            if ((b >= 0 && (a < 0 || b < a))) std::swap(idx[i], idx[j]);
        }
    for (int k = 0; k < static_cast<int>(idx.size()) && k < max_rows; ++k) {
        const R::Launcher& l = w.launchers[idx[k]];
        Log("[war] %s:   launcher %05X at (%.1f, %.1f, %.1f), %.0f m: enabled %d, burst %d, shots left %d, target mode %d%s", RoleName(), l.id, l.pos[0], l.pos[1],
            l.pos[2], l.dist, l.enabled ? 1 : 0, l.burst ? 1 : 0, l.shots, l.mode,
            l.target_us ? " (this Sam)" : l.target_entity ? " (an entity)" : l.mode == 1 ? " (a point)" : " (none)");
    }
}

// ---------------------------------------------------------------- the tick
R::Freeze g_gate = R::Freeze::off_ini;
int g_frozen_area = -1;  // the section her launchers were frozen in (valid while g_gate is frozen or held)
bool g_have_gate = false;
std::uint32_t g_fired_seen = 0, g_held_seen = 0, g_burst_fired_seen = 0, g_burst_held_seen = 0;
unsigned g_freezes = 0;
int g_census_area = -1;
double g_census_ms = -1e18, g_census_log_ms = -1e18;
R::Census g_last;

std::uint32_t IdOf(std::uintptr_t actor) {
    std::uint32_t id = 0;
    if (actor) mem::Rd(actor + kActId, id);
    return id;
}

void FireLog(double now) {
    (void)now;
    const std::uint32_t f = g_fired.load(std::memory_order_acquire), h = g_held.load(std::memory_order_acquire);
    for (; g_fired_seen < f;) {
        ++g_fired_seen;
        if (!R::FireLogged(g_fired_seen)) continue;
        const std::uintptr_t a = g_last_fired.load(std::memory_order_relaxed);
        if (g_role == 2)
            Log("[war] guest: a launcher fired in her world #%u (launcher %05X; her launchers are %s)", g_fired_seen, IdOf(a), R::FreezeText(g_gate));
        else Log("[war] %s: launcher fire #%u (launcher %05X; this world's shell)", RoleName(), g_fired_seen, IdOf(a));
    }
    for (; g_held_seen < h;) {
        ++g_held_seen;
        if (!R::FireLogged(g_held_seen)) continue;
        Log("[war] %s: launcher fire held #%u (launcher %05X: no shell made in this world)", RoleName(), g_held_seen, IdOf(g_last_held.load(std::memory_order_relaxed)));
    }
    // the test burst's own (always logged)
    const std::uint32_t bf = g_burst_fired.load(std::memory_order_acquire), bh = g_burst_held.load(std::memory_order_acquire);
    const std::uint32_t bid = IdOf(g_burst_actor.load(std::memory_order_relaxed));
    for (; g_burst_fired_seen < bf;) Log("[war] %s: test burst fire #%u (launcher %05X): fired, a shell made in this world", RoleName(), ++g_burst_fired_seen, bid);
    for (; g_burst_held_seen < bh;) Log("[war] %s: test burst fire #%u (launcher %05X): held, no shell made in this world", RoleName(), ++g_burst_held_seen, bid);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_on = cfg.war_gimmicks && g_role != 0;
    g_host_save = cfg.host_save;
    if (g_role == 0) return;
    if (!g_on) {
        Log("[war] %s: war gimmicks off (war_gimmicks=0): her launchers fire in her world, no war shells drawn", RoleName());
        return;
    }
    InstallHook();
    Log("[war] %s: war gimmicks on; the launcher fire (0x142DF9460) hooked: %s%s%s; census classes %d/%d; %s", RoleName(), g_hooked ? "yes" : "no",
        g_off[0] ? " - " : "", g_off, (g_cls_ok[0] ? 1 : 0) + (g_cls_ok[1] ? 1 : 0) + (g_cls_ok[2] ? 1 : 0), kNCls,
        g_role == 1 ? "the host's launchers fire as always, his war shells go to the guest"
                    : g_host_save ? "her launchers are frozen while the host is in the same war section, his shells drawn here"
                                  : "a real-save guest: her launchers are never frozen");
}

bool Takes() noexcept { return g_on; }
bool TakesShells() noexcept { return g_on && throws::Takes(); }
std::uintptr_t FiringLauncher() noexcept { return t_firing; }
bool IsBurstLauncher(std::uintptr_t launcher) noexcept { return launcher && launcher == g_burst_actor.load(std::memory_order_relaxed); }

void Tick(const TickIn& in, double now_ms) noexcept {
    if (!g_on) return;
    const std::uint16_t a16 = esync::AreaNow();
    const int area = a16 == 0xFFFF ? -1 : static_cast<int>(a16);
    R::FreezeIn fi;
    fi.on = g_on, fi.role = g_role, fi.host_save = g_host_save, fi.hooked = g_hooked, fi.area = area;
    fi.frozen_area = g_have_gate && R::Frozen(g_gate) ? g_frozen_area : -1;
    if (g_role == 2) {
        scenerules::AreaMsg am;
        double since = 0;
        if (scene::HostArea(now_ms, &am, &since) && am.area != scenerules::kNoArea) fi.host_known = true, fi.host_area = am.area;
    }
    const R::Freeze gate = R::FreezeOf(fi);
    if (!g_have_gate || gate != g_gate) {
        const bool was = g_have_gate && R::Frozen(g_gate);
        if (gate == R::Freeze::held) {
            Log("[war] %s: her launchers stay frozen in %s: %s", RoleName(), R::WarName(area), R::FreezeText(gate));
        } else if (R::Frozen(gate) && was) {
            Log("[war] %s: her launchers frozen again with the host in %s", RoleName(), R::WarName(area));
        } else if (R::Frozen(gate)) {
            ++g_freezes;
            Log("[war] %s: her launchers frozen in %s (entry #%u; the host is in %s too): no shell of hers is made, his shells are drawn here", RoleName(),
                R::WarName(area), g_freezes, R::WarName(fi.host_area));
        } else if (was) {
            Log("[war] %s: her launchers released: %s (area %d)", RoleName(), R::FreezeText(gate), area);
        } else if (g_have_gate && R::WarArea(area)) {
            Log("[war] %s: in %s: %s", RoleName(), R::WarName(area), R::FreezeText(gate));
        }
        if (R::Frozen(gate) && !was) g_frozen_area = area;
        g_gate = gate, g_have_gate = true;
        g_freeze.store(R::Frozen(gate), std::memory_order_release);
    }
    FireLog(now_ms);
    // the census: every 5 s in a war section; its line at the first and on a change (20 s apart at most)
    if (!R::WarArea(area)) {
        if (g_census_area >= 0) Log("[war] %s: out of %s (area %d)", RoleName(), R::WarName(g_census_area), area);
        g_census_area = -1;
        return;
    }
    if (now_ms - g_census_ms < R::kCensusMs) return;
    g_census_ms = now_ms;
    Walk w;
    DoWalk(in.local, in.local_ok, w);
    if (!w.ok) return;
    const bool first = g_census_area != area;
    if (R::CensusLogDue(first, w.c != g_last, now_ms - g_census_log_ms)) {
        LogCensus(w, "", area, first ? 4 : 0);
        g_census_log_ms = now_ms;
        g_last = w.c;
    }
    g_census_area = area;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op != 0 && op != 1) return std::snprintf(msg, cap, "war_gimmicks: 0 status and census (log), 1 [shots] [radius m] a test burst on the nearest launcher"), false;
    if (!g_on) return std::snprintf(msg, cap, "war_gimmicks: off (war_gimmicks=0 or not a host / guest)"), false;
    game::Entity* local = nullptr;
    const bool local_ok = game::TryGetLocalPlayer(&local) && local;
    const std::uint16_t a16 = esync::AreaNow();
    const int area = a16 == 0xFFFF ? -1 : static_cast<int>(a16);
    Walk w;
    DoWalk(local, local_ok, w);
    if (op == 0) {
        Log("[war] status (%s): fire hooked %s%s%s; her launchers %s; fires %u, held %u; shells: %s", RoleName(), g_hooked ? "yes" : "no", g_off[0] ? " - " : "", g_off,
            R::FreezeText(g_gate), g_fired.load(), g_held.load(),
            g_role == 1 ? (scene::PeerTakesWarShells() ? "the guest takes them (kCap2WarShells)" : "the guest does not take them") : "the host's drawn here (throw_sync)");
        if (!w.ok) return std::snprintf(msg, cap, "war_gimmicks: census refused: %s", w.why), false;
        LogCensus(w, " (war_gimmicks 0)", area, 12);
        return std::snprintf(msg, cap, "war_gimmicks: %u launcher(s), %u airplane(s), %u fixed gun(s); fires %u, held %u", w.c.launchers, w.c.airplanes,
                             w.c.fixed_guns, g_fired.load(), g_held.load()),
               true;
    }
    // op 1: the test burst (writes the launcher's shots left and its burst flag: hidden runs or sandboxed dev tools, review M12 (6))
    if (!automation::Enabled() && (!dev::Enabled() || dev::RealSaveRefusal()))
        return std::snprintf(msg, cap, "war_gimmicks 1: hidden runs, or dev tools on redirected saves only"), false;
    if (!g_hooked) return std::snprintf(msg, cap, "war_gimmicks 1: the launcher fire is not hooked (%s)", g_off), false;
    if (!w.ok) return std::snprintf(msg, cap, "war_gimmicks 1: census refused: %s", w.why), false;
    const int shots = R::BurstShots(v[1]);
    const double radius = R::BurstRadius(v[2]);
    const int i = R::PickBurst(w.launchers.data(), static_cast<int>(w.launchers.size()), radius);
    if (i < 0) {
        Log("[war] %s: test burst: no launcher that can aim within %.0f m (%u launcher(s) in this world)", RoleName(), radius, w.c.launchers);
        return std::snprintf(msg, cap, "war_gimmicks 1: no launcher that can aim within %.0f m", radius), false;
    }
    const std::uintptr_t o = w.objs[static_cast<std::size_t>(i)];
    const R::Launcher& l = w.launchers[static_cast<std::size_t>(i)];
    // still that launcher (its vtable and id), then the two fields; WriteProcessMemory: a stale address fails, never raises
    std::uint32_t id = 0;
    SIZE_T n1 = 0, n2 = 0;
    const std::int32_t s32 = shots;
    const std::uint8_t one = 1;
    const bool same = Q(o) == A(kClasses[kLauncher].vt) && mem::Rd(o + kActId, id) && id == l.id;
    if (same) g_burst_actor.store(o, std::memory_order_relaxed);
    const bool ok = same && WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(o + kOffShots), &s32, 4, &n1) && n1 == 4 &&
                    WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(o + kOffBurst), &one, 1, &n2) && n2 == 1;
    Log("[war] %s: test burst%s: launcher %05X at %.0f m (target mode %d%s), %d shot(s): %s", RoleName(), automation::Enabled() ? " (hidden run)" : " (dev tools)", l.id,
        l.dist, l.mode, l.target_us ? ", this Sam" : l.target_entity ? ", an entity" : ", a point", shots,
        ok ? (R::Frozen(g_gate) ? "set (held here: her launchers are frozen)" : "set (the game's update fires them)") : "NOT set (the launcher changed or the write failed)");
    return std::snprintf(msg, cap, "war_gimmicks 1: launcher %05X, %d shot(s)%s", l.id, shots, ok ? "" : " NOT set"), ok;
}

}  // namespace st::war
