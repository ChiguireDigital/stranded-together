// Round 34 G: the boss health buff. See boss_buff.hpp and docs/enemy-sync.md "Bosses (round 34)".
#include "boss_buff.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "boss_rules.hpp"
#include "boss_share_rules.hpp"
#include "log.hpp"
#include "partner_source.hpp"

namespace st::bossbuff {
namespace {

namespace mem = partner::mem;
namespace B = st::boss;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the two appliers (design round 34 A / G, Ghidra :8089)
// FUN_142FB6FB0(comp, entry): DSCliffDamageComponent's queue entry applied: the endurance +0x168 of the actor [comp+0x60] loses
// max(entry+0, entry+8), its stamina +0x164 loses entry+8 (x1.5 for some attacks), and 0x142FE9C10 takes entry+0 x a coefficient
// off its life +0x160 (round 35 [D]); the attack id is the u16 at entry+0xC.
// FUN_142FEA2E0(comp, entry): DSHiggsDamageComponent's entry applied: the actor's +0x158 loses entry+0x40; the attack id is the
// u16 at entry+0x5C; the boss is the actor id (u32) at [comp+0x48]+0x314.
constexpr std::uintptr_t kCliffApply = 0x142FB6FB0, kHiggsApply = 0x142FEA2E0;
constexpr const char* kCliffSig = "48 89 5C 24 20 56 48 81 EC 80 00 00 00 0F B7 42 0C 48 8B D9 B9 06 01 00 00";
constexpr const char* kHiggsSig = "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 30 48 8B 59 48 48 8B E9";

// The four integer argument registers pass through untouched (both take two; rax comes back as the original left it).
using ApplyFn = std::uintptr_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t);
ApplyFn o_cliff = nullptr, o_higgs = nullptr;
bool g_cliff_in = false, g_higgs_in = false;

std::atomic<bool> g_on{false};
std::atomic<std::uint32_t> g_faults{0};
bool g_installed = false;

// ---------------------------------------------------------------- the scales the hooks read (written by Update, game thread)
// One slot per boss: bits 0..20 the actor id, 21..23 the class, 32..63 the scale's float bits. A seqlock over the slots: a
// read that overlaps an Update gives 1.0 for that call (the next hit has the new table).
constexpr unsigned kSlots = 8;
std::atomic<std::uint32_t> g_seq{0};
std::atomic<std::uint32_t> g_count{0};
std::atomic<std::uint64_t> g_slot[kSlots] = {};
std::atomic<bool> g_any_scaled{false};  // some slot's scale is under 1.0 (Update): else the hooks read nothing at all

std::uint64_t Pack(std::uint32_t id, int cls, float scale) noexcept {
    std::uint32_t f = 0;
    std::memcpy(&f, &scale, 4);
    return (static_cast<std::uint64_t>(f) << 32) | (static_cast<std::uint64_t>(static_cast<unsigned>(cls) & 7u) << 21) | (id & 0x1FFFFFu);
}

// The scale for boss `id` of class `cls`: its own slot, else the only slot of its class, else 1.0.
double Lookup(int cls, std::uint32_t id) noexcept {
    const std::uint32_t s0 = g_seq.load(std::memory_order_acquire);
    if (s0 & 1u) return 1.0;
    const unsigned n = g_count.load(std::memory_order_relaxed);
    float exact = -1.0f, only = -1.0f;
    unsigned of_class = 0;
    for (unsigned i = 0; i < n && i < kSlots; ++i) {
        const std::uint64_t v = g_slot[i].load(std::memory_order_relaxed);
        if (static_cast<int>((v >> 21) & 7u) != cls) continue;
        float f = 0;
        const std::uint32_t bits = static_cast<std::uint32_t>(v >> 32);
        std::memcpy(&f, &bits, 4);
        ++of_class;
        only = f;
        if ((v & 0x1FFFFFu) == (id & 0x1FFFFFu)) exact = f;
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    if (g_seq.load(std::memory_order_relaxed) != s0) return 1.0;
    const float r = exact >= 0.0f ? exact : of_class == 1 ? only : 1.0f;
    return std::isfinite(r) && r > 0.0f && r <= 1.0f ? static_cast<double>(r) : 1.0;
}

// ---------------------------------------------------------------- the hooks' counters and lines
constexpr std::uint32_t kHitLines = 20;
std::atomic<std::uint32_t> g_lines{0};
std::atomic<std::uint32_t> g_win_hits{0};
std::atomic<std::int64_t> g_win_before_milli{0}, g_win_after_milli{0};
std::atomic<std::uint64_t> g_total_hits{0};

const char* ClsName(int cls) noexcept { return B::ClassName(static_cast<B::Class>(cls)); }

struct Hit {
    bool scaled = false;
    std::uint32_t id = 0;
    std::uint16_t attack = 0;
    float d0 = 0, d1 = 0, s0 = 0, s1 = 0;
};

// The hooks' own work: plain reads and writes of the entry the applier was handed (live, the game's own), the boss's id read
// without a fault. Under SEH in the callers (no objects with destructors here).
void ScaleCliff(std::uintptr_t comp, std::uintptr_t entry, Hit* h) noexcept {
    if (!comp || !entry || !g_any_scaled.load(std::memory_order_relaxed)) return;
    const std::uintptr_t actor = mem::Q(comp + 0x60);
    std::uint32_t id = 0;
    if (!actor || !mem::Rd(actor + 0x08, id)) return;
    const double s = Lookup(1, id);
    if (!(s < 1.0)) return;
    float* f = reinterpret_cast<float*>(entry);
    h->id = id & 0x1FFFFFu;
    h->attack = *reinterpret_cast<const std::uint16_t*>(entry + 0x0C);
    h->d0 = f[0], h->s0 = f[2];
    f[0] = B::ScaleValue(f[0], s);
    f[1] = B::ScaleValue(f[1], s);
    f[2] = B::ScaleValue(f[2], s);
    h->d1 = f[0], h->s1 = f[2];
    h->scaled = true;
}
void ScaleHiggs(std::uintptr_t comp, std::uintptr_t entry, Hit* h) noexcept {
    if (!comp || !entry || !g_any_scaled.load(std::memory_order_relaxed)) return;
    const std::uintptr_t ent = mem::Q(comp + 0x48);
    std::uint32_t id = 0;
    if (!ent || !mem::Rd(ent + 0x314, id)) return;
    const double s = Lookup(2, id);
    if (!(s < 1.0)) return;
    float* f = reinterpret_cast<float*>(entry + 0x40);
    h->id = id & 0x1FFFFFu;
    h->attack = *reinterpret_cast<const std::uint16_t*>(entry + 0x5C);
    h->d0 = *f;
    *f = B::ScaleValue(*f, s);
    h->d1 = *f;
    h->scaled = true;
}
int ScaleGuarded(int cls, std::uintptr_t comp, std::uintptr_t entry, Hit* h) noexcept {
    __try {
        if (cls == 1) ScaleCliff(comp, entry, h);
        else ScaleHiggs(comp, entry, h);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
void DetourFault(const char* where) noexcept {
    if (g_faults.fetch_add(1, std::memory_order_relaxed) == 0) {
        g_on.store(false);
        LogLater("[enemy] boss buff FAULT in %s: the buff stopped (the detours pass through)", where);
    }
}
void Count(int cls, const Hit& h) noexcept {
    const std::uint32_t k = g_lines.fetch_add(1, std::memory_order_relaxed);
    if (k < kHitLines)
        LogLater("[enemy] boss scale id %05X %s attack 0x%X: damage %.1f -> %.1f, stun %.1f -> %.1f", h.id, ClsName(cls), static_cast<unsigned>(h.attack),
                 static_cast<double>(h.d0), static_cast<double>(h.d1), static_cast<double>(h.s0), static_cast<double>(h.s1));
    g_win_hits.fetch_add(1, std::memory_order_relaxed);
    g_total_hits.fetch_add(1, std::memory_order_relaxed);
    auto milli = [](float v) -> std::int64_t {
        return std::isfinite(v) && std::fabs(v) < 1e7f ? static_cast<std::int64_t>(std::llround(static_cast<double>(v) * 1000.0)) : 0;
    };
    g_win_before_milli.fetch_add(milli(h.d0), std::memory_order_relaxed);
    g_win_after_milli.fetch_add(milli(h.d1), std::memory_order_relaxed);
}

thread_local bool t_in_apply = false;  // boss::Reentry: one scale per applier call (a nested call passes through)

// ---------------------------------------------------------------- round 35 S1: the shared Cliff (boss_share.cpp sets these)
// The guest's frozen Cliff copy (its actor; 0 none): no entry its applier is handed is applied (the original is not called: the
// caller 0x142FDA110 drops the entry from the queue either way). Zeroed damage was not enough: the applier always runs the life
// function 0x142FE9C10, whose phase test (+0x160 against his own +0x210's threshold) would start his escape ("Escape",
// FUN_142FE2090(.., 1)) on a copy whose life we write. His life is the host's, written by boss_share.
// The host's lethal guards (boss_hits_lethal=0): one per relayed hit the host applied, keyed by actor and attack, until its entry
// reaches the applier (then it also covers the rest of that queue flush, 2 ms) or `ms` pass. A matched entry (or one the handler
// merged into, +0x68 bit 22) is capped after the scale so his life stays >= 1 (bshare::LethalRoom). Entries no pending relayed
// hit names pass (the host's own, the game's scripted ones). Both off: H_Cliff is round 34's.
std::atomic<std::uintptr_t> g_mirror_actor{0};
std::atomic<std::uintptr_t> g_mirror_higgs{0};  // round 35 S2: her frozen Higgs copy's entity ([comp+0x48] in his applier)
std::atomic<std::uint32_t> g_mirror_higgs_id{0};
std::atomic<std::uint32_t> g_zeroed{0}, g_capped{0};
// Review fix: the mirror skip runs whether or not the buff is on (a fault in the scale or the lethal guard stops the buff, not the
// skip: her frozen copy's applier must never run); only a fault in the mirror check itself stops it (boss_share then releases).
std::atomic<bool> g_skip_fault{false};

constexpr unsigned kGuards = 8;
constexpr double kFlushMs = 2.0;
struct Guard {
    std::uintptr_t actor = 0;  // 0: free
    std::uint16_t attack = 0;
    std::uint32_t token = 0;
    std::uint64_t until = 0;       // GetTickCount64
    std::int64_t matched_qpc = 0;  // its entry reached the applier then (QPC; 0 not yet)
};
Guard g_guards[kGuards];
std::atomic<bool> g_guard_lock{false};
std::atomic<unsigned> g_guard_n{0};  // guards in use: the hook's lock-free early out
std::uint32_t g_guard_token = 0;
// A tiny spin lock: nothing inside it touches game memory (it cannot fault while held).
void GuardLock() noexcept {
    while (g_guard_lock.exchange(true, std::memory_order_acquire)) YieldProcessor();
}
void GuardUnlock() noexcept { g_guard_lock.store(false, std::memory_order_release); }
std::int64_t Qpc() noexcept {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return q.QuadPart;
}
std::atomic<std::int64_t> g_qpc_freq{0};
std::int64_t QpcFreq() noexcept {
    std::int64_t f = g_qpc_freq.load(std::memory_order_relaxed);
    if (!f) {
        LARGE_INTEGER q;
        QueryPerformanceFrequency(&q);
        f = q.QuadPart > 0 ? q.QuadPart : 1;
        g_qpc_freq.store(f, std::memory_order_relaxed);
    }
    return f;
}
void GuardFree(Guard& g) noexcept {
    if (!g.actor) return;
    g = Guard{};
    g_guard_n.fetch_sub(1, std::memory_order_relaxed);
}
// Under the lock: the guard that covers this entry (-1 none). An unmatched guard of the entry's attack first, then one of that
// attack in its flush window, then (a merged entry) any guard on the actor. Expired guards are freed on the way.
int GuardFind(std::uintptr_t actor, std::uint16_t attack, bool merged, std::uint64_t now, std::int64_t q) noexcept {
    const std::int64_t flush = static_cast<std::int64_t>(kFlushMs * static_cast<double>(QpcFreq()) / 1000.0);
    int best = -1, rank = 9;
    for (unsigned i = 0; i < kGuards; ++i) {
        Guard& g = g_guards[i];
        if (!g.actor) continue;
        if (now > g.until || (g.matched_qpc && q - g.matched_qpc > flush)) {
            GuardFree(g);
            continue;
        }
        if (g.actor != actor) continue;
        const int r = g.attack == attack ? (g.matched_qpc ? 1 : 0) : merged ? (g.matched_qpc ? 3 : 2) : 9;
        if (r < rank) rank = r, best = static_cast<int>(i);
    }
    return best;
}

// stage 0 (before the scale): 1 when the entry is the mirror's (not applied). stage 1 (after the scale): the cap. Under SEH.
int ShareCliff(std::uintptr_t comp, std::uintptr_t entry, int stage) noexcept {
    const std::uintptr_t ma = g_mirror_actor.load(std::memory_order_relaxed);
    if (!comp || !entry || (stage == 0 ? !ma : !g_guard_n.load(std::memory_order_relaxed))) return 0;
    const std::uintptr_t actor = mem::Q(comp + 0x60);
    if (!actor) return 0;
    float* f = reinterpret_cast<float*>(entry);
    if (stage == 0) {
        if (actor != ma) return 0;
        const std::uint32_t n = g_zeroed.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n <= 3 || n % 50 == 0) LogLater("[boss] her local damage on the mirror not applied (%u)", n);
        return 1;
    }
    const std::uint16_t attack = *reinterpret_cast<const std::uint16_t*>(entry + 0x0C);
    const bool merged = ((*reinterpret_cast<const std::uint32_t*>(entry + 0x68) >> 22) & 1u) != 0;  // the handler adds hits into it
    const std::uint64_t now = GetTickCount64();
    const std::int64_t q = Qpc();
    GuardLock();
    const int k = GuardFind(actor, attack, merged, now, q);
    if (k >= 0 && !g_guards[k].matched_qpc) g_guards[k].matched_qpc = q;
    GuardUnlock();
    if (k < 0) return 0;  // no pending relayed hit names it: the host's own and the game's scripted entries pass
    float life = 0, c34 = -1, c38 = -1;
    if (!mem::Rd(actor + 0x160, life)) return 0;
    const std::uintptr_t cfg = mem::Q(actor + 0xB8);
    if (cfg) mem::Rd(cfg + 0x34, c34), mem::Rd(cfg + 0x38, c38);
    const double room = bshare::LethalRoom(life, bshare::LifeCoef(c34, c38));
    if (!(std::isfinite(f[0]) && static_cast<double>(f[0]) > room)) return 0;
    const float was = f[0];
    f[0] = static_cast<float>(room);
    const std::uint32_t n = g_capped.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 5 || n % 50 == 0)
        LogLater("[boss] lethal guard: her hit's damage %.1f capped to %.1f (life %.1f, attack 0x%X%s) (%u)", static_cast<double>(was), room,
                 static_cast<double>(life), static_cast<unsigned>(attack), merged ? ", a merged entry" : "", n);
    return 0;
}
int ShareGuarded(std::uintptr_t comp, std::uintptr_t entry, int stage) noexcept {
    __try {
        return ShareCliff(comp, entry, stage);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
// Round 35 S2 (X8): the Higgs applier's entry for her frozen copy (its entity [comp+0x48], or the actor id at its +0x314) is not
// applied: her copy's life is the host's, and the applier's type-6 tar kill (AI var 0x144CAD73C := 0x13, life 0 in phase 2) and
// the phase-0/1 floor at 0 never run on it. 1: skip, 0: pass. Under SEH.
int ShareHiggs(std::uintptr_t comp) noexcept {
    const std::uintptr_t me = g_mirror_higgs.load(std::memory_order_relaxed);
    if (!comp || !me) return 0;
    const std::uintptr_t e = mem::Q(comp + 0x48);
    std::uint32_t id = 0;
    const std::uint32_t want = g_mirror_higgs_id.load(std::memory_order_relaxed) & 0x1FFFFFu;
    if (e != me && !(e && want && mem::Rd(e + 0x314, id) && (id & 0x1FFFFFu) == want)) return 0;
    const std::uint32_t n = g_zeroed.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 3 || n % 50 == 0) LogLater("[boss] her local damage on the mirror not applied (%u)", n);
    return 1;
}
int ShareHiggsGuarded(std::uintptr_t comp) noexcept {
    __try {
        return ShareHiggs(comp);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

std::uintptr_t H_Cliff(std::uintptr_t comp, std::uintptr_t entry, std::uintptr_t a3, std::uintptr_t a4) {
    B::Reentry re(t_in_apply);  // held across the original: a nested applier call inside it passes through
    if (re.First() && !g_skip_fault.load(std::memory_order_relaxed)) {  // review fix: the skip outside the buff's on gate
        const int z = ShareGuarded(comp, entry, 0);  // round 35 S1: the guest's frozen copy (nothing when none)
        if (z < 0) {
            g_skip_fault.store(true);
            DetourFault("the Cliff applier detour (the mirror check)");
        } else if (z == 1) {
            return 0;  // her frozen copy: the original is not called (a void applier; the caller drops the entry either way)
        }
    }
    if (re.First() && g_on.load(std::memory_order_relaxed)) {
        {
            Hit h;
            if (ScaleGuarded(1, comp, entry, &h) < 0) DetourFault("the Cliff applier detour");
            else if (h.scaled) Count(1, h);
            if (ShareGuarded(comp, entry, 1) < 0) DetourFault("the Cliff applier detour (the lethal guard)");  // round 35 S1
        }
    }
    return o_cliff(comp, entry, a3, a4);
}
std::uintptr_t H_Higgs(std::uintptr_t comp, std::uintptr_t entry, std::uintptr_t a3, std::uintptr_t a4) {
    B::Reentry re(t_in_apply);  // held across the original: a nested applier call inside it passes through
    if (re.First() && !g_skip_fault.load(std::memory_order_relaxed)) {  // review fix: the skip outside the buff's on gate
        const int z = ShareHiggsGuarded(comp);  // round 35 S2: the guest's frozen Higgs copy (nothing when none)
        if (z < 0) {
            g_skip_fault.store(true);
            DetourFault("the Higgs applier detour (the mirror check)");
        } else if (z == 1) {
            return 0;  // her frozen copy: the original is not called (a void applier, as the Cliff's)
        }
    }
    if (re.First() && g_on.load(std::memory_order_relaxed)) {
        {
            Hit h;
            if (ScaleGuarded(2, comp, entry, &h) < 0) DetourFault("the Higgs applier detour");
            else if (h.scaled) Count(2, h);
        }
    }
    return o_higgs(comp, entry, a3, a4);
}

bool Hook(std::uintptr_t va, void* detour, void** orig, const char* what) {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS s = MH_CreateHook(target, detour, orig);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s == MH_OK) return true;
    MH_RemoveHook(target);
    *orig = nullptr;
    Log("[enemy] boss buff: the %s detour not hooked (%s)", what, MH_StatusToString(s));
    return false;
}

// ---------------------------------------------------------------- the game thread
B::BuffCfg g_bcfg;
double g_next_sum_ms = 0, g_win_start_ms = 0;
bool g_fault_logged = false, g_once_logged = false;
struct Seen {
    std::uint32_t id = 0;
    int cls = 0;
    int milli = -1;  // the scale logged last (x1000)
    const char* mode = "";
};
Seen g_seen[16];
unsigned g_seen_n = 0;

}  // namespace

void Install(const Config& cfg) noexcept {
    g_bcfg.on = cfg.boss_buff;
    g_bcfg.health_mult = B::ClampMult(cfg.boss_health_mult);
    g_bcfg.classes = cfg.boss_buff_classes;
    g_bcfg.when = cfg.boss_buff_when == 2 ? 2 : 1;
    if (!cfg.boss_buff) {
        Log("[enemy] boss buff off (boss_buff=0): no detours");
        return;
    }
    if (!mem::Base()) {
        Log("[enemy] boss buff off: ds.exe base unknown");
        return;
    }
    unsigned checks = 0, ok = 0;
    if (cfg.boss_buff_classes & B::Bit(B::Class::cliff)) {
        ++checks;
        if (mem::CodeMatches(A(kCliffApply), kCliffSig)) {
            ++ok;
            g_cliff_in = Hook(kCliffApply, reinterpret_cast<void*>(&H_Cliff), reinterpret_cast<void**>(&o_cliff), "Cliff applier");
        } else {
            Log("[enemy] boss buff OFF for cliff: byte check FAILED: the Cliff applier FUN_142FB6FB0 at 0x%llX",
                static_cast<unsigned long long>(kCliffApply));
        }
    }
    if (cfg.boss_buff_classes & B::Bit(B::Class::higgs)) {
        ++checks;
        if (mem::CodeMatches(A(kHiggsApply), kHiggsSig)) {
            ++ok;
            g_higgs_in = Hook(kHiggsApply, reinterpret_cast<void*>(&H_Higgs), reinterpret_cast<void**>(&o_higgs), "Higgs applier");
        } else {
            Log("[enemy] boss buff OFF for higgs: byte check FAILED: the Higgs applier FUN_142FEA2E0 at 0x%llX",
                static_cast<unsigned long long>(kHiggsApply));
        }
    }
    g_on.store(g_cliff_in || g_higgs_in);
    g_installed = true;
    char hooks[64] = {};
    std::snprintf(hooks, sizeof(hooks), "cliff %s, higgs %s", g_cliff_in ? "in" : "OUT", g_higgs_in ? "in" : "OUT");
    char classes[96] = {};
    if (!B::ClassesText(cfg.boss_buff_classes, classes, sizeof(classes))) std::snprintf(classes, sizeof(classes), "(none)");
    Log("[enemy] boss buff: byte checks %u/%u ok (%s); scale %.2f with a partner, classes %s, when %s", ok, checks, hooks,
        1.0 / g_bcfg.health_mult, classes, g_bcfg.when == 2 ? "2 (a partner present)" : "1 (shared mode)");
}

void Update(const Target* t, unsigned n) noexcept {
    if (!g_installed) return;
    if (n > kSlots) n = kSlots;
    g_seq.fetch_add(1, std::memory_order_acq_rel);  // odd: being written
    std::atomic_thread_fence(std::memory_order_release);
    for (unsigned i = 0; i < n; ++i) g_slot[i].store(Pack(t[i].id, t[i].cls, static_cast<float>(t[i].scale)), std::memory_order_relaxed);
    g_count.store(n, std::memory_order_relaxed);
    g_seq.fetch_add(1, std::memory_order_release);  // even: done
    bool any = false;
    for (unsigned i = 0; i < n; ++i) any = any || t[i].scale < 1.0;
    g_any_scaled.store(any, std::memory_order_relaxed);
    for (unsigned i = 0; i < n; ++i) {
        const Target& x = t[i];
        const int milli = static_cast<int>(std::lround(x.scale * 1000.0));
        Seen* s = nullptr;
        for (unsigned k = 0; k < g_seen_n; ++k)
            if (g_seen[k].id == x.id && g_seen[k].cls == x.cls) s = &g_seen[k];
        if (!s) {
            s = &g_seen[g_seen_n < 16 ? g_seen_n++ : 15];
            *s = Seen{x.id, x.cls, -1, ""};
        }
        if (s->milli != milli || std::strcmp(s->mode, x.mode) != 0) {
            s->milli = milli, s->mode = x.mode;
            Log("[enemy] boss buff: scale %.2f for %s id %05X: mode %s, authoritative %d, partner %d%s", x.scale, ClsName(x.cls), x.id, x.mode,
                x.authoritative ? 1 : 0, x.partner ? 1 : 0, x.test_partner ? " (the test partner)" : "");
        }
        if (!g_once_logged && g_bcfg.on && g_bcfg.when != 2 && milli == 1000 && std::strcmp(x.mode, "shared") != 0 && std::strcmp(x.mode, "none") != 0 &&
            (g_bcfg.classes & B::Bit(static_cast<B::Class>(x.cls)))) {
            g_once_logged = true;
            Log("[enemy] boss buff: scale 1.00 for %s: mode %s (the buff applies where both players' damage reaches one boss)", ClsName(x.cls), x.mode);
        }
    }
}

void Tick(double now_ms) noexcept {
    if (!g_installed) return;
    LogFlushLater();  // the hooks' lines (worker threads only format them)
    if (g_faults.load(std::memory_order_relaxed) && !g_fault_logged) {
        g_fault_logged = true;
        Log("[enemy] boss buff stopped after a fault: %llu hits were scaled before it", static_cast<unsigned long long>(g_total_hits.load()));
    }
    if (now_ms < g_next_sum_ms) return;
    if (g_next_sum_ms > 0) {
        const std::uint32_t hits = g_win_hits.exchange(0, std::memory_order_relaxed);
        const std::int64_t before = g_win_before_milli.exchange(0, std::memory_order_relaxed);
        const std::int64_t after = g_win_after_milli.exchange(0, std::memory_order_relaxed);
        if (hits)
            Log("[enemy] boss scale summary: %u hits, damage %.1f -> %.1f in %.0f s", hits, static_cast<double>(before) / 1000.0,
                static_cast<double>(after) / 1000.0, (now_ms - g_win_start_ms) / 1000.0);
    }
    g_win_start_ms = now_ms;
    g_next_sum_ms = now_ms + 10000.0;
}

bool Hooked(int cls) noexcept {
    if (!g_on.load(std::memory_order_relaxed)) return false;
    return cls == 1 ? g_cliff_in : cls == 2 ? g_higgs_in : false;
}

bool MirrorSkipOk(int cls) noexcept {
    if (g_skip_fault.load(std::memory_order_relaxed)) return false;
    return cls == 1 ? g_cliff_in : cls == 2 ? g_higgs_in : false;
}

void SetMirrorActor(std::uintptr_t actor) noexcept { g_mirror_actor.store(actor, std::memory_order_relaxed); }
void SetMirrorHiggs(std::uintptr_t entity, std::uint32_t id) noexcept {
    g_mirror_higgs_id.store(entity ? id : 0, std::memory_order_relaxed);
    g_mirror_higgs.store(entity, std::memory_order_relaxed);
}
unsigned MirrorZeroed() noexcept { return g_zeroed.load(std::memory_order_relaxed); }
std::uint32_t SetLethalGuard(std::uintptr_t actor, std::uint16_t attack, unsigned ms) noexcept {
    QpcFreq();  // its one-time read here, on the game thread
    std::uint32_t token = 0;
    GuardLock();
    if (!actor || !ms) {
        for (Guard& g : g_guards) GuardFree(g);
    } else {
        Guard* slot = nullptr;
        for (Guard& g : g_guards)
            if (!g.actor) {
                slot = &g;
                break;
            }
        if (!slot) {  // all 8 pending: the one that ends first gives way
            slot = &g_guards[0];
            for (Guard& g : g_guards)
                if (g.until < slot->until) slot = &g;
            GuardFree(*slot);
        }
        if (++g_guard_token == 0) ++g_guard_token;
        token = g_guard_token;
        slot->actor = actor, slot->attack = attack, slot->token = token, slot->until = GetTickCount64() + ms, slot->matched_qpc = 0;
        g_guard_n.fetch_add(1, std::memory_order_relaxed);
    }
    GuardUnlock();
    return token;
}
void DropLethalGuard(std::uint32_t token) noexcept {
    if (!token) return;
    GuardLock();
    for (Guard& g : g_guards)
        if (g.actor && g.token == token) GuardFree(g);
    GuardUnlock();
}
unsigned LethalCapped() noexcept { return g_capped.load(std::memory_order_relaxed); }

}  // namespace st::bossbuff
