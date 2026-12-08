// GitHub issue #3: New Game together. See newgame_together.hpp and docs/coop-session.md "New Game together".
#include "newgame_together.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_rules.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "room_outfit_rules.hpp"
#include "scene_sync.hpp"
#include "settings_match.hpp"
#include "settings_rules.hpp"
#include "title_wait.hpp"

namespace st::ngt {
namespace {
namespace mem = partner::mem;
namespace R = coop::rules::ngt;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- ds.exe (DC, Ghidra 2026-12-07; byte-checked at Install)
// The birthday page (DSUIBirthdayMenuFunction, handler table 0x144D152F8..): OnPressAcceptDecidedBirthdayMenu is the thunk
// 0x1430D66D0 -> 0x1430EE600 = "UISystem getter 0x1430125A0; jmp 0x14300D5E0", the same body as PageFinished 0x141B1EB60 on the
// menu system [0x1457965F8]; reached only through that thunk (handler slot 0x144D15408). OnPressCancelInputBirthdayMenu 0x1430EEFE0
// takes the page back from the confirmation to the date list. OnPageOn 0x1430EDDC0 binds the page's tags (it reads the menu system
// global at +0x11: the address check of 0x1457965F8).
constexpr std::uintptr_t kDecided = 0x1430EE600;
constexpr std::uintptr_t kCancelInput = 0x1430EEFE0;
constexpr std::uintptr_t kBirthdayOn = 0x1430EDDC0;
constexpr std::uintptr_t kBirthdayOnMenuSys = 0x1430EDDD1;   // mov rcx, [0x1457965F8]
constexpr std::uintptr_t kMenuSysGlobal = 0x1457965F8;
constexpr std::uintptr_t kPageFinished = 0x141B1EB60;        // (menu system): the current page finished (title_wait uses it too)
// The pages' vtables (each constructor's first `lea rax, [vtable]` at +0x0E, as the title's 0x14326F220 -> 0x143E94BE8). None of
// the three overrides vt[14] (Update(this, float dt), the title's 0x143278AB0): it is the shared no-op 0x1418E9B10 (ret 0). Our
// function takes the slot in these three vtables only, so it runs for these pages alone; vt[15] (each class's own) checks the table.
constexpr std::uintptr_t kNoopUpdate = 0x1418E9B10;
constexpr unsigned kUpdateSlot = 14;
struct PageClass {
    const char* name;
    std::uintptr_t ctor, vtable, vt15;
};
constexpr PageClass kPages[3] = {
    {"Birthday", 0x1430D7C70, 0x143E67890, 0x1430EC4A0},
    {"HDR", 0x1430D8840, 0x143E67F28, 0x1430EC800},
    {"SDR", 0x1431070D0, 0x143E6ABD0, 0x143110180},
};
constexpr int kBirthday = 0, kHdr = 1, kSdr = 2;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kDecided,      "48 83 EC 28 E8 97 3F F2 FF 48 8B C8 48 83 C4 28 E9 CB EF F1 FF", "the birthday page's decided press 0x1430EE600"},
    {kCancelInput,  "40 53 48 83 EC 20 48 8B D9 33 D2 48 8B 89 C8 00 00 00 E8 59 78 A6 FE", "the birthday page's input cancel 0x1430EEFE0"},
    {kBirthdayOn,   "48 89 5C 24 10 57 48 83 EC 20 48 8B 59 50 48 8B F9 48 8B 0D", "the birthday page's OnPageOn 0x1430EDDC0"},
    {kPageFinished, "48 89 5C 24 08 57 48 83 EC 30 48 8B F9 48 8D 0D 4C F8 D6 02 E8 77 27 ED", "the menu's page finished 0x141B1EB60"},
    {kNoopUpdate,   "C2 00 00 CC", "the menu pages' shared Update no-op 0x1418E9B10"},
    {0x1430D7C70,   "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8D 05", "the birthday page's constructor"},
    {0x1430D8840,   "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8D 05", "the HDR page's constructor"},
    {0x1431070D0,   "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8D 05", "the SDR page's constructor"},
};
// clang-format on

using FnHandler4 = void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t);
using FnVoid1 = void (*)(std::uintptr_t);
using FnUpdate = void (*)(std::uintptr_t, float);
FnHandler4 o_decided = nullptr;
FnVoid1 o_cancel = nullptr, o_pageon = nullptr;

Config g_cfg;
int g_role = 0;                    // 1 host, 2 guest
std::atomic<bool> g_on{false};     // the key, every byte check and every hook: CAPS kCap2NewGameTogether
std::atomic<bool> g_test_finish{false};   // hidden runs (coop_session 10 1): the HDR / SDR page finishes at its next update
std::atomic<std::uint32_t> g_host_story_crc{0};

