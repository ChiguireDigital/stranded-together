// Round 39 (M5 G47): the guest's diff around a followed cutscene. See cut_diff.hpp and docs/coop-session.md "After a followed
// cutscene".
#include "cut_diff.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>

#include "coop_session.hpp"
#include "log.hpp"
#include "order_relay.hpp"
#include "partner_source.hpp"
#include "story_lock.hpp"
#include "story_rules.hpp"
#include "story_state.hpp"

namespace st::cutdiff {
namespace {
namespace mem = partner::mem;
namespace sr = storyrules;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// DSPlayerSystem_sExportedAddChiralCrystalCount(int) 0x1426E6530: mov rbx, [0x147BE7980] (the player system); the count at
// +0x1B7C, clamped to the cap at +0x1B80 (dev_tools.cpp's give reads the same field).
constexpr std::uintptr_t kAddChiral = 0x1426E6530, kAddChiralLoad = 0x1426E653A, kPlayerSystem = 0x147BE7980;
constexpr std::uintptr_t kCrystals = 0x1B7C;
constexpr char kAddChiralSig[] =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B 1D ?? ?? ?? ?? 8B F9 E8 ?? ?? ?? ?? 4C 8B C0 48 85 C0 74 2D 8B 93 7C 1B 00 00 03 D7 79 04 33 D2 EB 0B "
    "8B 83 80 1B 00 00 3B D0 0F 4F D0 89 93 7C 1B 00 00";

struct Cfg {
    bool on = false;
    int lock_s = sr::kSceneLockDefaultS;
    bool crystals_ok = false;
} g_cfg;
bool g_installed = false;

enum class Phase : std::uint8_t { idle, playing, ended, window };
struct State {
    Phase phase = Phase::idle;
    std::uint32_t cut_no = 0;     // the host's cut number of the followed cutscene
    std::uint32_t snap_cut = 0;   // the cut the before snapshot is for (BeforeStart, once per cut)
    bool snapped = false;
    sr::SceneSnap before, end;
    char scene[64] = {};
    double start_ms = 0, end_ms = 0, diff_at = 0;
    double window_until = 0;      // the tick clock (now_ms) end of the wide window
    bool wide = false, extended = false;
    unsigned wide_all0 = 0, wide_only0 = 0;
    unsigned scenes = 0;
} g_st;

sr::SceneSnap Snap() noexcept {
    sr::SceneSnap s;
    s.world = coop::LocalWorldSerial();
    sr::Summary sum;
    if (story::ReadNow(&sum)) sr::SnapStory(s, sum);
    s.held_read = orders::SamHeld(&s.held, &s.order_pieces, &s.held_crc);
    if (g_cfg.crystals_ok) {
        const std::uintptr_t ps = mem::Q(A(kPlayerSystem));
        std::int32_t c = 0;
        if (ps && mem::Rd(ps + kCrystals, c)) {
            s.crystals_read = true;
            s.crystals = c;
        }
    }
    return s;
}

// The wide lock until now + lock_s (both clocks: story_lock's GetTickCount64, our tick's now_ms).
const char* OpenWindow(double now) noexcept {
    if (g_cfg.lock_s <= 0) return "off (cut_diff_lock_s=0)";
    if (!storylock::Active()) return "not available (the guest lock's detours are not in: story_guest_lock=0 or its byte checks failed)";
    storylock::SetWide(GetTickCount64() + 1000ull * static_cast<unsigned>(g_cfg.lock_s), "after a followed cutscene");
    g_st.window_until = sr::SceneLockUntil(now, g_cfg.lock_s);
    if (!g_st.wide) {
        g_st.wide_all0 = storylock::WideRefusedCount();
        g_st.wide_only0 = storylock::WideOnlyCount();
    }
    g_st.wide = true;
    return nullptr;
}

void CloseWindow(const char* how) noexcept {
    if (!g_st.wide) return;
    storylock::SetWide(0, nullptr);
    g_st.wide = false;
    Log("[story] cut diff: the wide lock is over (host cut #%u; %s): %u order call(s) refused in it, %u of them by it alone", g_st.cut_no, how,
        storylock::WideRefusedCount() - g_st.wide_all0, storylock::WideOnlyCount() - g_st.wide_only0);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    if (g_installed) return;
    g_installed = true;
    if (!cfg.cut_diff) {
        Log("[story] cut diff off (cut_diff=0)");
        return;
    }
    g_cfg.on = true;
    g_cfg.lock_s = cfg.cut_diff_lock_s;
    g_cfg.crystals_ok = mem::CodeMatches(A(kAddChiral), kAddChiralSig) && mem::RipTarget(A(kAddChiralLoad), 3, 7) == A(kPlayerSystem);
    if (!g_cfg.crystals_ok) Log("[story] cut diff: byte check FAILED: AddChiralCrystalCount 0x1426E6530 / its player system global: the crystals are not read");
    char lock[160];
    if (g_cfg.lock_s <= 0) std::snprintf(lock, sizeof(lock), "off (cut_diff_lock_s=0)");
    else if (!storylock::Active()) std::snprintf(lock, sizeof(lock), "not available (the guest lock is off)");
    else std::snprintf(lock, sizeof(lock), "%d s after its end: every order's start and success refused", g_cfg.lock_s);
    Log("[story] cut diff on (guest: her story, Sam's baggage and chiral crystals before each followed cutscene, at its end and %.0f s after; "
        "the wide lock %s; crystals %s)",
        sr::kSceneDiffAfterMs / 1000.0, lock, g_cfg.crystals_ok ? "read" : "NOT read");
}

void BeforeStart(double now_ms, std::uint32_t cut_no) noexcept {
    (void)now_ms;
    if (!g_cfg.on || (g_st.snapped && g_st.snap_cut == cut_no)) return;
    g_st.before = Snap();
    g_st.snap_cut = cut_no;
    g_st.snapped = true;
}

void Started(double now_ms, std::uint32_t cut_no, const char* scene) noexcept {
    if (!g_cfg.on) return;
    if (g_st.phase == Phase::playing)
        Log("[story] cut diff: the end of the followed cutscene host cut #%u was not seen here (its plan was replaced): no diff of it", g_st.cut_no);
    if (g_st.phase == Phase::ended)
        Log("[story] cut diff: the next followed cutscene starts: the %.0f s diff of host cut #%u is not taken", sr::kSceneDiffAfterMs / 1000.0, g_st.cut_no);
    CloseWindow("the next followed cutscene starts");
    if (!g_st.snapped || g_st.snap_cut != cut_no) BeforeStart(now_ms, cut_no);
    g_st.phase = Phase::playing;
    g_st.cut_no = cut_no;
    g_st.start_ms = now_ms;
    g_st.extended = false;
    std::snprintf(g_st.scene, sizeof(g_st.scene), "%s", scene && *scene ? scene : "?");
    ++g_st.scenes;
    char t[700];
    sr::FormatSceneSnap(g_st.before, t, sizeof(t));
    Log("[story] cut diff: before the followed cutscene (host cut #%u, %s; #%u here): %s", cut_no, g_st.scene, g_st.scenes, t);
}

void Ended(double now_ms, std::uint32_t cut_no) noexcept {
    if (!g_cfg.on || g_st.phase != Phase::playing || cut_no != g_st.cut_no) return;
    g_st.snapped = false;
    g_st.end = Snap();
    g_st.end_ms = now_ms;
    g_st.diff_at = now_ms + sr::kSceneDiffAfterMs;
    g_st.phase = Phase::ended;
    const sr::SceneDiff d = sr::DiffScenes(g_st.before, g_st.end);
    char t[700];
    sr::FormatSceneDiff(d, g_st.before, g_st.end, t, sizeof(t));
    const char* off = OpenWindow(now_ms);
    char lock[200];
    if (off) std::snprintf(lock, sizeof(lock), "the wide lock %s", off);
    else std::snprintf(lock, sizeof(lock), "the wide lock: every order's start and success refused for %d s", g_cfg.lock_s);
    Log("[story] cut diff: the followed cutscene is over (host cut #%u, %s; %.1f s): at its end: %s; %s", g_st.cut_no, g_st.scene,
        (now_ms - g_st.start_ms) / 1000.0, t, lock);
}

void Tick(double now_ms) noexcept {
    if (!g_cfg.on) return;
    if (g_st.phase == Phase::ended && now_ms >= g_st.diff_at) {
        const sr::SceneSnap after = Snap();
        const sr::SceneDiff d = sr::DiffScenes(g_st.before, after);
        char t[700], a[700];
        sr::FormatSceneDiff(d, g_st.before, after, t, sizeof(t));
        sr::FormatSceneSnap(after, a, sizeof(a));
        Log("[story] cut diff: %.0f s after the followed cutscene (host cut #%u, %s): %s; now: %s", sr::kSceneDiffAfterMs / 1000.0, g_st.cut_no,
            g_st.scene, t, a);
        g_st.phase = Phase::window;
        if (sr::SceneLockExtends(d, g_st.extended)) {
            g_st.extended = true;
            const char* off = OpenWindow(now_ms);
            if (off) Log("[story] cut diff: her game moved after the followed cutscene (host cut #%u): the wide lock %s", g_st.cut_no, off);
            else Log("[story] cut diff: her game moved after the followed cutscene (host cut #%u): the wide lock goes on %d s more", g_st.cut_no, g_cfg.lock_s);
        }
    }
    if (g_st.phase == Phase::window || g_st.phase == Phase::ended) {
        if (g_st.wide && now_ms >= g_st.window_until && (g_st.phase == Phase::window || g_st.window_until < g_st.diff_at)) CloseWindow("its time is up");
        if (g_st.phase == Phase::window && !g_st.wide) g_st.phase = Phase::idle;
    }
}

}  // namespace st::cutdiff
