// Story guest lock. See story_lock.hpp.
#include "story_lock.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>

#include "MinHook.h"
#include "coop_session.hpp"
#include "game_actions.hpp"
#include "log.hpp"
#include "newgame_together.hpp"
#include "order_relay.hpp"
#include "partner_source.hpp"
#include "story_state.hpp"

namespace st::storylock {
namespace {
namespace mem = partner::mem;
namespace sr = storyrules;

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

constexpr ULONGLONG kNoteMs = 8000;      // the banner after a refusal / at a terminal
constexpr double kCheckAfterMs = 5000;   // the story re-read after a delivery's refusal
constexpr double kTerminalPollMs = 250;

using FnOrder = std::uint8_t (*)(std::uintptr_t, std::uint64_t, std::uint8_t, std::uint8_t);
FnOrder o_start = nullptr, o_success = nullptr;
std::atomic<bool> g_on{false};
std::atomic<int> g_bits{0};
std::atomic<unsigned> g_refused{0};
std::atomic<ULONGLONG> g_last_log{0};
std::atomic<std::uint64_t> g_last_id{0};
std::atomic<ULONGLONG> g_note_until{0};
std::atomic<int> g_note{0};  // sr::LockNote
// Round 39 (G47): the wide lock after a followed cutscene (cut_diff.cpp sets it).
std::atomic<ULONGLONG> g_wide_until{0};
std::atomic<const char*> g_wide_why{"after a followed cutscene"};
std::atomic<unsigned> g_wide_only{0}, g_wide_all{0};

// The refusals for Tick (the hook pushes, the game thread drains; both on the game's threads, never long under the lock).
struct Refusal {
    std::uint64_t id = 0;
    int order = 0;
    sr::LockKind kind = sr::LockKind::none;
    bool success = false;
};
SRWLOCK g_q_lock = SRWLOCK_INIT;
constexpr unsigned kQueue = 8;
Refusal g_q[kQueue];
unsigned g_q_n = 0;
unsigned g_q_lost = 0;

// Tick's state (game thread).
struct Check {
    bool on = false;
    Refusal r;
    double at = 0;
    bool have0 = false;
    std::uint32_t done_crc0 = 0;
    int completed0 = 0;
};
Check g_check;
double g_next_term = 0;
bool g_at_terminal = false;
unsigned g_terminals = 0;

void Note(sr::LockNote n) noexcept {
    g_note.store(static_cast<int>(n));
    g_note_until.store(GetTickCount64() + kNoteMs);
}

// The order's kind and Order No. from the main / sub list (none when the list is not readable or the id is not in it).
sr::LockKind Classify(std::uintptr_t ms, std::uint64_t id, int* order_out) noexcept {
    *order_out = 0;
    if (!ms || !id) return sr::LockKind::none;
    const std::uintptr_t list = mem::Q(ms + kMsList);
    std::int32_t n = 0;
    const std::uintptr_t items = list ? mem::Q(list + 8) : 0;
    if (!list || !items || !mem::Rd(list, n) || n <= 0 || n > 4096) return sr::LockKind::none;
    for (std::int32_t i = 0; i < n; ++i) {
        const std::uintptr_t res = mem::Q(items + 8ull * static_cast<std::uintptr_t>(i));
        std::uint64_t rid = 0;
        if (!res || !mem::Rd(res + kResId, rid) || rid != id) continue;
        std::uint8_t kind = 0xFF;
        std::uint16_t cat = 0xFFFF;
        std::int32_t order = 0;
        if (!mem::Rd(res + kResKind, kind) || !mem::Rd(res + kResCat, cat) || !mem::Rd(res + kResOrder, order)) return sr::LockKind::none;
        *order_out = order;
        return sr::LockKindOf(kind, cat, order);
    }
    return sr::LockKind::none;
}

bool Refuse(std::uintptr_t ms, std::uint64_t id, bool success) noexcept {
    if (!g_on.load() || !coop::Active()) return false;
    // GitHub issue #3: a guest who co-started the host's New Game plays her own opening in her sandbox world (her saves redirected and
    // refused, the game server gated) until the host's first save comes; its scripted Order 1 start is what runs that opening, and the
    // host cannot lead a story of a world he is not in. The lock is back as soon as she loads (or adopts) his save.
    if (ngt::GuestCoStarted()) {
        static std::atomic<unsigned> s_logged{0};
        if (s_logged.fetch_add(1) < 8)
            Log("[story] guest lock: the game's %s of order id %llu runs: her own New Game opening (New Game together) is not the host's story",
                success ? "completion" : "start", static_cast<unsigned long long>(id));
        return false;
    }
    int order = 0;
    const sr::LockKind kind = Classify(ms, id, &order);
    const int bits = g_bits.load();
    const ULONGLONG t = GetTickCount64();
    const bool wide = t < g_wide_until.load();
    if (!(success ? sr::LockRefusesSuccessIn(bits, kind, wide) : sr::LockRefusesStartIn(bits, kind, wide))) return false;
    const bool by_bits = success ? sr::LockRefusesSuccess(bits, kind) : sr::LockRefusesStart(bits, kind);
    g_refused.fetch_add(1);
    if (wide) g_wide_all.fetch_add(1);
    if (wide && !by_bits) g_wide_only.fetch_add(1);
    Note(sr::LockNoteOf(success));
    if (g_last_id.exchange(id) != id || t - g_last_log.load() > 10000) {  // once per id per 10 s (the game may ask again)
        g_last_log.store(t);
        if (wide && !by_bits)
            Log("[story] guest lock (wide, %s): the game's %s of %s Order %d (id %llu) refused: every order waits %.0f s more (story_guest_lock=%d "
                "would let it run)",
                g_wide_why.load(), success ? "completion" : "start", sr::LockKindLabel(kind), order, static_cast<unsigned long long>(id),
                static_cast<double>(g_wide_until.load() - t) / 1000.0, bits);
        else {
            char also[96] = {};
            if (wide)
                std::snprintf(also, sizeof(also), "; the wide lock %s too (%.0f s more)", g_wide_why.load(),
                              static_cast<double>(g_wide_until.load() - t) / 1000.0);
            if (success)
                Log("[story] guest lock: the game's completion of %s Order %d (id %llu) refused: it counts on the host's game (story_guest_lock=%d)%s",
                    sr::LockKindName(kind), order, static_cast<unsigned long long>(id), bits, also);
            else
                Log("[story] guest lock: the game's start of %s Order %d (id %llu) refused: the host leads the story (story_guest_lock=%d)%s",
                    sr::LockKindName(kind), order, static_cast<unsigned long long>(id), bits, also);
        }
        AcquireSRWLockExclusive(&g_q_lock);
        if (g_q_n < kQueue) g_q[g_q_n++] = Refusal{id, order, kind, success};
        else ++g_q_lost;
        ReleaseSRWLockExclusive(&g_q_lock);
    }
    return true;
}

std::uint8_t H_Start(std::uintptr_t ms, std::uint64_t id, std::uint8_t a, std::uint8_t b) {
    if (Refuse(ms, id, false)) return 0;
    return o_start(ms, id, a, b);
}
std::uint8_t H_Success(std::uintptr_t ms, std::uint64_t id, std::uint8_t a, std::uint8_t b) {
    if (Refuse(ms, id, true)) return 0;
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

bool InProgress(const sr::Summary& s, std::uint64_t id) noexcept {
    for (int i = 0; i < s.progress_count; ++i)
        if (s.progress_id[i] == id) return true;
    return false;
}

// A refusal, on the game thread: what the relay (M9 G67) would send the host, and the story to compare 5 s later.
void Relay(const Refusal& r, double now) noexcept {
    if (!r.success) {
        Log("[story] guest lock: nothing to relay for the start of Order %d (id %llu): the host starts orders, story follow brings them", r.order,
            static_cast<unsigned long long>(r.id));
        return;
    }
    char pieces[400] = {};
    const int n = orders::OwnPiecesOf(static_cast<std::uint32_t>(r.id), pieces, sizeof(pieces));
    sr::Summary s;
    const bool have = story::ReadNow(&s) && s.valid;
    char story[120] = "her story unread";
    if (have) std::snprintf(story, sizeof(story), "her done crc 0x%08X, %d completed", s.done_crc, s.completed_count);
    Log("[story] guest lock: would relay to the host (not built: M9 G67): the delivery of Order %d (%s, id %llu); the order pieces her Sam "
        "carries for it: %s; %s",
        r.order, sr::LockKindName(r.kind), static_cast<unsigned long long>(r.id), n < 0 ? "not read" : pieces, story);
    g_check = Check{};
    g_check.on = true;
    g_check.r = r;
    g_check.at = now + kCheckAfterMs;
    g_check.have0 = have;
    g_check.done_crc0 = s.done_crc;
    g_check.completed0 = s.completed_count;
}

void CheckTick(double now) noexcept {
    if (!g_check.on || now < g_check.at) return;
    g_check.on = false;
    sr::Summary s;
    if (!story::ReadNow(&s) || !s.valid || !g_check.have0) {
        Log("[story] guest lock: %.0f s after the refusal of Order %d (id %llu): her story unread, not checked", kCheckAfterMs / 1000.0, g_check.r.order,
            static_cast<unsigned long long>(g_check.r.id));
        return;
    }
    const bool same = s.done_crc == g_check.done_crc0 && s.completed_count == g_check.completed0;
    Log("[story] guest lock: %.0f s after the refusal of Order %d (id %llu): %s here, done crc 0x%08X %s (%d completed)", kCheckAfterMs / 1000.0,
        g_check.r.order, static_cast<unsigned long long>(g_check.r.id), InProgress(s, g_check.r.id) ? "still in progress" : "not in progress",
        s.done_crc, same ? "unchanged" : "CHANGED", s.completed_count);
}

// Her terminal (TerminalOperation / TerminalOperationSimple, gs bits 0 / 1): the banner once per visit while deliveries are locked.
void TerminalTick(double now) noexcept {
    if (now < g_next_term) return;
    g_next_term = now + kTerminalPollMs;
    if (!(g_bits.load() & sr::kLockAll) || !coop::Active()) return;
    std::uint64_t cur = 0, req = 0;
    const bool at = game::ReadGameState(&cur, &req) && (cur & 0x3ull) != 0;
    if (at == g_at_terminal) return;
    g_at_terminal = at;
    if (!at) return;
    ++g_terminals;
    Note(sr::LockNote::terminal);
    Log("[story] guest lock: at a terminal (#%u, gs 0x%llX): her deliveries here count on the host's game (%s locked)", g_terminals,
        static_cast<unsigned long long>(cur & 0x3ull), sr::LockBitsText(g_bits.load()));
}

}  // namespace

void Install(const Config& cfg) noexcept {
    const int bits = cfg.story_guest_lock & sr::kLockAll;
    if (!bits) {
        if (cfg.role == Role::guest && cfg.host_save) Log("[story] guest lock off (story_guest_lock=0): her game may start and complete orders alone");
        return;
    }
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
    g_bits.store(bits);
    g_on.store(true);
    Log("[story] guest lock on (story_guest_lock=%d: %s): the game's order success 0x%llX of %s and the start 0x%llX of %s are refused in our "
        "game while the host-held session runs; the host leads the story",
        bits, sr::LockBitsText(bits), static_cast<unsigned long long>(kOrderSuccess), sr::LockBitsText(bits),
        static_cast<unsigned long long>(kOrderStart), (bits & sr::kLockMain) ? "main orders" : "nothing");
}

bool Active() noexcept { return g_on.load(); }
int Bits() noexcept { return g_on.load() ? g_bits.load() : 0; }
unsigned RefusedCount() noexcept { return g_refused.load(); }

void SetWide(unsigned long long until_tick, const char* why) noexcept {
    if (why) g_wide_why.store(why);
    g_wide_until.store(static_cast<ULONGLONG>(until_tick));
}
bool WideNow() noexcept { return g_on.load() && GetTickCount64() < g_wide_until.load(); }
unsigned WideOnlyCount() noexcept { return g_wide_only.load(); }
unsigned WideRefusedCount() noexcept { return g_wide_all.load(); }

sr::LockNote CurrentNote() noexcept {
    if (!g_on.load() || GetTickCount64() >= g_note_until.load()) return sr::LockNote::none;
    return static_cast<sr::LockNote>(g_note.load());
}

void Tick(double now_ms) noexcept {
    if (!g_on.load()) return;
    Refusal q[kQueue];
    unsigned n = 0, lost = 0;
    AcquireSRWLockExclusive(&g_q_lock);
    for (; n < g_q_n; ++n) q[n] = g_q[n];
    g_q_n = 0;
    lost = g_q_lost;
    g_q_lost = 0;
    ReleaseSRWLockExclusive(&g_q_lock);
    if (lost) Log("[story] guest lock: %u refusal(s) not listed (the queue was full)", lost);
    for (unsigned i = 0; i < n; ++i) Relay(q[i], now_ms);
    CheckTick(now_ms);
    TerminalTick(now_ms);
}

}  // namespace st::storylock