// Everything below under g_mx (the worker's OnMessage, the game / menu thread's hooks and Tick).
SRWLOCK g_mx = SRWLOCK_INIT;
struct Lock {
    Lock() noexcept { AcquireSRWLockExclusive(&g_mx); }
    ~Lock() { ReleaseSRWLockExclusive(&g_mx); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};
struct State {
    std::uint32_t id = 0;            // host: the invite of this world; guest: the invite / co-start's
    std::uint8_t my_stage = 0;       // what this game said last (stx::NgtStage)
    double my_sent_ms = 0;
    std::uint8_t partner_stage = 0;
    std::uint8_t partner_flags = 0;
    double partner_ms = -1e18;       // the partner's last NGT for `id` (link::NowMsPrecise)
    bool partner_abort = false;
    // host
    bool host_invited = false;       // the invite went out for the host's current world
    bool partner_costarted = false;  // she reported stage 2..5 / 7 for `id` (her own New Game runs)
    bool joined = false;             // a save of the host's reached her world since (host: her RESULT ok)
    // guest
    bool invited = false;            // the invite is open (her title)
    int invite_diff = -1;            // GitHub issue #5: the host's difficulty in the INVITE (-1: none, a v1.0.2 host)
    double invite_ms = 0;            // when the INVITE came
    double autostart_ms = 0;         // GitHub issue #5: her auto-start ran (0: not): the claim on the invite (R::kAutoClaimMs)
    bool flow_passed = false;
    double flow_ms = 0;
    bool costart = false;            // her world is the co-started New Game
    bool costart_world = false;      // ... and her game has been in a session since (a later title ends it)
    std::uint32_t costart_serial = 0;
    bool fs_seen = false, fs_adopt = false;
    std::uint32_t fs_counter = 0, fs_crc = 0;
    // the hold (both)
    bool held = false, hold_done = false, released_together = false;
    double held_ms = 0;
    std::uintptr_t args[4] = {};     // the decided press's arguments (the release passes them on)
    unsigned consumed = 0;           // presses consumed while held
    // link
    double link_down_since = 0;
};
State g_s;
std::uint32_t g_next_id = 0;   // host: the New Game together numbers
// GitHub issue #5, kept outside g_s (an INVITE's ResetLocked must not wipe them). Under g_mx.
// The guest: the host's last HOST_TITLE.
struct HostTitleRx {
    std::uint8_t step = 0;
    int diff = -1;
    double ms = -1e18;
};
HostTitleRx g_host_title;
// The host: what HOST_TITLE said last on this link, and whether the partner has sent any NGT on it (a v1.0.2 partner drops HOST_TITLE
// with a shared, 5-line decode-failure log budget: no repeats to a partner that never answered).
struct HostTitleTx {
    std::uint32_t gen = 0;
    int step = 0, diff = -1;
    double ms = 0;
    unsigned n = 0;
};
HostTitleTx g_ht;
std::uint32_t g_peer_ngt_gen = 0;
bool g_host_watch = false;     // the host: title_wait::InstallHostWatch went in
int g_host_last_diff = -1;     // the host: the difficulty his pages showed last (the INVITE's fallback)
std::atomic<double> g_bday_seen_ms{-1e18};   // the birthday page's last update (menu thread)
std::atomic<std::uintptr_t> g_bday_self{0};

const char* Role() noexcept { return g_role == 1 ? "host" : "guest"; }

// Under g_mx. The sender's own stage on every op.
void SendLocked(stx::NgtOp op, std::uint8_t stage, std::uint8_t flags = 0, std::uint32_t load_counter = 0, std::uint32_t crc = 0,
                std::uint8_t reason = 0) noexcept {
    if (!g_s.id) return;
    stx::Ngt n;
    n.op = op;
    n.ng_id = g_s.id;
    n.stage = stage;
    n.flags = flags;
    n.load_counter = load_counter;
    n.story_crc = crc;
    n.reason = reason;
    std::uint8_t buf[stx::kHeaderSize + stx::kNgtBody];
    const std::size_t len = stx::EncodeNgt(n, buf, sizeof(buf));
    if (op == stx::NgtOp::stage || op == stx::NgtOp::invite) {
        g_s.my_stage = stage;
        g_s.my_sent_ms = link::NowMsPrecise();
    }
    if (!len || !link::SendSave(buf, len))
        Log("[ngt] %s: NGT %s #%u (stage %s) NOT sent (the link or its window)", Role(), stx::NgtOpName(op), g_s.id, stx::NgtStageName(stage));
}
void StageLocked(stx::NgtStage s, std::uint8_t flags = 0) noexcept { SendLocked(stx::NgtOp::stage, static_cast<std::uint8_t>(s), flags); }

// Under g_mx: a New Game together runs for this game's world (the host invited for it; the guest co-started it).
bool ActiveLocked() noexcept { return g_s.id && (g_role == 1 ? g_s.host_invited : g_s.costart); }

// Under g_mx (GitHub issue #5). The guest's claim on the invite after her auto-start: H_flow and the ticket still find it, even after
// an ABORT or the lapse rule cleared `invited` during her fade (else her title would stay faded with the start's input lock held).
bool ClaimLocked(double now) noexcept { return g_role == 2 && g_s.autostart_ms > 0 && now - g_s.autostart_ms < R::kAutoClaimMs && !g_s.costart; }
// The invite starts her world with the host's difficulty (her label says "Starting ..." until then, at most kAutoWaitMs).
bool AutoCapableLocked() noexcept {
    return g_role == 2 && g_s.invited && g_s.invite_diff >= 0 && g_cfg.newgame_together_auto && title_wait::AutoStartOk();
}

// Under g_mx (GitHub issue #5, the host): HOST_TITLE with the number his next INVITE carries.
void SendHostTitleLocked(int step, int diff) noexcept {
    stx::Ngt n;
    n.op = stx::NgtOp::host_title;
    n.ng_id = g_next_id + 1;
    n.stage = static_cast<std::uint8_t>(stx::NgtStage::title);
    n.reason = static_cast<std::uint8_t>(step);
    if (diff >= 0 && diff <= 4) {
        n.flags = stx::kNgtFlagDifficulty;
        n.story_crc = static_cast<std::uint32_t>(diff);
    }
    std::uint8_t buf[stx::kHeaderSize + stx::kNgtBody];
    const std::size_t len = stx::EncodeNgt(n, buf, sizeof(buf));
    if (!len || !link::SendSave(buf, len)) Log("[ngt] host: NGT HOST_TITLE (%s) NOT sent (the link or its window)", stx::NgtTitleStepName(n.reason));
}

void ResetLocked() noexcept {
    const double down = g_s.link_down_since;
    g_s = State{};
    g_s.link_down_since = down;
}

// ---------------------------------------------------------------- the release (menu thread: the birthday page's own update)
// The page proved alive by this very call, so the game's own decided action finishes this page and no other. The decision is
// taken under g_mx, the game's action after it (no lock held).
void ReleaseIfDue(double now) noexcept {
    std::uintptr_t a[4] = {};
    R::Release r = R::Release::hold;
    double held_for = 0;
    {
        Lock l;
        if (!g_s.held) return;
        const double age = now - g_s.partner_ms;
        const double down = g_s.link_down_since ? now - g_s.link_down_since : 0;
        r = R::ReleaseNow(now - g_s.held_ms, g_cfg.newgame_together_wait_s, g_s.partner_stage, down, age, g_s.partner_abort);
        if (r == R::Release::hold) return;
        held_for = now - g_s.held_ms;
        g_s.held = false;
        g_s.hold_done = true;
        // ReleaseNow says together on her stage 5 too; it was together only if her release says so (the adoption reads this)
        g_s.released_together =
            r == R::Release::together && (g_s.partner_stage == 4 || (g_s.partner_flags & stx::kNgtFlagTogether) != 0);
        std::memcpy(a, g_s.args, sizeof(a));
        StageLocked(stx::NgtStage::released, g_s.released_together ? stx::kNgtFlagTogether : 0);
    }
    o_decided(a[0], a[1], a[2], a[3]);   // the game's own decided action: its "page finished"
    Log("[ngt] %s: released (%s) after %.1f s", Role(), R::ReleaseName(r), held_for / 1000.0);
}

// ---------------------------------------------------------------- hooks
void MarkPrompts() noexcept {
    Lock l;
    if (ActiveLocked() && g_s.my_stage < static_cast<std::uint8_t>(stx::NgtStage::prompts)) StageLocked(stx::NgtStage::prompts);
}

// vt[14] of the three pages (the menu thread, every frame while the page is up). The shared no-op it replaced is called first.
struct PageSeen {
    std::uintptr_t self = 0;
    double last_ms = -1e18;
    unsigned n = 0;
};
PageSeen g_seen[3];
void PageUpdate(std::uintptr_t self, float dt) {
    reinterpret_cast<FnUpdate>(A(kNoopUpdate))(self, dt);
    std::uintptr_t vt = 0;
    if (!g_on.load() || !mem::Rd(self, vt)) return;
    int page = -1;
    for (int i = 0; i < 3; ++i)
        if (vt == A(kPages[i].vtable)) page = i;
    if (page < 0) return;
    const double now = link::NowMsPrecise();
    PageSeen& p = g_seen[page];
    if (p.self != self || now - p.last_ms > 1000) {
        ++p.n;
        if (page == kBirthday) Log("[ngt] page: Birthday updates (#%u): its release path is proved", p.n);
        else Log("[ngt] page: %s on (#%u, its update)", kPages[page].name, p.n);
        MarkPrompts();
    }
    p.self = self;
    p.last_ms = now;
    if (page == kBirthday) {
        g_bday_self.store(self);
        g_bday_seen_ms.store(now);
        ReleaseIfDue(now);
        return;
    }
    if (g_test_finish.exchange(false)) {
        const std::uintptr_t ms = mem::Q(A(kMenuSysGlobal));
        if (ms) reinterpret_cast<FnVoid1>(A(kPageFinished))(ms);
        Log("[ngt] test: the %s settings page finished (0x141B1EB60, the game's own page finished)%s", kPages[page].name, ms ? "" : ": NOT (no menu system)");
    }
}

void H_pageon(std::uintptr_t self) {
    o_pageon(self);
    if (!g_on.load()) return;
    Log("[ngt] page: Birthday on");
    MarkPrompts();
}

void H_decided(std::uintptr_t a, std::uintptr_t b, std::uintptr_t c, std::uintptr_t d) {
    if (!g_on.load()) return o_decided(a, b, c, d);
    const double now = link::NowMsPrecise();
    {
        Lock l;
        if (g_s.held) {
            if (++g_s.consumed <= 5) Log("[ngt] %s: the decided panel pressed again while held: consumed #%u", Role(), g_s.consumed);
            return;
        }
        if (!ActiveLocked() || g_s.hold_done) {
            // no New Game together for this world (or its page went on already): the game's own press
        } else {
            const bool page_alive = now - g_bday_seen_ms.load() < R::kPageAliveMs;
            const bool link_up = link::GetInfo().connected;
            const double age = now - g_s.partner_ms;
            if (R::ShouldHold(g_s.partner_stage, age, link_up, page_alive)) {
                g_s.held = true;
                g_s.held_ms = now;
                g_s.consumed = 0;
                g_s.args[0] = a, g_s.args[1] = b, g_s.args[2] = c, g_s.args[3] = d;
                StageLocked(stx::NgtStage::held);
                Log("[ngt] %s: the birthday page is done: held for the partner (stage %s, %.1f s ago; at most %d s)", Role(),
                    stx::NgtStageName(g_s.partner_stage), age / 1000.0, g_cfg.newgame_together_wait_s);
                return;
            }
            g_s.hold_done = true;
            // her stage 5 counts as together only with its flag (a release of hers alone: her hold timed out, the link, ...)
            const bool together = g_s.partner_stage == 4 || (g_s.partner_stage == 5 && (g_s.partner_flags & stx::kNgtFlagTogether));
            g_s.released_together = together;
            StageLocked(stx::NgtStage::released, together ? stx::kNgtFlagTogether : 0);
            Log("[ngt] %s: the birthday page is done: not held (the partner is %s%s%s%s); it goes on%s", Role(), stx::NgtStageName(g_s.partner_stage),
                age < R::kFreshMs ? "" : ", no word for a while", link_up ? "" : ", link down", page_alive ? "" : "; the page's update was not seen",
                together ? " together" : "");
        }
    }
    o_decided(a, b, c, d);
}

void H_cancel(std::uintptr_t self) {
    if (g_on.load()) {
        Lock l;
        if (g_s.held) {
            if (++g_s.consumed <= 5) Log("[ngt] %s: the birthday page's cancel while held: consumed #%u (the decided panel stays)", Role(), g_s.consumed);
            return;
        }
    }
    o_cancel(self);
}

bool Hook(std::uintptr_t va, void* detour, void** orig, const char* name, char* why, std::size_t cap) noexcept {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        std::snprintf(why, cap, "the %s hook failed (%s)", name, MH_StatusToString(st));
        return false;
    }
    return true;
}

