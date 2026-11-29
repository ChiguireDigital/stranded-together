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
#include "log.hpp"
#include "partner_source.hpp"

namespace st::bossbuff {
namespace {

namespace mem = partner::mem;
namespace B = st::boss;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the two appliers (design round 34 A / G, Ghidra :8089)
// FUN_142FB6FB0(comp, entry): DSCliffDamageComponent's queue entry applied: the life +0x168 of the actor [comp+0x60] loses
// max(entry+0, entry+8), its +0x164 loses entry+8 (x1.5 for some attacks); the attack id is the u16 at entry+0xC.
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

std::uintptr_t H_Cliff(std::uintptr_t comp, std::uintptr_t entry, std::uintptr_t a3, std::uintptr_t a4) {
    B::Reentry re(t_in_apply);  // held across the original: a nested applier call inside it passes through
    if (re.First() && g_on.load(std::memory_order_relaxed)) {
        Hit h;
        if (ScaleGuarded(1, comp, entry, &h) < 0) DetourFault("the Cliff applier detour");
        else if (h.scaled) Count(1, h);
    }
    return o_cliff(comp, entry, a3, a4);
}
std::uintptr_t H_Higgs(std::uintptr_t comp, std::uintptr_t entry, std::uintptr_t a3, std::uintptr_t a4) {
    B::Reentry re(t_in_apply);  // held across the original: a nested applier call inside it passes through
    if (re.First() && g_on.load(std::memory_order_relaxed)) {
        Hit h;
        if (ScaleGuarded(2, comp, entry, &h) < 0) DetourFault("the Higgs applier detour");
        else if (h.scaled) Count(2, h);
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

}  // namespace st::bossbuff
