// Round 42 (M7 G60 follow-up): the 'Hey' call relayed, native only. See hey_relay.hpp; the pure part is hey_rules.hpp,
// unit-tested in tests/hey_rules_tests.cpp.
#include "hey_relay.hpp"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "dev_tools.hpp"
#include "hey_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "real_body.hpp"
#include "scene_sync.hpp"
#include "self_voice.hpp"
#include "self_voice_setting.hpp"

#pragma intrinsic(_ReturnAddress)

namespace st::hey {
namespace {
namespace R = heyrules;
namespace mem = partner::mem;

// ---------------------------------------------------------------- ds.exe (RVAs at base 0x140000000; docs/audio-research.md 12.1)
// The locked enqueue on the voice manager (player + 0x4500): u8 (mgr, VoiceRequest*, u8 flag); it takes the manager's lock
// (+0x1C8) and calls 0x1426A6570 (the audio probe's hook, audio_probe=1 only).
constexpr std::uintptr_t kEnqueue = 0x26A6330;
constexpr const char* kEnqueueSig = "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30 48 8D 99 C8 01 00 00";
constexpr std::uintptr_t kToEnqueue = 0x27352E0;  // add rcx,0x4500; jmp kEnqueue (the player's form)
// The on-foot shout handler 0x1428C51F0 (after its input check of kDSFunctionCommon_Shout 0xE2 and the request built by
// 0x1428C9DF0 from the counter at ctrl + 0x3EC): mov rcx,[rbx+0x30] (the player); lea rdx,[rsp+0x20]; xor r8d,r8d; call kToEnqueue.
constexpr std::uintptr_t kShoutSite = 0x28C54BC, kShoutCall = 0x28C54C8, kShoutRet = 0x28C54CD;
constexpr const char* kShoutSiteSig = "48 8B 4B 30 48 8D 54 24 20 45 33 C0 E8";
constexpr std::uintptr_t kTblOnFoot = 0x4BD1660, kTblOnFootAlt = 0x4BD1680, kTblGesture = 0x4BD1600;  // its three tables of hash pointers
constexpr std::uintptr_t kShoutF0 = 0x4BACCF8;  // the request's first float (the handler's DAT_144BACCF8)
// The zipline's shout in 0x14285B750 (after its 0xE2 check at 0x14285BEAD): u8 (mgr, u32* hash, u8, u8) through
// add rcx,0x4500; jmp 0x1426A63C0. mov rcx,[rsi+0x30]; lea rdx,[rsp+0x34]; xor r9d,r9d; mov [rsp+0x34],0x50E4B74E; xor r8d,r8d; call.
constexpr std::uintptr_t kZipEnqueue = 0x26A63C0;
constexpr const char* kZipEnqueueSig = "48 89 5C 24 10 55 56 57 48 83 EC 50 48 8B 05";
constexpr std::uintptr_t kToZip = 0x2735300;
constexpr std::uintptr_t kZipSite = 0x285BEBB, kZipCall = 0x285BED2, kZipRet = 0x285BED7;
constexpr const char* kZipSiteSig = "48 8B 4E 30 48 8D 54 24 34 45 33 C9 C7 44 24 34 4E B7 E4 50 45 33 C0 E8";
// Round 45 (the user's decision (d)): Fragile's "Hey Sam." loaded on demand as story_jump's MovieRef does (a StreamingRef
// {path, GUID} copied into the local player's streaming manager; each function decompiled again in Ghidra for this round):
// the String ctor / dtor (the proxy's path; the manager copies it, refcounted), the StreamingRef copy 0x141DDB460 (dst, src:
// releases dst's old target, then the manager's vtable +0x10 register 0x141DE3F30 and its load request), the release 0x141DE4320
// (unload request if loaded, then unregister through vtable +0x20). Our box: {target, manager | flags << 52}; loaded when the
// flag byte is negative; the resource at target +0x20.
constexpr std::uintptr_t kStrCtor = 0x190AA00, kStrDtor = 0x190AD20;
constexpr const char* kStrCtorSig = "40 53 48 83 EC 20 48 8B D9 48 C7 01 00 00 00 00";
constexpr const char* kStrDtorSig = "40 53 48 83 EC 20 48 8B 19 48 8D 05 70 7F C5 02";
constexpr std::uintptr_t kRefCopy = 0x1DDB460, kRefRelease = 0x1DE4320, kRefRegister = 0x1DE3F30;
constexpr const char* kRefCopySig = "48 89 5C 24 10 48 89 7C 24 18 41 56 48 83 EC 20 48 8B 02 4C 8B F2 48 8B D9";
constexpr const char* kRefReleaseSig = "40 57 48 83 EC 20 48 8B 01 48 8B F9 48 83 38 00 74 ?? 48 8B 40 08 48 B9 FF FF FF FF FF FF 0F 00";
constexpr const char* kRefRegisterSig = "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57";
constexpr std::uintptr_t kMgrVtable = 0x3C1DEC8;  // the streaming manager's vtable; +0x10 its register
constexpr std::uintptr_t kEntResRef = 0x58;       // the local player's resource StreamingRef (its box +8: manager | prio << 52)
constexpr std::uintptr_t kRttiSentence = 0x4ADC440;  // SentenceResource
constexpr int kFrgPriority = 7;                   // as story_jump's movie reference

// The dev op: the game's own check before an enqueue (add rcx,0x4500; jmp 0x1426A0B70: mov rcx,[rcx+0x28]; jmp), as audio_probe's.
constexpr std::uintptr_t kVoiceCheck = 0x2717F30;
constexpr std::uintptr_t kVoiceMgr = 0x4500;

struct VoiceRequest {  // the shout handler's stack request (0x1428C9DF0): {hash, -1, 0, DAT_144BACCF8, 0}
    std::uint32_t hash;
    std::int32_t index;
    std::uint8_t b8;
    std::uint8_t pad[3];
    float f0, f1;
};
static_assert(sizeof(VoiceRequest) == 0x14, "request layout");

enum Site : std::uint8_t { kSiteFoot = 0, kSiteZip = 1, kSiteDev = 2 };
const char* SiteText(std::uint8_t s) { return s == kSiteFoot ? "the shout handler on foot" : s == kSiteZip ? "the zipline's shout" : "the dev op"; }

int g_role = 0;
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false, g_voice_sync = false;
bool g_force_sam = false;  // debug op 2 (test only, dev tools): this player's shouts go out as Sam's
bool g_foot_hooked = false, g_zip_hooked = false, g_dev_ok = false;
const char* g_foot_off = "not installed", *g_zip_off = "not installed";
std::uintptr_t g_base = 0, g_foot_ret = 0, g_zip_ret = 0;
double g_now = 0;

// ---------------------------------------------------------------- the detours' ring (any thread -> the game thread)
struct Shot {
    std::atomic<std::uint32_t> ready{0};  // the write index + 1 once the fields are written
    std::uint32_t hash = 0;
    std::uintptr_t mgr = 0;
    double ms = 0;
    std::uint8_t ok = 0, site = 0;
};
constexpr unsigned kRing = 8;
Shot g_ring[kRing];
std::atomic<std::uint32_t> g_wr{0};
std::uint32_t g_rd = 0;
unsigned g_lost = 0;

void Note(std::uint32_t hash, void* mgr, std::uint8_t ok, std::uint8_t site) {
    const std::uint32_t i = g_wr.fetch_add(1, std::memory_order_acq_rel);
    Shot& s = g_ring[i % kRing];
    s.ready.store(0, std::memory_order_relaxed);
    s.hash = hash;
    s.mgr = reinterpret_cast<std::uintptr_t>(mgr);
    s.ms = link::NowMsPrecise();
    s.ok = ok;
    s.site = site;
    s.ready.store(i + 1, std::memory_order_release);
}

using EnqFn = std::uint8_t (*)(void*, void*, std::uint8_t);
using ZipFn = std::uint8_t (*)(void*, std::uint32_t*, std::uint8_t, std::uint8_t);
EnqFn o_enq = nullptr;
ZipFn o_zip = nullptr;

// Only the shout sites' calls are looked at (their return address); the rest go straight to the original. Fault-free reads.
std::uint8_t H_Enq(void* mgr, void* req, std::uint8_t flag) {
    if (reinterpret_cast<std::uintptr_t>(_ReturnAddress()) != g_foot_ret) return o_enq(mgr, req, flag);
    std::uint32_t hash = 0;
    mem::Rd(reinterpret_cast<std::uintptr_t>(req), hash);
    const std::uint8_t r = o_enq(mgr, req, flag);
    Note(hash, mgr, r, kSiteFoot);
    return r;
}
std::uint8_t H_Zip(void* mgr, std::uint32_t* req, std::uint8_t a, std::uint8_t b) {
    if (reinterpret_cast<std::uintptr_t>(_ReturnAddress()) != g_zip_ret) return o_zip(mgr, req, a, b);
    std::uint32_t hash = 0;
    mem::Rd(reinterpret_cast<std::uintptr_t>(req), hash);
    const std::uint8_t r = o_zip(mgr, req, a, b);
    Note(hash, mgr, r, kSiteZip);
    return r;
}

// A table of pointers (8 B each) to the situation hashes (u32), in ds.exe's image.
bool TableOk(std::uintptr_t rva, const std::uint32_t* want, unsigned n) {
    std::uintptr_t p[12] = {};
    if (n > 12 || !mem::Read(g_base + rva, p, n * 8)) return false;
    for (unsigned i = 0; i < n; ++i) {
        std::uint32_t h = 0;
        if (!mem::InImage(p[i]) || !mem::Rd(p[i], h) || h != want[i]) return false;
    }
    return true;
}

// ---------------------------------------------------------------- round 45: Fragile's "Hey Sam." (the user's decision (d))
// One page, never freed (as story_jump's): our StreamingRef field and box, the temporary source field / box / proxy.
struct RefPage {
    std::uint64_t field;  // -> box
    std::uint64_t pad;
    std::uint64_t box[2];  // {target, manager | flags << 52}
    std::uint64_t src_field;  // -> src_box
    std::uint64_t pad2;
    std::uint64_t src_box[2];  // {&proxy, manager | prio << 52}
    struct {
        void* str;
        std::int32_t hash;
        std::uint32_t pad;
        std::uint8_t guid[16];
        std::uint64_t obj;
        std::int32_t regs;
        std::int32_t pad2;
    } proxy;
};
static_assert(sizeof(RefPage::proxy) == 0x30, "proxy layout");
RefPage* g_ref = nullptr;
bool g_frg_ok = false;             // the byte checks passed (and no call faulted)
const char* g_frg_off = "not checked";
bool g_frg_held = false;           // our reference is registered with the manager
std::uintptr_t g_frg_res = 0;      // the loaded SentenceResource (while held and checked)
R::Line g_line;
std::uint32_t g_frg_sender_ms = 0;  // the waiting call's shout time (the sender's clock)
std::uint8_t g_frg_flags = 0;
unsigned g_frg_played = 0, g_frg_not_played = 0;

void FrgCheck() {
    const std::uintptr_t b = g_base;
    const char* why = nullptr;
    if (!mem::CodeMatches(b + kStrCtor, kStrCtorSig)) why = "the String ctor 0x14190AA00 differs";
    else if (!mem::CodeMatches(b + kStrDtor, kStrDtorSig)) why = "the String dtor 0x14190AD20 differs";
    else if (!mem::CodeMatches(b + kRefCopy, kRefCopySig)) why = "the StreamingRef copy 0x141DDB460 differs";
    else if (!mem::CodeMatches(b + kRefRelease, kRefReleaseSig)) why = "the StreamingRef release 0x141DE4320 differs";
    else if (!mem::CodeMatches(b + kRefRegister, kRefRegisterSig) || mem::Q(b + kMgrVtable + 0x10) != b + kRefRegister)
        why = "the streaming manager's register (vtable 0x143C1DEC8 +0x10 = 0x141DE3F30) differs";
    g_frg_ok = !why;
    g_frg_off = why ? why : "";
    if (why) Log("[hey] Fragile's line \"Hey Sam.\" is OFF: %s (a Fragile-suit partner's call plays nothing)", why);
}

bool CallStr(std::uintptr_t fn, void* str, const char* text) noexcept {  // ctor (text) or dtor (text null)
    __try {
        if (text) reinterpret_cast<void (*)(void*, const char*)>(fn)(str, text);
        else reinterpret_cast<void (*)(void*)>(fn)(str);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallRef(std::uintptr_t fn, void* a, void* b) noexcept {  // copy (a dst, b src) or release (a, b null)
    __try {
        if (b) reinterpret_cast<void (*)(void*, void*)>(fn)(a, b);
        else reinterpret_cast<void (*)(void*)>(fn)(a);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Registers our StreamingRef {kFragileHeyCore, kFragileHeyGuid} with the local player's streaming manager. false: why; *hard:
// a call faulted (the line is off for the session).
bool FrgAsk(game::Entity* local, bool* hard, char* why, std::size_t cap) {
    *hard = false;
    if (!g_ref) {
        g_ref = static_cast<RefPage*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!g_ref) return std::snprintf(why, cap, "out of memory"), false;
        std::memset(g_ref, 0, sizeof(*g_ref));
    }
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    const std::uintptr_t sbox = sam ? mem::Q(sam + kEntResRef) : 0;
    std::uint64_t sblk[2] = {};
    if (!sbox || !mem::Read(sbox, sblk, sizeof(sblk))) return std::snprintf(why, cap, "the local player's resource reference is unreadable"), false;
    const std::uintptr_t mgr = sblk[1] & 0xFFFFFFFFFFFFFull;
    if (!mgr || mem::Q(mgr) != g_base + kMgrVtable) return std::snprintf(why, cap, "the streaming manager is not there"), false;
    std::uint8_t stop = 0;
    if (mem::Rd(mgr + 0x99, stop) && stop) return std::snprintf(why, cap, "the streaming manager refuses loads now (+0x99 set)"), false;
    std::memset(&g_ref->proxy, 0, sizeof(g_ref->proxy));
    g_ref->proxy.hash = -1;
    std::memcpy(g_ref->proxy.guid, R::kFragileHeyGuid, 16);
    if (!CallStr(g_base + kStrCtor, &g_ref->proxy.str, R::kFragileHeyCore) || !g_ref->proxy.str) {
        *hard = true;
        return std::snprintf(why, cap, "the String ctor FAULTED"), false;
    }
    g_ref->src_box[0] = reinterpret_cast<std::uint64_t>(&g_ref->proxy);
    g_ref->src_box[1] = (static_cast<std::uint64_t>(kFrgPriority) << 52) | mgr;
    g_ref->src_field = reinterpret_cast<std::uint64_t>(g_ref->src_box);
    g_ref->box[0] = g_ref->box[1] = 0;
    g_ref->field = reinterpret_cast<std::uint64_t>(g_ref->box);
    const bool ok = CallRef(g_base + kRefCopy, &g_ref->field, &g_ref->src_field);
    const bool dtor = CallStr(g_base + kStrDtor, &g_ref->proxy.str, nullptr);  // the manager copied the String (refcounted)
    std::memset(&g_ref->proxy, 0, sizeof(g_ref->proxy));
    g_ref->src_box[0] = g_ref->src_box[1] = 0;
    if (!ok || !dtor) {
        *hard = true;
        return std::snprintf(why, cap, "the StreamingRef copy %s", ok ? "worked, the String dtor FAULTED" : "FAULTED"), false;
    }
    if (!g_ref->box[0]) return std::snprintf(why, cap, "the manager did not register the reference"), false;
    g_frg_held = true;
    g_frg_res = 0;
    return true;
}

// The loaded object (0: not yet), and the box's flags for the log.
std::uintptr_t FrgLoaded(std::uint64_t* flags) {
    std::uint64_t blk[2] = {};
    if (!g_ref || !g_frg_held || !mem::Read(reinterpret_cast<std::uintptr_t>(g_ref->box), blk, sizeof(blk))) return 0;
    if (flags) *flags = blk[1];
    const bool loaded = blk[0] && static_cast<std::int8_t>(static_cast<std::uint8_t>(blk[1] >> 52)) < 0;
    return loaded ? mem::Q(blk[0] + 0x20) : 0;
}

// Releases our reference (unload request, unregister). false: the call faulted (the line goes off).
bool FrgRelease() {
    if (!g_frg_held || !g_ref) return true;
    const bool ok = CallRef(g_base + kRefRelease, &g_ref->field, nullptr);
    g_ref->box[0] = g_ref->box[1] = 0;
    g_frg_held = false;
    g_frg_res = 0;
    if (!ok) g_frg_ok = false, g_frg_off = "the StreamingRef release FAULTED";
    return ok;
}

bool Hook(std::uintptr_t rva, void* detour, void** orig, const char** why) {
    void* const at = reinterpret_cast<void*>(g_base + rva);
    const MH_STATUS s = MH_CreateHook(at, detour, orig);
    const MH_STATUS e = s == MH_OK ? MH_EnableHook(at) : s;
    if (e != MH_OK) {
        if (s == MH_OK) MH_RemoveHook(at);
        *why = MH_StatusToString(e);
        return false;
    }
    return true;
}

void InstallHooks() {
    g_base = mem::Base();
    const std::uintptr_t b = g_base;
    // on foot
    const char* why = nullptr;
    if (!mem::CodeMatches(b + kToEnqueue, "48 81 C1 00 45 00 00 E9") || mem::RipTarget(b + kToEnqueue + 7, 1, 5) != b + kEnqueue)
        why = "the player's enqueue 0x1427352E0 differs";
    else if (!mem::CodeMatches(b + kEnqueue, kEnqueueSig)) why = "the locked enqueue 0x1426A6330 differs";
    else if (!mem::CodeMatches(b + kShoutSite, kShoutSiteSig) || mem::RipTarget(b + kShoutCall, 1, 5) != b + kToEnqueue)
        why = "the shout handler's enqueue call at 0x1428C54C8 differs";
    else if (!TableOk(kTblOnFoot, R::kOnFoot, 4) || !TableOk(kTblOnFootAlt, R::kOnFootAlt, 4) || !TableOk(kTblGesture, R::kGesture, 12))
        why = "the shout handler's situation tables differ";
    g_dev_ok = !why && mem::CodeMatches(b + kVoiceCheck, "48 81 C1 00 45 00 00 E9") && mem::RipTarget(b + kVoiceCheck + 7, 1, 5) == b + 0x26A0B70 &&
               mem::CodeMatches(b + 0x26A0B70, "48 8B 49 28 E9");
    if (!why) {
        g_foot_ret = b + kShoutRet;
        g_foot_hooked = Hook(kEnqueue, reinterpret_cast<void*>(&H_Enq), reinterpret_cast<void**>(&o_enq), &why);
    }
    g_foot_off = why ? why : "";
    if (why) Log("[hey] the shout on foot is NOT watched: %s (this player's call is not sent)", why);
    // on a zipline
    why = nullptr;
    if (!mem::CodeMatches(b + kToZip, "48 81 C1 00 45 00 00 E9") || mem::RipTarget(b + kToZip + 7, 1, 5) != b + kZipEnqueue)
        why = "the player's enqueue 0x142735300 differs";
    else if (!mem::CodeMatches(b + kZipEnqueue, kZipEnqueueSig)) why = "the enqueue 0x1426A63C0 differs";
    else if (!mem::CodeMatches(b + kZipSite, kZipSiteSig) || mem::RipTarget(b + kZipCall, 1, 5) != b + kToZip)
        why = "the zipline's shout call at 0x14285BED2 differs";
    if (!why) {
        g_zip_ret = b + kZipRet;
        g_zip_hooked = Hook(kZipEnqueue, reinterpret_cast<void*>(&H_Zip), reinterpret_cast<void**>(&o_zip), &why);
    }
    g_zip_off = why ? why : "";
    if (why) Log("[hey] the shout on a zipline is NOT watched: %s", why);
    FrgCheck();
}

// ---------------------------------------------------------------- the sender
std::uint32_t g_seq = 0;
double g_last_send = -1e18;
unsigned g_shouts = 0, g_dev_shouts = 0, g_not_queued = 0, g_not_local = 0, g_sent = 0, g_gap = 0, g_no_peer = 0, g_unsent = 0;

// the receiver
R::Rx g_rx_state;
unsigned g_rx = 0, g_rx_bad = 0, g_played = 0, g_not_played = 0, g_v[R::kVerdicts] = {};
// A shout not played here because voice_sync=1 on both games: 2.5 s later the log says whether the partner's talk (STS1) did play
// one of that situation's sentences from his body (within 3 s either side of the HEY1), so the shout is heard once, not never.
struct VsCheck {
    bool on = false;
    std::uint32_t seq = 0, hash = 0;
    double rx_ms = 0;
} g_vs;
unsigned g_vs_heard = 0, g_vs_missed = 0;
constexpr double kVsWaitMs = 2500.0, kVsWindowMs = 3000.0;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
const char* PartnerRole() { return g_role == 1 ? "guest" : "host"; }
bool LocalIsSam() { return selfvoice::IsSamCharacter(selfvoice::Character()); }

double DistM(game::Entity* a, game::Entity* b) {
    game::WorldTransform x{}, y{};
    if (!a || !b || !game::TryGetTransform(a, &x) || !game::TryGetTransform(b, &y)) return -1;
    const double dx = x.pos.x - y.pos.x, dy = x.pos.y - y.pos.y, dz = x.pos.z - y.pos.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void OnLocalShout(const Shot& s, const pvoice::Frame& f, double now) {
    const std::uintptr_t player = s.mgr >= kVoiceMgr ? s.mgr - kVoiceMgr : 0;
    const R::Path path = R::PathOf(s.hash);
    if (!f.local || player != reinterpret_cast<std::uintptr_t>(f.local)) {
        ++g_not_local;
        Log("[hey] %s: a shout (situation 0x%08X, %s) queued for %p, not this game's Sam %p: not sent", RoleName(), s.hash, SiteText(s.site),
            reinterpret_cast<void*>(player), f.local);
        return;
    }
    if (!s.ok) {
        ++g_not_queued;
        Log("[hey] %s: this player's shout (%s, situation 0x%08X) was not queued by the game (a line of his was playing): not sent", RoleName(),
            SiteText(s.site), s.hash);
        return;
    }
    const bool dev = s.site == kSiteDev;
    ++g_shouts;
    g_dev_shouts += dev ? 1u : 0u;
    const bool own_sam = LocalIsSam(), sam = own_sam || g_force_sam;
    Log("[hey] %s: this player's shout #%u: %s (%s), situation 0x%08X (%d of its table), queued by the game%s", RoleName(), g_shouts, R::PathText(path),
        SiteText(s.site), s.hash, R::IndexOf(s.hash),
        own_sam ? "" : sam ? "; this player is not Sam: sent as Sam (test, hey 2 1)"
                           : "; this player is not Sam (the partner plays Fragile's line when it draws her porter suit, else nothing)");
    if (!R::KnownShout(s.hash)) {
        ++g_unsent;
        Log("[hey] %s: shout #%u NOT sent: situation 0x%08X is not a shout this build knows", RoleName(), g_shouts, s.hash);
        return;
    }
    if (!scene::PeerTakesHey()) {
        ++g_no_peer;
        Log("[hey] %s: shout #%u NOT sent: the partner does not take HEY1 (kCap2Hey; an older build, its hey_relay=0 or no link)", RoleName(), g_shouts);
        return;
    }
    if (!R::SendAllowed(g_last_send, now)) {
        ++g_gap;
        Log("[hey] %s: shout #%u not sent: the last went %.1f s ago (one per 2 s)", RoleName(), g_shouts, (now - g_last_send) / 1000.0);
        return;
    }
    R::HeyMsg m;
    // kVoiceSync: this game's STS1 carries the shout as a Sam line (voice_sync=1 and this player really is Sam; a Fragile guest's
    // STS1 carries no Sam lines, so a test send as Sam does not say it)
    m.flags = R::FlagsOf(g_role == 1, sam, g_voice_sync && own_sam, dev);
    m.seq = ++g_seq;
    m.hash = s.hash;
    m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(s.ms));
    std::uint8_t b[R::kSize];
    const std::size_t n = R::Encode(m, b, sizeof(b));
    if (!n || !link::SendCombat(b, n)) {
        ++g_unsent;
        Log("[hey] %s: shout #%u NOT sent (%s)", RoleName(), g_shouts, n ? "the link's channel 6 refused it" : "it does not encode");
        return;
    }
    ++g_sent;
    g_last_send = now;
    Log("[hey] %s: sent #%u (seq %u): the shout 0x%08X, flags 0x%X (Sam %d, voice_sync %d, dev %d), %.0f ms after the game queued it", RoleName(), g_sent,
        m.seq, m.hash, m.flags, sam ? 1 : 0, (m.flags & R::kVoiceSync) ? 1 : 0, dev ? 1 : 0, link::NowMsPrecise() - s.ms);
}

void DrainShots(const pvoice::Frame& f, double now) {
    const std::uint32_t w = g_wr.load(std::memory_order_acquire);
    if (w - g_rd > kRing) {
        g_lost += w - g_rd - kRing;
        Log("[hey] %s: %u shout record(s) overwritten before the game thread read them", RoleName(), w - g_rd - kRing);
        g_rd = w - kRing;
    }
    for (; g_rd != w; ++g_rd) {
        Shot& s = g_ring[g_rd % kRing];
        if (s.ready.load(std::memory_order_acquire) != g_rd + 1) break;  // still being written: the next tick
        Shot c;
        c.hash = s.hash, c.mgr = s.mgr, c.ms = s.ms, c.ok = s.ok, c.site = s.site;
        OnLocalShout(c, f, now);
    }
}

// ---------------------------------------------------------------- the receiver
void OnHey(const R::HeyMsg& m, std::uint32_t gen, const pvoice::Frame& f, double now) {
    ++g_rx;
    const double delay = R::SameClockDelayMs(m.sender_ms, static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise())));
    const bool fragile = realbody::SlotIsFragileSuit(realbody::GearSlot::partner);  // this game's own view of the partner body
    const R::Verdict v = R::Decide(g_rx_state, m, gen, pvoice::Enabled(), fragile, now);
    ++g_v[static_cast<int>(v)];
    char when[48];
    if (delay >= 0) std::snprintf(when, sizeof(when), "%.0f ms after the shout", delay);
    else std::snprintf(when, sizeof(when), "the shout's time unknown here");
    if (v == R::Verdict::voice_sync) g_vs.on = true, g_vs.seq = m.seq, g_vs.hash = m.hash, g_vs.rx_ms = now;
    if (v == R::Verdict::fragile) {
        // Round 45 (the user's decision (d)): Fragile's own line from her body, loaded on demand (FrgTick plays it once it is there)
        const bool queued = g_frg_ok && R::LineWant(g_line, m.seq, now);
        if (queued) g_frg_sender_ms = m.sender_ms, g_frg_flags = m.flags;
        else ++g_not_played, ++g_frg_not_played;
        Log("[hey] %s: rx #%u from the %s (seq %u): shout 0x%08X (%s)%s, %s: %s%s", RoleName(), g_rx, PartnerRole(), m.seq, m.hash,
            R::PathText(R::PathOf(m.hash)), (m.flags & R::kDev) ? " (the dev op)" : "", when, R::VerdictText(v),
            !queued ? (g_frg_ok ? "; NOT played: Fragile's line is off for this session (its loads failed)" : "; NOT played: Fragile's line is off (its byte checks or a call)")
            : g_line.phase == R::LinePhase::ready ? "; held: plays now"
                                                  : "; loading it");
        return;
    }
    if (v != R::Verdict::play) {
        Log("[hey] %s: rx #%u from the %s (seq %u): shout 0x%08X (%s)%s, %s: %s", RoleName(), g_rx, PartnerRole(), m.seq, m.hash, R::PathText(R::PathOf(m.hash)),
            (m.flags & R::kDev) ? " (the dev op)" : "", when, R::VerdictText(v));
        return;
    }
    char why[160];
    std::uintptr_t sentence = 0;
    const int r = pvoice::PlaySituation(f, m.hash, m.seq, now, &sentence, why, sizeof(why));
    const double after = R::SameClockDelayMs(m.sender_ms, static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise())));
    if (r != 1) {
        ++g_not_played;
        Log("[hey] %s: the %s's shout (seq %u, situation 0x%08X, %s) NOT played: %s", RoleName(), PartnerRole(), m.seq, m.hash,
            R::PathText(R::PathOf(m.hash)), why);
        return;
    }
    ++g_played;
    const double from_body = DistM(f.emitter, f.body), from_sam = DistM(f.emitter, f.local);
    Log("[hey] %s: the %s's shout (seq %u, situation 0x%08X, %s%s) played from the partner body: %s, sentence %p on the talking entity %p "
        "(%.2f m from the partner body's root, %.1f m from Sam); %.0f ms after the shout",
        RoleName(), PartnerRole(), m.seq, m.hash, R::PathText(R::PathOf(m.hash)), (m.flags & R::kDev) ? ", the dev op" : "", why,
        reinterpret_cast<void*>(sentence), f.emitter, from_body, from_sam, after);
}

void CheckVoiceSync(const pvoice::Frame& f, double now) {
    if (!g_vs.on || now - g_vs.rx_ms < kVsWaitMs) return;
    g_vs.on = false;
    double ms = 0;
    std::uintptr_t sentence = 0;
    const bool any = pvoice::LastPartnerLine(&ms, &sentence);
    const bool in_time = any && ms >= g_vs.rx_ms - kVsWindowMs && ms <= g_vs.rx_ms + kVsWindowMs;
    const int has = in_time ? pvoice::SituationHas(f.local, g_vs.hash, sentence) : -1;
    if (in_time && has == 1) {
        ++g_vs_heard;
        Log("[hey] %s: the %s's shout (seq %u, situation 0x%08X) was heard once, as the partner's talk (STS1): the partner line %p played %.0f ms %s the HEY1",
            RoleName(), PartnerRole(), g_vs.seq, g_vs.hash, reinterpret_cast<void*>(sentence), std::fabs(ms - g_vs.rx_ms), ms <= g_vs.rx_ms ? "before" : "after");
        return;
    }
    ++g_vs_missed;
    Log("[hey] %s: the %s's shout (seq %u, situation 0x%08X) was NOT heard as the partner's talk (STS1): %s", RoleName(), PartnerRole(), g_vs.seq, g_vs.hash,
        !in_time ? "no partner line played within 3 s of the HEY1" : has == 0 ? "the partner line then was another situation's" : "its situation is not resident here");
}

// Round 45: Fragile's line: load on demand, play the waiting call, hold kHoldMs after the last play, release.
void FrgTick(const pvoice::Frame& f, double now) {
    if (g_line.phase == R::LinePhase::idle && !g_line.want) return;
    bool loaded = false;
    if (g_line.phase == R::LinePhase::loading) {
        std::uint64_t flags = 0;
        const std::uintptr_t res = FrgLoaded(&flags);
        if (res) {
            std::uint8_t guid[16] = {};
            const bool is_sentence = mem::RttiOf(res) == g_base + kRttiSentence;
            const bool same = is_sentence && mem::Read(res + 8, guid, 16) && R::IsFragileHey(guid);
            if (!same) {
                const char* rn = mem::RttiName(mem::RttiOf(res));
                const bool rel = FrgRelease();
                R::LineFailed(g_line, !rel);
                ++g_not_played, ++g_frg_not_played;
                Log("[hey] %s: Fragile's line: the loaded object %p is %s%s: released%s; the %s's call (seq %u) is NOT played", RoleName(), reinterpret_cast<void*>(res),
                    is_sentence ? "a SentenceResource with another GUID" : "a ", is_sentence ? "" : (rn ? rn : "?"), rel ? "" : " (the release FAULTED: off)",
                    PartnerRole(), g_line.want_seq);
                return;
            }
            g_frg_res = res;
            loaded = true;
            std::uint8_t show = 0;
            mem::Rd(res + 0x28, show);
            Log("[hey] %s: Fragile's line \"Hey Sam.\" loaded after %.2f s: SentenceResource %p (%s, GUID e2369193-9b86-eb43-9d75-4de548a3ce94, "
                "ShowSubtitles %u, text %s; box flags 0x%016llX)",
                RoleName(), (now - g_line.load_ms) / 1000.0, reinterpret_cast<void*>(res), R::kFragileHeyCore, show, mem::Q(res + 0x40) ? "yes" : "no",
                static_cast<unsigned long long>(flags));
        }
    }
    const std::uint32_t seq = g_line.want_seq;
    const double want_ms = g_line.want_ms;
    const R::LineAct a = R::LineStep(g_line, loaded, now);
    switch (a) {
        case R::LineAct::none: return;
        case R::LineAct::load: {
            char why[128] = {};
            bool hard = false;
            if (!FrgAsk(f.local, &hard, why, sizeof(why))) {
                FrgRelease();
                R::LineFailed(g_line, hard);
                if (hard) g_frg_ok = false, g_frg_off = "a load call FAULTED";
                ++g_not_played, ++g_frg_not_played;
                Log("[hey] %s: Fragile's line: the load FAILED: %s; the %s's call (seq %u) is NOT played%s", RoleName(), why, PartnerRole(), seq,
                    g_line.phase == R::LinePhase::off ? " (the line is off for this session)" : "");
                return;
            }
            Log("[hey] %s: Fragile's line: loading \"Hey Sam.\" for the %s's call (seq %u): StreamingRef {%s, e2369193-9b86-eb43-9d75-4de548a3ce94} "
                "registered (load %u)",
                RoleName(), PartnerRole(), seq, R::kFragileHeyCore, g_line.loads);
            return;
        }
        case R::LineAct::timeout: {
            std::uint64_t flags = 0;
            FrgLoaded(&flags);
            const bool rel = FrgRelease();
            if (!rel) R::LineFailed(g_line, true);
            ++g_not_played, ++g_frg_not_played;
            Log("[hey] %s: Fragile's line did NOT load within %.0f s (box flags 0x%016llX): released%s; the %s's call (seq %u) is NOT played%s", RoleName(),
                R::kLoadTimeoutMs / 1000.0, static_cast<unsigned long long>(flags), rel ? "" : " (the release FAULTED)", PartnerRole(), seq,
                g_line.phase == R::LinePhase::off ? " (the line is off for this session)" : "");
            return;
        }
        case R::LineAct::late:
            ++g_not_played, ++g_frg_not_played;
            Log("[hey] %s: Fragile's line: the %s's call (seq %u) waited %.1f s for the load: NOT played (too late for the call)", RoleName(), PartnerRole(), seq,
                (now - want_ms) / 1000.0);
            return;
        case R::LineAct::release: {
            const bool rel = FrgRelease();
            if (!rel) R::LineFailed(g_line, true);
            Log("[hey] %s: Fragile's line released %.0f s after its last play%s (played %u, loads %u, releases %u)", RoleName(), R::kHoldMs / 1000.0,
                rel ? "" : ": the release FAULTED (the line is off for this session)", g_line.plays, g_line.loads, g_line.releases);
            return;
        }
        case R::LineAct::play: break;
    }
    // play: only while this game still draws her porter suit (never her line from another body, never Sam's voice from hers)
    char why[160] = {};
    int r = 0;
    if (!realbody::SlotIsFragileSuit(realbody::GearSlot::partner)) std::snprintf(why, sizeof(why), "the partner body is no longer Fragile's porter suit");
    else r = pvoice::PlaySentenceRes(f, g_frg_res, seq, now, "partner shout (Fragile's line)", why, sizeof(why));
    R::LinePlayed(g_line, r == 1);
    const double after = R::SameClockDelayMs(g_frg_sender_ms, static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise())));
    if (r != 1) {
        ++g_not_played, ++g_frg_not_played;
        Log("[hey] %s: the %s's shout (seq %u) as Fragile's line \"Hey Sam.\" NOT played: %s", RoleName(), PartnerRole(), seq, why);
        return;
    }
    ++g_played, ++g_frg_played;
    const double from_body = DistM(f.emitter, f.body), from_sam = DistM(f.emitter, f.local);
    Log("[hey] %s: the %s's shout (seq %u%s) played as Fragile's line \"Hey Sam.\" from the partner body: %s, sentence %p on the talking entity %p "
        "(%.2f m from the partner body's root, %.1f m from Sam); %.0f ms after the shout (Fragile plays %u)",
        RoleName(), PartnerRole(), seq, (g_frg_flags & R::kDev) ? ", the dev op" : "", why, reinterpret_cast<void*>(g_frg_res), f.emitter, from_body, from_sam,
        after, g_frg_played);
}