// The vtable slot (read-only data) pointed at our function; read back.
bool PatchSlot(std::uintptr_t slot, void* fn) noexcept {
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(slot), sizeof(void*), PAGE_READWRITE, &old)) return false;
    *reinterpret_cast<void* volatile*>(slot) = fn;
    DWORD ignored = 0;
    VirtualProtect(reinterpret_cast<void*>(slot), sizeof(void*), old, &ignored);
    return mem::Q(slot) == reinterpret_cast<std::uintptr_t>(fn);
}

}  // namespace

void Install(const Config& cfg, int role) noexcept {
    g_cfg = cfg;
    g_role = role;
    if (!cfg.newgame_together) {
        Log("[ngt] New Game together OFF (newgame_together=0): the guest joins at the host's first save");
        return;
    }
    const char* bad = nullptr;
    for (const Site& s : kSites)
        if (!bad && !mem::CodeMatches(A(s.va), s.sig)) bad = s.name;
    if (!bad && mem::RipTarget(A(kBirthdayOnMenuSys), 3, 7) != A(kMenuSysGlobal)) bad = "the menu system global (the birthday OnPageOn)";
    for (const PageClass& p : kPages) {
        if (bad) break;
        if (mem::RipTarget(A(p.ctor) + 0x0E, 3, 7) != A(p.vtable) || mem::Q(A(p.vtable) + kUpdateSlot * 8) != A(kNoopUpdate) ||
            mem::Q(A(p.vtable) + 15 * 8) != A(p.vt15))
            bad = p.name;
    }
    if (bad) {
        Log("[ngt] New Game together OFF: this game build differs (%s byte check failed); the guest joins at the host's first save", bad);
        return;
    }
    char why[120] = "";
    if (!Hook(kDecided, reinterpret_cast<void*>(&H_decided), reinterpret_cast<void**>(&o_decided), "decided press", why, sizeof(why)) ||
        !Hook(kCancelInput, reinterpret_cast<void*>(&H_cancel), reinterpret_cast<void**>(&o_cancel), "input cancel", why, sizeof(why)) ||
        !Hook(kBirthdayOn, reinterpret_cast<void*>(&H_pageon), reinterpret_cast<void**>(&o_pageon), "OnPageOn", why, sizeof(why))) {
        Log("[ngt] New Game together OFF: %s (the hooks that are in pass through)", why);
        return;
    }
    for (const PageClass& p : kPages)
        if (!PatchSlot(A(p.vtable) + kUpdateSlot * 8, reinterpret_cast<void*>(&PageUpdate))) {
            Log("[ngt] New Game together OFF: the %s page's Update slot could not be written (error %lu)", p.name, GetLastError());
            return;
        }
    g_on.store(true);
    Log("[ngt] New Game together ON (%s): %u byte checks ok; hooks in (the birthday page's decided press / input cancel / OnPageOn, the "
        "Update slot of the birthday, HDR and SDR pages); a held birthday page waits at most %d s; adoption of the first save %s",
        Role(), static_cast<unsigned>(sizeof(kSites) / sizeof(kSites[0])) + 4, cfg.newgame_together_wait_s,
        cfg.newgame_together_adopt ? "ON (newgame_together_adopt=1)" : "off (the first save is loaded)");
    // GitHub issue #5: the host's progress through his New Game pages goes to the guest's title (read only on his side).
    if (role == 1) {
        char w[160] = "";
        g_host_watch = title_wait::InstallHostWatch(w, sizeof(w));
        if (!g_host_watch) Log("[ngt] host: the New Game page progress for the partner's title is OFF (%s): the rest of New Game together is on", w);
    } else {
        Log("[ngt] guest: newgame_together_auto=%d: %s", cfg.newgame_together_auto ? 1 : 0,
            cfg.newgame_together_auto ? "the host's INVITE starts your New Game with his difficulty (no pages)"
                                      : "the game's own New Game dialog and pages open on your title (the v1.0.2 way)");
    }
}

