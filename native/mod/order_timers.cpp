// The order timers and the guest's timer hold. See order_timers.hpp; the pure part (the wire, the log and notice text, the
// hold decision) is order_rules.hpp, unit-tested in tests/order_rules_tests.cpp.
#include "order_timers.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_session.hpp"
#include "link.hpp"
#include "log.hpp"
#include "order_relay.hpp"
#include "partner_source.hpp"

namespace st::ordertimers {
namespace {
namespace mem = partner::mem;
namespace R = orderrules;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---- the mission event timers
constexpr std::uintptr_t kUpdate = 0x143356720;     // void (timer*, float dt): one timer's frame (the CountEnd post)
constexpr std::uintptr_t kMsGlobal = 0x147C0AFF8;   // DSMissionSystem*
constexpr std::uintptr_t kLookupLoad = 0x1433CCDCB; // mov rax,[kMsGlobal] in the scripts' timer lookup 0x1433CCDB0
constexpr std::uintptr_t kCtorAVt = 0x1433301DE, kCtorBVt = 0x1433306BE;  // lea rax,[vtable] in the two constructors
constexpr std::uintptr_t kVtA = 0x143EB8520, kVtB = 0x143EB85B0;
constexpr std::uintptr_t kStartA = 0x143350E80, kSetCurA = 0x1433527D0, kSetCurB = 0x143352830;
constexpr std::uintptr_t kSlotStart = 0x08, kSlotSetCur = 0x28;
constexpr std::uintptr_t kMsTimers = 0x50;          // DSMissionSystem +0x50: the timer manager (i32 count, +8 the pointers)
constexpr std::uintptr_t kTRes = 0x10, kTId = 0x1C, kTState = 0x20, kTMission = 0x28, kTLimit = 0x30, kTElapsed = 0x38, kTFlags = 0x58;
constexpr std::uintptr_t kResDisplay = 0x24;        // DSMissionEventTimerResource.DisplayMethodType (u8)
constexpr int kMaxScan = 512;
// ---- the scene count timers
constexpr std::uintptr_t kCountFind = 0x14345B2D0;  // FindDSCountTimerFromHashCode: mov r8,[kGmGlobal]; +0x488 / +0x480
constexpr std::uintptr_t kGmGlobal = 0x147BF83C0;
constexpr std::uintptr_t kGmCount = 0x480, kGmCountArr = 0x488;
constexpr std::uintptr_t kCRes = 0x20, kCData = 0x28, kCHashRes = 0x30, kCHash = 0x20, kCDataElapsed = 0x18, kCDataState = 0x10;
constexpr std::uintptr_t kCountTimeSeconds = 0x44; // DSCountTimer.TimeSeconds (float; Decima RTTI member)

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kUpdate, "40 53 56 48 81 EC A8 00 00 00 C5 F8 29 B4 24 90 00 00 00 C5 78 29 4C 24 60 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 50 8B 59 20 48 8B F1 4C 8B 49 58 41 B8 04 00 00 00",
     "the timer update 0x143356720 (+0x20 state, +0x58 the flag byte)"},
    {0x143356784, "41 83 E8 01 74 26 41 83 E8 01 74 19 41 83 E8 01 74 0C 41 83 F8 01 75 16", "the asked-for change 0x143356784"},
    {0x1433568FE, "C5 FB 10 76 38 C5 CB 5A C6 C5 F8 2F 46 30 72 7A 8B 7E 1C 48 8D 4C 24 20 48 8B 5E 28",
     "the end test 0x1433568FE (+0x38 elapsed >= +0x30 limit)"},
    {0x14335695C, "C7 44 24 44 02 00 00 00 E8", "the CountEnd post 0x14335695C (type 2)"},
    {0x143356973, "48 8B 46 58 80 08 08", "the end's flag 0x143356973"},
    {0x143356B23, "C5 FB 5A C8 48 8B CA E8 ?? ?? ?? ??", "the timer loop's call 0x143356B2A"},
    {0x1433C4051, "48 8B 4E 50 E8 ?? ?? ?? ??", "the mission system tick's timer loop 0x1433C4051 (+0x50)"},
    {0x1433CCDB0, "48 83 EC 38 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 28 4C 8B C1 48 85 C9 74 3D 48 8B 05 ?? ?? ?? ?? 48 8B 48 50 48 85 C9 74 2D",
     "the scripts' timer lookup 0x1433CCDB0"},
    {0x14333B830, "48 63 01 85 C0 7E 2A 48 8B 49 08 4C 8B D8 45 33 D2 48 8B 01 4C 39 40 28 75 06 44 39 48 1C 74 0E",
     "the timer find 0x14333B830 (count, +8 pointers, +0x28 mission, +0x1C id)"},
    {kStartA, "83 79 20 00 74 15 48 8B 41 58 80 08 40", "the timer Start 0x143350E80"},
    {kSetCurA, "4C 8B 49 68 4C 8B C1 C5 FB 11 49 38", "the timer SetCurTime 0x1433527D0"},
    {kSetCurB, "C5 FB 11 49 38 C3", "the timer SetCurTime 0x143352830 (control mode 1)"},
    {0x1433301D9, "E8 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 03", "the timer constructor's vtable 0x1433301DE"},
    {kCtorBVt, "48 8D 05 ?? ?? ?? ?? C7 83 90 00 00 00 FF FF 7F 7F 48 89 03", "the control-mode-1 constructor's vtable 0x1433306BE"},
};
constexpr Site kCountSites[] = {
    {kCountFind, "4C 8B 05 ?? ?? ?? ?? 4C 8B D2 4D 85 C0 74 3C 49 8B 80 88 04 00 00 4D 63 80 80 04 00 00", "FindDSCountTimerFromHashCode 0x14345B2D0"},
    {0x14345B300, "48 8B 10 48 8B 4A 30 44 39 41 20", "its walk 0x14345B300 (+0x30 the hash resource)"},
    {0x14345B1B0, "48 85 C9 74 1D 48 83 79 20 00 74 16 48 8B 41 28 48 85 C0 74 0D C5 FB 10 40 18",
     "GetCurrentTimeSecondsF 0x14345B1B0 (+0x28 data, +0x18 elapsed)"},
};
// clang-format on

