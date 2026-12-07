// Round 35 S1 / S2: the shared bosses (boss_share.hpp; docs/enemy-sync.md "Round 35 S1: shared Cliff" and section 32). S2 made
// the module table-driven: one pure bshare::Profile per shareable class (boss_share_rules.hpp) and one Layout per class here (the
// game fields). Cliff's profile behaves as S1 (the same calls, the same lines); Higgs is the second mirror profile (opt-in:
// boss_shared_classes=higgs). One pair is shared at a time.
#include "boss_share.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "boss_buff.hpp"
#include "boss_puppet.hpp"
#include "boss_puppet_rules.hpp"
#include "boss_rules.hpp"
#include "boss_share_rules.hpp"
#include "boss_sync.hpp"
#include "bt_catlink.hpp"
#include "bt_catlink_rules.hpp"
#include "dev_tools.hpp"
#include "enemy_census.hpp"
#include "enemy_combat.hpp"
#include "enemy_probe_rules.hpp"
#include "enemy_rules.hpp"
#include "enemy_sync.hpp"
#include "enemy_wire.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "pose_wire.hpp"
#include "real_body.hpp"

namespace st::bossshare {
namespace {

namespace mem = partner::mem;
namespace B = st::boss;
namespace S = st::bshare;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the HUD gauge post (design round 35 S1 4, Ghidra :8089)
// The life function 0x142FE9C10 posts the boss gauge after it changes his life (0x142FEA0B8..0x142FEA175): a message on its stack
// made by 0x14240B760, its vtable 0x143DA5DF0, +0x18 = 0x17, +0x1C = the HUD id ([comp+0x58]+0x314, else 0x1FFFFF), +0x20 =
// 0x34D394F, +0x24 = (int)life, +0x28 = (int)max, +0x30 = 0; FUN_1433BACF0(*(u64*)0x147C0AFD8, msg, 0, 0); then 0x1419F0360. Her
// copy's life is written by us, so its gauge is posted the same way (only when the int value changes). Every site byte-checked.
// Cliff only (Profile::gauge): Higgs' HUD (DSUIHiggsFightGaugeHUDLogic) reads his meter itself [I].
constexpr std::uintptr_t kLifeFn = 0x142FE9C10, kGaugeCtor = 0x14240B760, kGaugeVt = 0x143DA5DF0, kGaugeVt0 = 0x14299DED0, kGaugePost = 0x1433BACF0,
                         kGaugeMgr = 0x147C0AFD8, kGaugeDtor = 0x1419F0360, kCliffDmgVt = 0x143E2C8E0, kCliffDmgVt0 = 0x142FBF080;
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* what;
};
// clang-format off
constexpr Site kGaugeSites[] = {
    {kLifeFn,     "40 55 56 57 48 8D AC 24 60 FF FF FF 48 81 EC A0 01 00 00 48 8B 05 06 74 F7 01 48 33 C4 48 89 45", "the life function 0x142FE9C10"},
    {0x142FEA0B8, "E8 A3 16 42 FF",        "its message ctor call (0x14240B760)"},
    {0x142FEA0C1, "48 8D 05 28 BD DB 00",  "its message vtable (0x143DA5DF0)"},
    {0x142FEA0D0, "C7 45 CC FF FF 1F 00",  "its no-id 0x1FFFFF (+0x1C)"},
    {0x142FEA0E5, "C7 45 C8 17 00 00 00",  "its type 0x17 (+0x18)"},
    {0x142FEA128, "C7 45 D0 4F 39 4D 03",  "its hash 0x34D394F (+0x20)"},
    {0x142FEA14F, "48 8B 0D 82 0E C2 04",  "its manager (0x147C0AFD8)"},
    {0x142FEA16C, "E8 7F 0B 3D 00",        "its post call (0x1433BACF0)"},
    {0x142FEA175, "E8 E6 61 A0 FE",        "its dtor call (0x1419F0360)"},
    {kGaugeCtor,  "48 8D 05 19 AA 90 01 C6 41 08 00 48 89 01 48 8B C1 C6 41 10 01 C3", "the message ctor 0x14240B760"},
    {kGaugeDtor,  "48 8D 05 A9 62 19 02 48 89 01 C3", "the message dtor 0x1419F0360"},
    {kGaugePost,  "48 89 5C 24 18 55 56 41 56 48 83 EC 40 48 8B 05 14 B6 82 04 41 0F B6 E9 45 8B F0 48 8B DA 48 8B", "the post 0x1433BACF0"},
};
// clang-format on
using FnMsg = void (*)(void* msg);
using FnPostMsg = void (*)(std::uintptr_t mgr, void* msg, std::uint32_t a3, std::uint8_t a4);

// ---------------------------------------------------------------- the class layouts (the game's fields; Ghidra :8089)
// Cliff (DSCliffGameActor 0x143E2C958): life f32 +0x160, stamina f32 +0x164, max [+0xB8]+0x20, Occupied = +0x1F8 bit 14.
// Higgs (DSHiggsGameActor 0x143E2B738): life f32 +0x158, max by his u8 phase +0x154: +0x160 / +0x164 / +0x168, the phase-2
// "down" latch u8 +0x174 (read only: sent as SBS1's stamina 0 / 1; never written), Occupied = +0x150 bit 0x20 (0x142FD57F0), his
// hit handler 0x142FC8CE0 drops a hit while the entity's +0x88 bit 8 is set [D] (HitR::immune).
struct Layout {
    B::Class cls;
    std::uintptr_t life, stamina;
    bool stamina_u8;
    std::uint32_t occ_bit;
    const char* occ_name;  // the occupied word in the lines ("+0x1F8")
    bool max_by_phase;     // Higgs: max = +0x160 + 4 x min(phase, 2); Cliff: [+0xB8]+0x20
    bool immune_bit;       // entity +0x88 bit 8 read for HitR::immune
};
constexpr Layout kCliffL{B::Class::cliff, 0x160, 0x164, false, 1u << 14, "+0x1F8", false, false};
constexpr Layout kHiggsL{B::Class::higgs, 0x158, 0x174, true, 0x20u, "+0x150", true, true};
const Layout& LayoutOf(const S::Profile* p) noexcept { return p && p->cls == B::Class::higgs ? kHiggsL : kCliffL; }
const S::Profile* const kCliffP = S::ProfileOf(B::Class::cliff);
constexpr std::uintptr_t kConfig = 0xB8, kCfgMax = 0x20, kSkinnedModel = 0xB8, kHiggsMax0 = 0x160;
constexpr std::uintptr_t kEntFlags88 = 0x88;
constexpr double kSendMs = 100.0, kHitGapMs = 150.0, kPendingMs = 600.0, kBorrowRetryMs = 5000.0, kGuardMs = 1000.0;
constexpr double kRestoreGiveUpMs = 120000.0;  // a release left pending (Occupied{0} not posted yet): given up after 2 min
constexpr unsigned kHitLines = 20;

// ---------------------------------------------------------------- state (game thread)
struct Cfg {
    bool on = false;          // boss_share and boss_sync, a linked session
    bool host = true;         // host or solo: this game's boss is the host's
    bool guest = false;
    bool linked = false;
    bool tools = false;       // the debug actions: a hidden run or dev_tools
    bool lethal = false;      // boss_hits_lethal
    bool class_in = false;    // cliff in boss_shared_classes
    std::uint32_t classes = 0;  // round 35 S2: the shareable classes in boss_shared_classes (bshare::ProfileMask)
    std::uint32_t puppet = 0;   // round 35 puppet phase 2: boss_puppet_classes (higgs only; cfgval::SetBossPuppetClassesKey)
    bool puppet_hits = false;   // round 35 puppet phase 3: boss_puppet_hits (her hits on the puppet go to his Higgs)
    const char* role = "solo";
} g_c;
bool g_installed = false, g_stopped = false;
bool g_static_ok = false, g_gauge_ok = false;
bool g_higgs_ok = false;  // round 35 S2: esync::BossHiggsCheck (run only with higgs in boss_shared_classes or boss_puppet_classes)
double g_now = 0;
double g_holdoff_until = -1e18;  // after a give-up: not capable until then (the pair is local meanwhile)
bool g_holdoff_area = false;     // ... or until the area changes
int g_holdoff_at_area = -1;
// the class of the pair this game works on now (sticky while frozen, sending or a test runs; else the views decide each tick)
const S::Profile* g_p = kCliffP;
int Cls(const S::Profile* p) noexcept { return static_cast<int>(p ? p->cls : B::Class::cliff); }

// The host's SBS1 encoder state (one per boss followed): the last place for the velocity, the last capture's seq.
struct EncState {
    std::uint32_t pose_seq = 0;
    double last_pos[3] = {};
    double last_pos_ms = -1;
};
// the host's sender
struct Host {
    bool sending = false;
    const S::Profile* p = nullptr;
    std::uint32_t id = 0;
    std::uintptr_t actor = 0, entity = 0, sm = 0;
    int slot = -1;
    double next_ms = 0, last_send_ms = -1e18, next_borrow_ms = 0;
    EncState enc;  // the encoder's state (round 35 puppet Build 1: EncodeHostSbs, shared with the loopback)
    bool pose_none_logged = false;
    bool puppet = false;     // round 35 puppet phase 2: sending for her puppet (Mode::puppet), not a shared copy
    bool down = false;       // ... and his player is down (bpup::HostDownNow): the frames go out with kSbsHidden
    bool defeat_logged = false;  // round 47 (M13 G110): his defeat (state 2) logged once
} g_h;
unsigned g_sbs_sent = 0, g_sbs_pose = 0, g_sbs_unsent = 0;
wire::JointFrame g_jf_tx, g_jf_rx;

// the host's applies (her relayed hits, the tests): the life line once it moved (or after 600 ms)
struct Pending {
    bool on = false, her = false;
    const S::Profile* p = nullptr;
    std::uint32_t n = 0, hit_seq = 0, id = 0, her_id = 0;
    std::uint16_t attack = 0;
    std::uint8_t kind = 4, flags = 0;
    std::uintptr_t actor = 0;
    float before = -1;
    double t0 = 0;
};
Pending g_pend[8];
S::HitRate g_rate;
unsigned g_applied = 0, g_refused = 0, g_test_n = 0, g_lines = 0, g_no_change = 0;

// the tests (boss_hit on the host, boss_hit_send on the guest)
struct Test {
    int left = 0;
    const S::Profile* p = nullptr;
    std::uint16_t attack = 0;
    float amount = 0;  // round 47 (M13 G110): boss_hit_send's [amount] (0: the attack's own; at most erules::kHitAmountMax)
    double next = 0;
    bool send = false;
    std::uint32_t id = 0;
    std::uintptr_t actor = 0, entity = 0;
} g_test;

// the guest's copy
struct Mirror {
    bool frozen = false;
    const S::Profile* p = nullptr;
    std::uint32_t id = 0, host_id = 0;
    std::uintptr_t actor = 0, entity = 0, sm = 0, comp = 0;
    int slot = -1, area = -1;
    std::uint32_t a88_pre = 0;
    double frozen_ms = 0, last_teleport = -1e18, next_borrow_ms = 0;
    erules::TeleportRing ring;
    int gauge_last = -1;
    double place_err = -1;
    float life_hers = -1;
    bool we_hid = false;  // round 35 S2: the hidden follow hid her copy (vt+0x48(1)); shown again only then
    double phase_bad_since = -1;  // review fix: when phase_ok went false while frozen (GuestIn::phase_bad_ms)
    double hide_next_ms = 0;      // review fix: the hidden follow's next try (one per 300 ms)
    bool defeated = false;        // round 47 (M13 G110): the defeat hold (bshare::DefeatLatch)
    double defeat_since = 0;
} g_m;
unsigned g_defeats = 0;  // round 47: defeat holds this session (the status line)
// A release whose Occupied{0} could not be posted then (a cutscene or an unload, he was not realized, the mod's stop): left
// pending while the actor is still his, as the round 35 P lever's BossPending does (bit 14 must not stay on an actor that lives
// on: his weapons stay off). Occupied{0} once he is realized and nothing stops it, then the +0x88 bits that call set undone.
// Its clock is GetTickCount64 (AfterStop runs it after the mod's stop, when Tick no longer does).
struct Restore {
    bool on = false;
    const S::Profile* p = nullptr;
    std::uint32_t id = 0;
    std::uintptr_t actor = 0;
    std::uint32_t a88_pre = 0;
    bool we_hid = false;  // round 35 S2: the hidden follow had hidden her copy (shown again after the release)
    double give_up = 0;
    char why[64] = {};
};
// Review fix: up to 4 pending releases (a release of another actor no longer drops one that is still pending; full: the oldest
// is replaced)
constexpr int kRestoreN = 4;
Restore g_r[kRestoreN];
bool RestorePending() noexcept {
    for (const Restore& r : g_r)
        if (r.on) return true;
    return false;
}
S::RefreezeGate g_refreeze;
unsigned g_freeze_fails = 0;  // review fix: freezes refused in a row (3: not capable until the area changes)
unsigned g_places = 0, g_teleports = 0, g_refreezes = 0, g_pushes = 0, g_life_writes = 0, g_gauge_posts = 0, g_life_lines = 0;
unsigned g_hides = 0, g_shows = 0, g_hide_lines = 0;
bool g_gauge_fail_logged = false;
S::GuestV g_last_v = S::GuestV::none;
S::GuestWhy g_last_why = S::GuestWhy::count;

// SBS1 in (the guest)
struct Rx {
    erules::Track track;
    erules::SenderClock clock;
    S::Sbs last;
    bool have = false;
    double rx_ms = -1e18;
    std::uint32_t gen = 0;
    std::uint8_t pose[S::kSbsPoseMax] = {};
    std::uint16_t pose_len = 0;
    bool pose_new = false;
} g_rx;
unsigned g_sbs_received = 0, g_sbs_dropped = 0, g_sbs_late = 0, g_sbs_other = 0;
std::uint32_t g_sbs_seq_tx = 0;  // the host's SBS1 seq: kept across sender restarts (the guest drops a seq at or before its last)

// BHT1
std::uint32_t g_hit_seq = 0;
unsigned g_bht_sent = 0, g_bht_unsent = 0, g_bht_bad = 0, g_her_sent = 0, g_her_lines = 0, g_res_lines = 0, g_stray_hits = 0, g_her_refused = 0;
// round 35 puppet phase 3: her puppet hits (the guest: the hit_seqs sent from the puppet, for the life line's marker; the host: taken)
std::uint32_t g_pup_seqs[32] = {};
unsigned g_pup_seq_n = 0, g_pup_sent = 0, g_pup_taken = 0, g_pup_lines = 0;

// ---------------------------------------------------------------- small helpers
double Dist(const double (&a)[3], const double (&b)[3]) noexcept {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}
float F32(std::uintptr_t a, float dflt) noexcept {
    float f = dflt;
    return mem::Rd(a, f) && std::isfinite(f) ? f : dflt;
}
// His max life: Cliff his config's +0x20; Higgs the maximum of his phase (0..2; 3 and unknown read phase 2's). Review fix: a
// phase 0..2 passed in (the host's, for her copy's life) is used instead of the actor's own +0x154.
float MaxLife(const S::Profile* p, std::uintptr_t actor, int phase = -1) noexcept {
    const Layout& L = LayoutOf(p);
    if (L.max_by_phase) {
        std::uint8_t ph = 2;
        if (phase >= 0 && phase <= 2) ph = static_cast<std::uint8_t>(phase);
        else if (!mem::Rd(actor + 0x154, ph) || ph > 2) ph = 2;
        return F32(actor + kHiggsMax0 + 4u * ph, -1.0f);
    }
    const std::uintptr_t cfg = mem::Q(actor + kConfig);
    return cfg ? F32(cfg + kCfgMax, -1.0f) : -1.0f;
}
float Stamina(const S::Profile* p, std::uintptr_t actor) noexcept {
    const Layout& L = LayoutOf(p);
    if (!L.stamina_u8) return F32(actor + L.stamina, 0.0f);
    std::uint8_t b = 0;
    return mem::Rd(actor + L.stamina, b) && b ? 1.0f : 0.0f;
}
bool Immune(const S::Profile* p, std::uintptr_t entity) noexcept {
    std::uint64_t f = 0;
    return LayoutOf(p).immune_bit && entity && mem::Rd(entity + kEntFlags88, f) && ((f >> 8) & 1u) != 0;
}
bool WriteF(std::uintptr_t at, float v) noexcept {
    if (!at || (at & 3)) return false;
    __try {
        *reinterpret_cast<volatile float*>(at) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool Due(unsigned n) noexcept { return n <= kHitLines || n % 50 == 0; }
// Round 47 (M13 G110, lesson 6): the test hits (boss_hit, boss_hit_send, a kind-4 BHT1 taken by the host) write boss life: a hidden
// run, or dev_tools on a sandboxed save only (dev::RealSaveRefusal), on both the sender and the applying host.
bool ToolsNow() noexcept { return automation::Enabled() || (g_c.tools && dev::RealSaveRefusal() == nullptr); }
std::uint32_t Ms32(double now) noexcept { return static_cast<std::uint32_t>(static_cast<std::uint64_t>(now) & 0xFFFFFFFFull); }
int PhaseOf(std::uint8_t wire_phase) noexcept { return wire_phase <= 3 ? static_cast<int>(wire_phase) : -1; }

std::uintptr_t CliffDamageComp(std::uintptr_t entity) noexcept {
    std::int32_t n = 0;
    if (!entity || !mem::Rd(entity + 0x90, n) || n <= 0 || n > 96) return 0;
    const std::uintptr_t list = mem::Q(entity + 0x98);
    for (std::int32_t i = 0; list && i < n; ++i) {
        const std::uintptr_t c = mem::Q(list + 8ull * static_cast<unsigned>(i));
        if (c && mem::Q(c) == A(kCliffDmgVt)) return c;
    }
    return 0;
}
// The gauge message posted as the life function posts it (POD only, SEH). 1 posted, 0 not (no manager), -1 a fault.
int GaugeCall(std::uintptr_t comp, int life, int max) noexcept {
    const std::uintptr_t mgr = mem::Q(A(kGaugeMgr));
    if (!mgr) return 0;
    std::uint32_t id = 0x1FFFFFu;
    const std::uintptr_t h = comp ? mem::Q(comp + 0x58) : 0;
    std::uint32_t v = 0;
    if (h && mem::Rd(h + 0x314, v)) id = v;  // read without its lock (+0x318): one aligned u32
    alignas(16) std::uint8_t msg[0x80] = {};
    __try {
        reinterpret_cast<FnMsg>(A(kGaugeCtor))(msg);
        *reinterpret_cast<std::uintptr_t*>(msg) = A(kGaugeVt);
        *reinterpret_cast<std::uint32_t*>(msg + 0x18) = 0x17;
        *reinterpret_cast<std::uint32_t*>(msg + 0x1C) = id;
        *reinterpret_cast<std::uint32_t*>(msg + 0x20) = 0x34D394Fu;
        *reinterpret_cast<std::int32_t*>(msg + 0x24) = life;
        *reinterpret_cast<std::int32_t*>(msg + 0x28) = max;
        *reinterpret_cast<std::uint64_t*>(msg + 0x30) = 0;
        reinterpret_cast<FnPostMsg>(A(kGaugePost))(mgr, msg, 0, 0);
        reinterpret_cast<FnMsg>(A(kGaugeDtor))(msg);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// The message post 0x1433BACF0 is hooked by world_share (round 39 G49) before Install runs: its prologue is checked first, by
// PreHookChecks from the bootstrap, and that result stands for the site (the hook's JMP would fail the check later).
bool g_post_pre_done = false, g_post_pre_ok = false;

bool SiteOk(const Site& s) noexcept {
    if (s.va == kGaugePost && g_post_pre_done) return g_post_pre_ok;
    return mem::CodeMatches(A(s.va), s.sig);
}

bool GaugeCheck() noexcept {
    unsigned n = 0, ok = 0;
    for (const Site& s : kGaugeSites) {
        ++n;
        if (SiteOk(s)) ++ok;
        else Log("[boss] share: gauge byte check FAILED: %s at 0x%llX", s.what, static_cast<unsigned long long>(s.va));
    }
    ++n;
    if (mem::Q(A(kGaugeVt)) == A(kGaugeVt0)) ++ok;
    else Log("[boss] share: gauge byte check FAILED: the message vtable 0x143DA5DF0's first entry");
    ++n;
    if (mem::Q(A(kCliffDmgVt)) == A(kCliffDmgVt0)) ++ok;
    else Log("[boss] share: gauge byte check FAILED: DSCliffDamageComponent's vtable 0x143E2C8E0");
    Log("[boss] share: gauge byte checks %u/%u ok%s", ok, n, ok == n ? "" : " (her copy's life is written, its gauge not posted)");
    return ok == n;
}

void HoldOff(double ms, const char* why) noexcept {
    g_holdoff_until = g_now + ms;
    Log("[boss] share: not capable for %.0f s (%s): the pair is local meanwhile", ms / 1000.0, why);
}
void HoldOffArea(int area, const char* why) noexcept {
    g_holdoff_area = true, g_holdoff_at_area = area;
    Log("[boss] share: not capable until the area changes (%s): the pair is local", why);
}

// The class's own checks (the byte checks, boss_buff's applier detour for it, the role's path), without the common gates.
bool ClassReady(B::Class c) noexcept {
    if (!(g_c.classes & B::Bit(c))) return false;
    if (c == B::Class::cliff && !g_static_ok) return false;
    if (c == B::Class::higgs && !g_higgs_ok) return false;
    // the class's applier detour: her copy's zeroing (both), the host's lethal guard (Cliff)
    if (!bossbuff::Hooked(static_cast<int>(c))) return false;
    if (!g_c.host && !bossbuff::MirrorSkipOk(static_cast<int>(c))) return false;  // review fix: her copy's zeroing stopped after a fault
    return g_c.host ? ecombat::BossApplyReady() : ecombat::BossCaptureReady();
}
bool CommonOk() noexcept { return g_c.on && !g_stopped && g_now >= g_holdoff_until && !g_holdoff_area; }

// ---------------------------------------------------------------- BHT1 out
bool SendBht(const S::Bht& h) noexcept {
    std::uint8_t out[S::kBhtSize];
    const std::size_t n = S::EncodeBht(h, out, sizeof(out));
    if (n && link::SendCombat(out, n)) return ++g_bht_sent, true;
    ++g_bht_unsent;
    return false;
}

// ---------------------------------------------------------------- the host: one hit on its boss (hers relayed, or a test)
struct HitArgs {
    bool her = false;
    std::uint32_t hit_seq = 0, her_id = 0;
    std::uint8_t kind = ewire::kKindTest, flags = 0, b12E = 0, b180 = 0;
    std::uint16_t attack = 0;
    float amount = 0, mult = 1, a20 = 1;
    std::uint32_t power = 0x3F800000u, part = 0xFFFFFFFFu, v130 = 0, v188 = 0;
    double offset[3] = {0, 0, 1.2};  // from his root (world axes)
    bool shared = true, id_ok = true;
    S::HitR pre = S::HitR::applied;  // round 35 S2 (X18): BhtKindGate's verdict, before HitGate
};
void Result(const S::Profile* p, const HitArgs& a, std::uint32_t id, S::HitR r, float before, float after) noexcept {
    if (!a.her) return;
    S::Bht h;
    h.type = S::kBhtResult;
    h.cls = p ? p->cls : B::Class::cliff;
    h.result = r;
    h.actor_id = a.her_id ? a.her_id : id;
    h.hit_seq = a.hit_seq;
    h.attack = a.attack;
    h.kind = a.kind >= 1 && a.kind <= 4 ? a.kind : ewire::kKindTest;
    h.flags = static_cast<std::uint8_t>(a.flags & S::kBhtKnown);
    h.life_before = std::isfinite(before) && std::fabs(before) < S::kSbsLifeMax ? before : -1.0f;
    h.life_after = std::isfinite(after) && std::fabs(after) < S::kSbsLifeMax ? after : -1.0f;
    SendBht(h);
}
void AppliedLine(const Pending& p, float now_life, bool no_change = false) noexcept {
    Log("[boss] %s #%u %s%s %05X attack 0x%X: %s (life %.0f -> %.0f%s)", p.her ? "her hit" : "hit test", p.n, p.her ? "on " : "", p.p ? p.p->name : "cliff",
        p.id, static_cast<unsigned>(p.attack), no_change ? "no change" : "applied", static_cast<double>(p.before), static_cast<double>(now_life),
        no_change ? ": his handler takes the damage from the attack's own entry, or dropped the hit" : "");
}
void HostHit(const S::Profile* p, const HitArgs& a, std::uint32_t id, std::uintptr_t actor, std::uintptr_t entity) noexcept {
    if (!p) return;  // review fix: callers refuse a class without a profile (never applied as Cliff)
    const int cls = Cls(p);
    const std::uint32_t n = a.her ? a.hit_seq : ++g_test_n;
    char head[64];
    if (a.her) std::snprintf(head, sizeof(head), "her hit #%u on %s %05X", n, p->name, id);
    else std::snprintf(head, sizeof(head), "hit test #%u %s %05X", n, p->name, id);
    S::HitIn in;
    in.cls = p->cls;
    in.shared = a.shared;
    in.id_ok = a.id_ok;
    in.realized = esync::BossIsRealized(actor, id, entity, cls);
    std::uint32_t a88 = 0;
    std::int32_t state = 0, phase = 0;
    float life = -1;
    double root[3] = {};
    float yaw = 0;
    if (in.realized && !(esync::BossFlags(actor, nullptr, &a88, &state, &phase, &life, cls) && esync::BossReadPlace(entity, root, &yaw))) in.realized = false;
    in.state = state, in.phase = phase, in.asleep = (a88 & 3u) != 0;
    in.immune = in.realized && Immune(p, entity);
    in.dist_m = std::sqrt(a.offset[0] * a.offset[0] + a.offset[1] * a.offset[1] + a.offset[2] * a.offset[2]);
    in.attack = a.attack, in.amount = a.amount, in.mult = a.mult, in.a20 = a.a20, in.power_bits = a.power, in.part = a.part;
    in.rate_ok = g_rate.Ok(g_now);
    in.lethal_allowed = g_c.lethal;
    in.life = life;
    in.max = in.realized ? MaxLife(p, actor) : -1.0f;
    S::HitR r = a.pre != S::HitR::applied ? a.pre : S::HitGate(in);
    char why[160] = {};
    if (r == S::HitR::applied) {
        g_rate.Note(g_now);
        // before the apply: the handler queues the entry inside it, the applier takes it later (one guard per relayed hit; the
        // Cliff's applier detour holds the guard: Profile::lethal_guard)
        const std::uint32_t guard = g_c.lethal || !p->lethal_guard ? 0u : bossbuff::SetLethalGuard(actor, a.attack, static_cast<unsigned>(kGuardMs));
        ecombat::BossApplyIn ai;
        ai.entity = entity;
        ai.attack = a.attack, ai.b12E = a.b12E, ai.b180 = a.b180;
        ai.v130 = a.v130, ai.v184 = a.power, ai.v188 = a.v188, ai.part = a.part;
        ai.amount = a.amount, ai.mult = a.mult, ai.a20 = a.a20;
        for (int k = 0; k < 3; ++k) ai.point[k] = root[k] + a.offset[k];
        // the normal: from his root to the point, flat (the bullet's way in); straight along +x when the point is on his axis
        const double fx = a.offset[0], fy = a.offset[1], fl = std::sqrt(fx * fx + fy * fy);
        ai.normal[0] = fl > 1e-3 ? static_cast<float>(fx / fl) : 1.0f, ai.normal[1] = fl > 1e-3 ? static_cast<float>(fy / fl) : 0.0f, ai.normal[2] = 0;
        ecombat::BossApplyOut ao;
        const int ar = ecombat::BossApply(ai, &ao, why, sizeof(why));
        if (ar != 1) {
            r = S::HitR::failed;
            if (guard) bossbuff::DropLethalGuard(guard);  // nothing was queued for it
        }
    }
    if (r != S::HitR::applied) {
        ++g_refused;
        if (Due(++g_lines))
            Log("[boss] %s attack 0x%X: refused (%s%s%s)", head, static_cast<unsigned>(a.attack), S::HitRTextFor(r, p->cls), why[0] ? ": " : "", why);
        Result(p, a, id, r, life, life);
        return;
    }
    ++g_applied;
    Pending* q = &g_pend[0];
    for (Pending& x : g_pend)
        if (!x.on) {
            q = &x;
            break;
        }
    if (q->on) AppliedLine(*q, F32(q->actor + LayoutOf(q->p).life, -1.0f));  // all 8 waiting: the oldest one's line now
    *q = Pending{};
    q->on = true, q->her = a.her, q->p = p, q->n = n, q->hit_seq = a.hit_seq, q->id = id, q->her_id = a.her_id, q->attack = a.attack, q->kind = a.kind;
    q->flags = a.flags, q->actor = actor, q->before = life, q->t0 = g_now;
}
void PendingTick() noexcept {
    for (Pending& p : g_pend) {
        if (!p.on) continue;
        const float life = F32(p.actor + LayoutOf(p.p).life, -1.0f);
        if (life == p.before && g_now - p.t0 < kPendingMs) continue;
        p.on = false;
        // review fix: a class whose handler takes the amount from the attack's entry (Higgs) can leave his life unchanged (the
        // entry's damage is 0, or his handler dropped the hit): reported as no change, not applied
        const bool same = p.p && p.p->amount_from_entry && life == p.before;
        if (same) ++g_no_change;
        // round 47 (M13 G110): a hit that took him to 0 (his defeat) is always logged
        if (Due(++g_lines) || (life >= 0.0f && life < 0.5f && p.before >= 0.5f)) AppliedLine(p, life, same);
        if (p.her) {
            HitArgs a;
            a.her = true, a.hit_seq = p.hit_seq, a.her_id = p.her_id, a.attack = p.attack, a.kind = p.kind, a.flags = p.flags;
            Result(p.p, a, p.id, same ? S::HitR::no_change : S::HitR::applied, p.before, life);
        }
    }
}

// ---------------------------------------------------------------- the host's sender
void HostStop(const char* why) noexcept {
    if (g_h.slot >= 0) esync::ReturnBossSlot(g_h.slot);
    if (g_h.sending)
        Log("[boss] share: host stopped sending %s %05X (%s; %u SBS1 sent, %u with his pose)", g_h.p ? g_h.p->name : "cliff", g_h.id, why, g_sbs_sent, g_sbs_pose);
    g_h = Host{};
}
// One SBS1 of the boss (actor, entity, id) as the host sends it: his flags and place read now, the velocity from the last place,
// his pose from slot `slot`'s newest capture when it is new (none: the frame without it). 0 when his reads fail or nothing
// encodes. *info (optional): the frame's fields (pose nullptr); *phase_out / *state_out: the raw reads (the log line).
// Round 35 puppet Build 1: the loopback (boss_puppet 1) encodes through this same code (EncodeLoopback).
// Round 35 puppet phase 2: host_down (puppet mode only) adds kSbsHidden (no new SBS1 bit: an unknown one is refused).
std::size_t EncodeHostSbs(const S::Profile* p, std::uint32_t id, std::uintptr_t actor, std::uintptr_t entity, int slot, std::uint32_t seq,
                          EncState& st, std::uint8_t* out, std::size_t cap, S::Sbs* info, std::int32_t* phase_out, std::int32_t* state_out,
                          bool host_down = false) noexcept {
    std::uint32_t f1F8 = 0, a88 = 0;
    std::int32_t state = 0, phase = -1;
    float life = -1;
    double pos[3] = {};
    float yaw = 0;
    if (!esync::BossFlags(actor, &f1F8, &a88, &state, &phase, &life, Cls(p)) || !esync::BossReadPlace(entity, pos, &yaw)) return 0;
    S::Sbs s;
    s.cls = p->cls;
    s.actor_id = id;
    s.seq = seq;
    s.sender_ms = Ms32(g_now);
    s.f1F8 = f1F8;
    s.state = static_cast<std::uint8_t>(state >= 0 && state <= 15 ? state : 0);
    s.phase = static_cast<std::uint8_t>(phase >= 0 && phase <= 3 ? phase : 0xFF);
    for (int k = 0; k < 3; ++k) s.pos[k] = pos[k];
    s.yaw = yaw;
    if (st.last_pos_ms > 0 && g_now > st.last_pos_ms)
        for (int k = 0; k < 3; ++k) {
            const double v = (pos[k] - st.last_pos[k]) * 1000.0 / (g_now - st.last_pos_ms);
            s.vel[k] = static_cast<float>(v > S::kSbsVelMax ? S::kSbsVelMax : v < -S::kSbsVelMax ? -S::kSbsVelMax : v);
        }
    for (int k = 0; k < 3; ++k) st.last_pos[k] = pos[k];
    st.last_pos_ms = g_now;
    s.life = life >= 0.0f ? life : 0.0f;
    const float mx = MaxLife(p, actor);
    s.max = mx > 0.0f ? mx : (s.life > 1.0f ? s.life : 1.0f);
    s.stamina = Stamina(p, actor);
    s.flags = static_cast<std::uint8_t>((state == 2 ? S::kSbsDead : 0) | ((a88 & 2u) ? S::kSbsAsleep : 0) | ((a88 & 1u) || host_down ? S::kSbsHidden : 0));
    // his pose: the capture slot's newest capture (none: sent without it)
    static std::uint8_t pose[S::kSbsPoseMax];
    double cms = 0;
    if (slot >= 0 && realbody::CaptureEnemyFrame(static_cast<unsigned>(slot), &g_jf_tx, &cms) && g_jf_tx.seq != st.pose_seq) {
        st.pose_seq = g_jf_tx.seq;
        g_jf_tx.sender_ms = s.sender_ms;
        const std::size_t pn = wire::EncodeJoints(g_jf_tx, pose, sizeof(pose));
        if (pn >= S::kSbsPoseMin && pn <= S::kSbsPoseMax) s.pose = pose, s.pose_len = static_cast<std::uint16_t>(pn), s.flags |= S::kSbsPose;
    }
    std::size_t n = S::EncodeSbs(s, out, cap);
    if (!n && (s.flags & S::kSbsPose)) {  // the pose would not encode: the frame without it
        s.flags &= static_cast<std::uint8_t>(~S::kSbsPose), s.pose = nullptr, s.pose_len = 0;
        n = S::EncodeSbs(s, out, cap);
    }
    if (info) *info = s, info->pose = nullptr;
    if (phase_out) *phase_out = phase;
    if (state_out) *state_out = state;
    return n;
}
void HostSend() noexcept {
    const S::Profile* p = g_h.p ? g_h.p : kCliffP;
    const Layout& L = LayoutOf(p);
    if (g_h.slot >= 0 && !esync::BossSlotHeld(g_h.slot, g_h.sm)) {
        Log("[boss] share: host's pose slot %d given up (a MULE took it): SBS1 without his pose for now", g_h.slot);
        g_h.slot = -1, g_h.next_borrow_ms = g_now + kBorrowRetryMs;
    }
    if (g_h.slot < 0 && g_now >= g_h.next_borrow_ms) {
        g_h.slot = esync::BorrowBossSlot(g_h.sm, true);
        g_h.next_borrow_ms = g_now + kBorrowRetryMs;
        if (g_h.slot >= 0) Log("[boss] share: host's pose slot %d captures %s %05X", g_h.slot, p->name, g_h.id);
        else if (!g_h.pose_none_logged) {
            g_h.pose_none_logged = true;
            Log("[boss] share: no enemy pose slot for %s %05X (none free, or his model is not the 77-joint sam layout): SBS1 without his pose", p->name, g_h.id);
        }
    }
    // round 35 puppet phase 2: his player down (GameOver / KnotSpace, or gs bit 42) while her puppet follows: hidden there
    if (g_h.puppet) {
        std::uint64_t cur = 0, req = 0;
        game::ReadGameState(&cur, &req);
        const bool down = bpup::HostDownNow(esync::OurDownNow(), cur);
        if (down != g_h.down)
            Log("[boss] share: host %s: SBS1 of %s %05X %s", down ? "down" : "up again", p->name, g_h.id,
                down ? "sent hidden (her puppet hides: host down)" : "sent as he is again");
        g_h.down = down;
    }
    std::uint8_t out[S::kSbsMaxSize];
    S::Sbs s;
    std::int32_t phase = -1, state = 0;
    const std::size_t n =
        EncodeHostSbs(p, g_h.id, g_h.actor, g_h.entity, g_h.slot, g_sbs_seq_tx + 1, g_h.enc, out, sizeof(out), &s, &phase, &state, g_h.puppet && g_h.down);
    if (n) ++g_sbs_seq_tx;  // the next frame's seq (a frame that did not build takes none)
    // round 47 (M13 G110): his defeat in his own world (his death 0x142FBCB20 set +0x1F4 = 2): the frames carry kSbsDead from now on
    if (n && !g_h.defeat_logged && !g_h.puppet && S::HostDefeated(s.flags, s.state)) {
        g_h.defeat_logged = true;
        Log("[boss] share: host's %s %05X defeated (state %d, life %.0f/%.0f, phase %d): SBS1 carry the dead flag (her copy is held, never killed there)",
            p->name, g_h.id, state, static_cast<double>(s.life), static_cast<double>(s.max), phase);
    }
    if (n && link::SendCombatFrame(out, n)) {
        ++g_sbs_sent;
        if (s.flags & S::kSbsPose) ++g_sbs_pose;
        g_h.last_send_ms = g_now;
        if (g_sbs_sent == 1 || g_sbs_sent % 600 == 0)
            Log("[boss] share: SBS1 #%u sent (%s %05X at (%.1f, %.1f, %.1f), life %.0f/%.0f, phase %d, state %d, %s 0x%X, pose %s)", g_sbs_sent, p->name, g_h.id,
                s.pos[0], s.pos[1], s.pos[2], static_cast<double>(s.life), static_cast<double>(s.max), phase, state, L.occ_name, s.f1F8,
                (s.flags & S::kSbsPose) ? "yes" : "no");
    } else {
        ++g_sbs_unsent;
    }
}
void HostTick(const bosssync::ShareView& v, bool connected) noexcept {
    const int stop = esync::BossStopKind();
    const int cls = v.cls;
    const bool realized = v.have && esync::BossIsRealized(v.actor, v.our_id, v.entity, cls);
    // round 35 puppet phase 2: a puppet view (her world has none: Mode::puppet) is fed the same SBS1 (show only: her hits stay refused)
    const bool pair = v.shared || v.puppet;
    const bool active = g_c.on && connected && v.have && pair && v.same_area && realized && !esync::BossLeverRunning() &&
                        stop != static_cast<int>(eprobe::BossStop::unload);
    if (g_h.sending && (!active || g_h.id != v.our_id || g_h.actor != v.actor || g_h.entity != v.entity || Cls(g_h.p) != cls || g_h.puppet != v.puppet)) {
        HostStop(!connected ? "the link is down"
                 : !pair ? (g_h.puppet ? "the puppet is gone (not puppet mode)" : "not shared")
                 : g_h.puppet != v.puppet ? (g_h.puppet ? "the puppet is gone (shared now)" : "not shared (puppet mode now)")
                 : !v.same_area ? "the guest is not in this area" : !realized ? "his actor is not realized"
                 : stop == static_cast<int>(eprobe::BossStop::unload) ? "the world unloads" : esync::BossLeverRunning() ? "a boss lever runs" : "his actor changed");
    }
    if (active && !g_h.sending) {
        g_h = Host{};
        g_h.sending = true, g_h.p = S::ProfileOf(static_cast<B::Class>(cls)), g_h.id = v.our_id, g_h.actor = v.actor, g_h.entity = v.entity;
        g_h.puppet = v.puppet;
        if (!g_h.p) g_h.p = kCliffP;
        g_h.sm = mem::Q(v.entity + kSkinnedModel);
        g_rate.Reset();
        if (g_h.puppet)
            Log("[boss] share: host sending %s %05X for her puppet (SBS1 10 Hz; her hits on it %s)", g_h.p->name, g_h.id,
                g_c.puppet_hits ? "taken (boss_puppet_hits=1)" : "refused (boss_puppet_hits=0)");
        else
            Log("[boss] share: host sending %s %05X (SBS1 10 Hz; her hits applied here, boss_hits_lethal %d)", g_h.p->name, g_h.id, g_c.lethal ? 1 : 0);
    }
    if (g_h.sending && g_now >= g_h.next_ms) {
        g_h.next_ms = g_now + kSendMs;
        HostSend();
    }
}

// ---------------------------------------------------------------- the guest's copy
double Wall() noexcept { return static_cast<double>(GetTickCount64()); }
// A cutscene, the world's unload (game state) or the cutscene flag: Occupied{0} would run vt+0x138, which hides and sleeps him.
bool StopNow() noexcept { return esync::BossStopKind() != static_cast<int>(eprobe::BossStop::none) || esync::CutsceneNow(); }
// Occupied{0} on a realized boss with nothing stopping it, then the +0x88 bits that call itself set undone (never the bits he had
// before the freeze). True: posted.
bool PostRelease(const S::Profile* p, std::uint32_t id, std::uintptr_t actor, std::uint32_t a88_pre, std::uint32_t (&f)[2], std::uint32_t (&a)[2],
                 bool* shown) noexcept {
    const int cls = Cls(p);
    esync::BossFlags(actor, &f[0], &a[0], nullptr, nullptr, nullptr, cls);
    const bool posted = esync::BossOccupied(id, false);
    esync::BossFlags(actor, &f[1], &a[1], nullptr, nullptr, nullptr, cls);
    // review fix (X7): a hide the release set stays while the host's is hidden (ShowAfter / ShowAfterRelease then decide)
    const bool host_known = p && g_rx.have && g_rx.last.cls == p->cls;
    const bool host_hidden = host_known && (g_rx.last.flags & S::kSbsHidden) != 0;
    const std::uint32_t set = (a[1] & ~a[0] & ~a88_pre) & (p ? S::ReleaseUndoBits(*p, host_known, host_hidden) : 3u);
    if (set) *shown = esync::BossShow(actor, set, cls);
    return posted;
}
// X7 (Profile::show_after_release): Higgs' Occupied{0} in phases 0 / 1 ends with vt+0x48(1); when the release left her copy hidden
// and the host's newest SBS1 shows his visible, hers is shown once. A hide of the hidden follow's own (we_hid) is always undone.
// Review fix: called after every release of a show_after_release profile (posted or not); x7 false (no Occupied{0} posted now):
// only the hidden follow's own hide is undone.
// Round 47 (M13 G110): the hidden follow's own hide (Cliff's too now, and the defeat hold's) is undone for every profile; the X7
// show only for a show_after_release profile.
void ShowAfter(const S::Profile* p, std::uint32_t id, std::uintptr_t actor, bool we_hid, bool x7) noexcept {
    if (!p || (!p->show_after_release && !we_hid)) return;
    std::uint32_t a88 = 0;
    if (!esync::BossFlags(actor, nullptr, &a88, nullptr, nullptr, nullptr, Cls(p))) return;
    const bool host_known = g_rx.have && g_rx.last.cls == p->cls;
    const bool host_hidden = host_known && (g_rx.last.flags & S::kSbsHidden) != 0;
    if (we_hid && (a88 & 1u)) {
        const bool ok = esync::BossSetHidden(actor, false, Cls(p));
        Log("[boss] share: her %s %05X shown after the release (the hidden follow had hidden her copy): %s", p->title, id & 0x1FFFFFu,
            ok ? "vt+0x48(0) called" : "the show call FAULTED");
        return;
    }
    if (!x7 || !p->show_after_release) return;
    if (!S::ShowAfterRelease(*p, (a88 & 1u) != 0, host_known, host_hidden)) {
        if (a88 & 1u)
            Log("[boss] share: her %s %05X left hidden after the release (%s)", p->title, id & 0x1FFFFFu,
                !host_known ? "no SBS1 of the host's to compare" : "the host's is hidden too");
        return;
    }
    const bool ok = esync::BossSetHidden(actor, false, Cls(p));
    std::uint32_t a1 = 0;
    esync::BossFlags(actor, nullptr, &a1, nullptr, nullptr, nullptr, Cls(p));
    Log("[boss] share: her %s %05X shown after the release (Occupied{0} left her copy hidden; the host's is visible): %s, a88 0x%X -> 0x%X", p->title,
        id & 0x1FFFFFu, ok ? "vt+0x48(0) called" : "the show call FAULTED", a88, a1);
}
// A pending release (g_r): dropped when the actor is no longer his, given up after 2 min, else Occupied{0} once he is realized
// and nothing stops it.
void RestoreOne(Restore& r) noexcept {
    if (!r.on) return;
    const S::Profile* p = r.p ? r.p : kCliffP;
    const Layout& L = LayoutOf(p);
    const int cls = Cls(p);
    const unsigned id = r.id & 0x1FFFFFu;
    if (!esync::BossSameNow(r.actor, r.id, cls)) {
        Log("[boss] share: her %s %05X's pending release dropped: the actor was freed or reused (nothing to restore)", p->title, id);
        r = Restore{};
        return;
    }
    if (Wall() >= r.give_up) {
        std::uint32_t f = 0, a = 0;
        esync::BossFlags(r.actor, &f, &a, nullptr, nullptr, nullptr, cls);
        Log("[boss] share: her %s %05X's pending release given up after %.0f s (%s 0x%X, a88 0x%X)", p->title, id, kRestoreGiveUpMs / 1000.0, L.occ_name, f, a);
        r = Restore{};
        return;
    }
    if (!esync::BossRealizedNow(r.actor, r.id, cls) || StopNow()) return;  // later
    std::uint32_t f[2] = {}, a[2] = {};
    bool shown = true, posted = true;
    esync::BossFlags(r.actor, &f[0], &a[0], nullptr, nullptr, nullptr, cls);
    if (f[0] & L.occ_bit) posted = PostRelease(p, r.id, r.actor, r.a88_pre, f, a, &shown);
    else f[1] = f[0], a[1] = a[0];
    Log("[boss] share: her %s %05X restored after the release (%s): Occupied{0} %s, %s 0x%X -> 0x%X, a88 0x%X -> 0x%X%s", p->title, id, r.why,
        !(f[0] & L.occ_bit) ? (p->cls == B::Class::cliff ? "not needed (bit 14 already clear)" : "not needed (the occupied bit already clear)")
        : posted           ? "posted"
                           : "the post FAULTED",
        L.occ_name, f[0], f[1], a[0], a[1], shown ? "" : ", the show call FAULTED");
    // review fix: the hidden follow's own hide is undone whether or not Occupied{0} had to be posted
    ShowAfter(p, r.id, r.actor, r.we_hid, (f[0] & L.occ_bit) && posted);
    r = Restore{};
}
void RestoreTick() noexcept {
    for (Restore& r : g_r) RestoreOne(r);
}
// calls_ok false: no game call now (the world unloads); else Occupied{0} now when he is realized and nothing stops it. Whatever
// was not posted is left pending (g_r) while the actor is still his and the occupied bit is set (or the hidden follow's hide).
void Release(const char* why, bool calls_ok) noexcept {
    if (!g_m.frozen) return;
    const S::Profile* p = g_m.p ? g_m.p : kCliffP;
    const Layout& L = LayoutOf(p);
    const int cls = Cls(p);
    ecombat::SetBossMirror(0, 0);
    bossbuff::SetMirrorActor(0);
    bossbuff::SetMirrorHiggs(0, 0);
    if (g_m.slot >= 0) esync::ReturnBossSlot(g_m.slot);
    std::uint32_t f[2] = {}, a[2] = {};
    bool posted = false, shown = true, pending = false;
    const bool now_ok = calls_ok && !StopNow() && esync::BossIsRealized(g_m.actor, g_m.id, g_m.entity, cls);
    if (now_ok) {
        posted = PostRelease(p, g_m.id, g_m.actor, g_m.a88_pre, f, a, &shown);
    } else if (esync::BossSameNow(g_m.actor, g_m.id, cls) && esync::BossFlags(g_m.actor, &f[0], &a[0], nullptr, nullptr, nullptr, cls) &&
               ((f[0] & L.occ_bit) || (g_m.we_hid && (a[0] & 1u)))) {  // review fix: the hidden follow's hide also waits
        f[1] = f[0], a[1] = a[0];
        // the same actor's slot, else a free one, else the oldest
        Restore* r = nullptr;
        for (Restore& x : g_r)
            if (x.on && x.actor == g_m.actor && x.id == g_m.id) {
                r = &x;
                break;
            }
        if (!r)
            for (Restore& x : g_r)
                if (!x.on) {
                    r = &x;
                    break;
                }
        if (!r) {
            r = &g_r[0];
            for (Restore& x : g_r)
                if (x.give_up < r->give_up) r = &x;
        }
        if (r->on) Log("[boss] share: her %s %05X's pending release replaced (nothing restored there)", r->p ? r->p->title : "Cliff", r->id & 0x1FFFFFu);
        *r = Restore{};
        r->on = true, r->p = p, r->id = g_m.id, r->actor = g_m.actor, r->a88_pre = g_m.a88_pre, r->give_up = Wall() + kRestoreGiveUpMs;
        r->we_hid = g_m.we_hid;
        std::snprintf(r->why, sizeof(r->why), "%s", why ? why : "?");
        pending = true;
    } else {
        f[1] = f[0], a[1] = a[0];
    }
    Log("[boss] share: her %s %05X released (%s; Occupied{0} %s, %s 0x%X -> 0x%X, a88 0x%X -> 0x%X%s)", p->title, g_m.id, why,
        now_ok ? (posted ? "posted" : "the post FAULTED")
        : pending ? "pending until he is realized and no cutscene or unload runs"
                  : (p->cls == B::Class::cliff ? "not needed (his actor freed or reused, or bit 14 clear)" : "not needed (his actor freed or reused, or the occupied bit clear)"),
        L.occ_name, f[0], f[1], a[0], a[1], shown ? "" : ", the show call FAULTED");
    if (now_ok) ShowAfter(p, g_m.id, g_m.actor, g_m.we_hid, posted);  // review fix: the hidden follow's hide undone even on a faulted post
    g_m = Mirror{};
    g_refreeze.Reset();
}
bool Freeze(const bosssync::ShareView& v, double host_dist) noexcept {
    const S::Profile* p = g_p ? g_p : kCliffP;
    const Layout& L = LayoutOf(p);
    const int cls = Cls(p);
    std::uint32_t f0 = 0, a0 = 0, f1 = 0;
    esync::BossFlags(v.actor, &f0, &a0, nullptr, nullptr, nullptr, cls);
    // GuestStep refuses both already (the same tick's read); kept here so a freeze never takes them
    if (f0 & L.occ_bit) {  // the game's own Occupied (or a release of ours still pending): our Occupied{0} would end that hold
        if (p->cls == B::Class::cliff)
            Log("[boss] share: her Cliff %05X freeze skipped: +0x1F8 0x%X already has Occupied (bit 14): local", v.our_id, f0);
        else
            Log("[boss] share: her %s %05X freeze skipped: %s 0x%X already has Occupied (0x%X): local", p->title, v.our_id, L.occ_name, f0, L.occ_bit);
        return false;
    }
    if (a0 & 3u) {  // Occupied{1} shows and wakes him (Cliff 0x142FF2660, Higgs 0x142FD57F0: vt+0x48 / vt+0x50), and nothing would hide him again
        Log("[boss] share: her %s %05X freeze skipped: hidden or asleep (a88 0x%X): local", p->title, v.our_id, a0);
        return false;
    }
    const bool posted = esync::BossOccupied(v.our_id, true);
    esync::BossFlags(v.actor, &f1, nullptr, nullptr, nullptr, nullptr, cls);
    if (!posted || !(f1 & L.occ_bit)) {
        Log("[boss] share: her %s %05X NOT frozen (%s; %s 0x%X -> 0x%X): local", p->title, v.our_id,
            posted ? (p->cls == B::Class::cliff ? "bit 14 not set" : "the occupied bit not set") : "the post FAULTED", L.occ_name, f0, f1);
        // review fix: 3 refusals in a row (the post does not set the occupied bit on this boss): not capable until the area changes
        if (++g_freeze_fails >= 3) {
            g_freeze_fails = 0;
            HoldOffArea(v.area, "Occupied did not set the occupied bit 3 times");
        } else {
            HoldOff(erules::kNotHoldRetryMs, "the freeze was refused");
        }
        return false;
    }
    g_freeze_fails = 0;
    g_m = Mirror{};
    g_m.frozen = true, g_m.p = p, g_m.id = v.our_id, g_m.host_id = v.peer_id, g_m.actor = v.actor, g_m.entity = v.entity, g_m.area = v.area;
    g_m.sm = mem::Q(v.entity + kSkinnedModel);
    g_m.comp = p->gauge ? CliffDamageComp(v.entity) : 0;
    g_m.a88_pre = a0;
    g_m.frozen_ms = g_now;
    g_refreeze.Reset();
    ecombat::SetBossMirror(g_m.id, g_m.entity);
    if (p->cls == B::Class::higgs) bossbuff::SetMirrorHiggs(g_m.entity, g_m.id);
    else bossbuff::SetMirrorActor(g_m.actor);
    g_m.slot = esync::BorrowBossSlot(g_m.sm, false);
    g_m.next_borrow_ms = g_now + kBorrowRetryMs;
    if (p->gauge)
        Log("[boss] share: her %s %05X frozen (the host's %05X, %.1f m away; %s 0x%X -> 0x%X; pose slot %d%s; gauge %s)", p->title, g_m.id, g_m.host_id, host_dist,
            L.occ_name, f0, f1, g_m.slot, g_m.slot >= 0 ? "" : " none: his own idle", !g_gauge_ok ? "off (byte checks)" : g_m.comp ? "on" : "off (no damage component)");
    else
        Log("[boss] share: her %s %05X frozen (the host's %05X, %.1f m away; %s 0x%X -> 0x%X; pose slot %d%s; gauge his own HUD)", p->title, g_m.id, g_m.host_id,
            host_dist, L.occ_name, f0, f1, g_m.slot, g_m.slot >= 0 ? "" : " none: his own idle");
    if (g_m.slot >= 0) Log("[boss] share: her pose slot %d applies the host's pose on %05X", g_m.slot, g_m.id);
    return true;
}
void GuestLife(float host_life) noexcept {
    const S::Profile* p = g_m.p ? g_m.p : kCliffP;
    const Layout& L = LayoutOf(p);
    // Higgs: the max of the host's phase (review fix: hers is never written, so her own +0x154 can lag the host's)
    const int hph = g_rx.have && g_rx.last.cls == p->cls ? PhaseOf(g_rx.last.phase) : -1;
    const float mx = MaxLife(p, g_m.actor, hph);
    const float want = S::ClampLife(host_life, mx > 0.0f ? mx : host_life > 1.0f ? host_life : 1.0f);
    if (want < 0.0f) return;
    const float hers = F32(g_m.actor + L.life, -1.0f);
    g_m.life_hers = hers;
    if (hers != want) {
        if (WriteF(g_m.actor + L.life, want)) {
            ++g_life_writes;
            g_m.life_hers = want;
            if (++g_life_lines <= 40 || g_life_lines % 50 == 0)
                Log("[boss] share: her copy's life %.0f -> %.0f (the host's %.0f)", static_cast<double>(hers), static_cast<double>(want), static_cast<double>(host_life));
        }
    }
    // round 47 (M13 G110): defeated, her gauge shows 0 (the game's own post at his death) while her copy's life stays 1
    const float gv = S::GaugeValue(g_m.defeated, want);
    if (!p->gauge || !g_gauge_ok || !g_m.comp || !S::GaugeDue(g_m.gauge_last, gv)) return;
    const int r = GaugeCall(g_m.comp, static_cast<int>(gv), static_cast<int>(mx > 0.0f ? mx : want));
    if (r == 1) {
        if (g_m.defeated && g_m.gauge_last != 0)
            Log("[boss] share: her %s %05X gauge %d -> 0 (the host's defeat; her copy's own life stays %.0f)", p->title, g_m.id, g_m.gauge_last,
                static_cast<double>(want));
        g_m.gauge_last = static_cast<int>(gv);
        ++g_gauge_posts;
    } else if (r < 0) {
        g_gauge_ok = false;
        Log("[boss] share: the gauge post FAULTED: posts off for this session (her copy's life is still written)");
    } else if (!g_gauge_fail_logged) {
        g_gauge_fail_logged = true;
        Log("[boss] share: the gauge post skipped (no HUD manager yet)");
    }
}
// Round 35 S2, the hidden follow (Profile::hidden_follow): her frozen copy hidden while the host's is.
void GuestHidden(std::uint32_t a88) noexcept {
    const S::Profile* p = g_m.p;
    if (!p || !p->hidden_follow || !g_rx.have) return;
    const bool host_hidden = (g_rx.last.flags & S::kSbsHidden) != 0, hers_hidden = (a88 & 1u) != 0;
    const S::HideV hv = S::HiddenFollow(host_hidden, hers_hidden, g_m.we_hid);
    if (hv == S::HideV::none) return;
    if (g_now < g_m.hide_next_ms) return;  // review fix: one try per 300 ms (a faulting call is not retried each tick)
    g_m.hide_next_ms = g_now + 300.0;
    const bool hide = hv == S::HideV::hide;
    const bool ok = esync::BossSetHidden(g_m.actor, hide, Cls(p));
    if (ok) {
        g_m.we_hid = hide;
        hide ? ++g_hides : ++g_shows;  // review fix: counted only when the call ran
    }
    if (++g_hide_lines <= 20 || g_hide_lines % 50 == 0)
        Log("[boss] share: her %s %05X %s (the host's is %s): %s", p->title, g_m.id, hide ? "hidden" : "shown again", hide ? "hidden" : "visible",
            ok ? "vt+0x48 called" : "the call FAULTED");
}
// Round 47 (M13 G110): the defeat hold hides her copy once his frames stop (bshare::DefeatHide), through his own vt+0x48 (the hidden
// follow's call); it stays hidden until the release (ShowAfter undoes it when her copy lives on).
void DefeatHideTick(std::uint32_t a88) noexcept {
    const S::Profile* p = g_m.p;
    if (!p || !g_m.defeated) return;
    const double age = g_rx.have && g_rx.last.cls == p->cls ? g_now - g_rx.rx_ms : -1.0;
    if (!S::DefeatHide(true, age, (a88 & 1u) != 0) || g_now < g_m.hide_next_ms) return;
    g_m.hide_next_ms = g_now + 300.0;
    const bool ok = esync::BossSetHidden(g_m.actor, true, Cls(p));
    if (ok) g_m.we_hid = true, ++g_hides;
    if (++g_hide_lines <= 20 || g_hide_lines % 50 == 0)
        Log("[boss] share: her %s %05X hidden (the defeat hold: no frame of the host's %05X for %.1f s): %s", p->title, g_m.id, g_m.host_id & 0x1FFFFFu,
            age < 0 ? 0.0 : age / 1000.0, ok ? "vt+0x48 called" : "the call FAULTED");
}
void GuestPose() noexcept {
    if (g_m.slot >= 0 && !esync::BossSlotHeld(g_m.slot, g_m.sm)) {
        Log("[boss] share: her pose slot %d given up (a MULE took it): his own idle for now", g_m.slot);
        g_m.slot = -1, g_m.next_borrow_ms = g_now + kBorrowRetryMs;
    }
    if (g_m.slot < 0 && g_now >= g_m.next_borrow_ms) {
        g_m.slot = esync::BorrowBossSlot(g_m.sm, false);
        g_m.next_borrow_ms = g_now + kBorrowRetryMs;
        if (g_m.slot >= 0) Log("[boss] share: her pose slot %d applies the host's pose on %05X", g_m.slot, g_m.id);
    }
    if (g_m.slot < 0 || !g_rx.pose_new) return;
    g_rx.pose_new = false;
    if (wire::DecodeJoints(g_rx.pose, g_rx.pose_len, g_jf_rx) && realbody::PushEnemyFrame(static_cast<unsigned>(g_m.slot), g_jf_rx)) ++g_pushes;
}
void DrainSbs() noexcept {
    std::uint8_t buf[1024];
    std::size_t size = 0;
    std::uint32_t gen = 0;
    while (link::PopCombatFrame(link::CombatFrame::boss, buf, sizeof(buf), size, gen)) {
        if (gen != g_rx.gen) {
            g_rx.track.Reset(), g_rx.clock.Reset();
            g_rx.have = false, g_rx.pose_new = false, g_rx.gen = gen;
        }
        S::Sbs s;
        if (!g_c.guest || !S::DecodeSbs(buf, size, s)) {
            if (g_c.guest && (++g_sbs_dropped <= 3 || g_sbs_dropped % 100 == 0)) Log("[boss] share: a bad SBS1 dropped (%u so far)", g_sbs_dropped);
            continue;
        }
        // round 35 puppet phase 2: her puppet's feed (bpuppet filters: puppet mode, the view's host id and class; its own track)
        if (g_c.puppet) bpuppet::FeedLinkSbs(s, g_now);
        // a frozen copy follows the host's boss it was paired with: another id's (or class') frames are dropped (released after 3 s)
        if (g_m.frozen && g_m.host_id &&
            ((s.actor_id & 0x1FFFFFu) != (g_m.host_id & 0x1FFFFFu) || (g_m.p && s.cls != g_m.p->cls))) {
            if (++g_sbs_other <= 3 || g_sbs_other % 100 == 0)
                Log("[boss] share: an SBS1 of the host's %s %05X ignored: her copy follows %05X (%u so far)", B::ClassName(s.cls), s.actor_id,
                    g_m.host_id & 0x1FFFFFu, g_sbs_other);
            continue;
        }
        if (g_rx.have && (s.actor_id != g_rx.last.actor_id || s.cls != g_rx.last.cls)) {  // another boss of his: its own track
            g_rx.track.Reset(), g_rx.clock.Reset();
            g_rx.have = false, g_rx.pose_new = false;
        }
        // unreliable: a frame at or before the newest accepted one (a reorder) is dropped, its life and pose included
        if (!S::SbsAccept(g_rx.have, g_rx.last.seq, s.seq, g_now - g_rx.rx_ms)) {
            ++g_sbs_late;
            continue;
        }
        ++g_sbs_received;
        const double sent = g_rx.clock.Unwrap(s.sender_ms);
        g_rx.clock.Note(sent, g_now);
        erules::Sample x;
        x.t = sent;
        for (int k = 0; k < 3; ++k) x.pos[k] = s.pos[k], x.vel[k] = s.vel[k];
        x.yaw = s.yaw, x.state = s.state, x.phase = s.phase, x.flags = s.flags;
        g_rx.track.Push(x, g_now);
        if ((s.flags & S::kSbsPose) && s.pose && s.pose_len <= sizeof(g_rx.pose)) {
            std::memcpy(g_rx.pose, s.pose, s.pose_len);
            g_rx.pose_len = s.pose_len;
            g_rx.pose_new = true;
        }
        s.pose = nullptr;
        g_rx.last = s;
        g_rx.have = true;
        g_rx.rx_ms = g_now;
        if (g_sbs_received == 1)
            Log("[boss] share: SBS1 received from the host (%s %05X at (%.1f, %.1f, %.1f), life %.0f/%.0f, pose %s)", B::ClassName(s.cls), s.actor_id, s.pos[0],
                s.pos[1], s.pos[2], static_cast<double>(s.life), static_cast<double>(s.max), (s.flags & S::kSbsPose) ? "yes" : "no");
    }
}
// One of her hits relayed to the host as BHT1 (point: world, measured from root: her copy's root, or the puppet's rendered root).
// puppet: from the puppet (round 35 phase 3; its line says so). True when it went out.
bool SendHit(const S::Profile* p, const double (&root)[3], std::uint32_t actor_id, const ecombat::BossHit& c, bool test, bool puppet) noexcept {
    S::Bht h;
    h.type = S::kBhtHit;
    h.cls = p->cls;
    h.actor_id = actor_id;
    h.hit_seq = ++g_hit_seq;
    h.attack = c.attack;
    // Higgs takes only his allow-listed attacks (his handler drops the rest): refused here, never sent
    if (!S::ProfileAttackOk(*p, h.attack) && p->attacks == S::AttackRule::higgs) {
        ++g_her_refused;
        if (++g_her_lines <= kHitLines || g_her_lines % 50 == 0)
            Log("[boss] her hit #%u on %s %05X attack 0x%X: not an attack %s takes (not sent)", h.hit_seq, p->name, h.actor_id, static_cast<unsigned>(h.attack), p->title);
        return false;
    }
    h.flags = static_cast<std::uint8_t>((c.lethal ? S::kBhtLethal : 0) | (c.on_part ? S::kBhtOnPart : 0));
    h.kind = test ? ewire::kKindTest : (c.kind >= 1 && c.kind <= 4 ? c.kind : ewire::kKindJob);
    h.b12E = c.b12E, h.b180 = c.b180;
    h.amount = std::isfinite(c.amount) ? c.amount : 0.0f, h.mult = std::isfinite(c.mult) ? c.mult : 1.0f, h.a20 = std::isfinite(c.a20) ? c.a20 : 1.0f;
    h.power_bits = c.v184 ? c.v184 : 0x3F800000u;
    h.part = c.part, h.v130 = c.v130, h.v188 = c.v188;
    for (int k = 0; k < 3; ++k) {
        double d = c.have_point ? c.point[k] - root[k] : (k == 2 ? 1.2 : 0.0);
        if (!std::isfinite(d)) d = k == 2 ? 1.2 : 0.0;
        // beyond the wire's 20 m: clamped (the host's 8 m gate refuses it as far)
        const double lim = static_cast<double>(S::kBhtLocalMax) - 0.01;
        h.point[k] = static_cast<float>(d > lim ? lim : d < -lim ? -lim : d);
    }
    const bool sent = SendBht(h);
    if (sent) ++g_her_sent;
    if (sent && puppet) ++g_pup_sent, g_pup_seqs[g_pup_seq_n++ % 32] = h.hit_seq;
    const char* how = test ? "a test" : h.kind == ewire::kKindBullet ? "a bullet" : h.kind == ewire::kKindDirect ? "direct" : puppet ? "her melee" : "OnHit";
    if (++g_her_lines <= kHitLines || g_her_lines % 50 == 0)
        Log("[boss] her hit #%u on %s %05X attack 0x%X: %s (BHT1, %s, %.1f m from his %sroot)", h.hit_seq, p->name, h.actor_id, static_cast<unsigned>(h.attack),
            sent ? "sent" : "NOT sent (channel 6 full or down)", how,
            std::sqrt(static_cast<double>(h.point[0] * h.point[0] + h.point[1] * h.point[1] + h.point[2] * h.point[2])), puppet ? "puppet's " : "");
    return sent;
}
// Her hit on the copy relayed to the host (point: world, from her copy's root).
void SendHerHit(const ecombat::BossHit& c, bool test) noexcept {
    const S::Profile* p = g_m.p ? g_m.p : kCliffP;
    double root[3] = {};
    float yaw = 0;
    if (!esync::BossReadPlace(g_m.entity, root, &yaw)) return;
    SendHit(p, root, g_m.host_id ? g_m.host_id : g_m.id, c, test, false);
}
bool PuppetSeq(std::uint32_t seq) noexcept {
    for (std::uint32_t q : g_pup_seqs)
        if (q && q == seq) return true;
    return false;
}
void GuestTick(const bosssync::ShareView& v, bool connected) noexcept {
    const S::Profile* p = g_m.frozen && g_m.p ? g_m.p : g_p ? g_p : kCliffP;
    const Layout& L = LayoutOf(p);
    const int cls = Cls(p);
    const int stop = esync::BossStopKind();
    const bool cutscene = stop == static_cast<int>(eprobe::BossStop::cutscene) || esync::CutsceneNow();
    if (g_m.frozen && stop == static_cast<int>(eprobe::BossStop::unload)) Release("the world unloads", false);
    // in a cutscene Release leaves Occupied{0} pending (RestoreTick posts it once the cutscene ends, if he is still realized)
    if (g_m.frozen && v.area != g_m.area && v.area >= 0) Release("the area changed", true);
    // review fix: boss_buff's mirror skip (her copy's own zeroing) stopped after a fault: released, local until the area changes
    if (g_m.frozen && !bossbuff::MirrorSkipOk(Cls(g_m.p))) {
        const int area = g_m.area;
        Release("boss_buff's mirror skip stopped (a fault)", true);
        HoldOffArea(area, "boss_buff's mirror skip stopped");
    }
    // the host's frames of this class only (another class': no frame for this pair)
    const bool rx = g_rx.have && g_rx.last.cls == p->cls;
    S::GuestIn in;
    in.frozen = g_m.frozen;
    in.shared = g_c.on && connected && v.have && v.shared && !g_stopped && v.cls == cls;
    const std::uint32_t id = g_m.frozen ? g_m.id : v.our_id;
    const std::uintptr_t actor = g_m.frozen ? g_m.actor : v.actor, entity = g_m.frozen ? g_m.entity : v.entity;
    in.paired = v.have && actor && (!g_m.frozen || v.our_id == g_m.id);
    in.realized = actor && esync::BossIsRealized(actor, id, entity, cls);
    std::uint32_t f1F8 = 0, a88 = 0;
    std::int32_t state = 0, phase = -1;
    double hers[3] = {};
    float hyaw = 0;
    bool have_place = false;
    if (in.realized) {
        esync::BossFlags(actor, &f1F8, &a88, &state, &phase, nullptr, cls);
        have_place = esync::BossReadPlace(entity, hers, &hyaw);
    }
    // entry only: her boss or the host's hidden / asleep (Occupied{1} would show and wake hers), the occupied bit already set (not ours)
    in.hidden = (a88 & 3u) != 0 || (rx && (g_rx.last.flags & (S::kSbsHidden | S::kSbsAsleep)) != 0);
    in.game_occupied = !g_m.frozen && (f1F8 & L.occ_bit) != 0;
    in.dead = state == 2;
    in.cutscene = cutscene;
    in.frame_age_ms = rx ? g_now - g_rx.rx_ms : -1.0;
    // round 35 S2: the phases the profile holds, hers and the host's (Cliff: any)
    in.phase_ok = !in.realized || (S::PhaseOk(*p, phase) && (!rx || S::PhaseOk(*p, PhaseOf(g_rx.last.phase))));
    // review fix: how long a frozen copy has been held for a phase the share does not hold (kPhaseHoldMs: released)
    if (g_m.frozen && !in.phase_ok) {
        if (g_m.phase_bad_since < 0) g_m.phase_bad_since = g_now;
        in.phase_bad_ms = g_now - g_m.phase_bad_since;
    } else {
        g_m.phase_bad_since = -1;
    }
    if (rx && have_place) {
        const double hp[3] = {g_rx.last.pos[0], g_rx.last.pos[1], g_rx.last.pos[2]};
        in.host_dist_m = Dist(hers, hp);
    }
    double want[3] = {};
    float wyaw = 0;
    bool have_want = false;
    if (g_m.frozen && rx && have_place) {
        have_want = g_rx.track.At(g_rx.clock.Render(g_now, erules::kInterpDelayMs), want, &wyaw);
        if (have_want) g_m.place_err = Dist(hers, want);
        in.not_holding = have_want && erules::NotHolding(true, g_m.place_err, g_m.ring.Within(g_now, erules::kNotHoldWindowMs));
    }
    in.retry_wait = g_now < g_holdoff_until || g_holdoff_area;
    in.occupied = (f1F8 & L.occ_bit) != 0;
    in.refreeze_ok = g_refreeze.Ok(g_now);
    // round 47 (M13 G110): the host's defeat (his newest frame of the boss her copy follows) latches the defeat hold once
    in.connected = g_c.on && connected && !g_stopped;
    if (rx && S::DefeatLatch(*p, g_m.frozen, g_m.defeated, (g_rx.last.actor_id & 0x1FFFFFu) == (g_m.host_id & 0x1FFFFFu), g_rx.last.flags, g_rx.last.state)) {
        g_m.defeated = true, g_m.defeat_since = g_now;
        ++g_defeats;
        const float before = F32(g_m.actor + L.life, -1.0f);
        if (in.realized) GuestLife(g_rx.last.life);  // her copy's life to ClampLife's 1 and her gauge to 0 now
        Log("[boss] share: her %s %05X defeat hold (the host's %05X is defeated: state %u, life %.0f): held to the section's end, her gauge 0, "
            "her copy's own life %.0f -> %.0f (never killed here: no defeat, no BeatBoss in her world)",
            p->title, g_m.id, g_m.host_id & 0x1FFFFFu, static_cast<unsigned>(g_rx.last.state), static_cast<double>(g_rx.last.life),
            static_cast<double>(before), static_cast<double>(F32(g_m.actor + L.life, -1.0f)));
    }
    in.defeated = g_m.frozen && g_m.defeated;
    in.defeat_ms = in.defeated ? g_now - g_m.defeat_since : 0.0;
    const S::GuestOut o = S::GuestStep(in);
    if (!g_m.frozen && v.have && (o.v != g_last_v || o.why != g_last_why))
        Log("[boss] share: her %s %05X: %s (%s)", p->title, v.our_id, S::GuestVText(o.v), S::GuestWhyTextFor(o.why, p->cls));
    g_last_v = o.v, g_last_why = o.why;
    switch (o.v) {
        case S::GuestV::freeze:
            Freeze(v, in.host_dist_m);
            break;
        case S::GuestV::place: {
            if (have_want) {
                const erules::Drive d = erules::Band(g_m.place_err, erules::YawDiffDeg(hyaw, wyaw), g_now, g_m.last_teleport);
                if (d == erules::Drive::teleport) {
                    if (esync::BossTeleport(g_m.actor, g_m.entity, want, wyaw, cls)) ++g_teleports;
                    g_m.ring.Note(g_now);
                    g_m.last_teleport = g_now;
                } else if (d == erules::Drive::set) {
                    if (esync::BossPlace(g_m.actor, g_m.entity, want, wyaw, cls)) ++g_places;
                }
            }
            GuestHidden(a88);
            GuestPose();
            GuestLife(g_rx.last.life);
            break;
        }
        case S::GuestV::hold:
            if (g_m.defeated) DefeatHideTick(a88);  // round 47 (M13 G110)
            break;
        case S::GuestV::refreeze: {
            const bool ok = esync::BossOccupied(g_m.id, true);
            g_refreeze.Note(g_now);
            ++g_refreezes;
            std::uint32_t f1 = 0;
            esync::BossFlags(g_m.actor, &f1, nullptr, nullptr, nullptr, nullptr, cls);
            if (p->cls == B::Class::cliff)
                Log("[boss] share: her Cliff %05X re-frozen (+0x1F8 bit 14 had dropped; %s, +0x1F8 0x%X -> 0x%X)", g_m.id, ok ? "posted" : "the post FAULTED", f1F8, f1);
            else
                Log("[boss] share: her %s %05X re-frozen (the occupied bit had dropped; %s, %s 0x%X -> 0x%X)", p->title, g_m.id, ok ? "posted" : "the post FAULTED",
                    L.occ_name, f1F8, f1);
            break;
        }
        case S::GuestV::release: {
            const int area = g_m.area;
            Release(S::GuestWhyTextFor(o.why, p->cls), true);  // not realized or a stop: left pending
            if (o.why == S::GuestWhy::not_holding) HoldOff(erules::kNotHoldRetryMs, "her copy did not hold the host's place");
            else if (o.why == S::GuestWhy::refreeze_given_up) HoldOffArea(area, "Occupied dropped 3 times in 10 s");
            break;
        }
        case S::GuestV::none:
            break;
    }
    // her hits captured at OnHit on the copy: relayed while it is frozen
    ecombat::BossHit c;
    while (ecombat::PopBossHit(c)) {
        if (g_m.frozen) SendHerHit(c, false);
        else ++g_stray_hits;
    }
}
void GuestResult(const S::Bht& h) noexcept {
    const char* name = B::ClassName(h.cls);
    // round 47 (M13 G110): the result that took him to 0 (her hit was the final one) is always logged
    const bool final_hit = h.result == S::HitR::applied && h.life_after >= 0.0f && h.life_after < 0.5f && h.life_before >= 0.5f;
    if (++g_res_lines <= kHitLines || g_res_lines % 50 == 0 || final_hit) {
        if (h.result == S::HitR::applied || h.result == S::HitR::no_change)
            Log("[boss] her hit #%u on %s %05X attack 0x%X: %s on the host (life %.0f -> %.0f)", h.hit_seq, name, h.actor_id, static_cast<unsigned>(h.attack),
                h.result == S::HitR::applied ? "applied" : "no change", static_cast<double>(h.life_before), static_cast<double>(h.life_after));
        else
            Log("[boss] her hit #%u on %s %05X attack 0x%X: refused on the host (%s)", h.hit_seq, name, h.actor_id, static_cast<unsigned>(h.attack),
                S::HitRTextFor(h.result, h.cls));
    }
    // round 35 puppet phase 3: a hit from her puppet that landed marks the life line (" - hit")
    if (g_c.puppet && h.cls == B::Class::higgs && PuppetSeq(h.hit_seq))
        bpuppet::OnHitResult(h.result == S::HitR::applied || h.result == S::HitR::no_change, g_now);
}

// ---------------------------------------------------------------- BHT1 in (both)
void DrainBht() noexcept {
    std::uint8_t buf[256];
    std::size_t size = 0;
    std::uint32_t gen = 0;
    while (link::PopBossHit(buf, sizeof(buf), size, gen)) {
        S::Bht h;
        if (!S::DecodeBht(buf, size, h)) {
            if (++g_bht_bad <= 3 || g_bht_bad % 100 == 0) Log("[boss] share: a bad BHT1 dropped (%u so far)", g_bht_bad);
            continue;
        }
        if (btrules::catlink::TakesClass(h.cls)) {  // round 46 (M12 G105): the catcher link (bt_catlink) owns these classes, both ways
            bt::catlink::OnBht(h, g_now);
            continue;
        }
        if (h.type == S::kBhtHit && g_c.host && g_c.linked) {
            const S::Profile* p = S::ProfileOf(h.cls);
            if (!p) {  // review fix: a class without a share profile is refused (never applied as Cliff)
                ++g_refused;
                if (Due(++g_lines))
                    Log("[boss] her hit #%u on %s %05X attack 0x%X: refused (%s)", h.hit_seq, B::ClassName(h.cls), h.actor_id & 0x1FFFFFu,
                        static_cast<unsigned>(h.attack), S::HitRText(S::HitR::not_shared));
                S::Bht res;
                res.type = S::kBhtResult;
                res.cls = h.cls;
                res.result = S::HitR::not_shared;
                res.actor_id = h.actor_id;
                res.hit_seq = h.hit_seq;
                res.attack = h.attack;
                res.kind = h.kind >= 1 && h.kind <= 4 ? h.kind : ewire::kKindTest;
                res.flags = static_cast<std::uint8_t>(h.flags & S::kBhtKnown);
                res.life_before = res.life_after = -1.0f;
                SendBht(res);
                continue;
            }
            bosssync::ShareView v;
            if (p) bosssync::ClassShare(Cls(p), &v, nullptr);
            HitArgs a;
            a.her = true, a.hit_seq = h.hit_seq, a.her_id = h.actor_id, a.kind = h.kind, a.flags = h.flags, a.b12E = h.b12E, a.b180 = h.b180;
            a.attack = h.attack, a.amount = h.amount, a.mult = h.mult, a.a20 = h.a20, a.power = h.power_bits, a.part = h.part, a.v130 = h.v130, a.v188 = h.v188;
            for (int k = 0; k < 3; ++k) a.offset[k] = h.point[k];
            // X18: the kind (a test needs the host's tools) and the measured flag for the class, before HitGate
            a.pre = S::BhtKindGate(h.cls, h.kind, h.flags, ToolsNow());
            const bool ours = g_h.sending && g_h.p == p;
            // round 35 puppet phase 3: her hit on the puppet (we feed it: puppet mode) is taken as on a shared copy (boss_puppet_hits)
            const S::PuppetHitTake pt = S::PuppetHitTaken(ours, g_h.puppet, v.have, v.puppet, v.shared, g_c.puppet_hits);
            const bool puppet = pt.puppet;
            a.shared = pt.shared;
            a.id_ok = v.have && (h.actor_id & 0x1FFFFFu) == v.our_id;
            if (puppet) {
                ++g_pup_taken;
                if (++g_pup_lines <= kHitLines || g_pup_lines % 50 == 0)
                    Log("[boss] her hit #%u on the puppet's %s %05X attack 0x%X: from her puppet (BHT1, kind %u, %.1f m from his root)%s", h.hit_seq, p->name,
                        h.actor_id & 0x1FFFFFu, static_cast<unsigned>(h.attack), static_cast<unsigned>(h.kind),
                        std::sqrt(static_cast<double>(h.point[0] * h.point[0] + h.point[1] * h.point[1] + h.point[2] * h.point[2])),
                        g_c.puppet_hits ? "" : ": refused here (boss_puppet_hits=0)");
            }
            HostHit(p, a, v.have ? v.our_id : (h.actor_id & 0x1FFFFFu), ours ? g_h.actor : v.actor, ours ? g_h.entity : v.entity);
        } else if (h.type == S::kBhtResult && g_c.guest) {
            GuestResult(h);
        } else {
            ++g_bht_bad;
        }
    }
}

// ---------------------------------------------------------------- the tests
// The boss of the class (cls 0: the pair's view first, then any shareable one in the census, Cliff first).
bool TestBoss(int cls, const S::Profile** p, std::uint32_t* id, std::uintptr_t* actor, std::uintptr_t* entity) noexcept {
    for (const S::Profile& q : S::kProfiles) {
        if (cls && Cls(&q) != cls) continue;
        bosssync::ShareView v;
        if (bosssync::ClassShare(Cls(&q), &v, nullptr) && v.have && v.actor && v.entity)
            return *p = &q, *id = v.our_id, *actor = v.actor, *entity = v.entity, true;
    }
    enemy::BossActor a[8];
    const int n = enemy::BossActors(true, a, 8);
    for (const S::Profile& q : S::kProfiles) {
        if (cls && Cls(&q) != cls) continue;
        for (int i = 0; i < n; ++i)
            if (a[i].cls == Cls(&q) && a[i].obj && a[i].entity)
                return *p = &q, *id = a[i].actor & 0x1FFFFFu, *actor = a[i].obj, *entity = a[i].entity, true;
    }
    return false;
}
void TestTick() noexcept {
    if (g_test.left <= 0 || g_now < g_test.next) return;
    --g_test.left;
    g_test.next = g_now + kHitGapMs;
    if (g_test.send) {
        if (!g_m.frozen) {
            Log("[boss] hit send test: her %s is not frozen (no shared copy): stopped", g_test.p ? g_test.p->title : "Cliff");
            g_test.left = 0;
            return;
        }
        ecombat::BossHit c;
        c.id = g_m.id, c.attack = g_test.attack, c.kind = ewire::kKindTest, c.v184 = 0x3F800000u, c.amount = g_test.amount;
        c.have_point = false;  // his chest: 1.2 m above his root
        SendHerHit(c, true);
        return;
    }
    HitArgs a;
    a.attack = g_test.attack;
    HostHit(g_test.p, a, g_test.id, g_test.actor, g_test.entity);
}

bool ToolsOk(char* msg, std::size_t cap) noexcept {
    if (ToolsNow()) return true;
    std::snprintf(msg, cap, g_c.tools ? "dev_tools on a real save: refused (%s)" : "hidden runs or dev_tools only",
                  g_c.tools ? (dev::RealSaveRefusal() ? dev::RealSaveRefusal() : "?") : "");
    return false;
}

// The pair this game works on now: the one in progress (frozen, sending, a pending release does not hold it), else the first
// shareable class whose pair is shared, else the first with a pair, else Cliff.
const S::Profile* PickProfile(bosssync::ShareView* out) noexcept {
    const S::Profile* keep = g_m.frozen ? g_m.p : g_h.sending ? g_h.p : nullptr;
    bosssync::ShareView vs[sizeof(S::kProfiles) / sizeof(S::kProfiles[0])];
    const S::Profile* pick = keep;
    const S::Profile* have = nullptr;
    unsigned i = 0;
    for (const S::Profile& q : S::kProfiles) {
        bosssync::ClassShare(Cls(&q), &vs[i], nullptr);
        vs[i].cls = Cls(&q);
        // round 35 puppet phase 2: the host sends for a puppet view as for a shared one; the guest never freezes for one (her world
        // has no copy: the puppet is bpuppet's)
        if (!pick && vs[i].have && (vs[i].shared || (g_c.host && vs[i].puppet))) pick = &q;
        if (!have && vs[i].have && !(g_c.guest && vs[i].puppet)) have = &q;
        ++i;
    }
    if (!pick) pick = have ? have : kCliffP;
    i = 0;
    for (const S::Profile& q : S::kProfiles) {
        if (&q == pick) *out = vs[i];
        ++i;
    }
    return pick;
}

}  // namespace

// ---------------------------------------------------------------- public
void PreHookChecks() noexcept {
    if (!mem::Base() || g_post_pre_done) return;
    for (const Site& s : kGaugeSites)
        if (s.va == kGaugePost) g_post_pre_ok = mem::CodeMatches(A(s.va), s.sig);
    g_post_pre_done = true;
}

void Install(const Config& cfg) noexcept {
    const bool hidden = automation::Enabled();
    g_c.linked = cfg.role == Role::host || cfg.role == Role::guest;
    g_c.guest = cfg.role == Role::guest;
    g_c.host = !g_c.guest;
    g_c.role = cfg.role == Role::host ? "host" : cfg.role == Role::guest ? "guest" : "solo";
    g_c.tools = hidden || cfg.dev_tools;
    g_c.lethal = cfg.boss_hits_lethal;
    g_c.class_in = (cfg.boss_shared_classes & B::Bit(B::Class::cliff)) != 0;
    g_c.classes = cfg.boss_shared_classes & S::ProfileMask();
    g_c.puppet = g_c.linked ? (cfg.boss_puppet_classes & B::Bit(B::Class::higgs)) : 0u;
    g_c.puppet_hits = cfg.boss_puppet_hits;
    g_c.on = cfg.boss_share && cfg.boss_sync && g_c.linked;
    g_installed = cfg.boss_sync && (g_c.linked || (hidden && cfg.role == Role::solo));
    if (!g_c.on) {
        if (g_c.linked)
            Log("[boss] share off (%s): Cliff stays local in both games%s", !cfg.boss_sync ? "boss_sync=0" : "boss_share=0",
                g_c.puppet ? "; no puppet either (boss_puppet_classes needs boss_share)" : "");
        g_c.puppet = 0;
        return;
    }
    if (!mem::Base()) {
        g_c.on = false;
        Log("[boss] share off: ds.exe base unknown");
        return;
    }
    g_static_ok = esync::BossShareCheck();
    g_gauge_ok = GaugeCheck();
    Log("[boss] share on (%s): cliff %s in boss_shared_classes, byte checks %s, gauge %s, boss_hits_lethal %d", g_c.role, g_c.class_in ? "is" : "is NOT",
        g_static_ok ? "ok" : "FAILED (not capable)", g_gauge_ok ? "ok" : "off", g_c.lethal ? 1 : 0);
    if (g_c.classes & B::Bit(B::Class::higgs)) {  // round 35 S2: opt-in (boss_shared_classes=higgs); its checks only then
        g_higgs_ok = esync::BossHiggsCheck();
        Log("[boss] share on (%s): higgs is in boss_shared_classes, byte checks %s, his applier detour %s (her copy's local damage skipped)", g_c.role,
            g_higgs_ok ? "ok" : "FAILED (not capable)", bossbuff::Hooked(2) ? "in" : "NOT in (not capable: boss_buff=0 or its byte check)");
    }
    if (g_c.puppet) {  // round 35 puppet phase 2 (boss_puppet_classes=higgs): the host feeds her puppet from his reads
        if (g_c.host && !(g_c.classes & B::Bit(B::Class::higgs))) g_higgs_ok = esync::BossHiggsCheck();
        Log("[boss] share on (%s): higgs is in boss_puppet_classes (%s; her hits on it %s)", g_c.role,
            g_c.host ? (g_higgs_ok ? "his reads' byte checks ok: can feed" : "his reads' byte checks FAILED: cannot feed") : "the guest shows his puppet",
            g_c.puppet_hits ? "on (boss_puppet_hits=1)" : "off (boss_puppet_hits=0)");
    }
}

bool ShareOn() noexcept { return g_c.on && !g_stopped; }

bool PuppetDrainOn() noexcept { return g_installed && !g_stopped && g_c.linked && g_c.puppet != 0; }

bool SendPuppetHit(const ecombat::BossHit& c, const double (&root)[3], std::uint32_t host_id, bool test) noexcept {
    if (!g_installed || g_stopped || !g_c.on || !g_c.guest || !g_c.puppet_hits || !(g_c.puppet & B::Bit(B::Class::higgs))) return false;
    bosssync::ShareView v;
    if (!bosssync::ClassShare(static_cast<int>(B::Class::higgs), &v, nullptr) || !S::PuppetSendOk(v.have, v.puppet, v.shared, v.peer_id, host_id)) return false;
    const S::Profile* p = S::ProfileOf(B::Class::higgs);
    if (!p) return false;
    return SendHit(p, root, host_id, c, test, true);
}

std::uint8_t PuppetFeedMask() noexcept {
    if (!g_c.host || !g_c.linked || !CommonOk()) return 0;
    return (g_c.puppet & B::Bit(B::Class::higgs)) && g_higgs_ok ? static_cast<std::uint8_t>(B::Bit(B::Class::higgs)) : std::uint8_t{0};
}

bool ChecksOk(int cls) noexcept {
    if (!CommonOk() || !S::Shareable(static_cast<B::Class>(cls))) return false;
    return ClassReady(static_cast<B::Class>(cls));
}

std::uint8_t AdvertiseFlag() noexcept {
    // S1's rule for Cliff (S::Advertise), any shareable class since S2
    bool any = false;
    for (const S::Profile& q : S::kProfiles)
        any = any || S::Advertise(ShareOn(), (g_c.classes & B::Bit(q.cls)) != 0, ChecksOk(Cls(&q)));
    if (!any) return 0;
    return g_c.host ? B::kBstShareHost : B::kBstShareReady;
}

std::uint8_t AdvertiseMask() noexcept {
    std::uint8_t ok = 0;
    for (const S::Profile& q : S::kProfiles)
        if (ChecksOk(Cls(&q))) ok = static_cast<std::uint8_t>(ok | B::Bit(q.cls));
    return S::AdvertiseMask(ShareOn(), g_c.classes, ok);
}

bool MirrorWatch(std::uint32_t* id, double* age_ms) noexcept {
    if (g_c.guest && g_m.frozen) {
        if (id) *id = g_m.id;
        // round 47 (M13 G110): a defeat hold is held on purpose (the host's frames stop with his Cliff): reported mirrored and fresh,
        // so neither the boss watch's B1 (its stale frames: F1 would release her copy alive at life 1) nor its B2 (two bosses,
        // run 20261206-075804: F2 forced the pair local) fires on it
        if (age_ms) *age_ms = g_m.defeated ? 0.0 : g_rx.have ? g_now - g_rx.rx_ms : 1e9;
        return true;
    }
    if (g_c.host && g_h.sending) {
        if (id) *id = g_h.id;
        if (age_ms) *age_ms = g_h.last_send_ms > -1e17 ? g_now - g_h.last_send_ms : 0.0;
        return true;
    }
    return false;
}

bool ReleaseId(std::uint32_t id, const char* why) noexcept {
    if (!g_c.guest || !g_m.frozen || g_m.id != (id & 0x1FFFFFu)) return false;
    Release(why ? why : "the boss watch", true);  // in a cutscene: left pending
    HoldOff(erules::kNotHoldRetryMs, "the boss watch released her copy");
    return true;
}

void Tick(double now_ms) noexcept {
    if (!g_installed || g_stopped) return;
    g_now = now_ms;
    bosssync::ShareView v;
    g_p = PickProfile(&v);
    if (g_holdoff_area && v.area >= 0 && v.area != g_holdoff_at_area) {
        g_holdoff_area = false;
        Log("[boss] share: the area changed: capable again");
    }
    const bool connected = g_c.linked && link::GetInfo().connected;
    if (g_c.linked) DrainSbs();
    if (g_c.linked) DrainBht();
    RestoreTick();  // a pending release first: its occupied bit keeps the same boss from a new freeze until it is posted
    if (g_c.on && g_c.host) HostTick(v, connected);
    if (g_c.on && g_c.guest) GuestTick(v, connected);
    PendingTick();
    TestTick();
}

void EmergencyStop() noexcept {
    if (g_stopped) return;
    g_stopped = true;
    Release("the mod stops", true);  // in a cutscene or not realized: left pending for AfterStop
    if (g_h.sending || g_h.slot >= 0) HostStop("the mod stops");
    bossbuff::SetLethalGuard(0, 0, 0);
    g_test = Test{};
}

void AfterStop() noexcept {
    static int busy = -1;  // the slot a call was restoring
    if (busy >= 0 && busy < kRestoreN) {  // the previous call faulted (dllmain's GuardedStop caught it): not again
        Restore& r = g_r[busy];
        if (r.on) Log("[boss] share: her %s %05X's pending release dropped after a fault", r.p ? r.p->title : "Cliff", r.id & 0x1FFFFFu);
        r = Restore{};
        busy = -1;
    }
    for (int i = 0; i < kRestoreN; ++i) {
        if (!g_r[i].on) continue;
        busy = i;
        RestoreOne(g_r[i]);
        busy = -1;
    }
}

bool HitTest(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!ToolsOk(msg, cap)) return false;
    if (!g_installed) return std::snprintf(msg, cap, "boss sync is off here"), false;
    if (g_c.guest) return std::snprintf(msg, cap, "the guest sends (boss_hit_send)"), false;
    if (!ecombat::BossApplyReady()) return std::snprintf(msg, cap, "the apply path is off (enemy_hits, its byte checks, a stop)"), false;
    const int want = v[2] >= 1 && v[2] <= 2 ? static_cast<int>(v[2]) : 0;  // round 35 S2: [class] 1 cliff, 2 higgs; 0 any
    Test t;
    if (!TestBoss(want, &t.p, &t.id, &t.actor, &t.entity))
        return std::snprintf(msg, cap, want == 2 ? "no Higgs here" : want == 1 ? "no Cliff here" : "no Cliff here (nor Higgs)"), false;
    t.attack = v[0] >= 1 && v[0] <= 0xFFFF ? static_cast<std::uint16_t>(v[0]) : t.p->test_attack;
    t.left = v[1] >= 1 ? (v[1] > 50 ? 50 : static_cast<int>(v[1])) : 1;
    t.next = 0;
    g_test = t;
    return std::snprintf(msg, cap, "%d hit(s) of 0x%X on %s %05X", t.left, t.attack, t.p->name, t.id), true;
}

bool HitSend(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!ToolsOk(msg, cap)) return false;
    if (!g_c.guest) return std::snprintf(msg, cap, "the guest's (the host uses boss_hit)"), false;
    if (!g_m.frozen) return std::snprintf(msg, cap, "her %s is not frozen (not shared)", g_p ? g_p->title : "Cliff"), false;
    Test t;
    t.send = true;
    t.p = g_m.p ? g_m.p : kCliffP;
    t.attack = v[0] >= 1 && v[0] <= 0xFFFF ? static_cast<std::uint16_t>(v[0]) : t.p->test_attack;
    t.left = v[1] >= 1 ? (v[1] > 50 ? 50 : static_cast<int>(v[1])) : 1;
    // round 47 (M13 G110): [amount] (the host's hit gate caps it as any BHT1's: AmountCap)
    t.amount = v[2] > 0 ? static_cast<float>(v[2] > static_cast<double>(erules::kHitAmountMax) ? erules::kHitAmountMax : v[2]) : 0.0f;
    t.id = g_m.id;
    g_test = t;
    return std::snprintf(msg, cap, "%d test hit(s) of 0x%X at her %s %05X (amount %.0f%s)", t.left, t.attack, t.p->title, t.id, static_cast<double>(t.amount),
                         t.amount > 0.0f ? "" : ": the attack's own"),
           true;
}

bool Status(const double (&)[3], char* msg, std::size_t cap) noexcept {
    bosssync::ShareView v;
    const char* why = "";
    const S::Profile* p = g_m.frozen && g_m.p ? g_m.p : g_h.sending && g_h.p ? g_h.p : g_p ? g_p : kCliffP;
    bosssync::ClassShare(Cls(p), &v, &why);
    const Layout& L = LayoutOf(p);
    float host_life = -1, her_life = -1;
    if (g_c.host && g_h.sending) host_life = F32(g_h.actor + L.life, -1.0f);
    if (g_c.guest) {
        if (g_rx.have) host_life = g_rx.last.life;
        if (g_m.frozen) her_life = F32(g_m.actor + L.life, -1.0f);
    }
    unsigned seen = 0, capt = 0, drop = 0, over = 0;
    ecombat::BossHitCounts(&seen, &capt, &drop, &over);
    const realbody::EnemySlotStats ps = g_m.slot >= 0 ? realbody::GetEnemySlotStats(static_cast<unsigned>(g_m.slot), false)
                                        : g_h.slot >= 0 ? realbody::GetEnemySlotStats(static_cast<unsigned>(g_h.slot), false)
                                                        : realbody::EnemySlotStats{};
    const int slot = g_m.slot >= 0 ? g_m.slot : g_h.slot;
    char hid[64] = {};
    if (p->hidden_follow) std::snprintf(hid, sizeof(hid), ", hidden follow %u hides %u shows", g_hides, g_shows);
    char dft[96] = {};  // round 47 (M13 G110)
    if (p->defeat_hold && (g_defeats || g_h.defeat_logged))
        std::snprintf(dft, sizeof(dft), ", defeat hold %s (%u this session)%s", g_m.frozen && g_m.defeated ? "on" : "off", g_defeats,
                      g_h.defeat_logged ? ", the host's defeated" : "");
    char line[900];
    std::snprintf(line, sizeof(line),
                  "[boss] share: role %s, %s, mode %s, capability %s, mirror %05X, frozen %d, place err %.2f m (sets %u, teleports %u, re-freezes %u), "
                  "pose slot %d applies %u captures %u (pushed %u), life host %.0f / hers %.0f (writes %u, gauge %u), hits sent %u applied %u refused %u "
                  "(at OnHit %u seen, %u captured, %u dropped; not applied %u, capped %u), SBS1 sent %u received %u dropped %u late %u other %u, "
                  "BHT1 sent %u bad %u%s%s%s%s%s",
                  g_c.role, g_c.on ? "on" : "off", v.have ? bosssync::ModeName(v.our_id) : "none", why, g_m.frozen ? g_m.id : g_h.id, g_m.frozen ? 1 : 0,
                  g_m.place_err, g_places, g_teleports, g_refreezes, slot, ps.applies, ps.captures, g_pushes, static_cast<double>(host_life),
                  static_cast<double>(her_life), g_life_writes, g_gauge_posts, g_her_sent, g_applied, g_refused, seen, capt, drop, bossbuff::MirrorZeroed(),
                  bossbuff::LethalCapped(), g_sbs_sent, g_sbs_received, g_sbs_dropped, g_sbs_late, g_sbs_other, g_bht_sent, g_bht_bad,
                  RestorePending() ? ", a release pending" : "", p->cls == B::Class::cliff ? "" : ", class ", p->cls == B::Class::cliff ? "" : p->name, hid, dft);
    Log("%s", line);
    return std::snprintf(msg, cap, "%s", line + 7), true;
}

std::size_t EncodeLoopback(LoopFeed& f, double now_ms, std::uint8_t* out, std::size_t cap) noexcept {
    const S::Profile* p = S::ProfileOf(static_cast<B::Class>(f.cls));
    if (!p || !out || !f.actor || !f.entity) return 0;
    g_now = now_ms;  // the same frame's clock (Tick ran first): the frame's sender_ms
    EncState st;
    st.pose_seq = f.pose_seq, st.last_pos_ms = f.last_pos_ms;
    for (int k = 0; k < 3; ++k) st.last_pos[k] = f.last_pos[k];
    const std::size_t n = EncodeHostSbs(p, f.id, f.actor, f.entity, f.slot, f.seq + 1, st, out, cap, nullptr, nullptr, nullptr);
    if (n) ++f.seq;
    f.pose_seq = st.pose_seq, f.last_pos_ms = st.last_pos_ms;
    for (int k = 0; k < 3; ++k) f.last_pos[k] = st.last_pos[k];
    return n;
}

}  // namespace st::bossshare