bool Takes() noexcept { return g_on.load(); }

void OnMessage(const stx::Ngt& m, double now) noexcept {
    if (!g_on.load()) return;
    Lock l;
    if (g_role == 1) g_peer_ngt_gen = link::Generation();   // GitHub issue #5: the partner speaks NGT on this link
    // GitHub issue #5: the host's progress through his New Game pages (before the id check: it never names the guest's invite)
    if (m.op == stx::NgtOp::host_title) {
        if (g_role != 2) return;
        const int diff = (m.flags & stx::kNgtFlagDifficulty) && m.story_crc <= 4 ? static_cast<int>(m.story_crc) : -1;
        if (m.reason != g_host_title.step || diff != g_host_title.diff)
            Log("[ngt] guest: the host's New Game page: %s (difficulty %s)", stx::NgtTitleStepName(m.reason),
                diff >= 0 ? setrules::DifficultyName(diff) : "not chosen");
        g_host_title.step = m.reason;
        g_host_title.diff = diff;
        g_host_title.ms = now;
        return;
    }
    if (m.op == stx::NgtOp::invite) {
        if (g_role != 2) return;
        if (g_s.costart && g_s.id == m.ng_id) return;
        ResetLocked();
        g_s.id = m.ng_id;
        g_s.invited = true;
        g_s.partner_stage = m.stage;
        g_s.partner_ms = now;
        g_s.invite_ms = now;
        g_s.invite_diff = (m.flags & stx::kNgtFlagDifficulty) && m.story_crc <= 4 ? static_cast<int>(m.story_crc) : -1;
        g_host_title = HostTitleRx{};   // the pages are done: the invite's label takes over
        if (AutoCapableLocked())
            Log("[ngt] guest: the host started a New Game together (#%u, his load #%u, difficulty %s): your New Game starts with his "
                "difficulty (no pages)",
                m.ng_id, m.load_counter, setrules::DifficultyName(g_s.invite_diff));
        else
            Log("[ngt] guest: the host started a New Game together (#%u, his load #%u%s%s): the game's own New Game dialog opens on your title",
                m.ng_id, m.load_counter, g_s.invite_diff < 0 ? ", no difficulty in it" : "",
                g_s.invite_diff >= 0 && !g_cfg.newgame_together_auto ? ", newgame_together_auto=0"
                : g_s.invite_diff >= 0                              ? ", the start's byte checks failed"
                                                                    : "");
        return;
    }
    if (!g_s.id || m.ng_id != g_s.id) {
        Log("[ngt] %s: NGT %s #%u ignored (ours is #%u)", Role(), stx::NgtOpName(m.op), m.ng_id, g_s.id);
        return;
    }
    g_s.partner_ms = now;
    switch (m.op) {
        case stx::NgtOp::stage: {
            const bool changed = m.stage != g_s.partner_stage;
            g_s.partner_stage = m.stage;
            g_s.partner_flags = m.flags;
            if (g_role == 1) {
                const bool co = m.stage >= 2 && m.stage != 6;
                if (co && !g_s.partner_costarted) Log("[ngt] host: the partner's own New Game #%u runs: no partner body until she loads your first save", g_s.id);
                if (!co && g_s.partner_costarted && m.stage == 6) Log("[ngt] host: the partner left the New Game together #%u", g_s.id);
                if (co) g_s.partner_costarted = true;
                else if (m.stage == 6) g_s.partner_costarted = false;
            }
            if (changed)
                Log("[ngt] %s: the partner's stage: %s%s", Role(), stx::NgtStageName(m.stage),
                    m.stage == 5 ? ((m.flags & stx::kNgtFlagTogether) ? " (together)" : " (alone)") : "");
            return;
        }
        case stx::NgtOp::abort:
            g_s.partner_abort = true;
            Log("[ngt] %s: the partner cancelled the New Game together #%u (reason %u)", Role(), g_s.id, m.reason);
            if (g_role == 2 && g_s.invited) g_s.invited = false;
            return;
        case stx::NgtOp::first_save:
            if (g_role != 2) return;
            g_s.fs_seen = true;
            g_s.fs_adopt = (m.flags & stx::kNgtFlagAdopt) != 0;
            g_s.fs_counter = m.load_counter;
            g_s.fs_crc = m.story_crc;
            Log("[ngt] guest: the host's first save of the New Game together #%u comes as offer #%u (%s)", g_s.id, m.load_counter,
                g_s.fs_adopt ? "adoption allowed" : "it is loaded");
            return;
        case stx::NgtOp::invite: return;
    }
}