using FnUpdate = void (*)(std::uintptr_t, float);
using FnSetCur = void (*)(std::uintptr_t, double);
using FnStart = void (*)(std::uintptr_t);
FnUpdate o_update = nullptr;
std::atomic<bool> g_on{false}, g_hooked{false}, g_hold{false}, g_sync{false};
bool g_count_ok = false;
int g_role = 0;  // 1 host, 2 guest, 3 solo (the census lines only: a probe; nothing hooked, nothing sent)
const char* RoleName() noexcept { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
bool g_dev = false;
std::uintptr_t g_vt_a = 0, g_vt_b = 0;

// ---- the guest's hold snapshot (built in Tick, read in the detour; under its lock)
constexpr int kLed = 8;
struct Snap {
    bool on = false;
    int n_led = 0;
    std::uint32_t led[kLed] = {};
    int led_order[kLed] = {};
    int n_host = 0;
    R::Timer host[R::kMaxTimers] = {};
    ULONGLONG host_tick = 0;  // GetTickCount64 when his ORD1 came (its elapsed is counted on from it)
};
SRWLOCK g_snap_lock = SRWLOCK_INIT;
Snap g_snap;
std::atomic<bool> g_any_led{false};
// The detour's news for Tick.
std::atomic<unsigned> g_holds{0};
std::atomic<ULONGLONG> g_note_until{0}, g_last_hold_tick{0};
std::atomic<int> g_note_order{0};
std::atomic<std::uint64_t> g_hold_key{0};  // mission << 32 | timer id
std::atomic<float> g_hold_limit{0};
std::atomic<int> g_hold_host_state{-2};    // -2: his copy not listed

// ---- Tick's state (game thread)
struct Seen {
    std::uint32_t id = 0;
    int order_no = 0;
    double last_ms = 0;
};
constexpr int kSeen = 16;
Seen g_seen[kSeen];
double g_next_own = 0, g_next_snap = 0;
R::Msg g_own;
bool g_have_own = false;
unsigned g_logged_holds = 0;
bool g_hold_shown = false;
std::uint64_t g_shown_key = 0;
// ---- her timer sync (timer_sync=1; game thread)
struct SyncRec {
    std::uint64_t key = 0;  // mission << 32 | timer id
    R::SyncAct last = R::SyncAct::off;
    bool missing = false;   // her copy not running here (logged once)
    double last_set = 0, seen = 0;
    unsigned sets = 0;
};
constexpr int kSyncRecs = 8;
SyncRec g_sync_rec[kSyncRecs];
double g_next_sync = 0;
unsigned g_sync_sets = 0, g_sync_matches = 0;

bool IsTimer(std::uintptr_t t) noexcept {
    const std::uintptr_t vt = t ? mem::Q(t) : 0;
    return vt && (vt == g_vt_a || vt == g_vt_b);
}

float Sane(double v) noexcept {
    if (!(v >= 0.0)) return 0.0f;  // also NaN
    return v > 1e7 ? 1e7f : static_cast<float>(v);
}

// One mission timer's fields (the first 0x60 bytes); false when not a timer or unreadable.
bool ReadTimer(std::uintptr_t t, R::Timer* out, std::uintptr_t* res_out = nullptr) noexcept {
    if (!IsTimer(t)) return false;
    std::uint8_t b[0x60];
    if (!mem::Read(t, b, sizeof(b))) return false;
    std::int32_t id = 0, state = 0;
    std::uint64_t mission = 0;
    float limit = 0;
    double elapsed = 0;
    std::uintptr_t res = 0;
    std::memcpy(&res, b + kTRes, 8);
    std::memcpy(&id, b + kTId, 4);
    std::memcpy(&state, b + kTState, 4);
    std::memcpy(&mission, b + kTMission, 8);
    std::memcpy(&limit, b + kTLimit, 4);
    std::memcpy(&elapsed, b + kTElapsed, 8);
    std::uint8_t display = 0;
    if (res) mem::Rd(res + kResDisplay, display);
    R::Timer r;
    r.kind = R::kTimerMission;
    r.mission = mission <= 0xFFFFFFFFull ? static_cast<std::uint32_t>(mission) : 0;
    r.id = id;
    r.state = static_cast<std::int8_t>(state < R::kTimerIdle || state > R::kTimerEnded ? R::kTimerIdle : state);
    r.display = display <= R::kDisplayUp ? display : R::kDisplayNone;
    r.limit = Sane(limit);
    r.elapsed = Sane(elapsed);
    *out = r;
    if (res_out) *res_out = res;
    return true;
}

// The timer manager's pointers (at most kMaxScan); the count.
int TimerPtrs(std::uintptr_t* out, int cap) noexcept {
    const std::uintptr_t ms = mem::Q(A(kMsGlobal));
    const std::uintptr_t mgr = ms ? mem::Q(ms + kMsTimers) : 0;
    std::int32_t n = 0;
    if (!mgr || !mem::Rd(mgr, n) || n <= 0) return 0;
    const std::uintptr_t arr = mem::Q(mgr + 8);
    if (!arr) return 0;
    if (n > cap) n = cap;
    return mem::Read(arr, out, static_cast<std::size_t>(n) * 8) ? n : 0;
}

void ReadCount(R::Msg& m) noexcept {
    if (!g_count_ok) return;
    const std::uintptr_t gm = mem::Q(A(kGmGlobal));
    std::int32_t n = 0;
    if (!gm || !mem::Rd(gm + kGmCount, n) || n <= 0) return;
    const std::uintptr_t arr = mem::Q(gm + kGmCountArr);
    if (!arr) return;
    if (n > kMaxScan) n = kMaxScan;
    static std::uintptr_t ptrs[kMaxScan];
    if (!mem::Read(arr, ptrs, static_cast<std::size_t>(n) * 8)) return;
    for (int i = 0; i < n; ++i) {
        const std::uintptr_t e = ptrs[i];
        if (!e) continue;
        std::uintptr_t f[3] = {};  // +0x20 the resource, +0x28 the data, +0x30 the hash resource
        if (!mem::Read(e + kCRes, f, sizeof(f)) || !f[0] || !f[1]) continue;  // the getter's own test
        std::int32_t state = -1;
        double elapsed = 0;
        std::uint32_t hash = 0;
        if (!mem::Rd(f[1] + kCDataState, state) || !mem::Rd(f[1] + kCDataElapsed, elapsed)) continue;
        if (state < R::kTimerIdle || state > R::kTimerStandby) continue;  // not the layout read (no ended state here)
        if (f[2]) mem::Rd(f[2] + kCHash, hash);
        R::Timer t;
        t.kind = R::kTimerCount;
        t.id = static_cast<std::int32_t>(hash);
        t.state = static_cast<std::int8_t>(state);
        t.elapsed = Sane(elapsed);
        const char* tn = partner::TypeName(reinterpret_cast<const void*>(f[0]));
        if (tn && std::strcmp(tn, "DSCountTimer") == 0) {
            float lim = 0;
            if (mem::Rd(f[0] + kCountTimeSeconds, lim)) t.limit = Sane(lim);
        }
        R::AddTimer(m, t);
    }
}

void Census(R::Msg& m) noexcept {
    m.n_timers = 0;
    std::uintptr_t ptrs[kMaxScan];
    const int n = TimerPtrs(ptrs, kMaxScan);
    for (int i = 0; i < n; ++i) {
        R::Timer t;
        if (ReadTimer(ptrs[i], &t)) R::AddTimer(m, t);
    }
    ReadCount(m);
    m.flags |= R::kFlagTimers;
}

// ---- the hold: the game's timer update
void H_Update(std::uintptr_t t, float dt) {
    if (g_hold.load(std::memory_order_relaxed) && g_any_led.load(std::memory_order_relaxed)) {
        std::uint8_t b[0x60];
        if (mem::Read(t, b, sizeof(b))) {
            std::int32_t state = -1, id = 0;
            float limit = 0;
            double elapsed = 0;
            std::uint64_t mission = 0;
            std::uintptr_t flags = 0;
            std::memcpy(&state, b + kTState, 4);
            std::memcpy(&limit, b + kTLimit, 4);
            std::memcpy(&elapsed, b + kTElapsed, 8);
            std::uint8_t ask = 0xFF;
            if (state == R::kTimerRun && limit > 0.0f && static_cast<float>(elapsed) >= limit) {
                std::memcpy(&flags, b + kTFlags, 8);
                if (!flags || !mem::Rd(flags, ask)) ask = 0xFF;  // unread: never held
            }
            if (R::WouldEnd(state, ask, limit, elapsed)) {
                std::memcpy(&id, b + kTId, 4);
                std::memcpy(&mission, b + kTMission, 8);
                R::TimerHoldIn in;
                in.would_end = true;
                int order_no = 0;
                AcquireSRWLockShared(&g_snap_lock);
                in.on = g_snap.on;
                for (int i = 0; i < g_snap.n_led; ++i)
                    if (mission == g_snap.led[i]) {
                        in.host_leads = true;
                        order_no = g_snap.led_order[i];
                    }
                for (int i = 0; i < g_snap.n_host; ++i)
                    if (g_snap.host[i].kind == R::kTimerMission && g_snap.host[i].mission == mission && g_snap.host[i].id == id) {
                        in.host_has = true;
                        in.host_state = g_snap.host[i].state;
                        in.host_left = R::LeftNow(g_snap.host[i], static_cast<double>(GetTickCount64() - g_snap.host_tick));
                    }
                ReleaseSRWLockShared(&g_snap_lock);
                if (R::TimerHold(in)) {
                    const ULONGLONG now = GetTickCount64();
                    const std::uint64_t key = (mission << 32) | static_cast<std::uint32_t>(id);
                    if (g_hold_key.exchange(key) != key || now - g_last_hold_tick.load() > 1500) g_holds.fetch_add(1);
                    g_last_hold_tick.store(now);
                    g_hold_limit.store(limit);
                    g_hold_host_state.store(in.host_has ? in.host_state : -2);
                    g_note_order.store(order_no);
                    g_note_until.store(now + 1500);
                    return;  // her timer waits at its limit: nothing posted this frame
                }
            }
        }
    }
    o_update(t, dt);
}

bool Hook(std::uintptr_t va, void* detour, void** orig) {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[timers] hold OFF: the hook on 0x%llX failed (%s)", static_cast<unsigned long long>(va), MH_StatusToString(st));
    }
    return st == MH_OK;
}