// ---------------------------------------------------------------- the dev op
bool CallDev(std::uintptr_t player, VoiceRequest* req, std::uint8_t* ok, std::uint8_t* queued) {
    __try {
        *ok = reinterpret_cast<std::uint8_t (*)(std::uintptr_t, VoiceRequest*)>(g_base + kVoiceCheck)(player, req);
        if (*ok) *queued = reinterpret_cast<std::uint8_t (*)(std::uintptr_t, VoiceRequest*, std::uint8_t)>(g_base + kToEnqueue)(player, req, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool DevShout(int n, char* msg, std::size_t cap) {
    if (!g_on) return std::snprintf(msg, cap, "hey: %s", R::GateText(g_gate)), false;
    const char* no = !dev::Enabled() ? "dev tools are off (dev_tools=1 or a hidden run)"
                     : dev::RealSaveRefusal() ? "this game's saves are not redirected (never on a real save)"
                     : !g_dev_ok ? "the shout path's byte checks failed"
                                 : nullptr;
    if (no) {
        Log("[hey] %s: dev: shout refused: %s", RoleName(), no);
        return std::snprintf(msg, cap, "hey 1: %s", no), false;
    }
    game::Entity* local = nullptr;
    if (!game::TryGetLocalPlayer(&local) || !local) return std::snprintf(msg, cap, "hey 1: Sam is not there"), false;
    const std::uintptr_t player = reinterpret_cast<std::uintptr_t>(local);
    const char* tn = mem::RttiName(mem::RttiOf(player));
    if (!tn || std::strcmp(tn, "DSPlayerEntity") != 0) return std::snprintf(msg, cap, "hey 1: the local player is a %s", tn ? tn : "?"), false;
    if (n < 0 || n > 3) n = 0;
    float f0 = 0;
    mem::Rd(g_base + kShoutF0, f0);
    if (!std::isfinite(f0)) f0 = 0;
    VoiceRequest req{R::kOnFoot[n], -1, 0, {}, f0, 0.0f};
    std::uint8_t ok = 0, queued = 0;
    if (!CallDev(player, &req, &ok, &queued)) {
        g_dev_ok = false;
        Log("[hey] %s: dev: the game's voice enqueue FAULTED: the dev shout is off for this session", RoleName());
        return std::snprintf(msg, cap, "hey 1: faulted"), false;
    }
    Log("[hey] %s: dev: Sam shouts situation 0x%08X (the on-foot call %d) through the game's enqueue: check %u, queued %u", RoleName(), req.hash, n, ok, queued);
    Note(req.hash, reinterpret_cast<void*>(player + kVoiceMgr), static_cast<std::uint8_t>(ok && queued), kSiteDev);
    return std::snprintf(msg, cap, "dev shout 0x%08X: check %u, queued %u", req.hash, ok, queued), ok && queued;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.hey_relay);
    g_on = g_gate == R::Gate::on;
    g_voice_sync = cfg.voice_sync;
    if (g_role == 0) return;
    if (g_on) InstallHooks();
    Log("[hey] %s: the Hey relay %s; this player's shout watched: on foot %s, on a zipline %s; voice_sync=%d%s", RoleName(), R::GateText(g_gate),
        g_foot_hooked ? "yes" : "no", g_zip_hooked ? "yes" : "no", g_voice_sync ? 1 : 0,
        g_voice_sync ? " (a partner with voice_sync=1 too plays the shout as its STS1 talk, not twice)" : "");
}

bool Takes() noexcept { return g_on; }
bool EnqueueHooked() noexcept { return g_foot_hooked; }

void Tick(const pvoice::Frame& f, double now_ms) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    DrainShots(f, now_ms);
    CheckVoiceSync(f, now_ms);
    FrgTick(f, now_ms);
    std::uint8_t b[link::kHeyMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopHey(b, sizeof(b), n, gen)) {
        R::HeyMsg m;
        if (!R::Decode(b, n, m)) {
            ++g_rx_bad;
            Log("[hey] %s: rx: a bad HEY1 (%zu B) dropped", RoleName(), n);
            continue;
        }
        OnHey(m, gen, f, now_ms);
    }
    if (g_line.want) FrgTick(f, now_ms);  // a Fragile call just queued: load it (or play it when held) this tick
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 1) return DevShout(static_cast<int>(v[1]), msg, cap);
    if (op == 2) {  // test only: a partner who is not Sam is never played; this sends her shouts as Sam's to test the path
        if (!dev::Enabled() || dev::RealSaveRefusal()) return std::snprintf(msg, cap, "hey 2: dev tools and redirected saves only"), false;
        g_force_sam = v[1] != 0;
        Log("[hey] %s: test: this player's shouts are sent %s", RoleName(), g_force_sam ? "as Sam's (hey 2 1)" : "as this player's character's (hey 2 0)");
        return std::snprintf(msg, cap, "hey: sent as Sam %s", g_force_sam ? "on" : "off"), true;
    }
    if (op != 0) return std::snprintf(msg, cap, "hey: 0 status (log), 1 [n] a dev shout, 2 <0|1> test: send as Sam (sandbox only)"), false;
    std::uint64_t rx = 0, dropped = 0;
    link::HeyCounts(&rx, &dropped);
    Log("[hey] status (%s): %s; partner takes HEY1: %s; watched: on foot %s%s%s, on a zipline %s%s%s; this player Sam: %s%s; sender: %u shout(s) (%u dev), "
        "%u not queued by the game, %u not this game's Sam, %u sent, %u held by the 2 s gap, %u without a partner, %u not sent, %u record(s) lost; "
        "receiver: %u rx, %u bad, %u played, %u not played (a gate or the game), %u duplicate, %u unknown, %u not Sam, %u voice_sync (%u heard as the talk, %u not), %u rate; "
        "Fragile's line: %s%s%s, %u call(s), %u played, %u not played, loads %u, fails %u, late %u, releases %u, %s; "
        "link: %llu HEY1 received, %llu dropped",
        RoleName(), R::GateText(g_gate), scene::PeerTakesHey() ? "yes" : "no", g_foot_hooked ? "yes" : "no", g_foot_off[0] ? " - " : "", g_foot_off,
        g_zip_hooked ? "yes" : "no", g_zip_off[0] ? " - " : "", g_zip_off, LocalIsSam() ? "yes" : "no", g_force_sam ? " (sent as Sam: test)" : "", g_shouts, g_dev_shouts, g_not_queued, g_not_local,
        g_sent, g_gap, g_no_peer, g_unsent, g_lost, g_rx, g_rx_bad, g_played, g_not_played, g_v[static_cast<int>(R::Verdict::dup)],
        g_v[static_cast<int>(R::Verdict::unknown)], g_v[static_cast<int>(R::Verdict::not_sam)], g_v[static_cast<int>(R::Verdict::voice_sync)],
        g_vs_heard, g_vs_missed, g_v[static_cast<int>(R::Verdict::rate)], g_frg_ok ? "on" : "OFF", g_frg_off[0] ? " - " : "", g_frg_off,
        g_v[static_cast<int>(R::Verdict::fragile)], g_frg_played, g_frg_not_played, g_line.loads, g_line.fails, g_line.late, g_line.releases,
        g_frg_held ? "held" : "not held", static_cast<unsigned long long>(rx), static_cast<unsigned long long>(dropped));
    return std::snprintf(msg, cap, "hey: %u shout(s), %u sent, %u received, %u played", g_shouts, g_sent, g_rx, g_played), true;
}

}  // namespace st::hey