void Tick(double now, bool session, bool in_world) noexcept {
    (void)in_world;
    if (!g_on.load()) return;
    const bool up = link::GetInfo().connected;
    unsigned ev = g_role == 2 ? title_wait::TakeInviteEvents() : 0u;
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    const bool cut = gs_ok && roomoutfit::CutsceneState(cur);
    std::uint32_t show_invite = 0;
    int show_diff = -1;
    {
        Lock l;
        if (!up && !g_s.link_down_since) g_s.link_down_since = now;
        if (up) g_s.link_down_since = 0;
        if (g_role == 2) {
            // GitHub issue #5: her new world started with the host's difficulty (the claim holds even if an ABORT came meanwhile)
            if ((ev & title_wait::kInviteAutoStarted) && g_s.id && !g_s.costart) {
                g_s.autostart_ms = now;
                StageLocked(stx::NgtStage::title);
                Log("[ngt] guest: auto-started for #%u: stage title (no pages; the new world comes at the fade's end)", g_s.id);
            }
            if (g_s.invited && !g_s.costart) {
                if (ev & title_wait::kInviteOpened) {
                    StageLocked(stx::NgtStage::title);
                    Log("[ngt] guest: the New Game dialog for #%u is open: stage title", g_s.id);
                }
                if (ev & title_wait::kInviteDeclined) {
                    StageLocked(stx::NgtStage::declined);
                    Log("[ngt] guest: the New Game together #%u declined (back on the plain title): the host is not held for you", g_s.id);
                }
                // Lapsed: the host's opening went on (or he cancelled) before her dialog opened: she joins at his first save as before.
                const bool host_on = g_s.partner_stage == 5 || g_s.partner_stage == 7;
                if ((host_on || g_s.partner_abort) && (g_s.my_stage == 0 || g_s.my_stage == 6)) {
                    g_s.invited = false;
                    Log("[ngt] guest: the invite #%u lapsed (%s): you join at the host's first save", g_s.id,
                        g_s.partner_abort ? "the host cancelled it" : "the host's opening started already");
                }
            }
            if (g_s.costart && session) g_s.costart_world = true;
            // Back at the title = no session AND the title page up for 3 s (the guest's title rule): an in-world load of the host's
            // first save may pass through a session of 0, and must not end the co-start before GuestJoined.
            if (g_s.costart && g_s.costart_world && !session && title_wait::TitlePageUpMs(link::NowMsPrecise()) >= 3000) {
                g_s.costart = false;
                StageLocked(stx::NgtStage::declined);
                Log("[ngt] guest: back at the title: the New Game together #%u is over", g_s.id);
            }
            show_invite = (g_s.invited || ClaimLocked(now)) && !g_s.costart ? g_s.id : 0;
            show_diff = g_s.invite_diff;
        }
        // GitHub issue #5 (the host, at his title): HOST_TITLE on every change of his page step, repeated while on a page.
        if (g_role == 1 && g_host_watch) {
            int step = 0, diff = -1;
            title_wait::HostStep(&step, &diff);
            if (diff >= 0) g_host_last_diff = diff;
            const std::uint32_t gen = link::Generation();
            if (gen != g_ht.gen) {
                g_ht = HostTitleTx{};
                g_ht.gen = gen;
            }
            // Not after his INVITE (the title fades into the new world: the INVITE has told her everything) until he is back at the title.
            if (up && !session && !g_s.host_invited && scene::PeerTakesNewGameTogether()) {
                const bool changed = step != g_ht.step || diff != g_ht.diff;
                const bool talks = g_peer_ngt_gen != 0 && g_peer_ngt_gen == gen;
                const bool repeat = step != 0 && now - g_ht.ms >= R::kHostTitleRepeatMs && (talks || g_ht.n < R::kHostTitleQuietAfter);
                if (changed || repeat) {
                    SendHostTitleLocked(step, diff);
                    if (changed)
                        Log("[ngt] host: HOST_TITLE %s (difficulty %s) to the partner's title", stx::NgtTitleStepName(static_cast<std::uint8_t>(step)),
                            diff >= 0 ? setrules::DifficultyName(diff) : "not chosen");
                    g_ht.step = step;
                    g_ht.diff = diff;
                    g_ht.ms = now;
                    ++g_ht.n;
                }
            }
        }
        if (g_s.id && g_s.my_stage >= 1 && g_s.my_stage <= 4 && now - g_s.my_sent_ms >= R::kHeartbeatMs)
            StageLocked(static_cast<stx::NgtStage>(g_s.my_stage));
        // My opening started without a birthday hold (no birthday page in this world, or its press came before the page's update):
        // the partner's held page goes on at once.
        if (ActiveLocked() && cut && !g_s.held && !g_s.hold_done && g_s.my_stage >= 2 && g_s.my_stage <= 3) {
            g_s.hold_done = true;
            StageLocked(stx::NgtStage::passed);
            Log("[ngt] %s: my opening started without a birthday hold: stage passed (the partner is not held for me)", Role());
        }
        // The page stopped updating while held (gone, or no longer the menu's): the hold ends without a call into the game (a blind
        // "page finished" could close another page); a press of the panel then goes through.
        if (g_s.held && now - g_bday_seen_ms.load() > 3000 && now - g_s.held_ms > 3000) {
            g_s.held = false;
            g_s.hold_done = true;
            StageLocked(stx::NgtStage::released);
            Log("[ngt] %s: the birthday page stopped updating while held: the hold ends (no call into the game; a press goes through)", Role());
        }
    }
    if (g_role == 2) title_wait::SetInvite(show_invite, show_diff, g_cfg.newgame_together_auto);
}