// "12:04:48.634 UTC" for now + add_s.
void Wall(double add_s, char* out, std::size_t cap) noexcept {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    const double add = add_s * 1e7;
    u.QuadPart += static_cast<ULONGLONG>(add > 0 ? add : 0);
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    SYSTEMTIME st;
    FileTimeToSystemTime(&ft, &st);
    std::snprintf(out, cap, "%02u:%02u:%02u.%03u UTC", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
}

// One timer for the "Timers" line: "id 20 #1 running, 287.4 s left of 600 s (ends 12:04:48.634 UTC)".
void TimerLine(const R::Timer& t, double age_ms, char* out, std::size_t cap) noexcept {
    char head[48], ends[40] = "";
    if (t.kind == R::kTimerMission) std::snprintf(head, sizeof(head), "id %u #%d", static_cast<unsigned>(t.mission), static_cast<int>(t.id));
    else std::snprintf(head, sizeof(head), "count timer 0x%08X", static_cast<unsigned>(t.id));
    const double left = R::LeftNow(t, age_ms);
    if (left >= 0) {
        if (t.state == R::kTimerRun) {
            char w[24];
            Wall(left, w, sizeof(w));
            std::snprintf(ends, sizeof(ends), " (ends %s)", w);
        }
        std::snprintf(out, cap, "%s %s, %.2f s left of %.0f s%s", head, R::TimerStateName(t.state), left, static_cast<double>(t.limit), ends);
    } else {
        std::snprintf(out, cap, "%s %s, %.2f s (no limit)", head, R::TimerStateName(t.state), R::ElapsedNow(t, age_ms));
    }
}

void SnapTick(double now) noexcept {
    R::Msg h;
    double age = 0;
    const bool fresh = orders::HostOrders(now, &h, &age);
    if (fresh)
        for (int i = 0; i < h.n_orders; ++i) {
            Seen* s = nullptr;
            for (int k = 0; k < kSeen && !s; ++k)
                if (g_seen[k].id == h.orders[i].id) s = &g_seen[k];
            for (int k = 0; k < kSeen && !s; ++k)
                if (!g_seen[k].id || !R::LedRecently(now, g_seen[k].last_ms)) s = &g_seen[k];
            if (!s) s = &g_seen[h.orders[i].id % kSeen];
            s->id = h.orders[i].id;
            s->order_no = h.orders[i].order_no;
            s->last_ms = now;
        }
    Snap n;
    n.on = coop::Active() && coop::WorldReady(nullptr);
    if (fresh) {
        for (int k = 0; k < kSeen && n.n_led < kLed; ++k)
            if (g_seen[k].id && R::LedRecently(now, g_seen[k].last_ms)) {
                n.led[n.n_led] = g_seen[k].id;
                n.led_order[n.n_led++] = g_seen[k].order_no;
            }
        for (int i = 0; i < h.n_timers; ++i) n.host[n.n_host++] = h.timers[i];
        n.host_tick = GetTickCount64() - static_cast<ULONGLONG>(age > 0 ? age : 0);
    }
    AcquireSRWLockExclusive(&g_snap_lock);
    g_snap = n;
    ReleaseSRWLockExclusive(&g_snap_lock);
    g_any_led.store(n.on && n.n_led > 0);
}

void HoldLines(double now) noexcept {
    const unsigned holds = g_holds.load();
    const ULONGLONG tick = GetTickCount64();
    const bool active = tick - g_last_hold_tick.load() <= 1500;
    const std::uint64_t key = g_hold_key.load();
    const unsigned mission = static_cast<unsigned>(key >> 32);
    const int id = static_cast<int>(static_cast<std::uint32_t>(key));
    if (holds != g_logged_holds && active) {
        g_logged_holds = holds;
        g_hold_shown = true;
        g_shown_key = key;
        const int hs = g_hold_host_state.load();
        char his[96];
        if (hs == -2) std::snprintf(his, sizeof(his), "his copy is not in his ORD1");
        else {
            R::Msg h;
            double age = 0;
            const R::Timer* t = orders::HostOrders(now, &h, &age) ? R::TimerFor(h, mission, id) : nullptr;
            if (t) std::snprintf(his, sizeof(his), "his copy %s, %.1f s left", R::TimerStateName(t->state), R::LeftNow(*t, age));
            else std::snprintf(his, sizeof(his), "his copy %s", R::TimerStateName(hs));
        }
        Log("[timers] guest: her timer (id %u #%d, limit %.0f s) reached its end: HELD #%u (timer_hold=1; Order %d is the host's, %s)", mission, id,
            static_cast<double>(g_hold_limit.load()), holds, g_note_order.load(), his);
    } else if (g_hold_shown && !active) {
        g_hold_shown = false;
        const unsigned m2 = static_cast<unsigned>(g_shown_key >> 32);
        const int id2 = static_cast<int>(static_cast<std::uint32_t>(g_shown_key));
        R::Msg h;
        double age = 0;
        const bool fresh = orders::HostOrders(now, &h, &age);
        const R::Timer* t = fresh ? R::TimerFor(h, m2, id2) : nullptr;
        AcquireSRWLockShared(&g_snap_lock);
        bool led = false;
        for (int i = 0; i < g_snap.n_led; ++i) led = led || g_snap.led[i] == m2;
        ReleaseSRWLockShared(&g_snap_lock);
        const char* why = !g_hold.load() ? "the hold was turned off"
                          : !fresh       ? "no fresh ORD1 from the host"
                          : !led         ? "the host no longer runs the order"
                          : (t && t->state == R::kTimerEnded) ? "his copy ended"
                          : (t && R::LeftNow(*t, age) <= R::kHoldEndEpsS) ? "his copy's time is up"
                                                               : "her timer changed (reset, paused or ended by her game)";
        Log("[timers] guest: her timer (id %u #%d) released: %s", m2, id2, why);
    }
}

void OwnTick(double now) noexcept {
    if (now < g_next_own) return;
    g_next_own = now + 1000.0;
    R::Msg m;
    m.flags = R::kFlagStory;
    Census(m);
    if (!g_have_own || !R::SameTimers(m, g_own)) {
        char tt[400];
        R::FormatTimers(m, tt, sizeof(tt));
        Log("[timers] %s's own: %s", RoleName(), tt);
    }
    g_own = m;
    g_have_own = true;
}

// This game's timer of `mission` (0: any) and `id` (< 0: any): a started one (running / paused / stand-by); with startable, one
// its Start can run (not started or stand-by: the round 39 probe found the story points' timers waiting in stand-by). A
// running one comes before the others (a mission's other timers may wait in stand-by). 0 none.
std::uintptr_t FindOwn(std::uint32_t mission, std::int32_t id, bool startable, R::Timer* out) noexcept {
    std::uintptr_t ptrs[kMaxScan];
    const int n = TimerPtrs(ptrs, kMaxScan);
    std::uintptr_t first = 0;
    R::Timer first_t;
    for (int i = 0; i < n; ++i) {
        R::Timer t;
        if (!ReadTimer(ptrs[i], &t)) continue;
        if (mission && t.mission != mission) continue;
        if (id >= 0 && t.id != id) continue;
        if (!startable && (t.state == R::kTimerIdle || t.state == R::kTimerEnded)) continue;
        if (startable && t.state != R::kTimerIdle && t.state != R::kTimerStandby) continue;
        if (startable || t.state == R::kTimerRun) {
            *out = t;
            return ptrs[i];
        }
        if (!first) {
            first = ptrs[i];
            first_t = t;
        }
    }
    if (first) *out = first_t;
    return first;
}

// Her timer's elapsed set through its own SetCurTime (vtable +0x28, one of the two byte-checked ones); false when the vtable or
// the slot differs.
bool SetElapsed(std::uintptr_t p, double elapsed) noexcept {
    const std::uintptr_t vt = p ? mem::Q(p) : 0;
    if (!vt || (vt != g_vt_a && vt != g_vt_b)) return false;
    const std::uintptr_t fn = mem::Q(vt + kSlotSetCur);
    if (fn != A(kSetCurA) && fn != A(kSetCurB)) return false;
    reinterpret_cast<FnSetCur>(fn)(p, elapsed);
    return true;
}

bool LedNow(std::uint32_t mission, bool* on) noexcept {
    bool led = false;
    AcquireSRWLockShared(&g_snap_lock);
    if (on) *on = g_snap.on;
    for (int i = 0; i < g_snap.n_led; ++i) led = led || g_snap.led[i] == mission;
    ReleaseSRWLockShared(&g_snap_lock);
    return led;
}

SyncRec* SyncRecFor(std::uint64_t key, double now) noexcept {
    SyncRec* free_rec = nullptr;
    for (SyncRec& r : g_sync_rec) {
        if (r.key == key) return &r;
        if (!free_rec && (!r.key || now - r.seen > 60000.0)) free_rec = &r;
    }
    if (!free_rec) free_rec = &g_sync_rec[key % kSyncRecs];
    *free_rec = SyncRec{};
    free_rec->key = key;
    return free_rec;
}

// The guest, once a second: her copy of each of the host's mission timers compared with his (R::TimerSync); a differing one
// set to his. Lines on a change of the outcome and on each set.
void SyncTick(double now) noexcept {
    if (now < g_next_sync) return;
    g_next_sync = now + 1000.0;
    R::Msg h;
    double age = 0;
    if (!orders::HostOrders(now, &h, &age) || !(h.flags & R::kFlagTimers)) return;
    for (int i = 0; i < h.n_timers; ++i) {
        const R::Timer& ht = h.timers[i];
        if (ht.kind != R::kTimerMission) continue;
        const std::uint64_t key = (static_cast<std::uint64_t>(ht.mission) << 32) | static_cast<std::uint32_t>(ht.id);
        SyncRec* rec = SyncRecFor(key, now);
        rec->seen = now;
        R::Timer her;
        const std::uintptr_t p = FindOwn(ht.mission, ht.id, false, &her);
        if (!p) {
            if (!rec->missing)
                Log("[timers] guest: her copy of the host's timer id %u #%d is not running here (his %s, %.1f s left): nothing to sync",
                    static_cast<unsigned>(ht.mission), static_cast<int>(ht.id), R::TimerStateName(ht.state), R::LeftNow(ht, age));
            rec->missing = true;
            rec->last = R::SyncAct::off;
            continue;
        }
        rec->missing = false;
        R::TimerSyncIn in;
        bool on = false;
        in.host_leads = LedNow(ht.mission, &on);
        in.on = on && g_sync.load();
        in.host_has = true;
        in.host = ht;
        in.host_age_ms = age;
        in.her = her;
        in.now_ms = now;
        in.last_set_ms = rec->last_set;
        const R::TimerSyncOut o = R::TimerSync(in);
        const double her_left = static_cast<double>(her.limit) - her.elapsed, his_left = static_cast<double>(ht.limit) - o.his_elapsed;
        if (o.act == R::SyncAct::correct) {
            if (SetElapsed(p, o.his_elapsed)) {
                rec->last_set = now;
                ++rec->sets;
                ++g_sync_sets;
                Log("[timers] guest: her timer id %u #%d set to the host's: %.2f s left -> %.2f s left of %.0f s (diff %+.2f s; its SetCurTime; "
                    "set #%u, ORD1 %.0f ms old)",
                    static_cast<unsigned>(ht.mission), static_cast<int>(ht.id), her_left, his_left, static_cast<double>(ht.limit), o.diff, rec->sets, age);
            } else {
                Log("[timers] guest: her timer id %u #%d NOT set: its vtable or SetCurTime slot differs (timer sync off)", static_cast<unsigned>(ht.mission),
                    static_cast<int>(ht.id));
                g_sync.store(false);
            }
        } else if (o.act != rec->last && o.act != R::SyncAct::wait_gap) {
            if (o.act == R::SyncAct::match) ++g_sync_matches;
            Log("[timers] guest: her timer id %u #%d vs the host's: %s: hers %.2f s left (%s), his %.2f s left (%s), diff %+.2f s%s",
                static_cast<unsigned>(ht.mission), static_cast<int>(ht.id), R::SyncActName(o.act), her_left, R::TimerStateName(her.state), his_left,
                R::TimerStateName(ht.state), o.diff, o.diff < 1.0 && o.diff > -1.0 ? " (within 1 s)" : "");
        }
        if (o.act != R::SyncAct::wait_gap) rec->last = o.act;
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : cfg.role == Role::solo ? 3 : 0;
    if (!g_role) return;
    if (!cfg.cutscene_sync || !cfg.order_relay) {
        Log("[timers] order timers off (%s)", !cfg.cutscene_sync ? "cutscene_sync=0" : "order_relay=0");
        return;
    }
    for (const Site& s : kSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) continue;
        Log("[timers] order timers OFF: %s (0x%llX) byte check failed", s.name, static_cast<unsigned long long>(s.va));
        return;
    }
    if (mem::RipTarget(A(kLookupLoad), 3, 7) != A(kMsGlobal)) {
        Log("[timers] order timers OFF: the timer lookup does not read DSMissionSystem 0x%llX", static_cast<unsigned long long>(kMsGlobal));
        return;
    }
    if (mem::RipTarget(A(kCtorAVt), 3, 7) != A(kVtA) || mem::RipTarget(A(kCtorBVt), 3, 7) != A(kVtB) ||
        mem::Q(A(kVtA) + kSlotStart) != A(kStartA) || mem::Q(A(kVtA) + kSlotSetCur) != A(kSetCurA) || mem::Q(A(kVtB) + kSlotSetCur) != A(kSetCurB) ||
        mem::RipTarget(A(0x143356B23 + 7), 1, 5) != A(kUpdate)) {
        Log("[timers] order timers OFF: the timer vtables 0x%llX / 0x%llX or their slots differ", static_cast<unsigned long long>(kVtA),
            static_cast<unsigned long long>(kVtB));
        return;
    }
    g_vt_a = A(kVtA);
    g_vt_b = A(kVtB);
    int cok = 0;
    for (const Site& s : kCountSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) ++cok;
        else Log("[timers] count timers OFF: %s (0x%llX) byte check failed", s.name, static_cast<unsigned long long>(s.va));
    }
    g_count_ok = cok == static_cast<int>(sizeof(kCountSites) / sizeof(kCountSites[0])) && mem::RipTarget(A(kCountFind), 3, 7) == A(kGmGlobal);
    if (cok == static_cast<int>(sizeof(kCountSites) / sizeof(kCountSites[0])) && !g_count_ok) Log("[timers] count timers OFF: the find does not read the game manager");
    g_dev = cfg.dev_tools;
    g_on.store(true);
    if (g_role == 2) {
        g_sync.store(cfg.timer_sync);
        g_hold.store(cfg.timer_hold);
        if (Hook(kUpdate, reinterpret_cast<void*>(&H_Update), reinterpret_cast<void**>(&o_update))) g_hooked.store(true);
        else g_hold.store(false);
    }
    Log("[timers] order timers on (%s): the mission event timers%s read%s", RoleName(),
        g_count_ok ? " and the scene count timers" : " (not the count timers)",
        g_role == 1 ? ", sent in ORD1"
        : g_role == 3 ? " (solo: the lines only)"
        : !g_hooked.load() ? "; the hold is OFF (no hook)"
        : cfg.timer_hold   ? "; timer_hold=1: her timer of an order the host runs waits at its end for his (the update 0x143356720 hooked)"
                           : "; timer_hold=0: her timers end on their own (the update hooked, the hold off)");
    if (g_role == 2)
        Log("[timers] guest: timer_sync=%d: %s", cfg.timer_sync ? 1 : 0,
            cfg.timer_sync ? "her copy of a timer the host runs follows his (its own SetCurTime when more than 0.5 s off)"
                           : "her timers are compared with the host's and logged only");
}

