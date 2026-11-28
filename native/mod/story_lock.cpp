// Story guest lock. See story_lock.hpp.
#include "story_lock.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>

#include "MinHook.h"
#include "coop_session.hpp"
#include "log.hpp"
#include "partner_source.hpp"

namespace st::storylock {
namespace {
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

constexpr std::uintptr_t kOrderStart = 0x1433B80A0;    // u8 (MS, u64 id, u8, u8): CanStart, then the start queued
constexpr std::uintptr_t kOrderSuccess = 0x1433B82D0;  // u8 (MS, u64 id, u8, u8): attempt 4 / 0x800 only; the success queued
constexpr std::uintptr_t kMsList = 0x618B0;            // DSMissionSystem: the main / sub resource list {i32 n, i32 cap, T**}
constexpr std::uintptr_t kResId = 0x38, kResOrder = 0x40, kResCat = 0x44, kResKind = 0x46;
// the list layout is the one GetMainMissionIdArray 0x1433CD980 reads (story_state.cpp checks the same bytes)
constexpr const char* kListSig =
    "4C 8B DC 53 57 48 83 EC 68 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 48 48 8B 05 ?? ?? ?? ?? 48 8B D9 49 89 73 18 4D 89 63 E8 48 8B 90 B0 18 06 00";

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kOrderStart, "40 53 56 41 56 41 57 48 83 EC 48 45 0F B6 F8 45 0F B6 F1 45 33 C0 48 8B DA 48 8B F1 E8 ?? ?? ?? ??", "order start 0x1433B80A0"},
    {kOrderSuccess, "40 53 55 41 54 41 56 41 57 48 83 EC 40 45 0F B6 F8 48 8B E9 48 81 C1 A8 00 00 00 41 B0 FF 45 0F B6 E1 48 8B DA E8 ?? ?? ?? ??",
     "order success 0x1433B82D0"},
    {0x1433CD980, kListSig, "GetMainMissionIdArray 0x1433CD980 (the list +0x618B0)"},
};
// clang-format on

using FnOrder = std::uint8_t (*)(std::uintptr_t, std::uint64_t, std::uint8_t, std::uint8_t);
FnOrder o_start = nullptr, o_success = nullptr;
std::atomic<bool> g_on{false};
std::atomic<unsigned> g_refused{0};
std::atomic<ULONGLONG> g_last_log{0};
std::atomic<std::uint64_t> g_last_id{0};

// The main order's Order No. (> 0), 0 for any other mission or when the list is not readable.
int MainOrder(std::uintptr_t ms, std::uint64_t id) noexcept {
    if (!ms || !id) return 0;
    const std::uintptr_t list = mem::Q(ms + kMsList);
    std::int32_t n = 0;
    const std::uintptr_t items = list ? mem::Q(list + 8) : 0;
    if (!list || !items || !mem::Rd(list, n) || n <= 0 || n > 4096) return 0;
    for (std::int32_t i = 0; i < n; ++i) {
        const std::uintptr_t res = mem::Q(items + 8ull * static_cast<std::uintptr_t>(i));
        std::uint64_t rid = 0;
        if (!res || !mem::Rd(res + kResId, rid) || rid != id) continue;
        std::uint8_t kind = 0xFF;
        std::uint16_t cat = 0xFFFF;
        std::int32_t order = 0;
        if (!mem::Rd(res + kResKind, kind) || !mem::Rd(res + kResCat, cat) || !mem::Rd(res + kResOrder, order)) return 0;
        return kind <= 1 && cat == 0 && order > 0 ? order : 0;
    }
    return 0;
}

bool Refuse(std::uintptr_t ms, std::uint64_t id, const char* what) noexcept {
    if (!g_on.load() || !coop::Active()) return false;
    const int order = MainOrder(ms, id);
    if (order <= 0) return false;
    g_refused.fetch_add(1);
    const ULONGLONG t = GetTickCount64();
    if (g_last_id.exchange(id) != id || t - g_last_log.load() > 10000) {
        g_last_log.store(t);
        Log("[story] guest lock: the game's %s of main Order %d (id %llu) refused: the host leads the story (story_guest_lock=1)", what, order,
            static_cast<unsigned long long>(id));
    }
    return true;
}

std::uint8_t H_Start(std::uintptr_t ms, std::uint64_t id, std::uint8_t a, std::uint8_t b) {
    if (Refuse(ms, id, "start")) return 0;
    return o_start(ms, id, a, b);
}
std::uint8_t H_Success(std::uintptr_t ms, std::uint64_t id, std::uint8_t a, std::uint8_t b) {
    if (Refuse(ms, id, "completion")) return 0;
    return o_success(ms, id, a, b);
}

bool Hook(std::uintptr_t va, void* detour, void** orig) {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[story] guest lock OFF: the hook on 0x%llX failed (%s)", static_cast<unsigned long long>(va), MH_StatusToString(st));
    }
    return st == MH_OK;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    if (!cfg.story_guest_lock) return;
    if (cfg.role != Role::guest || !cfg.host_save) {
        Log("[story] guest lock not used: %s", cfg.role != Role::guest ? "not a guest (the host leads the story)" : "host_save=0 (no host-held save)");
        return;
    }
    for (const Site& s : kSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) continue;
        Log("[story] guest lock OFF: %s (0x%llX) byte check failed", s.name, static_cast<unsigned long long>(s.va));
        return;
    }
    if (!Hook(kOrderStart, reinterpret_cast<void*>(&H_Start), reinterpret_cast<void**>(&o_start))) return;
    if (!Hook(kOrderSuccess, reinterpret_cast<void*>(&H_Success), reinterpret_cast<void**>(&o_success))) {
        MH_DisableHook(reinterpret_cast<void*>(A(kOrderStart)));
        MH_RemoveHook(reinterpret_cast<void*>(A(kOrderStart)));
        return;
    }
    g_on.store(true);
    Log("[story] guest lock on: the game's main order start 0x%llX and success 0x%llX are refused in our game while the host-held session runs; the "
        "host leads the story",
        static_cast<unsigned long long>(kOrderStart), static_cast<unsigned long long>(kOrderSuccess));
}

bool Active() noexcept { return g_on.load(); }
unsigned RefusedCount() noexcept { return g_refused.load(); }

}  // namespace st::storylock