bool HostInvite(std::uint32_t load_counter, const char** why) noexcept {
    *why = nullptr;
    // GitHub issue #5: his difficulty for her start. His text-size accept committed profile byte 6 before this new world; the
    // difficulty his pages showed last is the fallback (the profile read's byte checks failed).
    const int profile = setmatch::ProfileDifficulty();
    Lock l;
    ResetLocked();
    if (g_role != 1) return *why = "not the host", false;
    if (!g_on.load()) return *why = "New Game together is off here", false;
    if (!link::GetInfo().connected) return *why = "the partner is not linked", false;
    if (!scene::PeerTakesNewGameTogether())
        return *why = "the partner does not take it (an older build, newgame_together=0 or a byte check failed there)", false;
    const int diff = profile >= 0 ? profile : g_host_last_diff;
    g_s.id = ++g_next_id;
    g_s.host_invited = true;
    SendLocked(stx::NgtOp::invite, static_cast<std::uint8_t>(stx::NgtStage::loading), diff >= 0 ? stx::kNgtFlagDifficulty : 0, load_counter,
               diff >= 0 ? static_cast<std::uint32_t>(diff) : 0);
    g_host_last_diff = -1;
    g_ht.step = 0;   // the pages are over: no step-0 message for them (the INVITE ends them on her side)
    g_ht.diff = -1;
    Log("[ngt] host: INVITE #%u carries your difficulty %s%s", g_s.id, diff >= 0 ? setrules::DifficultyName(diff) : "(none: she walks her own pages)",
        diff < 0 ? "" : profile >= 0 ? " (your profile)" : " (your difficulty page)");
    return true;
}

