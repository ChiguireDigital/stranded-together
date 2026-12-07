// Round 46 (M12 G103 + G104): bt_sense (bt_sense.hpp). The pure part is bt_sense_rules.hpp. No new ds.exe call site or hook: the
// census is bt_sync's (byte-checked there), the reaction is bt_mirror's (its own byte checks, writes and drops), the marker is the
// game's own add / remove through dev_tools (byte-checked there, as the ping and the partner marker use them).
// Round 47 (M13 D3): ONE new ds.exe call site, the host's hunt start from her body: the game's own FUN_1429B8D60 (the hunt start the
// gazer's FOUND action calls at 0x1429C4EFA), byte-checked here (its prologue, FOUND's argument reads and call, the hunter manager's
// global) and called under SEH on the game thread; a failed check or a fault turns only the hunt start off, with one log line.
#include "bt_sense.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "boss_sync.hpp"
#include "bt_mirror.hpp"
#include "bt_sense_rules.hpp"
#include "bt_sync_internal.hpp"
#include "config.hpp"
#include "coop_session.hpp"
#include "dev_rules.hpp"
#include "dev_tools.hpp"
#include "enemy_sync.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_map.hpp"
#include "partner_map_rules.hpp"
#include "partner_source.hpp"
#include "save_guard.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"