bool Active() noexcept { return g_on.load(); }
unsigned HoldCount() noexcept { return g_holds.load(); }

bool Read(R::Msg& m) noexcept {
    if (!g_on.load()) return false;
    Census(m);
    return true;
}

bool CurrentNote(int* order_no) noexcept {
    if (!g_on.load() || g_role != 2 || GetTickCount64() >= g_note_until.load()) return false;
    if (order_no) *order_no = g_note_order.load();
    return true;
}

void Tick(double now_ms) noexcept {
    if (!g_on.load()) return;
    if (!coop::Active() || coop::WorldReady(nullptr)) OwnTick(now_ms);
    if (g_role != 2) return;
    if (now_ms >= g_next_snap) {
        g_next_snap = now_ms + 200.0;
        SnapTick(now_ms);
    }
    HoldLines(now_ms);
    if (coop::Active() && coop::WorldReady(nullptr)) SyncTick(now_ms);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (!g_on.load()) return std::snprintf(msg, cap, "timers: off (see the [timers] lines at start)"), op == 0;
    const bool hidden = automation::Enabled() && automation::SavesRedirected();
    switch (op) {
        case 0: {
            R::Msg m;
            m.flags = R::kFlagStory;
            Census(m);
            char w[24];
            Wall(0, w, sizeof(w));
            if (!m.n_timers) Log("[timers] %s: at %s: own: none", RoleName(), w);
            for (int i = 0; i < m.n_timers; ++i) {
                char line[200];
                TimerLine(m.timers[i], 0, line, sizeof(line));
                Log("[timers] %s: at %s: own %s", RoleName(), w, line);
            }
            {  // the idle ones too (not in ORD1): which missions have a timer that has not started
                std::uintptr_t ptrs[kMaxScan];
                const int n = TimerPtrs(ptrs, kMaxScan);
                int idle = 0, timers = 0;
                char list[320] = "";
                std::size_t at = 0;
                for (int i = 0; i < n; ++i) {
                    R::Timer t;
                    if (!ReadTimer(ptrs[i], &t)) continue;
                    ++timers;
                    if (t.state != R::kTimerIdle) continue;
                    if (++idle <= 12 && at + 1 < sizeof(list)) {
                        const int k = std::snprintf(list + at, sizeof(list) - at, "%sid %u #%d %.0f s", idle > 1 ? ", " : "", static_cast<unsigned>(t.mission),
                                                    static_cast<int>(t.id), static_cast<double>(t.limit));
                        if (k > 0) at += static_cast<std::size_t>(k) < sizeof(list) - at ? static_cast<std::size_t>(k) : sizeof(list) - at - 1;
                    }
                }
                Log("[timers] %s: at %s: the manager holds %d timer(s) (%d entries), %d not started%s%s", RoleName(), w, timers, n, idle,
                    idle ? ": " : "", list);
            }
            if (g_role == 2) {
                R::Msg h;
                double age = 0;
                if (!orders::HostOrders(link::NowMsPrecise(), &h, &age)) Log("[timers] guest: at %s: no fresh ORD1 from the host", w);
                else if (!(h.flags & R::kFlagTimers)) Log("[timers] guest: at %s: the host's ORD1 has no timers (an older build)", w);
                else if (!h.n_timers) Log("[timers] guest: at %s: the host's timers: none", w);
                for (int i = 0; i < h.n_timers && (h.flags & R::kFlagTimers); ++i) {
                    char line[200], tt[48];
                    TimerLine(h.timers[i], age, line, sizeof(line));
                    R::TimerText(h.timers[i], age, tt, sizeof(tt));
                    Log("[timers] guest: at %s: the host's timer %s (\"%s\"; ORD1 %.0f ms old)", w, line, tt, age);
                    // Her own copy of it, read from her game now, compared with his counted on to now.
                    const R::Timer& ht = h.timers[i];
                    if (ht.kind != R::kTimerMission) continue;
                    R::Timer her;
                    if (!FindOwn(ht.mission, ht.id, false, &her)) {
                        Log("[timers] guest: at %s: compare id %u #%d: her copy is not running here", w, static_cast<unsigned>(ht.mission), static_cast<int>(ht.id));
                        continue;
                    }
                    R::TimerSyncIn in;
                    bool on = false;
                    in.host_leads = LedNow(ht.mission, &on);
                    in.on = true;  // the comparison only
                    in.host_has = true;
                    in.host = ht;
                    in.host_age_ms = age;
                    in.her = her;
                    const R::TimerSyncOut o = R::TimerSync(in);
                    Log("[timers] guest: at %s: compare id %u #%d: hers %.2f s left (%s), his %.2f s left (%s), diff %+.2f s%s: %s", w,
                        static_cast<unsigned>(ht.mission), static_cast<int>(ht.id), static_cast<double>(her.limit) - her.elapsed, R::TimerStateName(her.state),
                        static_cast<double>(ht.limit) - o.his_elapsed, R::TimerStateName(ht.state), o.diff,
                        o.diff < 1.0 && o.diff > -1.0 ? " (within 1 s)" : " (NOT within 1 s)", R::SyncActName(o.act));
                }
                Log("[timers] guest: hold %s, %u hold(s) so far; sync %s, %u set(s), %u match(es) logged", g_hold.load() ? "on" : "off", g_holds.load(),
                    g_sync.load() ? "on" : "off", g_sync_sets, g_sync_matches);
            }
            std::snprintf(msg, cap, "timers: %d of this game's (the [timers] lines)", m.n_timers);
            return true;
        }
        case 1: {
            if (!hidden) return std::snprintf(msg, cap, "timers 1: hidden runs only (sandboxed saves)"), false;
            const double left = v[1];
            R::Timer t;
            const std::uintptr_t p = FindOwn(static_cast<std::uint32_t>(v[2] > 0 ? v[2] : 0), -1, false, &t);
            if (!p) return std::snprintf(msg, cap, "timers 1: no started timer%s here", v[2] > 0 ? " of that mission" : ""), false;
            if (!(t.limit > 0) || left < 0 || left > t.limit) return std::snprintf(msg, cap, "timers 1: %.1f s left is not within its limit %.0f s", left, static_cast<double>(t.limit)), false;
            const std::uintptr_t vt = mem::Q(p);
            const std::uintptr_t fn = vt ? mem::Q(vt + kSlotSetCur) : 0;
            if (fn != A(kSetCurA) && fn != A(kSetCurB)) return std::snprintf(msg, cap, "timers 1: the timer's SetCurTime slot differs"), false;
            reinterpret_cast<FnSetCur>(fn)(p, static_cast<double>(t.limit) - left);
            Log("[timers] %s: TEST: own timer id %u #%d set to %.1f s left of %.0f s (its SetCurTime; was %.1f s left)", RoleName(),
                static_cast<unsigned>(t.mission), static_cast<int>(t.id), left, static_cast<double>(t.limit), static_cast<double>(t.limit - t.elapsed));
            std::snprintf(msg, cap, "timers: id %u #%d set to %.1f s left", static_cast<unsigned>(t.mission), static_cast<int>(t.id), left);
            return true;
        }
        case 2: {
            if (!hidden && !g_dev) return std::snprintf(msg, cap, "timers 2: hidden runs or dev_tools only"), false;
            if (g_role != 2) return std::snprintf(msg, cap, "timers 2: the guest only"), false;
            if (!g_hooked.load()) return std::snprintf(msg, cap, "timers 2: no hook (see the [timers] lines at start)"), false;
            const bool on = v[1] != 0;
            g_hold.store(on);
            Log("[timers] guest: the hold %s (timers 2)", on ? "on" : "off");
            std::snprintf(msg, cap, "timers: hold %s", on ? "on" : "off");
            return true;
        }
        case 4: {
            if (!hidden && !g_dev) return std::snprintf(msg, cap, "timers 4: hidden runs or dev_tools only"), false;
            if (g_role != 2) return std::snprintf(msg, cap, "timers 4: the guest only"), false;
            const bool on = v[1] != 0;
            g_sync.store(on);
            Log("[timers] guest: the timer sync %s (timers 4)", on ? "on" : "off");
            std::snprintf(msg, cap, "timers: sync %s", on ? "on" : "off");
            return true;
        }
        case 3: {
            if (!hidden) return std::snprintf(msg, cap, "timers 3: hidden runs only (sandboxed saves)"), false;
            if (v[1] <= 0) return std::snprintf(msg, cap, "timers 3 <mission id> [timer id]"), false;
            R::Timer t;
            const std::uintptr_t p = FindOwn(static_cast<std::uint32_t>(v[1]), v[2] > 0 ? static_cast<std::int32_t>(v[2]) : -1, true, &t);
            if (!p) return std::snprintf(msg, cap, "timers 3: no not-started or stand-by timer of id %.0f here", v[1]), false;
            if (mem::Q(p) != g_vt_a) return std::snprintf(msg, cap, "timers 3: a control-mode-1 timer (its Start does nothing)"), false;
            reinterpret_cast<FnStart>(A(kStartA))(p);
            Log("[timers] %s: TEST: own timer id %u #%d started (its Start, from %s; limit %.0f s)", RoleName(), static_cast<unsigned>(t.mission),
                static_cast<int>(t.id), R::TimerStateName(t.state), static_cast<double>(t.limit));
            std::snprintf(msg, cap, "timers: id %u #%d started", static_cast<unsigned>(t.mission), static_cast<int>(t.id));
            return true;
        }
        default: break;
    }
    std::snprintf(msg, cap, "timers: 0 the timers (with the wall-clock time); hidden runs: 1 <s left> [id] set, 3 <id> [timer] start; 2 <1|0> the guest's hold, 4 <1|0> her sync");
    return false;
}

}  // namespace st::ordertimers