void HostCancel(const char* why) noexcept {
    Lock l;
    if (g_role != 1 || !g_s.id || !g_s.host_invited) return;
    SendLocked(stx::NgtOp::abort, static_cast<std::uint8_t>(stx::NgtStage::declined), 0, 0, 0, 1);
    Log("[ngt] host: the New Game together #%u is over (%s): ABORT to the partner", g_s.id, why);
    ResetLocked();
}

void HostFirstSave(std::uint32_t load_counter) noexcept {
    Lock l;
    if (g_role != 1 || !g_s.id || !g_s.host_invited || !g_s.partner_costarted || g_s.joined) return;
    const bool together = g_s.released_together || (g_s.partner_stage == 5 && (g_s.partner_flags & stx::kNgtFlagTogether));
    const bool adopt = g_cfg.newgame_together_adopt && together;
    const std::uint32_t crc = g_host_story_crc.load();
    SendLocked(stx::NgtOp::first_save, g_s.my_stage, adopt ? stx::kNgtFlagAdopt : 0, load_counter, crc);
    Log("[ngt] host: FIRST_SAVE #%u for the New Game together #%u (%s; story crc 0x%08X)", load_counter, g_s.id,
        adopt ? "the partner may adopt it without a load" : "the partner loads it", crc);
}

void HostPartnerLoaded(std::uint32_t load_counter) noexcept {
    Lock l;
    if (g_role != 1 || !g_s.id || !g_s.partner_costarted || g_s.joined) return;
    g_s.joined = true;
    Log("[ngt] host: the partner is in your world (save #%u): the New Game together #%u is done, her body shows again", load_counter, g_s.id);
}

void HostStoryCrc(std::uint32_t crc) noexcept { g_host_story_crc.store(crc); }