namespace st::bt::sense {
namespace {

namespace R = st::btrules;
namespace S = st::btrules::sense;
namespace I = st::bt::internal;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using uptr = std::uintptr_t;

constexpr uptr kActKind = 0x214, kActHealth = 0x180;
constexpr u32 kTestLoc = 0x7E570001u;  // bt_sense 1's entry (no gazer has it: a crc32c of a GUID)
// DSGameState bits during which the pool is never touched (as partner_map and the ping): Loading 22, Setup 26, AreaChanging 29,
// FastTravel 12.
constexpr u64 kGsBusy = (1ull << 22) | (1ull << 26) | scenerules::kGsAreaChanging | scenerules::kGsFastTravel;

int g_key = 0, g_mark_key = 0;  // bt_sense, bt_sense_marker (Install)
int g_hunt_key = 0;              // bt_sense_hunt (Install; the host only; 0 again after a failed byte check or a fault)
int g_role = 0, g_level = 0;    // 1 host, 2 guest; bt_sync
bool g_host_save = false;
std::atomic<bool> g_dead{false};
bool g_peer = false;
R::LineBudget g_budget;

template <class... A>
void Lg(const char* fmt, A... a) {
    if (g_budget.Take(I::NowMs())) Log(fmt, a...);
}
const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
void PartnerName(char (&name)[64]) {
    u32 gen = 0;
    if (!link::PeerName(name, sizeof(name), &gen, nullptr) || !name[0]) std::snprintf(name, sizeof(name), g_role == 1 ? "your partner" : "the host");
}
bool Post(const char* text) {
    const bool queued = nativeui::Post(text);
    Lg("[bt] sense: %s: notice: \"%s\"%s", RoleName(), text,
       queued ? " (queued for the info log)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
    return queued;
}
template <class T>
T Rd(uptr a, T def) {
    T v{};
    return a && I::Read(a, v) ? v : def;
}

constexpr int kGzCap = 160;
I::GzInfo g_gz[kGzCap];
double g_gate_ms = -1e18;

// ================================================================ G103: this game's gazers sense the partner's body
S::TrackTable g_tracks;
unsigned g_rises = 0, g_falls = 0, g_fed = 0;
double g_host_note_ms = -1e18;
const char* g_last_why = "not run yet";

double Dist3(const double* a, const double* b) {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The entry bt_mirror takes for a gazer that senses her here (as a GZST2 entry would carry it; bits NEAR, agitation 1.0).
R::Gz2Entry MirrorEntry(const I::GzInfo& z, double dist_her) {
    R::Gz2Entry e;
    e.field = z.field, e.loc = z.loc, e.state = static_cast<u8>(std::clamp(z.state, 0, 255));
    e.bits = R::kGzNear | (z.state == 2 ? R::kGzRealized : 0);
    e.kind = Rd<u8>(z.actor + kActKind, 0);
    e.agit = 255;
    for (int k = 0; k < 3; ++k) e.pos[k] = static_cast<float>(z.pos[k]);
    e.dist_dm = R::DistDm(static_cast<float>(dist_her));
    return e;
}

void SensePass(const TickCtx& c, int n, double now) {
    for (int i = 0; i < n; ++i) {
        const I::GzInfo& z = g_gz[i];
        S::Track* existing = g_tracks.Find(z.field, z.loc);
        const double d = (c.partner_ok && z.pos_ok) ? Dist3(z.pos, c.partner_pos) : -1.0;
        // only gazers near her (or one that senses her now) take a record
        if (!existing && !(d >= 0 && z.trig > 0 && d <= z.trig + S::kOffSlackM)) continue;
        S::SenseIn in;
        in.was = existing && existing->on;
        in.loading = c.loading, in.not_playing = c.playing_why;
        in.partner_ok = c.partner_ok, in.partner_fresh = c.partner_fresh;
        in.pos_ok = z.pos_ok, in.dist_m = d, in.trigger_m = z.trig, in.state = z.state, in.flags = z.flags;
        in.health = Rd<float>(z.actor + kActHealth, std::nanf(""));
        const S::SenseOut o = S::Sense(in);
        S::Track* tr = existing ? existing : g_tracks.Get(z.field, z.loc, now);
        if (!tr) continue;
        const int edge = S::TrackStep(*tr, o.on, now);
        if (!o.on) g_last_why = o.why;
        if (edge > 0) {
            ++g_rises;
            const double me = c.me_ok && z.pos_ok ? Dist3(z.pos, c.me) : -1.0;
            Lg("[bt] sense: %s: rise #%u: this game's gazer loc %08X (field %08X %s) senses the partner's body %.1f m from it (trigger %.1f m, "
               "state %d, flags 0x%X), you %.1f m from it; %s",
               RoleName(), g_rises, z.loc, z.field, R::FieldName(z.field), d, z.trig, z.state, z.flags, me,
               g_level >= 2 ? "its realized copy reacts here (bt_mirror)" : "logged only (bt_sync 1)");
            if (g_role == 1 && now - g_host_note_ms >= S::kNoticeGapMs) {
                g_host_note_ms = now;
                char name[64], text[128];
                PartnerName(name);
                S::PartnerSensedText(name, text, sizeof(text));
                Post(text);
            }
        } else if (edge < 0) {
            ++g_falls;
            Lg("[bt] sense: %s: fall: gazer loc %08X (field %08X) no longer senses the partner's body (%s; %.1f m, trigger %.1f m) after %.1f s",
               RoleName(), z.loc, z.field, o.why, d, z.trig, (now - tr->since_ms) / 1000.0);
        }
        if (tr->on && g_level >= 2) {
            mirror::LocalSense(MirrorEntry(z, d), now);
            ++g_fed;
        }
    }
    // a record whose gazer is gone from the census (freed, streamed out): it no longer senses her
    for (S::Track& t : g_tracks.t) {
        if (!t.used || now - t.seen_ms < 1000.0) continue;
        if (t.on) {
            ++g_falls;
            Lg("[bt] sense: %s: fall: gazer loc %08X (field %08X) gone from this game's census after %.1f s", RoleName(), t.loc, t.field,
               (now - t.since_ms) / 1000.0);
        }
        t = S::Track{};
    }
}

// ================================================================ round 47 (M13 D3): a real hunt in the host's world from her body
// The user's decision (b), 2026-12-06 (bt_sense_rules.hpp "a real hunt in the host's world from her body"). The host only.
// ds.exe DC: the hunt start FUN_1429B8D60(hunter manager, const double pos[3], char gold, u8 arg) (returns the hunter area entity, 0
// without the manager's +0x138 resource; an area already up is MOVED to pos), called by the gazer's FOUND case at 0x1429C4EFA with
// rcx = [0x147BECBD0] (0x1429C4ED8), r9b = [[comp+0x108]+0xAC], r8b = [[comp+0x110]+0xCF] & 1 (0x1429C4ECC..0x1429C4EF9); comp is the
// DSGazerComponent, comp+0x110 = the gazer actor + 0xE8 (bt_mirror's drop detour checks the same back pointer).
constexpr uptr kHuntStartFn = 0x1429B8D60, kFoundArgs = 0x1429C4ECC, kFoundCall = 0x1429C4EFA, kFoundHmLoad = 0x1429C4ED8;
constexpr uptr kHunterGlobal = 0x147BECBD0, kFoundCase = 0x1429C4BCF;
constexpr uptr kHmResource = 0x138, kHmArea = 0x140;
constexpr uptr kActEntRef = 0x68, kActBack = 0xE8, kCompArgs = 0x108, kCompBackPtr = 0x110, kArgsByte = 0xAC, kGoldByte = 0xCF;
struct HSite {
    uptr va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr HSite kHuntSites[] = {
    {kHuntStartFn, "40 55 53 41 54 41 55 41 56 48 8B EC 48 83 EC 70 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 E8 48 83 B9 38 01 00 00 00",
     "the hunt start FUN_1429B8D60 (its +0x138 test)"},
    {kFoundArgs, "48 8B 86 08 01 00 00 48 8D 54 24 20 48 8B 0D ?? ?? ?? ?? 44 0F B6 88 AC 00 00 00 48 8B 86 10 01 00 00 44 0F B6 80 CF 00 00 00 "
                 "41 80 E0 01 E8", "FOUND's arguments [[comp+0x108]+0xAC], [[comp+0x110]+0xCF] & 1 (0x1429C4ECC)"},
    {kFoundCase, "3D CB E6 21 62", "the FOUND action case 0x6221E6CB (0x1429C4BCF)"},
};
// clang-format on
int g_hunt_checks = 0;  // 0 not run, 1 passed, -1 failed
S::HuntEpisode g_hep;
double g_hunt_last_ms = -1e18;
unsigned g_hunts = 0, g_hunt_fail = 0;
const char* g_hunt_why = "not run yet";
const char* g_hunt_why_logged = "";
struct OurHunt {
    bool up = false;       // a hunt this module started is up in his world (hm+0x140), watched until it goes down
    unsigned n = 0;
    u32 loc = 0;
    uptr area = 0;
    double start_ms = 0, line_ms = 0;
    double at[3] = {};
    bool posted = false;   // round 48: it lasted kHuntLastsMs: his info-log line went out, HGZ says kHfHunt
    // round 48: the hold (bt_sense_rules.hpp HoldStep)
    bool crowd_seen = false, held = false, released = false;
    uptr comp = 0;         // its crowd component (comp+0x48 == area - 0x20)
    u32 orig = 0;          // comp+0x140 as the game wrote it (read before the hold)
    int kind = -1;
    double crowd_ms = 0, held_ms = 0, fresh_ms = 0;
    const char* hold_why = "";
};
OurHunt g_our;

// ================================================================ round 48 (the M13 D3 carry-over): the hold (bt_sense_rules.hpp HoldStep)
// The crowd's target is an actor id at comp+0x140 (the player's, from the start); the crowd tick FUN_1429E29E0 reads it each tick,
// looks it up in the actor registry and flags "outside the radius" (+0x228) only for an id the registry resolves; the decision
// FUN_1429E5D50 ends a flagged crowd with no members. The hold writes the game's own "no actor" id (the crowd constructor's 0x1FFFFF)
// there while her body is within the crowd's reach and writes the player id back when she leaves. One u32, read by the game as an id
// (masked, compared, passed to the registry lookup, which refuses 0x1FFFFF first), never as a pointer.
constexpr uptr kCrowdTickRead = 0x1429E2A71, kCrowdLookup = 0x1429E2E56, kCrowdLookupCall = 0x1429E2E62, kCrowdRadiusRead = 0x1429E2EBC;
constexpr uptr kCrowdOutStore = 0x1429E2EFD, kCrowdEndTest = 0x1429E6C34, kCrowdCtorNone = 0x1429B44F0;
constexpr uptr kRegGlobal = 0x147BBB8C0, kRegLookupFn = 0x1422FA980, kRegNoneId = 0x144AF1150;
constexpr uptr kHmCrowdN = 0x50, kHmCrowds = 0x58, kCrowdEntOff = 0x230, kCrowdAreaRef = 0x48, kCrowdTarget = 0x140, kCrowdKind = 0x150;
constexpr uptr kCrowdOut = 0x228, kCrowdCentre = 0x260, kCrowdRadius = 0x278, kCrowdMembers = 0x2B0;
// clang-format off
constexpr HSite kHoldSites[] = {
    {kCrowdTickRead, "8B 9E 40 01 00 00 4C 8D B6 B0 02 00 00 41 8B 06 44 8B EB 41 81 E5 00 E0 1F 00",
     "the crowd tick's target read comp+0x140 and its type test (0x1429E2A71)"},
    {kCrowdLookup, "48 8B 0D ?? ?? ?? ?? 8B D3 C5 F8 77 E8 ?? ?? ?? ?? 48 85 C0 0F 84 8D 00 00 00",
     "the crowd tick's registry lookup of its target (0x1429E2E56; none: not outside)"},
    {kCrowdRadiusRead, "C5 FA 10 86 78 02 00 00", "the crowd tick's radius read +0x278 (0x1429E2EBC)"},
    {kCrowdOutStore, "88 86 28 02 00 00", "the crowd tick's +0x228 store (0x1429E2EFD)"},
    {kCrowdEndTest, "44 38 B7 28 02 00 00 0F 84 A6 00 00 00 44 39 B7 B0 02 00 00", "the crowd decision's +0x228 / +0x2B0 end test (0x1429E6C34)"},
    {kCrowdCtorNone, "C7 87 40 01 00 00 FF FF 1F 00", "the crowd constructor's no-actor target 0x1FFFFF (0x1429B44F0)"},
};
// clang-format on
int g_hold_key = 0;     // bt_sense_hunt_hold (Install; 0 again after a failed byte check or a failed write)
int g_hold_checks = 0;  // 0 not run, 1 passed, -1 failed
unsigned g_holds = 0, g_hold_releases = 0, g_hold_drops = 0, g_hold_fail = 0, g_lasted = 0, g_short = 0;

bool HoldChecks() {
    if (g_hold_checks) return g_hold_checks > 0;
    int ok = 0, total = 0;
    for (const HSite& s : kHoldSites) {
        ++total;
        if (I::SiteOk(s.va, s.sig)) ++ok;
        else Log("[bt] sense: host: byte check FAILED: %s: the hunt hold is off", s.name);
    }
    ++total;
    if (I::RipOk(kCrowdLookup, 3, 7, kRegGlobal)) ++ok;
    else Log("[bt] sense: host: byte check FAILED: the crowd tick's registry load 0x147BBB8C0 (0x1429E2E56): the hunt hold is off");
    ++total;
    if (I::RipOk(kCrowdLookupCall, 1, 5, kRegLookupFn)) ++ok;
    else Log("[bt] sense: host: byte check FAILED: the crowd tick's call to FUN_1422FA980 (0x1429E2E62): the hunt hold is off");
    ++total;
    u32 none = 0;
    if (I::Read(I::Addr(kRegNoneId), none) && none == S::kCrowdNoTarget) ++ok;
    else Log("[bt] sense: host: byte check FAILED: the registry's no-actor id [0x144AF1150] is 0x%X, not 0x1FFFFF: the hunt hold is off", none);
    g_hold_checks = ok == total ? 1 : -1;
    Log("[bt] sense: host: hunt hold byte checks %d/%d ok%s", ok, total, ok == total ? "" : ": the hunt hold is OFF this session");
    return g_hold_checks > 0;
}

struct CrowdRead {
    uptr comp = 0;
    u32 target = 0;
    int kind = -1, members = -1;
    u8 out = 0;
    float radius = -1;
    double centre[3] = {0, 0, 0};
    bool centre_ok = false;
};
// The crowd of hunter area `area` in his hunter manager's list (bt_hunt's reads); false when none.
bool FindCrowd(uptr hm, uptr area, CrowdRead* r) {
    std::int32_t cn = 0;
    uptr list = 0;
    if (!hm || !area || !I::Read(hm + kHmCrowdN, cn) || !I::Read(hm + kHmCrowds, list) || !list) return false;
    for (int i = 0; i < cn && i < 16; ++i) {
        uptr e = 0, c48 = 0;
        if (!I::Read(list + static_cast<uptr>(i) * 8, e) || e < kCrowdEntOff) continue;
        const uptr comp = e - kCrowdEntOff;
        if (!I::Read(comp + kCrowdAreaRef, c48) || c48 != area - 0x20) continue;
        u8 kind = 0xFF;
        if (!I::Read(comp + kCrowdTarget, r->target) || !I::Read(comp + kCrowdKind, kind)) return false;
        r->comp = comp, r->kind = kind;
        I::Read(comp + kCrowdMembers, r->members), I::Read(comp + kCrowdRadius, r->radius), I::Read(comp + kCrowdOut, r->out);
        r->centre_ok = I::ReadN(comp + kCrowdCentre, r->centre, sizeof(r->centre)) && std::isfinite(r->centre[0]) && std::isfinite(r->centre[1]) &&
                       std::isfinite(r->centre[2]);
        return true;
    }
    return false;
}
// Our hunt's crowd, only while hm+0x140 is still our area.
bool OurCrowd(CrowdRead* r) {
    const uptr hm = I::HunterMgr();
    uptr area = 0;
    return g_our.up && hm && I::Read(hm + kHmArea, area) && area && area == g_our.area && FindCrowd(hm, area, r);
}
// Writes the player id back if comp+0x140 still holds our value (a link drop, the hold off, her leaving).
bool HoldRelease(const CrowdRead& cr, const char* why, double now) {
    bool wrote = false;
    u32 back = 0;
    if (cr.comp == g_our.comp && cr.target == S::kCrowdNoTarget) wrote = I::Write(cr.comp + kCrowdTarget, g_our.orig) && I::Read(cr.comp + kCrowdTarget, back) && back == g_our.orig;
    g_our.held = false, g_our.released = true;
    ++g_hold_releases;
    if (!wrote) ++g_hold_fail;
    Lg("[bt] sense: host: hunt #%u from her body: HOLD off after %.1f s (%s): its crowd's target 0x%X -> 0x%X %s; the game's own rules decide now",
       g_our.n, (now - g_our.held_ms) / 1000.0, why, cr.target, g_our.orig, wrote ? "(the player id, as the game wrote it)" : "NOT written back (read-back failed)");
    return wrote;
}

void HoldTick(const TickCtx& c, double now) {
    if (g_role != 1 || !g_our.up) return;
    if (c.partner_fresh) g_our.fresh_ms = now;
    CrowdRead cr;
    const bool crowd = OurCrowd(&cr) && (!g_our.comp || cr.comp == g_our.comp);
    const double her = crowd && cr.centre_ok && c.partner_ok ? Dist3(cr.centre, c.partner_pos) : -1.0;
    if (crowd && !g_our.crowd_seen) {
        g_our.crowd_seen = true, g_our.comp = cr.comp, g_our.orig = cr.target, g_our.kind = cr.kind, g_our.crowd_ms = now;
        Lg("[bt] sense: host: hunt #%u from her body: its crowd listed at +%.2f s: kind %d, target actor 0x%X (type %u%s), radius %.1f m, centre %.1f m "
           "from her body, members %d, +0x228 %u",
           g_our.n, (now - g_our.start_ms) / 1000.0, cr.kind, cr.target, R::ActorType(cr.target), S::HoldTargetIsPlayer(cr.target) ? ": the player" : "",
           static_cast<double>(cr.radius), her, cr.members, static_cast<unsigned>(cr.out));
    }
    S::HoldIn in;
    in.key = g_hold_key >= 1;
    in.checks_ok = in.key && (crowd || g_our.held) ? HoldChecks() : g_hold_checks >= 0;
    in.held = g_our.held, in.released = g_our.released, in.crowd = crowd;
    in.kind = cr.kind, in.target = cr.target, in.orig = g_our.orig;
    in.link = c.peer && c.link_up, in.loading = c.loading;
    in.partner_down = esync::PeerDownNow();
    in.partner_age_ms = now - g_our.fresh_ms;
    std::uint16_t a = 0xFFFF, b = 0xFFFF;
    in.same_area = game::ReadArea(&a) && a != 0xFFFF && bosssync::PartnerArea(now, &b) && b == a;
    in.her_dist_m = her, in.radius_m = cr.radius, in.held_ms = g_our.held ? now - g_our.held_ms : 0;
    const S::HoldOut o = S::HoldStep(in);
    switch (o.act) {
        case S::HoldAct::hold: {
            u32 back = 0;
            const bool w = I::Write(cr.comp + kCrowdTarget, S::kCrowdNoTarget) && I::Read(cr.comp + kCrowdTarget, back) && back == S::kCrowdNoTarget;
            if (!w) {
                ++g_hold_fail;
                g_our.released = true, g_hold_key = 0;
                Lg("[bt] sense: host: hunt #%u from her body: the HOLD write failed (comp+0x140 reads 0x%X): the hunt hold is OFF this session", g_our.n, back);
                return;
            }
            ++g_holds;
            g_our.held = true, g_our.held_ms = now;
            Lg("[bt] sense: host: hunt #%u from her body: HOLD on at +%.2f s: its crowd (kind %d) targets 0x%X (the player) -> 0x1FFFFF (no actor): it hunts "
               "round its own place; her body %.1f m from its centre, radius %.1f m (reach %.1f m)",
               g_our.n, (now - g_our.start_ms) / 1000.0, cr.kind, g_our.orig, her, static_cast<double>(cr.radius), S::HoldReachM(cr.radius));
            return;
        }
        case S::HoldAct::release: HoldRelease(cr, o.why, now); return;
        case S::HoldAct::drop:
            g_our.held = false, g_our.released = true;
            ++g_hold_drops;
            Lg("[bt] sense: host: hunt #%u from her body: HOLD dropped after %.1f s (%s): no write", g_our.n, (now - g_our.held_ms) / 1000.0, o.why);
            return;
        case S::HoldAct::none: break;
    }
    if (!g_our.held && !g_our.released && std::strcmp(o.why, g_our.hold_why) != 0) {
        g_our.hold_why = o.why;
        Lg("[bt] sense: host: hunt #%u from her body: no hold yet: %s", g_our.n, o.why);
    }
}

bool HuntChecks() {
    if (g_hunt_checks) return g_hunt_checks > 0;
    int ok = 0, total = 0;
    for (const HSite& s : kHuntSites) {
        ++total;
        if (I::SiteOk(s.va, s.sig)) ++ok;
        else Log("[bt] sense: host: byte check FAILED: %s: the hunt start from her body is off", s.name);
    }
    ++total;
    if (I::RipOk(kFoundCall, 1, 5, kHuntStartFn)) ++ok;
    else Log("[bt] sense: host: byte check FAILED: FOUND's call to FUN_1429B8D60 (0x1429C4EFA): the hunt start from her body is off");
    ++total;
    if (I::RipOk(kFoundHmLoad, 3, 7, kHunterGlobal)) ++ok;
    else Log("[bt] sense: host: byte check FAILED: FOUND's hunter manager load 0x147BECBD0 (0x1429C4ED8): the hunt start from her body is off");
    g_hunt_checks = ok == total ? 1 : -1;
    Log("[bt] sense: host: hunt start byte checks %d/%d ok%s", ok, total, ok == total ? "" : ": the hunt start from her body is OFF this session");
    return g_hunt_checks > 0;
}

// The game's own hunt start under SEH (the game thread; the function takes the manager's lock +0x128 itself).
uptr CallHuntStart(uptr fn, uptr hm, const double* pos, char gold, u8 arg, bool* ok) noexcept {
    __try {
        const uptr e = reinterpret_cast<uptr (*)(void*, const double*, char, u8)>(fn)(reinterpret_cast<void*>(hm), pos, gold, arg);
        *ok = true;
        return e;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *ok = false;
        return 0;
    }
}

void HuntWhy(const char* why) {
    g_hunt_why = why;
    if (std::strcmp(why, g_hunt_why_logged) == 0) return;
    g_hunt_why_logged = why;
    Lg("[bt] sense: host: hunt from her body (episode #%u): not now: %s", g_hep.n, why);
}

// The gazer's own two arguments as its FOUND reads them (false: unreadable, or the component is not this actor's).
bool FoundArgs(const I::GzInfo& z, char* gold, u8* arg) {
    uptr ref = 0;
    if (!z.actor || !I::Read(z.actor + kActEntRef, ref) || ref <= 0x20) return false;
    const uptr comp = partner::FindComponentByName(reinterpret_cast<game::Entity*>(ref - 0x20), "DSGazerComponent");
    uptr back = 0, args = 0;
    u8 g = 0, a = 0;
    if (!comp || !I::Read(comp + kCompBackPtr, back) || back != z.actor + kActBack || !I::Read(comp + kCompArgs, args) || !args ||
        !I::Read(back + kGoldByte, g) || !I::Read(args + kArgsByte, a))
        return false;
    *gold = static_cast<char>(g & 1), *arg = a;
    return true;
}

void HuntWatch(const TickCtx& c, double now) {
    if (!g_our.up) return;
    uptr hm = I::HunterMgr(), area = 0;
    const bool read = hm && I::Read(hm + kHmArea, area);
    const double up_s = (now - g_our.start_ms) / 1000.0;
    if (!read || !area || c.loading) {
        g_our.up = false;
        const char* why = c.loading ? "a load" : !read ? "the hunter manager is unreadable" : "hm+0x140 none: the game ended it";
        if (g_our.posted)
            Lg("[bt] sense: host: hunt #%u from her body: down after %.1f s (%s%s)", g_our.n, up_s, why,
               g_our.released ? "; after the hold let go" : g_our.held ? "; while held" : "");
        else {
            ++g_short;
            // round 48: under kHuntLastsMs nothing was posted (no info-log line, no kHfHunt): an honest log line only
            Lg("[bt] sense: host: hunt #%u from her body: started and ended by the game after %.1f s (%s%s): no info-log line, no kHfHunt", g_our.n, up_s,
               why, g_our.held ? "; while held" : g_our.crowd_seen ? "; never held" : "; its crowd was never listed");
        }
        return;
    }
    if (!g_our.posted && S::HuntLasted(now - g_our.start_ms)) {
        // round 48: the hunt lasted 3 s: his info-log line now, HGZ says kHfHunt from the next send (her own line follows it)
        g_our.posted = true;
        ++g_lasted;
        Lg("[bt] sense: host: hunt #%u from her body: it has lasted %.1f s (%s): the info-log line now, kHfHunt to her", g_our.n, up_s,
           g_our.held ? "held round her body" : "not held");
        char name[64], text[128];
        PartnerName(name);
        S::HuntHostText(name, text, sizeof(text));
        Post(text);
    }
    if (now - g_our.line_ms < (now - g_our.start_ms < 5000.0 ? 1000.0 : 5000.0)) return;
    g_our.line_ms = now;
    const double her = c.partner_ok ? Dist3(c.partner_pos, g_our.at) : -1.0, me = c.me_ok ? Dist3(c.me, g_our.at) : -1.0;
    // its crowd (bt_hunt's reads: hm+0x50 / +0x58, comp = entry - 0x230, local when comp+0x48 == area - 0x20; +0x260 centre, +0x278
    // radius, +0x2B0 members; round 48: +0x140 its target, +0x228 "outside"): logged only
    std::int32_t cn = 0;
    I::Read(hm + kHmCrowdN, cn);
    CrowdRead cr;
    const bool got = FindCrowd(hm, area, &cr);
    Lg("[bt] sense: host: hunt #%u from her body: +%.1f s up (hm+0x140 0x%llX%s), her body %.1f m and you %.1f m from its start; crowds %d, "
       "ours: members %d, radius %.1f, centre %.1f m from her body, %.1f m from you, target 0x%X, +0x228 %u; hold %s",
       g_our.n, up_s, static_cast<unsigned long long>(area), area == g_our.area ? "" : ", another area entity now", her, me, cn, got ? cr.members : -1,
       static_cast<double>(got ? cr.radius : -1.0f), got && cr.centre_ok && c.partner_ok ? Dist3(cr.centre, c.partner_pos) : -1.0,
       got && cr.centre_ok && c.me_ok ? Dist3(cr.centre, c.me) : -1.0, got ? cr.target : 0u, got ? static_cast<unsigned>(cr.out) : 0u,
       g_our.held ? "on" : g_our.released ? "let go" : "off");
}

void HuntPass(const TickCtx& c, int n, double now) {
    if (g_role != 1 || g_hunt_key < 1) return;
    HuntWatch(c, now);
    const int ep = S::HuntEpisodeStep(g_hep, g_tracks.OnCount() > 0, now);
    if (ep > 0) g_hunt_why_logged = "", Lg("[bt] sense: host: sensing episode #%u: a gazer of this world senses her body (one hunt start at most)", g_hep.n);
    else if (ep < 0) Lg("[bt] sense: host: sensing episode #%u ended: no gazer sensed her for %.0f s", g_hep.n, S::kHuntEpisodeEndMs / 1000.0);
    if (!g_hep.on || g_hep.started) return;
    // the gazer that would find her: one whose own FOUND the mirror dropped, else the one sensing her longest
    const S::Track* best = nullptr;
    const I::GzInfo* bz = nullptr;
    bool best_found = false;
    for (const S::Track& t : g_tracks.t) {
        if (!t.used || !t.on) continue;
        const I::GzInfo* z = nullptr;
        for (int i = 0; i < n && !z; ++i)
            if (g_gz[i].field == t.field && g_gz[i].loc == t.loc) z = &g_gz[i];
        if (!z) continue;
        const bool found = mirror::FoundDrops(t.field, t.loc) > 0;
        if (!best || (found && !best_found) || (found == best_found && t.since_ms < best->since_ms)) best = &t, bz = z, best_found = found;
    }
    S::HuntIn in;
    in.key = g_hunt_key >= 1, in.host = true;
    in.checks_ok = best ? HuntChecks() : g_hunt_checks >= 0;
    in.peer = c.peer && c.link_up, in.peer_real_save = c.partner.real_save;
    in.loading = c.loading, in.not_playing = c.playing_why, in.carried = c.carried;
    u64 cur = 0, req = 0;
    in.gs_ok = game::ReadGameState(&cur, &req), in.gs = cur | req;
    std::uint16_t a = 0xFFFF;
    in.my_area = game::ReadArea(&a) && a != 0xFFFF ? a : -1;
    a = 0xFFFF;
    in.her_area = bosssync::PartnerArea(now, &a) && a != 0xFFFF ? a : -1;
    in.hunted_here = c.hunted_here;
    const uptr hm = I::HunterMgr();
    uptr res = 0, area0 = 0;
    in.hm_ready = hm && I::Read(hm + kHmResource, res) && res && I::Read(hm + kHmArea, area0);
    in.hunted_here = in.hunted_here || area0 != 0;
    in.partner_fresh = c.partner_fresh, in.partner_down = esync::PeerDownNow(), in.partner_travelling = scene::PartnerTravelling();
    in.partner_trouble = c.partner_trouble;
    in.episode_on = g_hep.on, in.episode_started = g_hep.started;
    in.now_ms = now, in.last_start_ms = g_hunt_last_ms;
    if (best) {
        in.senses = true, in.state = bz->state, in.flags = bz->flags, in.sensed_ms = now - best->since_ms, in.found = best_found;
        in.host_dist_m = c.me_ok && bz->pos_ok ? Dist3(bz->pos, c.me) : -1.0;
        in.trigger_m = bz->trig;
    }
    const S::HuntOut o = S::HuntDecide(in);
    if (!o.go) return HuntWhy(o.why);
    // one try per episode, whatever its outcome
    g_hep.started = true, g_hunt_last_ms = now;
    char gold = 0;
    u8 arg = 0;
    if (!FoundArgs(*bz, &gold, &arg)) {
        ++g_hunt_fail;
        g_hunt_why = "the gazer's own hunt arguments are unreadable";
        Lg("[bt] sense: host: hunt from her body NOT started (episode #%u): gazer loc %08X: its component's +0x108 / +0x110 are unreadable or not "
           "this actor's (no call)",
           g_hep.n, bz->loc);
        return;
    }
    double pos[3] = {c.partner_pos[0], c.partner_pos[1], c.partner_pos[2]};
    bool ok = false;
    const uptr ent = CallHuntStart(I::Addr(kHuntStartFn), hm, pos, gold, arg, &ok);
    uptr area1 = 0;
    I::Read(hm + kHmArea, area1);
    if (!ok) {
        ++g_hunt_fail;
        g_hunt_key = 0;
        g_hunt_why = "the hunt start faulted";
        Lg("[bt] sense: host: hunt start FAULTED (FUN_1429B8D60 at her body, episode #%u): the hunt start from her body is OFF this session", g_hep.n);
        return;
    }
    const double dist_her = bz->pos_ok ? Dist3(bz->pos, c.partner_pos) : -1.0;
    if (!area1) {
        ++g_hunt_fail;
        g_hunt_why = "the hunt start made no hunter area";
        Lg("[bt] sense: host: hunt from her body NOT up (episode #%u): FUN_1429B8D60 returned 0x%llX, hm+0x140 0x%llX -> 0x%llX (gazer loc %08X, %s)",
           g_hep.n, static_cast<unsigned long long>(ent), static_cast<unsigned long long>(area0), static_cast<unsigned long long>(area1), bz->loc, o.why);
        return;
    }
    ++g_hunts;
    g_our = OurHunt{};
    g_our.up = true, g_our.n = g_hunts, g_our.loc = bz->loc, g_our.area = area1, g_our.start_ms = now, g_our.line_ms = now;
    for (int k = 0; k < 3; ++k) g_our.at[k] = pos[k];
    g_hunt_why = "started";
    Lg("[bt] sense: host: HUNT START #%u from her body (episode #%u): gazer loc %08X (field %08X %s) found her: %s (%.1f s, her body %.1f m from it, "
       "trigger %.1f m, you %.1f m from it); the game's own hunt start FUN_1429B8D60 at her body (%.1f, %.1f, %.1f) gold %d arg %u returned 0x%llX, "
       "hm+0x140 0x%llX -> 0x%llX: the hunt runs in this world",
       g_hunts, g_hep.n, bz->loc, bz->field, R::FieldName(bz->field), o.why, in.sensed_ms / 1000.0, dist_her, bz->trig, in.host_dist_m, pos[0], pos[1],
       pos[2], static_cast<int>(gold), static_cast<unsigned>(arg), static_cast<unsigned long long>(ent), static_cast<unsigned long long>(area0),
       static_cast<unsigned long long>(area1));
    // round 48: the hold at once (the crowd tick may end it within a frame); the info-log line once it has lasted 3 s (HuntWatch)
    HoldTick(c, now);
}

void HuntForget(const char* why, bool may_write) {
    if (g_our.up && g_our.held) {
        // round 48: a link drop / the partner gone: the player id goes back (the crowd is still ours); a load frees the crowd: no write
        CrowdRead cr;
        if (may_write && OurCrowd(&cr)) HoldRelease(cr, why, I::NowMs());
        else {
            g_our.held = false, g_our.released = true;
            ++g_hold_drops;
            Lg("[bt] sense: host: hunt #%u from her body: HOLD dropped (%s): no write", g_our.n, why);
        }
    }
    if (g_our.up) Lg("[bt] sense: host: hunt #%u from her body: no longer watched (%s; the game's own hunt goes on or ends by itself)", g_our.n, why);
    g_our.up = false;
    if (g_hep.on) Lg("[bt] sense: host: sensing episode #%u dropped (%s)", g_hep.n, why);
    g_hep.on = false, g_hep.started = false;
    g_hunt_why_logged = "";
}

// ================================================================ HGZ: the host -> the guest
unsigned g_tx = 0, g_tx_end = 0, g_tx_skip = 0;
double g_send_ms = -1e18, g_send_line_ms = -1e18;
bool g_had = false;           // the last HGZ listed gazers (an end is due when none is left)
unsigned g_last_rises = 0;
bool g_last_hunt_flag = false;  // round 47 (M13 D3): kHfHunt in the last HGZ
int g_test_left = 0;          // bt_sense 1: test messages still to send
double g_test_north = 20.0;
const char* g_send_why = "not run yet";

bool SendHgz(const TickCtx& c, S::BtsHgz& m) {
    u8 buf[R::kBtsMaxSize];
    const std::size_t len = S::EncodeHgz(c.seq ? c.seq() : 0, m, buf, sizeof(buf));
    if (!len || !c.send || !c.send(buf, len)) return false;
    ++g_tx;
    return true;
}

void HostSend(const TickCtx& c, int n, double now) {
    if (g_role != 1) return;
    const bool hunt_flag = g_our.up && g_our.posted && scene::PeerTakesBtHunt();  // round 47 (M13 D3); round 48: once it lasted 3 s
    const bool due = now - g_send_ms >= S::kSendMs || g_rises != g_last_rises ||
                     hunt_flag != g_last_hunt_flag;  // the test too: once a second (bt_sense 1 sends the first now)
    if (!due) return;
    if (!c.peer || !c.link_up) return void(g_send_why = "no partner hello");
    if (!scene::PeerTakesBtSense()) return void(g_send_why = "the partner does not take HGZ (kCap2BtSense; an older build or its bt_sense=0)");
    if (!c.partner_ok) return void(g_send_why = "the partner's body is not here");
    g_send_ms = now;
    g_last_rises = g_rises;
    g_last_hunt_flag = hunt_flag;
    S::BtsHgz m;
    m.sender_ms = static_cast<u32>(static_cast<u64>(now));
    if (hunt_flag) m.flags |= S::kHfHunt;
    for (int k = 0; k < 3; ++k) m.her[k] = static_cast<float>(c.partner_pos[k]);
    if (g_test_left > 0) {  // bt_sense 1: one host-only entry m north of her body
        --g_test_left;
        m.flags = S::kHfTest;
        S::HgzEntry& e = m.e[m.n++];
        e.field = 0, e.loc = kTestLoc;
        e.pos[0] = m.her[0], e.pos[1] = static_cast<float>(c.partner_pos[1] + g_test_north), e.pos[2] = m.her[2];
        e.bits = S::kHgSensesHer | S::kHgTest, e.state = 0, e.dist_dm = R::DistDm(static_cast<float>(g_test_north));
        m.near_n = 1;
        if (SendHgz(c, m)) {
            g_had = true;
            Lg("[bt] sense: host: HGZ sent (test, %d left): a host-only test entry loc %08X %.0f m north of her body at (%.1f, %.1f, %.1f)", g_test_left,
               kTestLoc, g_test_north, c.partner_pos[0], c.partner_pos[1], c.partner_pos[2]);
        } else {
            ++g_tx_skip;
        }
        return;
    }
    int idx[kGzCap];
    double dist[kGzCap];
    int k = 0;
    for (int i = 0; i < n; ++i) {
        const I::GzInfo& z = g_gz[i];
        if (!z.pos_ok) continue;
        const double d = Dist3(z.pos, c.partner_pos);
        if (!(d <= S::kNearHerM) || (z.flags & R::kFlagDead)) continue;
        dist[i] = d;
        idx[k++] = i;
    }
    std::sort(idx, idx + k, [&](int a, int b) { return dist[a] < dist[b]; });
    m.near_n = static_cast<u16>(std::min(k, 0xFFFF));
    unsigned senses = 0;
    for (int t = 0; t < k && m.n < R::kBtsHgzMax; ++t) {
        const I::GzInfo& z = g_gz[idx[t]];
        S::HgzEntry& e = m.e[m.n];
        e.field = z.field, e.loc = z.loc, e.state = static_cast<u8>(std::clamp(z.state, 0, 255));
        for (int q = 0; q < 3; ++q) e.pos[q] = static_cast<float>(z.pos[q]);
        const S::Track* tr = g_tracks.Find(z.field, z.loc);
        e.bits = static_cast<u8>((tr && tr->on ? S::kHgSensesHer : 0) | ((z.flags & R::kFlagNear) ? S::kHgNearHost : 0) |
                                 (z.state == 2 ? S::kHgRealized : 0));
        e.dist_dm = R::DistDm(static_cast<float>(dist[idx[t]]));
        senses += (e.bits & S::kHgSensesHer) ? 1u : 0u;
        if (S::HgzEntryValid(e)) ++m.n;
    }
    if (!m.n) {
        if (!g_had) return void(g_send_why = "no gazer of his within 60 m of her");
        m.flags = S::kHfEnd;  // (an end never carries kHfHunt: her side takes the hunt as down with the list)
        m.near_n = 0;
        if (SendHgz(c, m)) {
            g_had = false, ++g_tx_end;
            Lg("[bt] sense: host: HGZ end sent: no gazer of his within 60 m of her any more");
        }
        g_send_why = "none near her";
        return;
    }
    if (!SendHgz(c, m)) return void(++g_tx_skip);
    g_send_why = "sending";
    if (!g_had || now - g_send_line_ms >= 10000.0) {
        g_send_line_ms = now;
        Lg("[bt] sense: host: HGZ sent #%u: %u of his %u live gazers within 60 m of her body (%u sense her), nearest loc %08X (field %08X %s) %.1f m "
           "from her",
           g_tx, m.n, static_cast<unsigned>(m.near_n), senses, m.e[0].loc, m.e[0].field, R::FieldName(m.e[0].field), m.e[0].dist_dm / 10.0);
    }
    g_had = true;
}

// ================================================================ the guest: the host's gazers against her own census
S::BtsHgz g_rx;
double g_rx_ms = -1e18;
bool g_rx_have = false;
unsigned g_rx_n = 0, g_rx_bad = 0, g_rx_tests = 0;
bool g_rx_hunt = false;           // round 47 (M13 D3): the host's last HGZ said kHfHunt (a hunt from her body is up in his world)
unsigned g_rx_hunts = 0;
double g_rx_hunt_ms = -1e18, g_hunt_note_ms = -1e18;
void GuestHuntFlag(bool on, double now, const char* why);
struct Seen {
    bool used = false;
    u32 field = 0, loc = 0;
    u8 bits = 0;
    S::Here here = S::Here::unknown;
    double ms = 0;
};
Seen g_seen[24];
S::Episode g_ep;
double g_sense_note_ms = -1e18;
unsigned g_host_only_now = 0, g_live_now = 0, g_rx_sense_rises = 0;
bool g_target_ok = false;
double g_target[3] = {};
u32 g_target_loc = 0;

Seen* SeenFor(u32 field, u32 loc, double now) {
    Seen* pick = nullptr;
    for (Seen& s : g_seen) {
        if (s.used && s.field == field && s.loc == loc) return &s;
        if (!pick || !s.used || (pick->used && s.ms < pick->ms)) pick = &s;
    }
    *pick = Seen{};
    pick->used = true, pick->field = field, pick->loc = loc, pick->ms = now;
    return pick;
}

void GuestCompare(const TickCtx& c, int n_census, double now) {
    if (g_role != 2) return;
    const bool fresh = g_rx_have && now - g_rx_ms <= S::kQuietMs;
    unsigned host_only = 0, live = 0;
    double best = 1e18;
    bool found = false;  // the target (the nearest host-only gazer) is kept through the episode's 5 s hold: a gap or an end does not churn the marker
    if (fresh) {
        for (unsigned i = 0; i < g_rx.n; ++i) {
            const S::HgzEntry& e = g_rx.e[i];
            const I::GzInfo* mine = nullptr;
            for (int j = 0; j < n_census && !mine; ++j)
                if (g_gz[j].field == e.field && g_gz[j].loc == e.loc) mine = &g_gz[j];
            const S::Here here = S::HereOf(n_census >= 0, mine != nullptr);
            host_only += here == S::Here::host_only ? 1u : 0u;
            live += here == S::Here::live ? 1u : 0u;
            Seen* s = SeenFor(e.field, e.loc, now);
            const bool rise = (e.bits & S::kHgSensesHer) && !(s->bits & S::kHgSensesHer);
            if (s->here != here || rise)
                Lg("[bt] sense: guest: the host's gazer loc %08X (field %08X %s)%s %.1f m from you: %s%s", e.loc, e.field, R::FieldName(e.field),
                   (e.bits & S::kHgTest) ? " (test)" : "", e.dist_dm == R::kGzDistUnknown ? -1.0 : e.dist_dm / 10.0, S::HereText(here),
                   (e.bits & S::kHgSensesHer) ? "; it senses you in his world" : "");
            if (rise) {
                ++g_rx_sense_rises;
                // her own copy senses her already (its NEAR bit, her within its trigger radius + 10 m): her game warns her itself
                bool own = false;
                if (mine && c.me_ok && mine->pos_ok) {
                    const double dme = Dist3(mine->pos, c.me);
                    own = (mine->flags & R::kFlagNear) && mine->trig > 0 && dme <= mine->trig + 10.0;
                }
                if (S::SenseNoticeWant(true, own, now, g_sense_note_ms)) {
                    g_sense_note_ms = now;
                    char name[64], text[128];
                    PartnerName(name);
                    S::SenseText(name, text, sizeof(text));
                    Post(text);
                } else {
                    Lg("[bt] sense: guest: no line for loc %08X: %s", e.loc, own ? "your own copy of it senses you (your game warns you itself)" : "one within 30 s");
                }
            }
            s->bits = e.bits, s->here = here, s->ms = now;
            if (here == S::Here::host_only && c.me_ok) {
                const double pos[3] = {e.pos[0], e.pos[1], e.pos[2]};
                const double d = S::FlatDist(pos, c.me);
                if (d < best) best = d, found = true, g_target_loc = e.loc, g_target[0] = pos[0], g_target[1] = pos[1], g_target[2] = pos[2];
            }
        }
    }
    g_host_only_now = host_only, g_live_now = live;
    if (found) g_target_ok = true;
    const int ep = S::EpisodeStep(g_ep, host_only > 0, now);
    if (ep < 0) g_target_ok = false;
    if (ep > 0) {
        Lg("[bt] sense: guest: host-only episode #%u: %u of the host's %u listed gazers near you are not in your world (nearest loc %08X %.1f m from you, "
           "%u live here too)",
           g_ep.n, host_only, g_rx.n, g_target_loc, best < 1e17 ? best : -1.0, live);
    } else if (ep < 0) {
        Lg("[bt] sense: guest: host-only episode #%u ended: none listed for %.0f s (%.1f s long)", g_ep.n, S::kHostOnlyHoldMs / 1000.0,
           (now - g_ep.start_ms) / 1000.0);
    }
    if (!fresh && g_rx_hunt && now - g_rx_ms > S::kQuietMs) GuestHuntFlag(false, now, "no HGZ for 3 s");
    if (!fresh && g_rx_have && now - g_rx_ms > S::kQuietMs) {
        g_rx_have = false;
        Lg("[bt] sense: guest: no HGZ for %.0f s: the host's gazers are taken as gone", S::kQuietMs / 1000.0);
        for (Seen& s : g_seen) s = Seen{};
    }
}

// ---------------------------------------------------------------- the marker (her sandbox map only)
struct Mark {
    bool shown = false, paused = false, noted = false;
    int letter = -1;
    u64 id = 0;
    double at[3] = {};
    double placed_ms = 0, last_ms = -1e18;
    unsigned ep = 0;  // the episode it was placed / paused in
};
Mark g_mark;
unsigned g_mk_added = 0, g_mk_moved = 0, g_mk_removed = 0, g_mk_gone = 0, g_mk_fail = 0, g_mk_noletter = 0;
double g_mark_ms = -1e18;
const char* g_mark_why = "not run yet";
const char* g_mark_why_logged = "";
bool g_pool_off_logged = false;

void NoteEpisodeLine(int letter) {
    if (g_mark.noted) return;
    g_mark.noted = true;
    char name[64], text[160];
    PartnerName(name);
    S::HostOnlyText(name, letter, text, sizeof(text));
    Post(text);
}

void MarkStep(const TickCtx& c, double now) {
    if (g_role != 2 || now - g_mark_ms < S::kMarkerStepMs) return;
    g_mark_ms = now;
    if (g_ep.on && g_mark.ep != g_ep.n) g_mark.paused = false, g_mark.noted = false, g_mark.ep = g_ep.n;  // a new episode
    if (!g_ep.on && !g_mark.shown) return void(g_mark_why = "no host-only gazer near her");  // nothing to show or take back: no pool read
    const bool sandbox = g_host_save;
    const dev::MapPool pool = dev::MapMarkerPool();
    bool touch = sandbox && pool.read && pool.add && pool.remove;
    if (sandbox && !(pool.read && pool.add && pool.remove) && !g_pool_off_logged) {
        g_pool_off_logged = true;
        Lg("[bt] sense: guest: the map markers' byte checks failed (%s): no host-only marker (the info-log line only)", pool.off && pool.off[0] ? pool.off : "?");
    }
    u64 cur = 0, req = 0;
    touch = touch && game::ReadGameState(&cur, &req) && !((cur | req) & kGsBusy) && c.me_ok && !c.loading;
    devrules::Marker mk[dev::kMapMarkerSlots];
    const int n = touch ? dev::MapMarkersRead(mk) : -1;
    if (n < 0) touch = false;
    bool used[5] = {};
    const devrules::Marker* ours = nullptr;
    for (int i = 0; i < n; ++i) {
        if (g_mark.shown && mk[i].letter == g_mark.letter && mk[i].number == 0 && (mk[i].id == g_mark.id || g_mark.id == 0)) {
            ours = &mk[i];
            continue;
        }
        if (mk[i].letter >= 0 && mk[i].letter < 5) used[mk[i].letter] = true;
    }
    S::MarkIn in;
    in.key = g_mark_key >= 1, in.sandbox_guest = sandbox, in.touch = touch;
    in.session = coop::Active() && coop::SessionRole() == 2 && coop::WorldReady(nullptr);
    in.saving = saveguard::ReadsOk() && saveguard::Busy();
    in.episode = g_ep.on, in.have_target = g_target_ok;
    for (int k = 0; k < 3; ++k) in.target[k] = g_target[k], in.shown_at[k] = g_mark.at[k];
    in.shown = g_mark.shown, in.have = ours != nullptr, in.paused = g_mark.paused;
    in.now_ms = now, in.last_ms = g_mark.last_ms;
    const S::MarkOut o = S::MarkDecide(in);
    g_mark_why = o.why;
    char nm[4];
    switch (o.act) {
        case S::MarkAct::add:
        case S::MarkAct::move: {
            int letter = g_mark.shown ? g_mark.letter : -1;
            if (letter < 0) {
                int pm = -1;
                if (pmap::OurMarker(&pm, nullptr) && pm >= 0 && pm < 5) used[pm] = true;  // never the partner marker's route
                letter = pmaprules::PickLetter(used);
            }
            if (letter < 0) {
                ++g_mk_noletter;
                g_mark.paused = true;
                Lg("[bt] sense: guest: host-only marker NOT placed: all five routes (A..E) hold markers");
                NoteEpisodeLine(-1);
                break;
            }
            if (!dev::MapMarkerAdd(g_target[0], g_target[1], g_target[2], letter, 0)) {
                ++g_mk_fail;
                g_mark.paused = true;
                Lg("[bt] sense: guest: the host-only marker add in route %c FAILED (the game's add is off or faulted)", 'A' + letter);
                NoteEpisodeLine(-1);
                break;
            }
            devrules::Marker after[dev::kMapMarkerSlots];
            const int na = dev::MapMarkersRead(after);
            u64 id = 0;
            for (int i = 0; i < na; ++i)
                if (after[i].letter == letter && after[i].number == 0) id = after[i].id;
            const bool move = o.act == S::MarkAct::move;
            g_mark.shown = true, g_mark.letter = letter, g_mark.id = id, g_mark.last_ms = now, g_mark.ep = g_ep.n;
            for (int k = 0; k < 3; ++k) g_mark.at[k] = g_target[k];
            if (!move) g_mark.placed_ms = now, ++g_mk_added;
            else ++g_mk_moved;
            devrules::MarkerName(letter, 0, nm);
            Lg("[bt] sense: guest: host-only marker %s (id %llu) %s at the host's gazer loc %08X (%.1f, %.1f, %.1f), %.0f m from her (%s)", nm,
               static_cast<unsigned long long>(id), move ? "moved" : "placed", g_target_loc, g_target[0], g_target[1], g_target[2],
               c.me_ok ? S::FlatDist(g_target, c.me) : -1.0, o.why);
            if (!move) NoteEpisodeLine(letter);
            break;
        }
        case S::MarkAct::remove: {
            devrules::MarkerName(g_mark.letter, 0, nm);
            if (!dev::MapMarkerRemove(ours ? ours->slot : g_mark.letter * 10)) {
                ++g_mk_fail;
                Lg("[bt] sense: guest: the host-only marker %s remove FAILED (the game's remove is off or faulted)", nm);
                break;
            }
            ++g_mk_removed;
            Lg("[bt] sense: guest: host-only marker %s removed: %s (%.1f s after it was placed)", nm, o.why, (now - g_mark.placed_ms) / 1000.0);
            const bool paused = g_mark.paused;
            const unsigned ep = g_mark.ep;
            g_mark = Mark{};
            g_mark.paused = paused, g_mark.ep = ep, g_mark.noted = g_ep.on;
            break;
        }
        case S::MarkAct::gone: {
            ++g_mk_gone;
            devrules::MarkerName(g_mark.letter, 0, nm);
            Lg("[bt] sense: guest: host-only marker %s: %s, %.1f s after it was placed: not placed again this episode", nm, o.why,
               (now - g_mark.placed_ms) / 1000.0);
            const unsigned ep = g_mark.ep;
            g_mark = Mark{};
            g_mark.paused = true, g_mark.ep = ep, g_mark.noted = true;
            break;
        }
        default:
            // no marker here (a real-save guest, bt_sense_marker=0, the pool off): the episode's line all the same
            if (g_ep.on && !g_mark.shown && (!sandbox || g_mark_key < 1 || !(pool.read && pool.add && pool.remove))) NoteEpisodeLine(-1);
            if (std::strcmp(o.why, g_mark_why_logged) != 0 && (g_ep.on || g_mark.shown)) Lg("[bt] sense: guest: host-only marker: %s", o.why);
            break;
    }
    g_mark_why_logged = o.why;
}

// Round 47 (M13 D3): the guest, HGZ's kHfHunt edges (on = the flag in a fresh HGZ).
void GuestHuntFlag(bool on, double now, const char* why) {
    if (on == g_rx_hunt) return;
    g_rx_hunt = on;
    if (!on) {
        Lg("[bt] sense: guest: the host's hunt from your body is down there (%s, %.1f s)", why, (now - g_rx_hunt_ms) / 1000.0);
        return;
    }
    ++g_rx_hunts, g_rx_hunt_ms = now;
    Lg("[bt] sense: guest: the host's world hunts at your body (#%u: a BT of his found you there); its HUNT reaches you as tar (bt_hunt / bt_tar)",
       g_rx_hunts);
    if (now - g_hunt_note_ms >= S::kNoticeGapMs) {
        g_hunt_note_ms = now;
        char name[64], text[128];
        PartnerName(name);
        S::HuntHerText(name, text, sizeof(text));
        Post(text);
    }
}

// Taken back at once (a load frees nothing of ours: the marker is in her pool; the remove waits for her world to be played again).
void ForgetGuest(const char* why) {
    if (g_role == 2) GuestHuntFlag(false, I::NowMs(), why);
    if (g_rx_have || g_ep.on) Lg("[bt] sense: guest: %s: the host's gazers are forgotten (the marker, if any, goes at the next step)", why);
    g_rx_have = false;
    g_rx = S::BtsHgz{};
    g_ep.on = false;
    g_target_ok = false;
    for (Seen& s : g_seen) s = Seen{};
}

}  // namespace

// ================================================================ the interface
void Install(const Config& config) noexcept {
    g_role = config.role == Role::host ? 1 : config.role == Role::guest ? 2 : 0;
    g_level = config.bt_sync;
    g_host_save = config.host_save;
    g_key = config.bt_sense >= 1 ? 1 : 0;
    g_mark_key = config.bt_sense_marker >= 1 ? 1 : 0;
    g_hunt_key = config.bt_sense_hunt >= 1 ? 1 : 0;
    g_hold_key = config.bt_sense_hunt_hold >= 1 ? 1 : 0;
    if (!g_role) return;
    if (g_key < 1 || g_level < 1) {
        Log("[bt] sense: off (%s)", g_key < 1 ? "bt_sense=0" : "bt_sync=0");
        g_key = 0;
        return;
    }
    Log("[bt] sense: %s: on (bt_sense=1, bt_sync %d): this game's gazers sense the partner's body (the game's near rule on her place)%s; %s", RoleName(),
        g_level, g_level >= 2 ? ", its realized copy reacting through bt_mirror" : ", logged only (bt_sync 1)",
        g_role == 1 ? "HGZ (his gazers near her) to a guest whose CAPS carry kCap2BtSense"
                    : (g_host_save && g_mark_key ? "the host's gazers her world lacks as one of her game's own user markers (bt_sense_marker=1)"
                                                 : g_host_save ? "host-only gazers: the info log only (bt_sense_marker=0)"
                                                               : "host-only gazers: the info log only (her own real save: no marker)"));
    if (g_role == 1)
        Log("[bt] sense: host: hunt from her body %s", g_hunt_key ? "on (bt_sense_hunt=1): a gazer of this world that senses her body 5 s in a row (or its own "
                                                                    "FOUND) starts the game's own hunt at her body, once per episode"
                                                                  : "off (bt_sense_hunt=0): her body is sensed, never hunted here");
    if (g_role == 1 && g_hunt_key)
        Log("[bt] sense: host: hunt hold %s", g_hold_key ? "on (bt_sense_hunt_hold=1): the hunt lasts while her body is within its crowd's reach (its "
                                                           "target the crowd's own no-actor id; the player id back when she leaves)"
                                                         : "off (bt_sense_hunt_hold=0): the game ends the hunt by its own rules at once");
}

bool Takes() noexcept { return g_key >= 1 && !g_dead.load() && (g_role == 1 || g_role == 2); }
bool TakesHunt() noexcept { return Takes(); }

void OnHello(const PeerHello&) noexcept {
    if (g_key < 1 || g_dead.load()) return;
    g_peer = true;
}

void OnMsg(std::uint8_t type, const std::uint8_t* msg, std::size_t n, double now_ms) noexcept {
    if (g_key < 1 || g_dead.load() || type != R::kBtsHgz) return;
    if (g_role != 2) return void(++g_rx_bad);  // only the guest takes the host's HGZ
    S::BtsHgz m;
    if (!S::DecodeHgz(msg, n, m)) {
        ++g_rx_bad;
        Lg("[bt] sense: guest: a bad HGZ (%zu B) dropped", n);
        return;
    }
    ++g_rx_n;
    if (m.flags & S::kHfTest) ++g_rx_tests;
    if (!g_rx_have || g_rx_n == 1)
        Lg("[bt] sense: guest: HGZ #%u from the host: %u of his %u gazers within 60 m of your body%s%s", g_rx_n, m.n, static_cast<unsigned>(m.near_n),
           (m.flags & S::kHfTest) ? " (test)" : "", (m.flags & S::kHfEnd) ? " (end)" : "");
    g_rx = m;
    g_rx_ms = now_ms;
    g_rx_have = m.n > 0;
    GuestHuntFlag((m.flags & S::kHfHunt) != 0, now_ms, (m.flags & S::kHfEnd) ? "his list ended" : "his HGZ says it is down");
}

void Tick(const TickCtx& c) noexcept {
    if (g_our.held && g_key >= 1 && !g_dead.load() && c.sync_level < 1) {
        // round 48: bt_sync turned off while a hunt was held: the player id goes back now (this module ticks no more)
        CrowdRead cr;
        if (OurCrowd(&cr)) HoldRelease(cr, "bt_sync is 0 now", c.now_ms);
        else g_our.held = false, g_our.released = true, ++g_hold_drops;
    }
    if (g_key < 1 || g_dead.load() || (c.role != 1 && c.role != 2) || c.sync_level < 1) return;
    const double now = c.now_ms;
    MarkStep(c, now);  // 1 Hz (it also takes the marker back after a quiet HGZ)
    HoldTick(c, now);  // round 48: every BT tick while his hunt from her body is up
    if (now - g_gate_ms < S::kGateMs) return;
    g_gate_ms = now;
    const int got = c.loading ? -1 : I::Gazers(g_gz, kGzCap);
    const int n = got < 0 ? 0 : got;
    SensePass(c, n, now);
    HuntPass(c, n, now);
    HostSend(c, n, now);
    GuestCompare(c, got, now);
}

void OnWorldEvent(WorldEvent e, double now_ms) noexcept {
    if (g_key < 1 || g_dead.load()) return;
    (void)now_ms;
    switch (e) {
        case WorldEvent::load_start: {
            const unsigned on = g_tracks.OnCount();
            g_tracks.Clear();
            g_had = false;
            if (on) Lg("[bt] sense: %s: load: %u sensing record(s) dropped", RoleName(), on);
            HuntForget("a load", false);
            ForgetGuest("a load");
            break;
        }
        case WorldEvent::link_lost:
        case WorldEvent::partner_gone:
            g_tracks.Clear();
            g_had = false, g_test_left = 0;
            if (e == WorldEvent::link_lost) g_peer = false;
            HuntForget(e == WorldEvent::link_lost ? "link lost" : "the partner is gone", true);
            ForgetGuest(e == WorldEvent::link_lost ? "link lost" : "the partner is gone");
            break;
        case WorldEvent::load_end: break;
    }
}

void EmergencyStop() noexcept {
    g_dead.store(true);
    if (g_key >= 1) Log("[bt] sense: emergency stop: nothing more sensed, sent or shown (a host-only marker stays in her sandbox pool)");
    // round 48: a held crowd gets the player id back (guarded reads and writes; only while comp+0x140 still holds our value)
    CrowdRead cr;
    if (g_our.up && g_our.held && OurCrowd(&cr) && cr.comp == g_our.comp) {
        const bool back = cr.target == S::kCrowdNoTarget && I::Write(cr.comp + kCrowdTarget, g_our.orig);
        g_our.held = false, g_our.released = true;
        Log("[bt] sense: emergency stop: hunt #%u from her body: HOLD off (%s)", g_our.n, back ? "the player id written back" : "nothing written");
    }
}

bool OurMarker(int* letter) noexcept {
    if (!g_mark.shown) return false;
    if (letter) *letter = g_mark.letter;
    return true;
}

void Status(char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    if (g_key < 1) return void(std::snprintf(out, cap, "sense: off (bt_sense=0, bt_sync=0 or not a two-game session)"));
    char nm[4];
    devrules::MarkerName(g_mark.letter, 0, nm);
    char hunt[192];
    if (g_role == 1)
        std::snprintf(hunt, sizeof(hunt), "hunts %u (fail %u, up %s, episode %u, lasted %u, short %u; holds %u, let go %u, dropped %u, fail %u)", g_hunts,
                      g_hunt_fail, g_our.up ? "yes" : "no", g_hep.n, g_lasted, g_short, g_holds, g_hold_releases, g_hold_drops, g_hold_fail);
    else std::snprintf(hunt, sizeof(hunt), "his hunts at her %u (up %s)", g_rx_hunts, g_rx_hunt ? "yes" : "no");
    std::snprintf(out, cap, "sense: senses her now %u, rises %u falls %u, fed %u; HGZ sent %u (end %u, skip %u) got %u bad %u; host-only now %u episodes %u; "
                  "marker %s (added %u moved %u removed %u gone %u fail %u); %s; last %s / %s",
                  g_tracks.OnCount(), g_rises, g_falls, g_fed, g_tx, g_tx_end, g_tx_skip, g_rx_n, g_rx_bad, g_host_only_now, g_ep.n, g_mark.shown ? nm : "none",
                  g_mk_added, g_mk_moved, g_mk_removed, g_mk_gone, g_mk_fail, hunt, g_role == 1 ? g_send_why : g_mark_why, g_last_why);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    auto put = [&](const char* text) {
        if (msg && cap) std::snprintf(msg, cap, "%s", text);
    };
    if (g_dead.load()) return put("bt_sense: stopped (emergency stop)"), false;
    if (g_key < 1) return put("bt_sense: off (bt_sense=0, bt_sync=0 or not a two-game session)"), false;
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        char line[kStatusCap + 96];
        Status(line, sizeof(line));
        Log("[bt] sense: status (action): %s", line);
        for (const S::Track& t : g_tracks.t)
            if (t.used) Log("[bt] sense: record loc %08X (field %08X %s): %s", t.loc, t.field, R::FieldName(t.field), t.on ? "senses her" : "does not sense her");
        if (g_role == 1)
            Log("[bt] sense: hunt from her body: %s; starts %u, fail %u, episode #%u %s; last: %s; lasted 3 s %u, short %u; hold %s (checks %s): holds %u, "
                "let go %u, dropped %u, fail %u%s",
                g_hunt_key ? "on" : "off", g_hunts, g_hunt_fail, g_hep.n, g_hep.on ? (g_hep.started ? "on (its hunt started)" : "on") : "off", g_hunt_why,
                g_lasted, g_short, g_hold_key ? "on" : "off", g_hold_checks > 0 ? "ok" : g_hold_checks < 0 ? "FAILED" : "not run", g_holds, g_hold_releases,
                g_hold_drops, g_hold_fail, g_our.held ? ", held now" : "");
        return put("bt_sense: status (log)"), true;
    }
    if (op == 1) {
        if (!automation::Enabled()) return put("bt_sense 1: hidden runs only"), false;
        if (g_role != 1) return put("bt_sense 1: the host only (HGZ goes host -> guest)"), false;
        g_test_north = v[1] > 0 && v[1] <= 60 ? v[1] : 20.0;
        g_test_left = 10;
        g_send_ms = -1e18;
        Lg("[bt] sense: host: test: a host-only entry %.0f m north of her body, sent once a second for 10 s, then the end", g_test_north);
        return put("bt_sense 1: test HGZ for 10 s"), true;
    }
    return put("bt_sense: 0 status, 1 [m north] a test host-only entry (hidden runs, the host)"), false;
}

}  // namespace st::bt::sense