std::uint32_t HostActive() noexcept {
    Lock l;
    return g_role == 1 && g_s.host_invited ? g_s.id : 0;
}

std::uint32_t GuestInvite() noexcept {
    Lock l;
    return g_role == 2 && (g_s.invited || ClaimLocked(link::NowMsPrecise())) && !g_s.costart ? g_s.id : 0;
}

bool GuestAutoStarting() noexcept {
    Lock l;
    if (g_role != 2) return false;
    const double now = link::NowMsPrecise();
    if (g_s.autostart_ms > 0 && now - g_s.autostart_ms < R::kAutoClaimMs) return true;   // her fade and the new world's load
    return !g_s.costart && AutoCapableLocked() && now - g_s.invite_ms < R::kAutoWaitMs;
}

void GuestHostStep(std::uint8_t* step, int* diff) noexcept {
    Lock l;
    const bool fresh = g_role == 2 && link::NowMsPrecise() - g_host_title.ms < R::kFreshMs;
    *step = fresh ? g_host_title.step : 0;
    *diff = fresh ? g_host_title.diff : -1;
}

void GuestFlowPassed() noexcept {
    Lock l;
    g_s.flow_passed = true;
    g_s.flow_ms = link::NowMsPrecise();
}

bool GuestTakeTicket(std::uint32_t* id, std::uint32_t local_serial) noexcept {
    Lock l;
    const double now = link::NowMsPrecise();
    if (g_role != 2 || !(g_s.invited || ClaimLocked(now)) || g_s.costart || !g_s.flow_passed || now - g_s.flow_ms > 10000) return false;
    g_s.invited = false;   // (autostart_ms stays: the "Starting ..." label lasts through the new world's load; the claim ends with costart)
    g_s.flow_passed = false;
    g_s.costart = true;
    g_s.costart_world = false;
    g_s.costart_serial = local_serial;
    g_s.joined = false;
    g_s.hold_done = false;
    StageLocked(stx::NgtStage::loading);
    *id = g_s.id;
    return true;
}

bool GuestCoStarted() noexcept {
    Lock l;
    return g_role == 2 && g_s.costart && !g_s.joined;
}

void GuestJoined(bool adopted, std::uint32_t load_counter) noexcept {
    Lock l;
    if (g_role != 2 || !g_s.costart) return;
    g_s.costart = false;
    g_s.joined = true;
    Log("[ngt] guest: the host's save #%u is %s: the New Game together #%u is done (one world: the partner body shows again)", load_counter,
        adopted ? "adopted" : "loaded", g_s.id);
}

void GuestCoStartCancelled(const char* why) noexcept {
    Lock l;
    if (g_role != 2 || !g_s.costart) return;
    g_s.costart = false;
    StageLocked(stx::NgtStage::declined);
    Log("[ngt] guest: the New Game together #%u is over (%s)", g_s.id, why);
}

bool GuestAdoptFacts(std::uint32_t load_counter, AdoptFacts* out) noexcept {
    Lock l;
    if (g_role != 2 || !g_s.costart || !g_s.fs_seen || g_s.fs_counter != load_counter) return false;
    out->host_allows = g_s.fs_adopt;
    out->same_id = true;
    out->released_together = g_s.released_together;
    out->host_story_crc = g_s.fs_crc;
    out->costart_serial = g_s.costart_serial;
    return true;
}

bool PartnerInSharedWorld() noexcept {
    if (!g_on.load()) return true;
    Lock l;
    if (g_role == 1) return !(g_s.id && g_s.host_invited && g_s.partner_costarted && !g_s.joined);
    return !(g_s.costart && !g_s.joined);
}

bool TestCommand(int sub, char* msg, std::size_t cap) noexcept {
    if (sub == 1) {
        if (!automation::Enabled()) return std::snprintf(msg, cap, "ngt: hidden runs only"), false;
        if (!g_on.load()) return std::snprintf(msg, cap, "ngt: New Game together is off"), false;
        g_test_finish.store(true);
        std::snprintf(msg, cap, "ngt test: the HDR / SDR settings page finishes at its next update");
        Log("[ngt] %s", msg);
        return true;
    }
    Lock l;
    std::snprintf(msg, cap, "ngt %s: %s; #%u, my stage %s, partner %s (%.1f s ago)%s%s%s; held %d, hold done %d; one world %d", Role(),
                  g_on.load() ? "on" : "off", g_s.id, stx::NgtStageName(g_s.my_stage), stx::NgtStageName(g_s.partner_stage),
                  (link::NowMsPrecise() - g_s.partner_ms) / 1000.0, g_s.invited ? ", invited" : "", g_s.costart ? ", co-started" : "",
                  g_s.joined ? ", joined" : "", g_s.held ? 1 : 0, g_s.hold_done ? 1 : 0,
                  g_role == 1 ? !(g_s.id && g_s.host_invited && g_s.partner_costarted && !g_s.joined) : !(g_s.costart && !g_s.joined));
    Log("[ngt] %s", msg);
    return true;
}

}  // namespace st::ngt
