// Round 32 B: the cutscene presence and the P1 / P2 / P3 probes. See scene_sync.hpp and docs/real-partner-body.md section 44.
#include "scene_sync.hpp"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_session.hpp"
#include "cut_follow.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "overlay/overlay_input.hpp"
#include "partner_source.hpp"
#include "player_sync.hpp"
#include "real_body.hpp"
#include "rescue_rules.hpp"
#include "ride_together.hpp"
#include "scene_rules.hpp"
#include "boss_puppet.hpp"
#include "boss_sync.hpp"
#include "shot_sync.hpp"
#include "shot_wire.hpp"
#include "story_catalogue.hpp"
#include "story_jump.hpp"
#include "story_state.hpp"

#pragma intrinsic(_ReturnAddress)

namespace st::scene {
namespace {
namespace mem = partner::mem;
namespace R = scenerules;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// "; cut cs02_s00400" when the root SequenceResource GUID is in the story catalogue (tools/testenv/cutscenes.txt), else empty.
void CutTag(const std::uint8_t* guid, char* out, std::size_t cap) noexcept {
    const char* n = storycat::CutName(guid);
    if (n) std::snprintf(out, cap, "; cut %s", n);
    else if (cap) out[0] = 0;
}

// ---------------------------------------------------------------- game addresses (ds.exe, Director's Cut)
// The sequence a player is bound to (design section 4; [V] from the code below, the offsets proven by the byte checks):
// Entity::IsBoundToSequence 0x142381700 takes the entity's CRITICAL_SECTION at +0x288 (TryEnterCriticalSection, else
// EnterCriticalSection: the IAT slots 0x143B3A578 / 0x143B3A588), looks the SequenceComponent up in the component table at
// +0x90 (0x1422B2A60 with the type 0x144B67BC0) and reports component +0x50 (the Sequence) non-zero. The lookup is a pure
// binary search: table +0x08 the components, +0x10 the count (i32), +0x18 the sorted keys (i16); the type is {u16 key,
// u16 range}; a hit when (u16)(keys[i] - key) <= range. It is replicated here with reads under the same lock (no game call).
constexpr std::uintptr_t kIsBound = 0x142381700;
constexpr std::uintptr_t kLookup = 0x1422B2A60;
constexpr std::uintptr_t kLookupTail = 0x1422B2AD0;  // the range check and the component load
constexpr std::uintptr_t kSeqType = 0x144B67BC0;
constexpr std::uintptr_t kEntityLock = 0x288, kEntityComponents = 0x90, kCompSequence = 0x50;
// GetSequenceCurrentFrameNumber 0x1424D07C0 (component +0x50, then +0x378); Sequence::Update at 0x1424AEF74 reads the frame
// +0x378 and the stop frame +0x33C. SetEndState 0x1424C1110 finds the root (+0x450 the parent link, the parent at link - 0x20)
// and reads its resource through the StreamingRef at root +0x58 (0x141DDE990: P = [ref], L = [P], loaded when bit 59 of
// [P+8], the resource [L+0x20]; replicated with reads, its refcount inc / dec is net zero). The GUID at resource +8 [R].
constexpr std::uintptr_t kFrameGetter = 0x1424D07C0;
constexpr std::uintptr_t kSeqUpdateFrame = 0x1424AEF74;
constexpr std::uintptr_t kSetEndState = 0x1424C1110;
constexpr std::uintptr_t kStreamRef = 0x141DDE990;
constexpr std::uintptr_t kSeqFrame = 0x378, kSeqStop = 0x33C, kSeqParent = 0x450, kSeqRef = 0x58, kResGuid = 8;
// IsRootVisible 0x1426A0DE0: cmp dword [scene-hide counter], 0 (real_body.cpp's check, the same bytes).
constexpr std::uintptr_t kIsRootVisible = 0x1426A0DE0;
// The cutscene pause (the pause / skip research [D], scratchpad round32/r-pause-skip.md): the UI globals *0x147C00128 (its
// getter 0x1430125A0 creates or asserts on null, so never called: read directly), DemoPause = UIG +0x298 (getter 0x143102670),
// the skip state = UIG +0x2B0 (getter 0x1432764F0). DSUIDemoPauseMenuFunction's vtable 0x143E6B060: slot 3 OnOpen
// 0x1431105E0, slot 5 OnClose 0x14310FFB0 (it clears DemoPause +0x29 at its end). The open request 0x143112570(DemoPause,
// mode) stores the mode at +0x28 and pushes the page; the SkipMenu actions OnContinue 0x1432778D0 (skip flags &= ~1) and OnSkip
// 0x14327B090 (skip flags |= 2). 0x147BE630A: the skip confirm byte (the fade end at 0x14310F776 sets it and calls PageFinished).
// The sequence seek-all 0x1424AE820(seq, frame) is what the skip runs.
constexpr std::uintptr_t kUigGlobal = 0x147C00128;
constexpr std::uintptr_t kUigCheck = 0x1430125B9;  // in the getter: mov rax, [UIG]; test; jnz
constexpr std::uintptr_t kUigGetter = 0x1430125A0;
constexpr std::uintptr_t kGetDemoPause = 0x143102670;
constexpr std::uintptr_t kGetSkipState = 0x1432764F0;
constexpr std::uintptr_t kDemoPauseVt = 0x143E6B060;
constexpr std::uintptr_t kPauseOpen = 0x143112570;
constexpr std::uintptr_t kOnContinue = 0x1432778D0;
constexpr std::uintptr_t kOnSkip = 0x14327B090;
constexpr std::uintptr_t kOnOpen = 0x1431105E0, kOnOpenTail = 0x14311061D;
constexpr std::uintptr_t kOnClose = 0x14310FFB0, kOnCloseTail = 0x14310FFE6;
constexpr std::uintptr_t kSeekAll = 0x1424AE820;
constexpr std::uintptr_t kSkipConfirm = 0x14310F776;  // mov rcx, [menu sys]; mov byte [0x147BE630A], 1; ...; jmp PageFinished
constexpr std::uintptr_t kSkipByte = 0x147BE630A;
constexpr std::uintptr_t kMenuSysGlobal = 0x1457965F8;
constexpr std::uintptr_t kPageFinished = 0x141B1EB60;
constexpr std::uintptr_t kUigDemoPause = 0x298, kUigSkipState = 0x2B0;
// Stage E (design section 7): the area manager *0x147AE90E8 (+0x48 the area, +0xA8 valid: game::ReadArea through the checked
// GetCurrentArea fast path). Its pending change +0x4C: RequestSwitchArea 0x1432C6B80 (RequestAreaChange 0x1426368A0 calls it
// with the global, then sets DSGameState AreaChanging) compares the target with +0x48 and stores it at +0x4C; 0xFFFF while
// none is pending (the story jump tools' runs).
constexpr std::uintptr_t kAreaMgrGlobal = 0x147AE90E8;
constexpr std::uintptr_t kRequestAreaGlobalLoad = 0x1426368B4;  // mov rax, [0x147AE90E8]
constexpr std::uintptr_t kAreaMgrPending = 0x4C;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// The sequence reads (the presence's GUID, bound, frame).
constexpr Site kDetectSites[] = {
    {kIsBound, "48 89 5C 24 10 57 48 83 EC 20 48 8D 99 88 02 00 00 48 8B F9 48 8B CB FF 15 ?? ?? ?? ?? 85 C0 75 09 48 8B CB FF 15 ?? ?? ?? ?? "
               "48 8D 8F 90 00 00 00 48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 75 05 40 32 FF EB 09 48 83 78 50 00",
     "Entity::IsBoundToSequence"},
    {kLookup, "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 48 8B 59 18 4C 8B DA 48 63 41 10 48 8B F9", "component lookup"},
    {kLookupTail, "41 0F B7 00 66 41 2B 03 66 41 3B 43 02 77 21 48 8B 47 08 4C 2B C3 49 D1 F8 49 63 C8 48 8B 04 C8", "component lookup tail"},
    {kFrameGetter, "48 83 EC 28 48 85 C9 74 2C 48 81 C1 90 00 00 00 48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 14 48 8B 40 50 48 85 C0 74 0B 8B 80 78 03 00 00",
     "GetSequenceCurrentFrameNumber"},
    {kSeqUpdateFrame, "8B 87 78 03 00 00 8B 8F 3C 03 00 00", "Sequence::Update frame / stop frame"},
    {kSetEndState, "48 89 5C 24 18 55 56 57 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 38 48 8B 81 50 04 00 00 48 8B D9 48 85 C0 89 54 24 30 "
                   "8B F2 48 8D 48 E0 48 0F 44 CB 48 83 C1 58 E8 ?? ?? ?? ??",
     "Sequence::SetEndState (root, resource)"},
    {kStreamRef, "48 89 5C 24 20 57 48 83 EC 20 48 8B 01 33 C9 89 4C 24 30 48 89 74 24 40 48 8B 38 48 85 FF 74 33 48 8B 40 08 48 C1 E8 34 84 C0 79 27 48 8B 7F 20",
     "StreamingRef resource read"},
};
constexpr Site kHideSite = {kIsRootVisible, "48 83 B9 38 03 00 00 00 75 0C 83 3D ?? ?? ?? ?? 00 75 03 B0 01 C3 32 C0", "IsRootVisible"};
// The pause reads and calls (ops 2..4 and the hooks' state).
constexpr Site kUiSites[] = {
    {kUigCheck, "48 8B 05 ?? ?? ?? ?? 48 85 C0 75 1B", "UI globals getter"},
    {kGetDemoPause, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 80 98 02 00 00 48 83 C4 28 C3", "DemoPause getter"},
    {kGetSkipState, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 80 B0 02 00 00 48 83 C4 28 C3", "skip state getter"},
};
constexpr Site kOpenSite = {kPauseOpen, "48 89 5C 24 08 57 48 83 EC 20 0F B6 DA 48 8B F9 E8 ?? ?? ?? ?? 33 D2 48 8B C8 E8 ?? ?? ?? ?? 84 C0 75 2D 88 5F 28",
                            "DemoPause open request"};
constexpr Site kContinueSite = {kOnContinue, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 88 B0 02 00 00 80 61 20 FE 48 83 C4 28 C3", "SkipMenu OnContinue"};
constexpr Site kSkipSite = {kOnSkip, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 88 B0 02 00 00 80 49 20 02 E8 ?? ?? ?? ??", "SkipMenu OnSkip"};
constexpr Site kOnOpenSites[] = {
    {kOnOpen, "40 53 48 83 EC 20 48 8B D9 33 D2 B1 06 E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? C7 40 28 01 00 00 00", "DemoPause OnOpen"},
    {kOnOpenTail, "80 7B 28 03 0F 94 C1 88 48 21 E8 ?? ?? ?? ?? 80 7B 28 04 0F 94 C1 88 48 22", "DemoPause OnOpen (kind 3 / 4 flags)"},
};
constexpr Site kOnCloseSites[] = {
    {kOnClose, "40 53 48 83 EC 20 48 8B D9 B1 06 E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? C7 40 28 00 00 00 00", "DemoPause OnClose"},
    {kOnCloseTail, "C6 43 29 00", "DemoPause OnClose (+0x29 cleared)"},
};
constexpr Site kSeekSite = {kSeekAll, "40 53 55 56 57 41 54 41 57 48 83 EC 58 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 48 48 8B 99 B0 03 00 00",
                            "sequence seek-all"};
constexpr Site kConfirmSite = {kSkipConfirm, "48 8B 0D ?? ?? ?? ?? C6 05 ?? ?? ?? ?? 01 48 83 C4 28 E9 ?? ?? ?? ??", "skip confirm (630A + PageFinished)"};
constexpr Site kPageSite = {kPageFinished, "48 89 5C 24 08 57 48 83 EC 30 48 8B F9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ??", "menu page finished"};
constexpr Site kAreaSites[] = {
    {0x1432C6BCC, "66 3B 6E 48 0F 84 ?? ?? ?? ?? 0F B7 CD E8 ?? ?? ?? ??", "RequestSwitchArea: target vs +0x48"},
    {0x1432C6C13, "8B D3 66 89 6E 4C C1 EA 10 48 8B CE 66 33 D3 44 89 BE A0 00 00 00", "RequestSwitchArea: target -> +0x4C"},
};

// ---------------------------------------------------------------- state
struct Cfg {
    bool sync = true, hold = true, host_save = false, probes = false;
    bool pause_sync = true;  // session.ini cutscene_pause_sync (Stage C)
    int guest_skip = 1;      // session.ini cutscene_guest_skip: 0 never, 1 solo
    int role = 0;  // 1 host, 2 guest, 0 solo / echo
    bool stage_c = false;  // a host or guest of a host_save=1 session with cutscene_sync=1: the pause / skip detours go in
    bool story_warn = false;  // round 32 D: STORYTAG out and in (host_save=0, story_warn=1, a host or guest)
    bool section = false;       // round 32 E: section_follow=1 for a host or guest with cutscene_sync=1 (AREA out / in)
    bool section_hold = true;   // session.ini section_hold
    bool follow_area = true;    // round 33 S2: session.ini section_follow_area (0: the flashbacks only)
    bool cut_follow = false;    // round 33 S3: cut_follow=1 for a host or guest of a host_save=1 session with cutscene_sync=1 (CUTPLAN)
    bool intro_link = false;    // round 34: section_intro_link=1 for a guest of a host_save=1 session with section follow on
    bool rescue = false;        // round 35 S0: section_rescue=1 for a guest of a host_save=1 session with section follow on
} g_cfg;
bool g_installed = false;
bool g_detect_ok = false;  // the sequence reads
bool g_hide_ok = false;
std::uintptr_t g_hide_counter = 0;
bool g_ui_ok = false;        // UIG, DemoPause, the skip state
bool g_open_ok = false, g_continue_ok = false, g_skip_ok = false, g_page_ok = false, g_byte_ok = false;
char g_detect_off[160] = {}, g_pause_off[160] = {};
bool g_pending_ok = false;  // Stage E: the area manager's pending area +0x4C (RequestSwitchArea's store, the global)
// Stage C (section 45): the detours that are in, and what they make possible.
bool g_hook_open = false, g_hook_close = false, g_hook_skip = false;
bool g_hook_seek = false;   // the seek-all detour (the probes' alone: hidden runs, dev_tools)
bool g_mirror_ok = false;   // the pause mirror: Stage C, cutscene_pause_sync=1, OnOpen / OnClose hooked, the open and OnContinue verified
bool g_skipctl_ok = false;  // the skip control: Stage C, OnSkip hooked
// Written by the game thread's tick, read by the detours (whatever thread the UI runs them on).
std::atomic<const char*> g_skip_refuse{nullptr};  // the guest's OnSkip is refused now, and why (nullptr: allowed)
std::atomic<bool> g_pause_open{false};           // our DemoPause is open (OnOpen .. OnClose)
constexpr std::uint16_t kPadStart = 0x0010;       // XINPUT_GAMEPAD_START

// ---------------------------------------------------------------- reads
int B(std::uintptr_t a) {
    std::uint8_t v = 0;
    return a && mem::Rd(a, v) ? v : -1;
}
std::uintptr_t Uig() { return g_ui_ok ? mem::Q(A(kUigGlobal)) : 0; }
std::uintptr_t DemoPause() {
    const std::uintptr_t u = Uig();
    return u ? mem::Q(u + kUigDemoPause) : 0;
}
std::uintptr_t SkipState() {
    const std::uintptr_t u = Uig();
    return u ? mem::Q(u + kUigSkipState) : 0;
}
int SkipByte() { return g_byte_ok ? B(A(kSkipByte)) : -1; }
unsigned long long Va(const void* ra) {
    const std::uintptr_t a = reinterpret_cast<std::uintptr_t>(ra);
    return mem::InImage(a) ? static_cast<unsigned long long>(a - mem::Base() + kImage) : static_cast<unsigned long long>(a);
}

// The entity's lock, guarded (a stale entity faults inside kernel32: seh_guard leaves that to this __except).
bool TryLock(std::uintptr_t cs) {
    __try {
        return TryEnterCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(cs)) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void Unlock(std::uintptr_t cs) {
    __try {
        LeaveCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(cs));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// 0x1422B2A60 replicated with reads (see above): 0 when none or unreadable. The type's {key, range} is filled at run time (the
// image holds 0xFFFF 0xFFFF there, which would match anything): read each time, refused while still 0xFFFF.
std::uintptr_t FindComponent(std::uintptr_t tbl) {
    std::uint16_t key = 0xFFFF, range = 0xFFFF;
    if (!mem::Rd(A(kSeqType), key) || !mem::Rd(A(kSeqType) + 2, range) || key == 0xFFFF) return 0;
    std::int32_t n = 0;
    const std::uintptr_t keys = mem::Q(tbl + 0x18), comps = mem::Q(tbl + 8);
    if (!keys || !comps || !mem::Rd(tbl + 0x10, n) || n <= 0 || n > 4096) return 0;
    std::int32_t lo = 0, count = n;
    while (count > 0) {  // lower_bound, signed 16-bit keys (cmp word / jge)
        const std::int32_t half = count >> 1;
        std::int16_t k = 0;
        if (!mem::Rd(keys + 2u * static_cast<std::uintptr_t>(lo + half), k)) return 0;
        if (k < static_cast<std::int16_t>(key)) {
            lo += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }
    if (lo >= n) return 0;
    std::uint16_t k = 0;
    if (!mem::Rd(keys + 2u * static_cast<std::uintptr_t>(lo), k) || static_cast<std::uint16_t>(k - key) > range) return 0;
    return mem::Q(comps + 8u * static_cast<std::uintptr_t>(lo));
}

struct Local {
    bool gs_ok = false;
    std::uint64_t cur = 0, req = 0;
    std::uint8_t kind = 0;
    bool seq_ok = false, bound = false;  // seq_ok: the lookup ran (the lock was free)
    std::uintptr_t seq = 0, root = 0, res = 0;
    int steps = 0;
    bool frame_ok = false;
    std::uint32_t frame = 0, stop = 0;
    std::uint8_t guid[16] = {};
    bool flags_ok = false;
    std::uint64_t flags = 0;
    bool hide_ok = false;
    std::int32_t scene_hide = 0;
    bool area_ok = false;
    std::uint16_t area = 0;
    bool self_shown = false;
};

void ReadSequence(std::uintptr_t sam, Local& l) {
    if (!g_detect_ok || !sam) return;
    std::uint8_t probe[sizeof(CRITICAL_SECTION)];
    if (!mem::Read(sam + kEntityLock, probe, sizeof(probe))) return;
    if (!TryLock(sam + kEntityLock)) return;  // held elsewhere this tick: the next one
    const std::uintptr_t comp = FindComponent(sam + kEntityComponents);
    const std::uintptr_t seq = comp ? mem::Q(comp + kCompSequence) : 0;
    Unlock(sam + kEntityLock);
    l.seq_ok = true;
    l.bound = seq != 0;
    l.seq = seq;
    if (!seq) return;
    l.frame_ok = mem::Rd(seq + kSeqFrame, l.frame) && mem::Rd(seq + kSeqStop, l.stop);
    std::uintptr_t root = seq;
    for (int i = 0; i < 8; ++i) {
        const std::uintptr_t p = mem::Q(root + kSeqParent);
        if (!p) break;
        root = p - 0x20;
        ++l.steps;
    }
    l.root = root;
    const std::uintptr_t p = mem::Q(root + kSeqRef);
    std::uint64_t fl = 0;
    const std::uintptr_t ld = p ? mem::Q(p) : 0;
    if (!ld || !mem::Rd(p + 8, fl) || !((fl >> 59) & 1)) return;  // not loaded
    l.res = mem::Q(ld + 0x20);
    if (l.res && !mem::Read(l.res + kResGuid, l.guid, 16)) std::memset(l.guid, 0, 16);
}

Local ReadLocal(game::Entity* local) {
    Local l;
    l.gs_ok = game::ReadGameState(&l.cur, &l.req);
    l.kind = l.gs_ok ? R::KindOf(l.cur | l.req) : 0;
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    ReadSequence(sam, l);
    if (local) l.flags_ok = partner::ReadFlags(local, &l.flags);
    l.hide_ok = g_hide_ok && mem::Rd(g_hide_counter, l.scene_hide);
    l.area_ok = game::ReadArea(&l.area);
    l.self_shown = realbody::SelfShown();
    return l;
}

// ---------------------------------------------------------------- presence
struct LocalCut {
    std::uint8_t kind = 0, flags = 0;
    std::uint8_t guid[16] = {};
    std::uint8_t last_guid[16] = {};  // the last non-zero GUID of this cutscene and when it was first seen
    double kind_since = 0, guid_since = 0;
    double raw_ms = 0;  // the last tick the raw kind was non-zero (the kCutFallMs debounce)
    std::uint32_t cut_no = 0, frame = 0, stop = 0;
    std::uint64_t gs = 0;  // DSGameState current | requested, this tick
    // round 33 S3 (the cut follow's drift line): this tick's root sequence and its frame (0 / false when Sam is not bound)
    bool bound = false, root_frame_ok = false;
    std::uintptr_t root = 0;
    std::uint32_t root_frame = 0;
    std::uint16_t area = 0xFFFF;  // this game's area this tick (0xFFFF unknown)
} g_lc;
struct PartnerCut {
    bool have = false;
    R::CutMsg cut;
    double rx_ms = 0, since = 0, guid_first = 0;
} g_pc;
struct Link {
    std::uint32_t gen = 0;
    bool up = false, beacon = false, hello_sent = false, peer_hello = false, wait_logged = false, silent_logged = false;
    double next_info_ms = 0, hello_ms = 0, next_cut_ms = 0;
    int hellos = 0;
    std::uint16_t seq = 0;
    R::HelloMsg peer;
    R::CutMsg last_sent;
    bool sent_any = false;
    const char* end_reason = nullptr;  // why the partner's cutscene ended, when not by its own CUT
    std::uint64_t tx_hello = 0, tx_cut = 0, rx_hello = 0, rx_cut = 0, rx_reserved = 0, rx_bad = 0, rx_stale = 0, unsent = 0;
    std::uint64_t tx_plan = 0, rx_plan = 0;  // round 33 S3 (this link session's)
} g_ln;
R::Episode g_ep;
double g_link_ms = 0;  // round 33 S3: the episode linked since (local clock; 0 not linked)
View g_view;
SRWLOCK g_view_lock = SRWLOCK_INIT;
double g_hold_since = 0;

// Round 32 D (story_warn=1, host_save=0): each game sends its story (STORYTAG) on a change and every 5 s and compares the
// partner's with its own (game thread).
struct StoryTag {
    bool have_peer = false;
    R::StoryTagMsg peer;
    double peer_ms = 0;
    R::StoryTagMsg last_sent;
    bool sent_any = false;
    double next_send_ms = 0, next_cmp_ms = 0;
    std::uint64_t tx = 0, rx = 0;
    std::uint64_t logged = 0;   // the differing pair logged last (0: same, or never compared)
    char text[160] = {};
} g_stag;

// Stage C: the pause mirror and the skip (game thread only; the detours hand their events over through g_ev).
struct Mirror {
    double echo_open_until = 0, echo_close_until = 0;  // our own open / close request for the partner: its OnOpen / OnClose is no news
    bool echo_for_skip = false;  // the echo open is the guest's skip mirror's (no "Paused by" banner)
    bool by_partner = false;     // our open pause was opened by the partner's PAUSE ("Paused by <partner>")
    double open_since = 0;       // the last OnOpen
    bool start_prev = false;     // the held guest's START (kept from the game by the hold)
    double press_ms = 0;
    int skip_phase = 0;          // the guest's skip mirror: 1 the pause opening, 2 open: OnSkip after kSkipSettleMs
    double skip_t = 0;
    std::uint32_t skip_cut_no = 0;
    std::uint8_t skip_guid[16] = {};
    bool watch = false;          // 3 s after a skip: did the cutscene end here?
    double watch_at = 0;
    const char* watch_who = "";
    std::uint32_t watch_cut_no = 0;
    std::uint8_t watch_guid[16] = {};
    long watch_seek = 0;         // round 34: the skip path's seek-all count at the skip (a later one: the skip ran)
    std::uint64_t tx_pause = 0, tx_resume = 0, tx_skip = 0, rx_pause = 0, rx_resume = 0, rx_skip = 0;
} g_mx;
volatile LONG g_refused_n = 0;

// Stage E (design section 7): the host's area tracker and its AREA; the guest's section hold (game thread).
R::SectionState g_hs;
SectionEvents g_sev;
std::uint16_t g_pending_now = R::kNoArea;  // the pending area read this tick (kNoArea: none / not changing / unreadable)
std::uint64_t g_bits_logged = 0;
struct AreaLink {
    bool sent_any = false;
    R::AreaMsg last;
    double next_ms = 0;
    std::uint64_t tx = 0, rx = 0;
} g_al;
struct PartnerArea {
    bool have = false;
    R::AreaMsg msg;
    double rx_ms = 0;
    // Round 33 S2: the host's settled area (no change under way) and when its AREA first named it (local clock; 0 none): a
    // host pose received after that (+ kFollowPoseAfterMs) is that area's (R::HostPoseInArea).
    std::uint16_t since_area = R::kNoArea;
    double area_since = 0;
} g_pa;
struct GuestSection {
    bool p_in = false;            // the host's last fresh AREA said: in a section
    std::uint32_t p_no = 0;
    std::uint16_t p_section = 0;
    std::uint8_t p_phase = 0;     // its phase then (entering then open: the entry was cancelled)
    bool followed = false;        // this game is in the host's section
    double end_ms = 0;            // the host's last section end (local clock)
    bool held_at_end = false;
    double hold_since = 0;        // the banner's start (the 10 min cap)
    double held_from = 0;         // the hold's start (the released-after times)
    double left_since = 0;        // the host left the section with this game still in it: since
    bool fresh = false;           // the host's AREA was fresh last tick
    std::uint8_t p_mom = 0;       // the host's moment last tick
    bool boss_quiet = false;      // round 35: the boss-battle banner dropped (she is in the same synced fight)
    double synced_ms = 0;         // round 35: her last tick in a synced fight (the 2 s hold over feed gaps)
    R::SectionHoldOut out;
    char banner[200] = {};
} g_gx;
// Round 32 E: the guest's own area change into a flashback (no save there) and back out of it. Round 33 S2: into every area
// the host is in (R::FollowDecide).
struct AreaFollow {
    R::FollowState st;
    R::FollowStage stage = R::FollowStage::off;  // this tick's (SectionHold reads it)
    std::uint16_t target = R::kNoArea;           // ... and its target (round 34: the intro link's "following")
    char last[200] = {};          // the last wait reason logged
} g_af;
// Round 34: the section intro link (the guest's; R::IntroTrack / IntroLinked / IntroSkipKeep / IntroSkipDue): the anchors, and
// the host's SKIP kept for this game's copy of the host's section intro (game thread).
struct Intro {
    R::IntroTrack t;
    std::uint16_t area = R::kNoArea;   // this game's last readable area
    bool loading = false;              // this tick: a load or its setup here
    bool kept = false;
    double kept_ms = 0;                // local clock: the SKIP's arrival
    std::uint32_t kept_cut_no = 0;     // the host's cut number
    std::uint32_t kept_no = 0;         // the host's section_no
    std::uint16_t kept_section = 0;
    double kept_host_in = 0, kept_host_cut = 0;
    std::uint8_t kept_guid[16] = {};
    const char* wait_why = nullptr;    // the last wait reason logged
} g_intro;

const char* RoleText(int r) { return r == 1 ? "host" : r == 2 ? "guest" : "solo"; }

bool Send(const std::uint8_t* b, std::size_t n) {
    if (!n) return false;
    if (!link::SendCombat(b, n)) {
        ++g_ln.unsent;
        return false;
    }
    ++g_ln.seq;
    return true;
}

void SendHello(double now) {
    R::HelloMsg h;
    h.caps = static_cast<std::uint16_t>(R::kCapCut | (g_mirror_ok ? R::kCapPause : 0) | (g_skipctl_ok ? R::kCapSkip : 0) |
                                        (g_cfg.story_warn ? R::kCapStoryTag : 0) | (g_cfg.section ? R::kCapArea : 0) |
                                        (g_cfg.cut_follow ? R::kCapCutPlan : 0));
    h.role = static_cast<std::uint8_t>(g_cfg.role);
    std::uint8_t b[R::kScnHelloSize];
    if (!Send(b, R::EncodeHello(g_ln.seq, h, b, sizeof(b)))) return;
    ++g_ln.tx_hello;
    ++g_ln.hellos;
    g_ln.hello_sent = true;
    g_ln.hello_ms = now;
    if (g_ln.hellos == 1) Log("[scene] hello sent (role %s, caps 0x%X)", RoleText(g_cfg.role), h.caps);
}

R::CutMsg CurrentCut(double now) {
    R::CutMsg m;
    m.kind = g_lc.kind;
    m.flags = g_lc.flags;
    std::memcpy(m.guid, g_lc.guid, 16);
    m.frame = g_lc.frame;
    m.stop = g_lc.stop;
    m.cut_no = g_lc.cut_no;
    auto ms = [&](double since) -> std::uint32_t {
        const double d = since > 0 ? now - since : 0;
        return d <= 0 ? 0u : d > 3600000.0 ? 3600000u : static_cast<std::uint32_t>(d);
    };
    m.kind_ms = g_lc.kind ? ms(g_lc.kind_since) : 0;
    m.guid_ms = R::GuidZero(g_lc.guid) ? 0 : ms(g_lc.guid_since);
    return m;
}

void SendCut(double now) {
    const R::CutMsg m = CurrentCut(now);
    std::uint8_t b[R::kScnCutSize];
    if (!Send(b, R::EncodeCut(g_ln.seq, m, b, sizeof(b)))) return;
    ++g_ln.tx_cut;
    g_ln.last_sent = m;
    g_ln.sent_any = true;
    g_ln.next_cut_ms = now + 500;  // 2 Hz while in a cutscene
}

void OnPartnerCut(const R::CutMsg& m, double now) {
    const bool was_in = g_pc.have && g_pc.cut.kind != 0;
    if (m.kind != 0 && (!was_in || m.cut_no != g_pc.cut.cut_no)) g_pc.since = now - m.kind_ms;
    if (!R::GuidZero(m.guid) && (!was_in || !R::GuidEq(m.guid, g_pc.cut.guid))) g_pc.guid_first = now - m.guid_ms;
    g_pc.cut = m;
    g_pc.rx_ms = now;
    g_pc.have = true;
}

void NewGeneration(std::uint32_t gen) {
    if (g_ep.on) g_ln.end_reason = "a new link session";
    const std::uint64_t keep[] = {g_ln.tx_hello, g_ln.tx_cut, g_ln.rx_hello, g_ln.rx_cut, g_ln.rx_reserved, g_ln.rx_bad, g_ln.rx_stale, g_ln.unsent};
    const char* reason = g_ln.end_reason;
    g_ln = Link{};
    g_ln.tx_hello = keep[0], g_ln.tx_cut = keep[1], g_ln.rx_hello = keep[2], g_ln.rx_cut = keep[3], g_ln.rx_reserved = keep[4], g_ln.rx_bad = keep[5],
    g_ln.rx_stale = keep[6], g_ln.unsent = keep[7];
    g_ln.end_reason = reason;
    g_ln.gen = gen;
    g_pc = PartnerCut{};
    g_stag.have_peer = false;   // Stage D: the new link's partner sends its own tag
    g_stag.sent_any = false;
    g_al.sent_any = false;      // Stage E: the host's AREA again at once
    g_pa.have = false;
    g_pa.since_area = R::kNoArea;  // round 33 S2: the new link's host names its area afresh
    g_pa.area_since = 0;
    // round 34: the section intro's anchors are the old link's (its first AREA is not a start seen live); a kept SKIP goes
    if (g_intro.kept) Log("[scene] section intro: the host's skip (cut #%u) dropped (a new link session)", g_intro.kept_cut_no);
    g_intro.t = R::IntroTrack{};
    g_intro.kept = false;
    g_intro.wait_why = nullptr;
}

// Stage C, defined with the pause calls below: the partner's PAUSE / RESUME / SKIP (game thread, from Drain).
void OnRemotePause(const R::PauseMsg& m, double now);
void OnRemoteResume(const R::ResumeMsg& m, double now);
void OnRemoteSkip(const R::SkipMsg& m, double now);

void Drain(double now) {
    std::uint8_t b[link::kSceneMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    for (int i = 0; i < 32 && link::PopScene(b, sizeof(b), n, gen); ++i) {
        // The message's generation is the authority (odradek_sync.cpp's rule): one of a newer link session (queued before the
        // 100 ms Generation() check moved on) starts that session here first, so its HELLO is not lost; only older ones are stale.
        if (static_cast<std::int32_t>(gen - g_ln.gen) < 0) {
            ++g_ln.rx_stale;
            continue;
        }
        if (gen != g_ln.gen) {
            NewGeneration(gen);
            g_ln.up = link::GetInfo().connected;
            g_ln.next_info_ms = now + 100;
        }
        R::ScnHeader h;
        if (!R::DecodeScnHeader(b, n, h)) {
            ++g_ln.rx_bad;
            continue;
        }
        if (h.type == R::kScnHello) {
            R::HelloMsg m;
            if (!R::DecodeHello(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_hello;
            const bool first = !g_ln.peer_hello;
            g_ln.peer_hello = true;
            g_ln.peer = m;
            if (first && !g_cfg.sync) {
                Log("[scene] partner hello (role %s, caps 0x%X): our cutscene_sync is 0, the presence stays off", RoleText(m.role), m.caps);
            } else if (first) {
                Log("[scene] partner hello (role %s, caps 0x%X): cutscene presence on", RoleText(m.role), m.caps);
                // Answer it once (per generation): our own hello may have been lost, and the partner stops resending once it has
                // one. Its hello proves channel 6 as its SEH1 beacon would. Then what we play now, at once.
                g_ln.beacon = true;
                SendHello(now);
                if (g_ln.hello_sent) SendCut(now);
            }
        } else if (h.type == R::kScnCut) {
            R::CutMsg m;
            if (!R::DecodeCut(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_cut;
            if (g_ln.peer_hello) OnPartnerCut(m, now);
        } else if (h.type == R::kScnPause) {
            R::PauseMsg m;
            if (!R::DecodePause(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello) OnRemotePause(m, now);
        } else if (h.type == R::kScnResume) {
            R::ResumeMsg m;
            if (!R::DecodeResume(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello) OnRemoteResume(m, now);
        } else if (h.type == R::kScnSkip) {
            R::SkipMsg m;
            if (!R::DecodeSkip(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello) OnRemoteSkip(m, now);
        } else if (h.type == R::kScnStoryTag) {
            R::StoryTagMsg m;
            if (!R::DecodeStoryTag(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_stag.rx;
            if (g_ln.peer_hello && g_cfg.story_warn) {
                g_stag.have_peer = true;
                g_stag.peer = m;
                g_stag.peer_ms = now;
            }
        } else if (h.type == R::kScnArea) {
            R::AreaMsg m;
            if (!R::DecodeArea(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_al.rx;
            if (g_ln.peer_hello && g_cfg.section && g_cfg.role == 2) {  // Stage E: the host's area
                g_pa.have = true;
                g_pa.msg = m;
                g_pa.rx_ms = now;
                // round 33 S2: since when the host's settled area is this one
                const bool settled = m.area != R::kNoArea && m.pending == R::kNoArea && !(m.gs & R::kGsAreaChanging);
                if (!settled) {
                    g_pa.since_area = R::kNoArea;
                    g_pa.area_since = 0;
                } else if (g_pa.since_area != m.area || g_pa.area_since <= 0) {
                    g_pa.since_area = m.area;
                    g_pa.area_since = now;
                }
            }
        } else if (h.type == R::kScnCutPlan) {  // round 33 S3: the host's cutscene plan
            R::CutPlanMsg m;
            if (!R::DecodeCutPlan(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_plan;
            if (g_ln.peer_hello && g_cfg.role == 2) cutfollow::OnPlan(m, now);
        } else {
            ++g_ln.rx_reserved;
        }
    }
}

void UpdateLocal(const Local& l, double now) {
    const std::uint8_t kind = l.kind;
    g_lc.gs = l.gs_ok ? (l.cur | l.req) : 0;
    g_lc.root = 0;  // round 33 S3: this tick's root only (a debounced tick below keeps none)
    g_lc.bound = g_lc.root_frame_ok = false;
    if (kind) g_lc.raw_ms = now;
    // A raw gap shorter than kCutFallMs (the one tick between back-to-back sequences): the last CUT stands unchanged (kind,
    // flags, GUID, frame), so the partner sees no end, no new cut number and no GUID change.
    else if (g_lc.kind && now - g_lc.raw_ms < R::kCutFallMs) return;
    if (kind && !g_lc.kind) {
        ++g_lc.cut_no;
        g_lc.kind_since = now;
        std::memset(g_lc.last_guid, 0, 16);
        g_lc.guid_since = 0;
    }
    if (!kind) {
        std::memset(g_lc.last_guid, 0, 16);
        g_lc.guid_since = 0;
        g_lc.kind_since = 0;
    }
    g_lc.kind = kind;
    // Stage C: our pause open (the held guest's START toggles by it) and this guest held (the host's pause goes to it).
    g_lc.flags = static_cast<std::uint8_t>(R::FlagsOf(l.cur | l.req, l.bound) | (g_pause_open.load() ? R::kFlagPaused : 0) |
                                           (g_ep.held ? R::kFlagHeld : 0));
    std::uint8_t guid[16] = {};
    if (kind && l.bound) std::memcpy(guid, l.guid, 16);  // the GUID only counts inside a cutscene
    if (!R::GuidZero(guid) && !R::GuidEq(guid, g_lc.last_guid)) {
        std::memcpy(g_lc.last_guid, guid, 16);
        g_lc.guid_since = now;
    }
    std::memcpy(g_lc.guid, guid, 16);
    g_lc.frame = l.bound && l.frame_ok ? l.frame : 0;
    g_lc.stop = l.bound && l.frame_ok ? l.stop : 0;
    g_lc.bound = kind && l.bound && l.frame_ok;
    g_lc.root = g_lc.bound ? l.root : 0;
    g_lc.root_frame = 0;
    g_lc.root_frame_ok = g_lc.root && mem::Rd(g_lc.root + kSeqFrame, g_lc.root_frame);
    g_lc.area = l.area_ok ? l.area : 0xFFFF;
}

void PeerName(char* out, std::size_t cap) {
    out[0] = 0;
    std::uint32_t gen = 0;
    bool from_host = false;
    if (!link::PeerName(out, cap, &gen, &from_host)) out[0] = 0;
}

// Round 34: the section intro rule's inputs. This game's side: its last readable area, its arrival, its cutscene's start and GUID.
void IntroLocal(R::IntroIn& in) {
    in.local_guest = g_cfg.role == 2;
    in.host_save = g_cfg.host_save;
    in.local_area = g_intro.area;
    in.local_in_ms = g_intro.t.local_in_ms;
    in.local_cut_ms = g_lc.kind ? g_lc.kind_since : 0;
    std::memcpy(in.local_guid, g_lc.guid, 16);
}
// ... and the host's, live: its section start seen live, its fresh CUT.
R::IntroIn IntroNow(double now) {
    R::IntroIn in;
    IntroLocal(in);
    in.host_section = g_intro.t.section;
    in.host_in_ms = g_intro.t.host_in_ms;
    const bool cut = g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs;
    in.host_cut_ms = cut ? g_pc.since : 0;
    if (cut) std::memcpy(in.host_guid, g_pc.cut.guid, 16);
    return in;
}

void Presence(double now) {
    const bool partner_cut = g_cfg.sync && g_ln.up && g_ln.peer_hello && g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs;
    if (g_ep.on && !partner_cut && !g_ln.end_reason)
        g_ln.end_reason = !g_ln.up ? "link lost" : (g_pc.have && g_pc.cut.kind != 0) ? "no CUT for 3 s" : nullptr;
    R::StepIn in;
    in.now = now;
    in.partner_cut = partner_cut;
    in.kind = g_pc.cut.kind;
    std::memcpy(in.guid, g_pc.cut.guid, 16);
    in.partner_since = g_pc.since;
    // round 33 S3: a cutscene the cut follow started on both (cutfollow::LinkWindowMs) links within 30 s
    const bool both = partner_cut && g_lc.kind != 0;
    const bool guid_linked =
        both && !g_ep.linked && R::Linked(g_lc.guid, g_lc.guid_since, g_pc.cut.guid, g_pc.guid_first, cutfollow::LinkWindowMs(g_lc.cut_no, g_pc.cut.cut_no));
    // round 34: the guest's copy of the host's section intro (no root GUID, no CUTPLAN: each game's own begins at its arrival)
    const bool intro_linked = both && !g_ep.linked && !guid_linked && g_cfg.intro_link && R::IntroLinked(IntroNow(now));
    in.linked = both && (g_ep.linked || guid_linked || intro_linked);
    in.h.sync_on = g_cfg.sync;
    in.h.hold_on = g_cfg.hold;
    in.h.local_guest = g_cfg.role == 2;
    in.h.host_save = g_cfg.host_save;
    in.h.session = coop::Active() && coop::SessionRole() == 2;
    in.h.in_world = in.h.session && coop::WorldReady(nullptr);  // never held at the title screen or in a load
    in.h.link_up = g_ln.up;
    const bool was_held = g_ep.held;
    const bool was_on = g_ep.on;
    const R::StepOut o = R::StepEpisode(g_ep, in);
    const bool guest = g_cfg.role == 2;
    const char* who = guest ? "host" : "guest";
    char gt[40], nm[64];
    R::GuidText(in.guid, gt, sizeof(gt));
    CutTag(in.guid, nm, sizeof(nm));
    if (o.begin) {
        if (o.decision.what == R::Hold::hold) Log("[scene] host cutscene kind %d (guid %s): guest held%s", in.kind, gt, nm);
        else if (o.decision.what == R::Hold::none) Log("[scene] %s cutscene kind %d (guid %s): %s, not held%s", who, in.kind, gt, o.decision.why, nm);
        else if (guest) Log("[scene] host cutscene kind %d (guid %s): banner only (%s)%s", in.kind, gt, o.decision.why, nm);
        else Log("[scene] guest cutscene kind %d (guid %s): banner only (the host is never held)%s", in.kind, gt, nm);
    } else if (o.guid_changed) {
        Log("[scene] %s cutscene now kind %d (guid %s)%s", who, in.kind, gt, nm);
    }
    if (o.linked && intro_linked) {
        char gl[40];
        R::GuidText(g_lc.guid, gl, sizeof(gl));
        Log("[scene] linked (section intro, %s, begins %.1f s apart: the host's cut #%u, ours #%u; host guid %s, ours %s)", R::SectionName(g_intro.t.section),
            (g_lc.kind_since - g_pc.since) / 1000.0, g_pc.cut.cut_no, g_lc.cut_no, gt, gl);
    } else if (o.linked) {
        Log("[scene] linked (guid %s)%s", gt, nm);
    }
    if (o.linked) g_link_ms = now;
    if (!g_ep.linked) g_link_ms = 0;
    if (o.hold_on && !o.begin) Log("[scene] host cutscene kind %d (guid %s): guest held%s", in.kind, gt, nm);
    if (o.hold_on) g_hold_since = now;
    if (o.hold_off && !o.end)
        Log("[scene] guest released during the host's cutscene (%s, held %.1f s)", o.decision.why, (now - g_hold_since) / 1000.0);
    if (o.end) {
        const double s = o.lasted_ms / 1000.0;
        const char* why = g_ln.end_reason;
        if (was_held && !why) Log("[scene] host cutscene over (%.1f s): guest released", s);
        else if (was_held) Log("[scene] host cutscene ended by %s (%.1f s): guest released", why, s);
        else Log("[scene] %s cutscene over (%.1f s)%s%s", who, s, why ? ": " : "", why ? why : "");
    }
    if (!g_ep.on) g_ln.end_reason = nullptr;
    // the co-op view
    View v;
    if (g_ep.on && g_ep.what != R::Hold::none) {
        char name[64];
        PeerName(name, sizeof(name));
        const char* n = name[0] ? name : guest ? "The host" : "Your partner";
        const bool paused = g_mirror_ok && (g_pc.cut.flags & R::kFlagPaused) != 0;  // Stage C: the partner's pause is open
        R::BannerText(n, (now - g_ep.since) / 1000.0, g_ep.held, v.banner, sizeof(v.banner), paused);
        v.hold = g_ep.held;
    }
    if (g_mx.by_partner && g_pause_open.load()) {  // Stage C: our pause, opened by the partner's
        char name[64];
        PeerName(name, sizeof(name));
        R::PausedByText(name[0] ? name : guest ? "the host" : "the guest", v.banner, sizeof(v.banner));
    }
    std::snprintf(v.story, sizeof(v.story), "%s", g_stag.text);
    // Stage E: the host's linear section / moment, under a cutscene's banner; its hold adds to the cutscene's.
    if (g_gx.banner[0] && !v.banner[0]) {
        std::snprintf(v.banner, sizeof(v.banner), "%s", g_gx.banner);
        v.section = true;
    }
    if (g_gx.out.what == R::Hold::hold) v.hold = true;
    bool changed = false;
    AcquireSRWLockExclusive(&g_view_lock);
    changed = (g_view.hold != v.hold) || ((g_view.banner[0] != 0) != (v.banner[0] != 0)) || std::strcmp(g_view.story, v.story) != 0 ||
              g_view.section != v.section;
    g_view = v;
    ReleaseSRWLockExclusive(&g_view_lock);
    if (changed || was_held != g_ep.held || was_on != g_ep.on) coop::RefreshView();  // the hold's release at once
}

void LinkTick(double now) {
    if (g_cfg.role != 1 && g_cfg.role != 2) return;
    if (now >= g_ln.next_info_ms) {
        g_ln.next_info_ms = now + 100;
        const std::uint32_t gen = link::Generation();
        if (gen != g_ln.gen) NewGeneration(gen);
        g_ln.up = link::GetInfo().connected;
    }
    Drain(now);
    if (!g_cfg.sync || !g_ln.up) return;
    if (!g_ln.beacon) {
        shotw::Beacon b;
        double age = 0;
        g_ln.beacon = shots::PeerBeacon(&b, &age);
        if (!g_ln.beacon && !g_ln.wait_logged) {
            g_ln.wait_logged = true;
            Log("[scene] waiting for the partner's SEH1 beacon (it proves channel 6) before the hello");
        }
    }
    if (g_ln.beacon && (!g_ln.hello_sent || (!g_ln.peer_hello && g_ln.hellos < 3 && now - g_ln.hello_ms > 10000))) SendHello(now);
    if (g_ln.hello_sent && !g_ln.peer_hello && !g_ln.silent_logged && now - g_ln.hello_ms > 30000) {
        g_ln.silent_logged = true;
        Log("[scene] no partner SCN1 hello after 30 s (its cutscene_sync is 0): the presence is off");
    }
    if (!g_ln.peer_hello || !g_ln.hello_sent) return;
    const R::CutMsg m = CurrentCut(now);
    if (!g_ln.sent_any || R::CutChanged(m, g_ln.last_sent) || (m.kind != 0 && now >= g_ln.next_cut_ms)) SendCut(now);
}

// ---------------------------------------------------------------- Stage D: STORYTAG (story_warn=1, host_save=0)
R::StoryTagMsg TagOf(const storyrules::Summary& s) {
    R::StoryTagMsg m;
    auto u16 = [](int x) { return static_cast<std::uint16_t>(x < 0 ? 0 : x > 0xFFFF ? 0xFFFF : x); };
    m.episode = s.episode >= 0 && s.episode <= 15 ? static_cast<std::uint8_t>(s.episode) : 0xFF;
    m.main_done = u16(s.main_done);
    m.sub_done = u16(s.sub_done);
    m.highest_order = u16(s.highest_done_order);
    m.done_crc = s.done_crc;
    return m;
}

int EpisodeOf(std::uint8_t e) { return e == 0xFF ? -1 : static_cast<int>(e); }

bool PeerCan(std::uint16_t cap);   // defined with the pause calls below

void StoryTagTick(double now) {
    if (!g_cfg.story_warn || now < g_stag.next_cmp_ms) return;
    g_stag.next_cmp_ms = now + 1000;
    const bool peer_ok = PeerCan(R::kCapStoryTag);
    storyrules::Summary s;
    const bool mine = story::ReadNow(&s) && s.valid;
    R::StoryTagMsg me;
    if (mine) me = TagOf(s);
    if (mine && peer_ok) {
        const bool changed = !g_stag.sent_any || me.done_crc != g_stag.last_sent.done_crc || me.episode != g_stag.last_sent.episode;
        if (changed || now >= g_stag.next_send_ms) {
            std::uint8_t b[R::kScnStoryTagSize];
            if (Send(b, R::EncodeStoryTag(g_ln.seq, me, b, sizeof(b)))) {
                ++g_stag.tx;
                if (!g_stag.sent_any) Log("[story] story tag sent to the partner (episode %d, %u + %u done, done crc 0x%08X)", EpisodeOf(me.episode),
                                          me.main_done, me.sub_done, me.done_crc);
                g_stag.sent_any = true;
                g_stag.last_sent = me;
                g_stag.next_send_ms = now + 5000;
            }
        }
    }
    char text[160] = "";
    const bool fresh = peer_ok && g_stag.have_peer && now - g_stag.peer_ms < 15000;
    if (mine && fresh) {
        const R::StoryTagMsg& p = g_stag.peer;
        char name[64];
        PeerName(name, sizeof(name));
        const char* n = name[0] ? name : "your partner";
        if (me.done_crc != p.done_crc || me.episode != p.episode) {
            std::snprintf(text, sizeof(text), "Your story differs from %s's (episode %d vs %d, %u vs %u missions done)", n, EpisodeOf(me.episode),
                          EpisodeOf(p.episode), static_cast<unsigned>(me.main_done + me.sub_done), static_cast<unsigned>(p.main_done + p.sub_done));
            const std::uint64_t key = ((static_cast<std::uint64_t>(p.done_crc ^ (static_cast<std::uint32_t>(p.episode) << 24)) << 32) |
                                       (me.done_crc ^ (static_cast<std::uint32_t>(me.episode) << 24))) | 1ull;
            if (key != g_stag.logged) {
                g_stag.logged = key;
                Log("[story] differs from %s (theirs: episode %d, main %u, sub %u done, done crc 0x%08X; ours: episode %d, main %u, sub %u done, done "
                    "crc 0x%08X)",
                    n, EpisodeOf(p.episode), p.main_done, p.sub_done, p.done_crc, EpisodeOf(me.episode), me.main_done, me.sub_done, me.done_crc);
            }
        } else if (g_stag.logged) {
            g_stag.logged = 0;
            Log("[story] same as %s's again (episode %d, %u + %u done)", n, EpisodeOf(me.episode), me.main_done, me.sub_done);
        }
    }
    if (std::strcmp(text, g_stag.text) != 0) {
        std::snprintf(g_stag.text, sizeof(g_stag.text), "%s", text);
        coop::RefreshView();
    }
}

// ---------------------------------------------------------------- the probe (op 1)
struct Probe {
    bool on = false;
    double t0 = 0, last_frame_log = 0, frame_since = 0;
    bool have = false, stall_logged = false;
    Local last;
    std::uint32_t last_frame = 0;
} g_probe;

void LogLocal(const char* head, const Local& l, double now) {
    char gt[40], nm[64];
    R::GuidText(l.guid, gt, sizeof(gt));
    CutTag(l.guid, nm, sizeof(nm));
    Log("[scene] %s +%.3f s: gs cur 0x%llX req 0x%llX (kind %d %s) bound %d frame %u stop %u guid %s asleep %d visible %d scene_hide %d area %d "
        "self %d%s",
        head, (now - g_probe.t0) / 1000.0, static_cast<unsigned long long>(l.cur), static_cast<unsigned long long>(l.req), l.kind, R::KindName(l.kind),
        l.seq_ok ? (l.bound ? 1 : 0) : -1, l.frame, l.stop, gt, l.flags_ok ? ((l.flags & 0x100) ? 1 : 0) : -1, l.flags_ok ? ((l.flags & 0x2) ? 1 : 0) : -1,
        l.hide_ok ? l.scene_hide : -1, l.area_ok ? static_cast<int>(l.area) : -1, l.self_shown ? 1 : 0, nm);
}

bool Differs(const Local& a, const Local& b) {
    return a.cur != b.cur || a.req != b.req || a.seq_ok != b.seq_ok || a.bound != b.bound || a.stop != b.stop || std::memcmp(a.guid, b.guid, 16) != 0 ||
           ((a.flags ^ b.flags) & 0x102) != 0 || a.flags_ok != b.flags_ok || a.scene_hide != b.scene_hide || a.hide_ok != b.hide_ok ||
           a.area != b.area || a.area_ok != b.area_ok || a.self_shown != b.self_shown;
}

void ProbeTick(const Local& l, double now) {
    if (!g_probe.on) return;
    if (!g_probe.have || Differs(l, g_probe.last)) {
        LogLocal("probe", l, now);
        if (l.res && (!g_probe.have || std::memcmp(l.guid, g_probe.last.guid, 16) != 0)) {
            const char* sn = mem::RttiName(mem::RttiOf(l.seq));
            const char* rn = mem::RttiName(mem::RttiOf(l.root));
            const char* res = mem::RttiName(mem::RttiOf(l.res));
            const char* cn = storycat::CutName(l.guid);
            Log("[scene] probe: sequence 0x%llX (%s), root 0x%llX (%s, %d parent steps), resource 0x%llX (%s); cut %s", static_cast<unsigned long long>(l.seq),
                sn ? sn : "?", static_cast<unsigned long long>(l.root), rn ? rn : "?", l.steps, static_cast<unsigned long long>(l.res), res ? res : "?",
                cn ? cn : "not in the catalogue");
        }
        g_probe.last = l;
        g_probe.have = true;
        g_probe.last_frame_log = now;
    } else if (l.bound && l.frame != g_probe.last_frame && now - g_probe.last_frame_log >= 500) {
        Log("[scene] probe +%.3f s: frame %u / %u", (now - g_probe.t0) / 1000.0, l.frame, l.stop);
        g_probe.last_frame_log = now;
    }
    if (l.bound && l.frame_ok) {
        if (l.frame != g_probe.last_frame) {
            g_probe.last_frame = l.frame;
            g_probe.frame_since = now;
            g_probe.stall_logged = false;
        } else if (!g_probe.stall_logged && g_probe.frame_since && now - g_probe.frame_since >= 300) {
            g_probe.stall_logged = true;
            Log("[scene] probe +%.3f s: frame stalled at %u / %u (%.0f ms)", (now - g_probe.t0) / 1000.0, l.frame, l.stop, now - g_probe.frame_since);
        }
    } else {
        g_probe.frame_since = 0;
    }
}

// ---------------------------------------------------------------- the pause (ops 2..4) and the hooks
void PauseBytes(char* out, std::size_t cap) {
    const std::uintptr_t dp = DemoPause(), ss = SkipState();
    std::snprintf(out, cap, "DemoPause 0x%llX +0x18 %d +0x21 %d +0x22 %d +0x28 %d +0x29 %d; skip state +0x18 %d +0x20 %d +0x21 %d +0x22 %d +0x28 %d; 630A %d",
                  static_cast<unsigned long long>(dp), B(dp ? dp + 0x18 : 0), B(dp ? dp + 0x21 : 0), B(dp ? dp + 0x22 : 0), B(dp ? dp + 0x28 : 0),
                  B(dp ? dp + 0x29 : 0), B(ss ? ss + 0x18 : 0), B(ss ? ss + 0x20 : 0), B(ss ? ss + 0x21 : 0), B(ss ? ss + 0x22 : 0),
                  B(ss ? ss + 0x28 : 0), SkipByte());
}

struct Follow {
    double at = 0;
    const char* what = nullptr;
} g_follow;

using FnOpen = void (*)(std::uintptr_t, std::uint8_t);
using FnVoid = void (*)();
using FnPage = void (*)(std::uintptr_t);
using FnThis = void (*)(std::uintptr_t);
using FnSeek = void (*)(std::uintptr_t, std::uint32_t);

bool CallOpen(std::uintptr_t dp, std::uint8_t mode) {
    __try {
        reinterpret_cast<FnOpen>(A(kPauseOpen))(dp, mode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallVoid(std::uintptr_t va) {
    __try {
        reinterpret_cast<FnVoid>(A(va))();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallPage(std::uintptr_t menu_sys) {
    __try {
        reinterpret_cast<FnPage>(A(kPageFinished))(menu_sys);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

FnThis o_open = nullptr, o_close = nullptr;
FnVoid o_skip = nullptr;
FnSeek o_seek = nullptr;
volatile LONG g_seek_n = 0;
volatile LONG g_skip_seek_n = 0;  // round 34: seek-alls from the menu skip path 0x143574EA5 (a skip that ran)

const char* VtNote(std::uintptr_t self) { return mem::Q(self) == A(kDemoPauseVt) ? "" : ", NOT the DemoPause vtable"; }

// The game's original OnSkip, past our refusal (the guest's skip mirror): the trampoline when OnSkip is hooked.
bool CallSkipOriginal() {
    __try {
        if (o_skip) o_skip();
        else reinterpret_cast<FnVoid>(A(kOnSkip))();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool WriteByte(std::uintptr_t a, std::uint8_t v) {
    std::uint8_t probe = 0;
    if (!a || !mem::Rd(a, probe)) return false;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The detours' events, for the game thread's tick (the UI may run OnOpen / OnClose / OnSkip on its own thread: the sends,
// the echo flags and the mirror state stay on the game thread).
enum class EvType : std::uint8_t { open, close, skip };
struct HookEv {
    EvType type = EvType::open;
    int kind = 0, b29 = 0, b630 = 0;
    long seek = 0;  // skip: the skip path's seek-all count before OnSkip ran (round 34: WatchTick)
};
SRWLOCK g_ev_lock = SRWLOCK_INIT;
HookEv g_ev[16];
int g_ev_n = 0;
volatile LONG g_ev_lost = 0;
void PushEv(const HookEv& e) {
    AcquireSRWLockExclusive(&g_ev_lock);
    if (g_ev_n < 16) g_ev[g_ev_n++] = e;
    else InterlockedIncrement(&g_ev_lost);
    ReleaseSRWLockExclusive(&g_ev_lock);
}
int TakeEv(HookEv (&out)[16]) {
    AcquireSRWLockExclusive(&g_ev_lock);
    const int n = g_ev_n;
    for (int i = 0; i < n; ++i) out[i] = g_ev[i];
    g_ev_n = 0;
    ReleaseSRWLockExclusive(&g_ev_lock);
    return n;
}

// The guest's Skip item, hidden while its skip is refused (section 45; [I] from the SkipMenu data source 0x143272C40: its two
// bindings read skip state +0x22 and +0x22 || +0x21, which OnOpen just set from the page kind). Unverified: logged.
void HideSkip(std::uintptr_t ss, const char* why) {
    const int b21 = B(ss + 0x21), b22 = B(ss + 0x22);
    if (b21 <= 0 && b22 <= 0) {
        Log("[scene] guest pause: Skip item left as is (skip state +0x21 %d +0x22 %d; %s)", b21, b22, why);
        return;
    }
    const bool ok = WriteByte(ss + 0x21, 0) && WriteByte(ss + 0x22, 0);
    Log("[scene] guest pause: Skip item %s (skip state +0x21 %d -> 0, +0x22 %d -> 0; %s; unverified)", ok ? "hidden" : "NOT hidden (write failed)", b21, b22, why);
}

void H_open(std::uintptr_t self) {
    const unsigned long long from = Va(_ReturnAddress());
    o_open(self);
    const std::uintptr_t ss = SkipState();
    const int kind = B(self + 0x28);
    if (g_cfg.probes)
        Log("[scene] hook OnOpen (0x%llX%s) from 0x%llX: kind +0x28 %d +0x18 %d +0x29 %d; skip state +0x20 %d +0x21 %d +0x22 %d; 630A %d",
            static_cast<unsigned long long>(self), VtNote(self), from, kind, B(self + 0x18), B(self + 0x29), B(ss ? ss + 0x20 : 0),
            B(ss ? ss + 0x21 : 0), B(ss ? ss + 0x22 : 0), SkipByte());
    g_pause_open.store(true);
    if (g_cfg.role == 2 && g_skipctl_ok && ss) {
        if (const char* why = g_skip_refuse.load()) HideSkip(ss, why);
    }
    HookEv e;
    e.type = EvType::open;
    e.kind = kind;
    PushEv(e);
}
void H_close(std::uintptr_t self) {
    const unsigned long long from = Va(_ReturnAddress());
    const int b29 = B(self + 0x29), b630 = SkipByte();  // before: OnClose clears +0x29 at its end
    o_close(self);
    if (g_cfg.probes)
        Log("[scene] hook OnClose (0x%llX%s) from 0x%llX: before +0x29 %d 630A %d; after +0x18 %d +0x29 %d 630A %d (%s)", static_cast<unsigned long long>(self),
            VtNote(self), from, b29, b630, B(self + 0x18), B(self + 0x29), SkipByte(), (b29 > 0 || b630 > 0) ? "looks like a skip" : "looks like a resume");
    g_pause_open.store(false);
    HookEv e;
    e.type = EvType::close;
    e.b29 = b29;
    e.b630 = b630;
    PushEv(e);
}
void H_skip() {
    const unsigned long long from = Va(_ReturnAddress());
    // Stage C: the guest's Skip is refused (the original not run) while its cutscene is linked to the host's, or always with
    // cutscene_guest_skip=never; the host's skip goes to the guest after the original (the tick sends SKIP).
    if (g_cfg.role == 2 && g_skipctl_ok) {
        if (const char* why = g_skip_refuse.load()) {
            InterlockedIncrement(&g_refused_n);
            Log("[scene] guest skip refused (%s)", why);
            return;
        }
    }
    const std::uintptr_t ss0 = SkipState();
    const int before = B(ss0 ? ss0 + 0x20 : 0);
    const long seek = g_skip_seek_n;
    o_skip();
    if (g_cfg.probes) {
        char t[300];
        PauseBytes(t, sizeof(t));
        Log("[scene] hook OnSkip from 0x%llX: skip state +0x20 before %d; after: %s", from, before, t);
    }
    HookEv e;
    e.type = EvType::skip;
    e.seek = seek;
    PushEv(e);
}
void H_seek(std::uintptr_t seq, std::uint32_t frame) {
    const unsigned long long from = Va(_ReturnAddress());
    o_seek(seq, frame);
    const LONG n = InterlockedIncrement(&g_seek_n);
    if (from == 0x143574EA5ull) InterlockedIncrement(&g_skip_seek_n);  // the menu skip's own path (the scene 4 / Skip item)
    // the SkipSequence event's two skip paths are always logged: 0x143574EA5 (menu, 630A) and 0x1435750B0 (hold release)
    if (n <= 40 || n % 200 == 0 || from == 0x143574EA5ull || from == 0x1435750B0ull) {
        const std::uintptr_t dp = DemoPause();
        Log("[scene] hook seek-all #%ld (seq 0x%llX frame %u) from 0x%llX: 630A %d DemoPause +0x18 %d +0x29 %d", n, static_cast<unsigned long long>(seq),
            frame, from, SkipByte(), B(dp ? dp + 0x18 : 0), B(dp ? dp + 0x29 : 0));
    }
}

bool Matches(const Site& s) { return mem::CodeMatches(A(s.va), s.sig); }
template <std::size_t N>
const Site* FirstMismatch(const Site (&sites)[N]) {
    for (const Site& s : sites)
        if (!Matches(s)) return &s;
    return nullptr;
}

bool Hook(std::uintptr_t va, void* detour, void** orig, const char* name) {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) Log("[scene] hook %s (0x%llX) off: %s", name, static_cast<unsigned long long>(va), MH_StatusToString(st));
    return st == MH_OK;
}

void InstallChecks() {
    // the sequence reads
    if (const Site* s = FirstMismatch(kDetectSites)) {
        std::snprintf(g_detect_off, sizeof(g_detect_off), "%s (0x%llX) byte check failed", s->name, static_cast<unsigned long long>(s->va));
    } else if (mem::RipTarget(A(kIsBound) + 0x31, 3, 7) != A(kSeqType) || mem::RipTarget(A(kIsBound) + 0x38, 1, 5) != A(kLookup)) {
        std::snprintf(g_detect_off, sizeof(g_detect_off), "IsBoundToSequence does not name the SequenceComponent type / the lookup");
    } else if (mem::RipTarget(A(kSetEndState) + 58, 1, 5) != A(kStreamRef)) {
        std::snprintf(g_detect_off, sizeof(g_detect_off), "SetEndState does not call the StreamingRef read");
    } else if (std::uint32_t ty = 0; !mem::Rd(A(kSeqType), ty)) {
        std::snprintf(g_detect_off, sizeof(g_detect_off), "the SequenceComponent type is unreadable");
    } else {
        g_detect_ok = true;
    }
    if (g_detect_ok)
        Log("[scene] sequence reads verified (Sam's SequenceComponent at +0x90 / +0x50; frame +0x378, stop +0x33C, root +0x450 - 0x20, "
            "resource +0x58, GUID +8)");
    else Log("[scene] sequence reads off (kind only, no GUID / bound / frame): %s", g_detect_off);
    if (Matches(kHideSite)) {
        g_hide_counter = mem::RipTarget(A(kIsRootVisible) + 10, 2, 7);
        std::int32_t v = 0;
        g_hide_ok = g_hide_counter && mem::Rd(g_hide_counter, v);
    }
    if (!g_hide_ok) Log("[scene] the scene-hide counter is off (IsRootVisible byte check)");
    // the pause
    if (const Site* s = FirstMismatch(kUiSites)) {
        std::snprintf(g_pause_off, sizeof(g_pause_off), "%s (0x%llX) byte check failed", s->name, static_cast<unsigned long long>(s->va));
    } else if (mem::RipTarget(A(kUigCheck), 3, 7) != A(kUigGlobal) || mem::RipTarget(A(kGetDemoPause) + 4, 1, 5) != A(kUigGetter) ||
               mem::RipTarget(A(kGetSkipState) + 4, 1, 5) != A(kUigGetter)) {
        std::snprintf(g_pause_off, sizeof(g_pause_off), "the UI globals getters do not name 0x%llX", static_cast<unsigned long long>(kUigGlobal));
    } else if (mem::Q(A(kDemoPauseVt) + 3 * 8) != A(kOnOpen) || mem::Q(A(kDemoPauseVt) + 5 * 8) != A(kOnClose)) {
        std::snprintf(g_pause_off, sizeof(g_pause_off), "the DemoPause vtable 0x%llX does not hold OnOpen / OnClose", static_cast<unsigned long long>(kDemoPauseVt));
    } else {
        g_ui_ok = true;
    }
    if (g_ui_ok) {
        g_open_ok = Matches(kOpenSite);
        g_continue_ok = Matches(kContinueSite) && mem::RipTarget(A(kOnContinue) + 4, 1, 5) == A(kUigGetter);
        g_skip_ok = Matches(kSkipSite) && mem::RipTarget(A(kOnSkip) + 4, 1, 5) == A(kUigGetter);
        g_page_ok = Matches(kPageSite) && Matches(kConfirmSite) && mem::RipTarget(A(kSkipConfirm), 3, 7) == A(kMenuSysGlobal) &&
                    mem::RipTarget(A(kSkipConfirm) + 18, 1, 5) == A(kPageFinished);
        g_byte_ok = Matches(kConfirmSite) && mem::RipTarget(A(kSkipConfirm) + 7, 2, 7) == A(kSkipByte);
        Log("[scene] pause sites: UI globals ok, open %s, OnContinue %s, OnSkip %s, PageFinished %s, skip byte 630A %s", g_open_ok ? "ok" : "OFF",
            g_continue_ok ? "ok" : "OFF", g_skip_ok ? "ok" : "OFF", g_page_ok ? "ok" : "OFF", g_byte_ok ? "ok" : "OFF");
    } else {
        Log("[scene] pause calls off: %s", g_pause_off);
    }
    // Stage E: the area manager's pending area (+0x4C, RequestSwitchArea's store; RequestAreaChange loads the global)
    if (const Site* s = FirstMismatch(kAreaSites))
        Log("[scene] area pending read off: %s (0x%llX) byte check failed (a section start is seen at its arrival only)", s->name,
            static_cast<unsigned long long>(s->va));
    else if (mem::RipTarget(A(kRequestAreaGlobalLoad), 3, 7) != A(kAreaMgrGlobal))
        Log("[scene] area pending read off: RequestAreaChange does not load the area manager 0x%llX", static_cast<unsigned long long>(kAreaMgrGlobal));
    else g_pending_ok = true;
}

void InstallHooks() {
    // The pause menu's OnOpen / OnClose / OnSkip: Stage C's pause mirror and skip control (a host_save=1 session), and the
    // P2 / P3 logging (hidden runs or dev_tools; the seek-all detour is the probes' alone). At start-up, never mid-game
    // (enabling a hook suspends every thread). Each one checks its own bytes and goes off alone.
    const char* what = g_cfg.probes ? "probe" : "pause";
    const char* state[4] = {"off", "off", "off", g_cfg.probes ? "off" : "not used"};
    if (!g_ui_ok) {
        Log("[scene] %s hooks off: the pause sites are not verified", what);
        return;
    }
    if (const Site* s = FirstMismatch(kOnOpenSites))
        Log("[scene] hook OnOpen off: %s (0x%llX) byte check failed", s->name, static_cast<unsigned long long>(s->va));
    else if ((g_hook_open = Hook(kOnOpen, reinterpret_cast<void*>(&H_open), reinterpret_cast<void**>(&o_open), "OnOpen")))
        state[0] = "on";
    if (const Site* s = FirstMismatch(kOnCloseSites))
        Log("[scene] hook OnClose off: %s (0x%llX) byte check failed", s->name, static_cast<unsigned long long>(s->va));
    else if ((g_hook_close = Hook(kOnClose, reinterpret_cast<void*>(&H_close), reinterpret_cast<void**>(&o_close), "OnClose")))
        state[1] = "on";
    if (!g_skip_ok) Log("[scene] hook OnSkip off: %s (0x%llX) byte check failed", kSkipSite.name, static_cast<unsigned long long>(kSkipSite.va));
    else if ((g_hook_skip = Hook(kOnSkip, reinterpret_cast<void*>(&H_skip), reinterpret_cast<void**>(&o_skip), "OnSkip")))
        state[2] = "on";
    if (!g_cfg.probes) {
    } else if (!Matches(kSeekSite)) {
        Log("[scene] hook seek-all off: %s (0x%llX) byte check failed", kSeekSite.name, static_cast<unsigned long long>(kSeekSite.va));
    } else if (Hook(kSeekAll, reinterpret_cast<void*>(&H_seek), reinterpret_cast<void**>(&o_seek), "seek-all")) {
        state[3] = "on";
        g_hook_seek = true;
    }
    Log("[scene] %s hooks: OnOpen %s, OnClose %s, OnSkip %s, seek-all %s", what, state[0], state[1], state[2], state[3]);
}

bool OpsAllowed() { return g_cfg.probes; }

// The skip's last step. OnSkip only arms it (skip state +0x20 |= 2); DemoPause's Update then shows the fade element for kinds
// 1 / 2 / 4 (kind 3 shows none), sets +0x29 = 1 and clears bit 2; the fade's end, OnFadeAnimationEnd 0x14310F700, is what
// sets 630A = 1 and calls PageFinished (its tail is kSkipConfirm). A kind-3 page never gets that call (run 20261128-124410:
// the scene stayed frozen with the page open), so once Update has run we do the tail ourselves: 630A = 1, PageFinished(menu
// system). The page closes, the frames resume, and the SkipSequence event's next tick consumes 630A (seek to the event's end
// frame, terminate). Kinds 1 / 2 / 4 get 1.5 s for the game's own fade end first.
struct SkipFinish {
    bool on = false;
    double t0 = 0;
    int kind = -1;
} g_skip_fin;
bool PutByte(std::uintptr_t va, std::uint8_t v) {
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(va) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void ArmSkipFinish(std::uintptr_t dp, double now) { g_skip_fin = {true, now, B(dp + 0x28)}; }
void SkipFinishTick(double now) {
    if (!g_skip_fin.on) return;
    const std::uintptr_t dp = DemoPause(), ss = SkipState();
    char t[300];
    if (!dp || B(dp + 0x18) <= 0) {
        PauseBytes(t, sizeof(t));
        Log("[scene] skip: the pause page closed by itself %.0f ms after OnSkip (kind %d): %s", now - g_skip_fin.t0, g_skip_fin.kind, t);
        g_skip_fin.on = false;
        return;
    }
    const bool updated = ss && (B(ss + 0x20) & 2) == 0 && B(dp + 0x29) == 1;
    // Kinds 1 / 2 / 4 show the fade element, and its end (OnFadeAnimationEnd) does more than our tail (the screen fade,
    // the e240 / e270 pair): only kind 3, which never gets that call, is finished by us; the others are watched.
    if (updated && g_skip_fin.kind == 3) {
        g_skip_fin.on = false;
        const std::uintptr_t ms = mem::Q(A(kMenuSysGlobal));
        if (!g_byte_ok || !g_page_ok || !ms) {
            Log("[scene] skip: the fade end's step is off (630A %s, PageFinished %s); the page stays open", g_byte_ok ? "ok" : "OFF", g_page_ok && ms ? "ok" : "OFF");
            return;
        }
        char before[300];
        PauseBytes(before, sizeof(before));
        const bool ok = PutByte(A(kSkipByte), 1) && CallPage(ms);
        PauseBytes(t, sizeof(t));
        Log("[scene] skip finished (630A = 1, PageFinished: the fade end's step) %s %.0f ms after OnSkip, kind %d: before %s; after %s", ok ? "called" : "FAULTED",
            now - g_skip_fin.t0, g_skip_fin.kind, before, t);
        g_follow = {now + 500, "the skip finish"};
    } else if (now - g_skip_fin.t0 > 3000) {
        g_skip_fin.on = false;
        PauseBytes(t, sizeof(t));
        Log("[scene] skip: %s within 3 s (kind %d): %s", updated ? "the fade end did not close the page" : "the pause did not process OnSkip", g_skip_fin.kind, t);
    }
}

// ---------------------------------------------------------------- Stage C: the pause mirror and the skip (section 45)
bool PeerCan(std::uint16_t cap) { return g_ln.up && g_ln.peer_hello && g_ln.hello_sent && (g_ln.peer.caps & cap) != 0; }

R::MirrorIn MirrorNow(double now) {
    R::MirrorIn in;
    in.pause_sync = g_cfg.pause_sync && g_mirror_ok;
    in.host_save = g_cfg.host_save;
    in.partner = PeerCan(R::kCapPause);
    in.local_cut = g_lc.kind != 0;
    in.local_cut_no = g_lc.cut_no;
    in.partner_cut = g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs;
    in.partner_cut_no = g_pc.cut.cut_no;
    in.linked = g_ep.linked && in.local_cut;
    in.partner_held = g_pc.have && (g_pc.cut.flags & R::kFlagHeld) != 0;  // a held guest has no cutscene: its CUT only on change
    in.held = g_ep.held;
    in.pause_open = g_pause_open.load();
    in.menu_open = (g_lc.gs & (game::kGameStatePauseMenu | game::kGameStateSystemPause)) != 0;
    return in;
}

void SendPause(std::uint32_t cut_no, std::uint8_t kind, std::uint8_t flags) {
    R::PauseMsg m;
    m.cut_no = cut_no;
    m.kind = kind > R::kPageKindMax ? 0 : kind;
    m.flags = flags;
    std::uint8_t b[R::kScnPauseSize];
    if (Send(b, R::EncodePause(g_ln.seq, m, b, sizeof(b)))) ++g_mx.tx_pause;
}
void SendResume(std::uint32_t cut_no, std::uint8_t flags) {
    R::ResumeMsg m;
    m.cut_no = cut_no;
    m.flags = flags;
    std::uint8_t b[R::kScnResumeSize];
    if (Send(b, R::EncodeResume(g_ln.seq, m, b, sizeof(b)))) ++g_mx.tx_resume;
}
void SendSkip(std::uint32_t cut_no, const std::uint8_t (&guid)[16]) {
    R::SkipMsg m;
    m.cut_no = cut_no;
    std::memcpy(m.guid, guid, 16);
    std::uint8_t b[R::kScnSkipSize];
    if (Send(b, R::EncodeSkip(g_ln.seq, m, b, sizeof(b)))) ++g_mx.tx_skip;
}

// The DemoPause object for an open request (nullptr and why when there is none).
std::uintptr_t PauseTarget(const char** why) {
    if (!g_ui_ok || !g_open_ok) return *why = "the open request's byte check", 0;
    const std::uintptr_t dp = DemoPause();
    if (!dp) return *why = "no DemoPause object (the UI is not up)", 0;
    if (mem::Q(dp) != A(kDemoPauseVt)) return *why = "UIG +0x298 is not a DemoPause (vtable)", 0;
    return dp;
}

// `seek`: the skip path's seek-all count before OnSkip ran (a later one says the skip ran: round 34, WatchTick).
void StartWatch(double now, const char* who, long seek) {
    g_mx.watch = true;
    g_mx.watch_at = now + R::kSkipCheckMs;
    g_mx.watch_who = who;
    g_mx.watch_cut_no = g_lc.cut_no;
    std::memcpy(g_mx.watch_guid, g_lc.guid, 16);
    g_mx.watch_seek = seek;
}

void OnRemotePause(const R::PauseMsg& m, double now) {
    ++g_mx.rx_pause;
    const R::MirrorIn in = MirrorNow(now);
    const R::Decision d = R::RemotePauseOpens(in, m);
    const char* held = (m.flags & R::kPauseHeld) ? ", held" : "";
    if (!d.act) {
        if (!in.local_cut && in.partner_cut && R::MirrorGate(in).act)
            Log("[scene] partner paused its cutscene (cut #%u, kind %d): no cutscene here, the banner says so", m.cut_no, m.kind);
        else Log("[scene] partner PAUSE (cut #%u, kind %d%s): ignored (%s)", m.cut_no, m.kind, held, d.why);
        return;
    }
    const char* why = "";
    const std::uintptr_t dp = PauseTarget(&why);
    if (!dp) return Log("[scene] partner PAUSE (cut #%u%s): cannot open the pause here (%s)", m.cut_no, held, why);
    g_mx.echo_open_until = now + R::kEchoMs;
    g_mx.echo_for_skip = false;
    const bool ok = CallOpen(dp, 3);
    if (!ok) g_mx.echo_open_until = 0;
    Log("[scene] partner PAUSE (cut #%u%s; %s): opening the pause (kind 3)%s", m.cut_no, held, d.why, ok ? "" : ": the open FAULTED");
}

void OnRemoteResume(const R::ResumeMsg& m, double now) {
    ++g_mx.rx_resume;
    const R::MirrorIn in = MirrorNow(now);
    const R::Decision d = R::RemoteResumeCloses(in, m);
    const char* held = (m.flags & R::kPauseHeld) ? ", held" : "";
    if (!d.act) {
        if (!in.local_cut && in.partner_cut && R::MirrorGate(in).act) Log("[scene] partner resumed its cutscene (cut #%u)", m.cut_no);
        else Log("[scene] partner RESUME (cut #%u%s): ignored (%s)", m.cut_no, held, d.why);
        return;
    }
    if (!g_continue_ok) return Log("[scene] partner RESUME (cut #%u%s): cannot close the pause here (OnContinue's byte check)", m.cut_no, held);
    g_mx.echo_close_until = now + R::kEchoMs;
    const bool ok = CallVoid(kOnContinue);
    if (!ok) g_mx.echo_close_until = 0;
    Log("[scene] partner RESUME (cut #%u%s; %s): closing the pause (OnContinue)%s", m.cut_no, held, d.why, ok ? "" : ": FAULTED");
}

// The guest's skip mirror of the host's skip (proven: runs 144915 / 145212): our pause first (kind 3, an echo with no "Paused
// by" banner), then OnSkip past our refusal 300 ms after it opened and the 3 s check (SkipMirrorTick, WatchTick). The caller
// checked g_skipctl_ok and that no skip is under way. nullptr: started (`*open`: the pause was already open); else why not.
const char* StartSkipMirror(double now, bool* open) {
    g_mx.skip_cut_no = g_lc.cut_no;
    std::memcpy(g_mx.skip_guid, g_lc.guid, 16);
    *open = g_pause_open.load();
    if (*open) {
        g_mx.skip_phase = 2;
        g_mx.skip_t = g_mx.open_since;
        return nullptr;
    }
    const char* why = "";
    const std::uintptr_t dp = PauseTarget(&why);
    if (!dp) return why;
    g_mx.echo_open_until = now + R::kEchoMs;
    g_mx.echo_for_skip = true;
    if (!CallOpen(dp, 3)) {
        g_mx.echo_open_until = 0;
        return "the pause open FAULTED";
    }
    g_mx.skip_phase = 1;
    g_mx.skip_t = now;
    return nullptr;
}

// Round 34: is this game following into the host's section (its area follow awaits / runs / settles for it)?
bool IntroFollowing(std::uint16_t section) {
    if (!section) return false;
    if (g_af.st.awaiting && g_af.st.target == section) return true;
    return (g_af.stage == R::FollowStage::settling || g_af.stage == R::FollowStage::running) && g_af.target == section;
}

// Round 34: the host's SKIP that RemoteSkipApplies refused (the section intro has no root GUID): kept for this game's copy
// of the host's section intro (R::IntroSkipKeep)? false: not this rule's (the caller logs the plain refusal).
bool IntroKeep(const R::SkipMsg& m, double now, const char* why, const char* gt, const char* gl, const char* nm) {
    if (!g_cfg.intro_link) return false;
    const R::IntroIn in = IntroNow(now);
    const R::Decision k = R::IntroSkipKeep(in, IntroFollowing(in.host_section), m.cut_no, g_pc.cut.cut_no);
    if (!k.act) {
        Log("[scene] host skipped (cut #%u, guid %s%s): ignored here (%s; ours kind %d guid %s; section intro: %s)", m.cut_no, gt, nm, why, g_lc.kind, gl, k.why);
        return true;
    }
    if (!g_skipctl_ok) {
        Log("[scene] host skipped (guid %s%s): NOT skipped here (the OnSkip detour is off)", gt, nm);
        return true;
    }
    if (g_intro.kept) Log("[scene] section intro: the host's skip (cut #%u) replaced by its newer one", g_intro.kept_cut_no);
    g_intro.kept = true;
    g_intro.kept_ms = now;
    g_intro.kept_cut_no = m.cut_no;
    g_intro.kept_no = g_intro.t.live_no;
    g_intro.kept_section = in.host_section;
    g_intro.kept_host_in = in.host_in_ms;
    g_intro.kept_host_cut = in.host_cut_ms;
    std::memcpy(g_intro.kept_guid, in.host_guid, 16);
    g_intro.wait_why = nullptr;
    Log("[scene] section intro: the host skipped its intro (cut #%u, %s, section #%u; its cutscene began %.1f s after its arrival): kept for this "
        "game's copy (%s)",
        m.cut_no, R::SectionName(in.host_section), g_intro.kept_no, (in.host_cut_ms - in.host_in_ms) / 1000.0, k.why);
    return true;
}

void OnRemoteSkip(const R::SkipMsg& m, double now) {
    ++g_mx.rx_skip;
    char gt[40], gl[40], nm[64];
    R::GuidText(m.guid, gt, sizeof(gt));
    R::GuidText(g_lc.guid, gl, sizeof(gl));
    CutTag(m.guid, nm, sizeof(nm));
    const R::Decision d = R::RemoteSkipApplies(g_cfg.role == 2, g_cfg.host_save, g_lc.kind != 0, g_lc.guid, m);
    if (!d.act) {
        if (g_cfg.role == 2 && g_cfg.host_save && IntroKeep(m, now, d.why, gt, gl, nm)) return;
        return Log("[scene] host skipped (cut #%u, guid %s%s): ignored here (%s; ours kind %d guid %s)", m.cut_no, gt, nm, d.why, g_lc.kind, gl);
    }
    if (!g_skipctl_ok) return Log("[scene] host skipped (guid %s%s): NOT skipped here (the OnSkip detour is off)", gt, nm);
    if (g_mx.skip_phase) return Log("[scene] host skipped (guid %s%s): a skip is already under way here", gt, nm);
    bool open = false;
    if (const char* why = StartSkipMirror(now, &open)) return Log("[scene] host skipped (guid %s%s): NOT skipped here (%s)", gt, nm, why);
    Log("[scene] host skipped (cut #%u, guid %s%s): skipping here too (%s)", m.cut_no, gt, nm, open ? "the pause is open" : "opening the pause first");
}

// Round 34: the kept SKIP, each tick (R::IntroSkipDue on the kept host fields: it still runs after the host's CUT ended).
void IntroSkipTick(double now) {
    if (!g_intro.kept) return;
    if (g_intro.t.live_no != g_intro.kept_no) {
        g_intro.kept = false;
        return Log("[scene] section intro: the host's skip (cut #%u) dropped (the host left its section #%u)", g_intro.kept_cut_no, g_intro.kept_no);
    }
    R::IntroIn in;
    IntroLocal(in);
    in.host_section = g_intro.kept_section;
    in.host_in_ms = g_intro.kept_host_in;
    in.host_cut_ms = g_intro.kept_host_cut;
    std::memcpy(in.host_guid, g_intro.kept_guid, 16);
    const char* why = "";
    R::KeptSkip k = R::IntroSkipDue(in, g_intro.kept_ms, now, &why);
    // never into a load, nor over another skip under way here
    if (k == R::KeptSkip::run && g_intro.loading) k = R::KeptSkip::wait, why = "a load runs here";
    if (k == R::KeptSkip::run && g_mx.skip_phase) k = R::KeptSkip::wait, why = "a skip is already under way here";
    if (k == R::KeptSkip::wait) {
        if (why != g_intro.wait_why) Log("[scene] section intro: the host's skip (cut #%u) waits (%s)", g_intro.kept_cut_no, why);
        g_intro.wait_why = why;
        return;
    }
    g_intro.kept = false;
    if (k == R::KeptSkip::drop) return Log("[scene] section intro: the host's skip (cut #%u) dropped (%s)", g_intro.kept_cut_no, why);
    const double in_s = (now - g_lc.kind_since) / 1000.0, after_s = (now - g_intro.kept_ms) / 1000.0;
    bool open = false;
    if (const char* fail = StartSkipMirror(now, &open))
        return Log("[scene] section intro: the host's skip (cut #%u) NOT applied here (%s; this game's cut #%u, %.1f s in)", g_intro.kept_cut_no, fail, g_lc.cut_no,
                   in_s);
    Log("[scene] section intro: the host's skip (cut #%u) applies to this game's copy (cut #%u, %.1f s in, %.1f s after the SKIP): skipping here too (%s)",
        g_intro.kept_cut_no, g_lc.cut_no, in_s, after_s, open ? "the pause is open" : "opening the pause first");
}

// The detours' events: our pause opened / closed, our skip ran.
void OnHookEvents(double now) {
    HookEv ev[16];
    const int n = TakeEv(ev);
    for (int i = 0; i < n; ++i) {
        const HookEv& e = ev[i];
        const R::MirrorIn in = MirrorNow(now);
        // OnSkip ran (a refused one pushes no event): a kind-3 page never gets the game's fade end, so arm our finish
        if (e.type == EvType::skip) {
            if (const std::uintptr_t dp = DemoPause()) ArmSkipFinish(dp, now);
        }
        if (e.type == EvType::open) {
            g_mx.open_since = now;
            const bool echo = g_mx.echo_open_until > 0 && now <= g_mx.echo_open_until;
            if (echo) {
                g_mx.echo_open_until = 0;
                g_mx.by_partner = !g_mx.echo_for_skip;
                if (g_mx.echo_for_skip) Log("[scene] host skipped: pause page opened here for the skip (kind %d)", e.kind);
                else Log("[scene] partner paused: pause page opened (kind %d)", e.kind);
                continue;
            }
            g_mx.by_partner = false;
            if (!g_mirror_ok) continue;
            const R::Decision d = R::LocalOpenSends(in, false);
            if (d.act) {
                SendPause(g_lc.cut_no, static_cast<std::uint8_t>(e.kind < 0 ? 0 : e.kind), 0);
                Log("[scene] local pause (kind %d, cut #%u): PAUSE sent (%s)", e.kind, g_lc.cut_no, d.why);
            } else {
                Log("[scene] local pause (kind %d, cut #%u): not sent (%s)", e.kind, g_lc.cut_no, d.why);
            }
        } else if (e.type == EvType::close) {
            const bool skip_bytes = e.b29 > 0 || e.b630 > 0;
            const bool echo = g_mx.echo_close_until > 0 && now <= g_mx.echo_close_until;
            if (echo) g_mx.echo_close_until = 0;
            g_mx.by_partner = false;
            if (!g_mirror_ok) continue;
            const R::Decision d = R::LocalCloseSends(in, echo, skip_bytes);
            if (d.act) {
                SendResume(g_lc.cut_no, 0);
                Log("[scene] local resume (cut #%u): RESUME sent (%s)", g_lc.cut_no, d.why);
            } else if (echo) {
                Log("[scene] partner resumed: pause page closed");
            } else if (skip_bytes) {
                Log("[scene] pause closed by a skip (+0x29 %d, 630A %d): no RESUME", e.b29, e.b630);
            } else {
                Log("[scene] local resume (cut #%u): not sent (%s)", g_lc.cut_no, d.why);
            }
        } else if (g_cfg.role == 1 && g_skipctl_ok) {
            char gt[40], nm[64];
            R::GuidText(g_lc.guid, gt, sizeof(gt));
            CutTag(g_lc.guid, nm, sizeof(nm));
            const char* why = !g_cfg.host_save ? "host_save=0" : g_lc.kind == 0 ? "no cutscene here" : !PeerCan(R::kCapSkip) ? "no partner with the skip" : nullptr;
            if (!why) {
                SendSkip(g_lc.cut_no, g_lc.guid);
                Log("[scene] host skip (cut #%u, guid %s%s): SKIP sent", g_lc.cut_no, gt, nm);
            } else {
                Log("[scene] host skip (cut #%u, guid %s%s): not sent (%s)", g_lc.cut_no, gt, nm, why);
            }
            if (g_lc.kind) StartWatch(now, "host skip", e.seek);
        } else if (g_cfg.role == 2 && g_skipctl_ok) {
            const R::Decision d = R::MaySkip(static_cast<R::GuestSkip>(g_cfg.guest_skip), true, g_cfg.host_save, g_ep.linked && g_lc.kind != 0);
            Log("[scene] guest skip allowed (%s)", d.why);
            if (g_lc.kind) StartWatch(now, "guest skip", e.seek);
        }
    }
}

// The held guest's START (the hold keeps it from the game; input::RidePadButtons records the pad before that) and the
// scene 5 / 6 debug actions: PAUSE / RESUME to the host, for the host's cutscene.
bool SendHeld(R::Press p, const char* src, double now) {
    const R::MirrorIn in = MirrorNow(now);
    if (p == R::Press::none || !R::MirrorGate(in).act || !in.held || !in.partner_cut) return false;
    if (p == R::Press::pause) SendPause(g_pc.cut.cut_no, 0, R::kPauseHeld);
    else SendResume(g_pc.cut.cut_no, R::kPauseHeld);
    Log("[scene] held: %s: %s sent to the host (its cut #%u)", src, p == R::Press::pause ? "PAUSE" : "RESUME", g_pc.cut.cut_no);
    return true;
}
void HeldPressTick(double now) {
    if (!g_mirror_ok || g_cfg.role != 2) return;
    const bool held = g_ep.held && overlay::input::WaitBlocked();
    const bool down = held && (overlay::input::RidePadButtons(300) & kPadStart) != 0;
    if (down && !g_mx.start_prev && now - g_mx.press_ms >= R::kPressGapMs) {
        g_mx.press_ms = now;
        const R::MirrorIn in = MirrorNow(now);
        const R::Press p = R::HeldPress(in, (g_pc.cut.flags & R::kFlagPaused) != 0);
        if (!SendHeld(p, "START", now)) Log("[scene] held: START: nothing sent (%s)", R::MirrorGate(in).act ? "the host is not in a cutscene" : R::MirrorGate(in).why);
    }
    g_mx.start_prev = down;
}

void SkipMirrorTick(double now) {
    char gt[40];
    R::GuidText(g_mx.skip_guid, gt, sizeof(gt));
    if (g_mx.skip_phase == 1) {
        if (g_pause_open.load()) {
            g_mx.skip_phase = 2;
            g_mx.skip_t = now;
        } else if (now - g_mx.skip_t > R::kSkipOpenWaitMs) {
            g_mx.skip_phase = 0;
            Log("[scene] host skipped: NOT skipped here (the pause did not open within 2 s; guid %s)", gt);
        }
    }
    if (g_mx.skip_phase == 2 && now - g_mx.skip_t >= R::kSkipSettleMs) {
        g_mx.skip_phase = 0;
        if (!g_pause_open.load()) Log("[scene] host skipped: the pause closed before OnSkip (guid %s): OnSkip not called", gt);
        const long seek = g_skip_seek_n;
        const bool ok = g_pause_open.load() && CallSkipOriginal();
        if (ok) {
            Log("[scene] host skipped: OnSkip called here (guid %s)", gt);
            if (const std::uintptr_t dp = DemoPause()) ArmSkipFinish(dp, now);  // CallSkipOriginal skips the detour
        } else if (g_pause_open.load()) Log("[scene] host skipped: OnSkip FAULTED here (guid %s)", gt);
        g_mx.watch = true;
        g_mx.watch_at = now + R::kSkipCheckMs;
        g_mx.watch_who = "host skipped";
        g_mx.watch_cut_no = g_mx.skip_cut_no;
        std::memcpy(g_mx.watch_guid, g_mx.skip_guid, 16);
        g_mx.watch_seek = seek;
    }
}

void WatchTick(double now) {
    if (!g_mx.watch || now < g_mx.watch_at) return;
    g_mx.watch = false;
    char gt[40], nm[64];
    R::GuidText(g_mx.watch_guid, gt, sizeof(gt));
    CutTag(g_mx.watch_guid, nm, sizeof(nm));
    const bool landed = R::SkipLanded(g_mx.watch_cut_no, g_mx.watch_guid, g_lc.kind, g_lc.cut_no, g_lc.guid);
    // Round 34 (run 20261128-212618): a skip that worked leaves the cutscene state on for ~34 s (the scene's remainder, then a
    // bound tail), so "still plays after 3 s" is no proof of a failure. The skip's own seek-all (the menu skip path
    // 0x143574EA5, ~140 ms after OnSkip; the probes' detour) is: counted as the skip having run.
    const bool seeked = g_hook_seek && g_skip_seek_n != g_mx.watch_seek;
    if (std::strcmp(g_mx.watch_who, "host skipped") == 0) {
        if (landed) Log("[scene] host skipped: skipped here too (guid %s%s; now kind %d, cut #%u)", gt, nm, g_lc.kind, g_lc.cut_no);
        else if (seeked)
            Log("[scene] host skipped: skipped here too (the skip path's seek-all ran; the cutscene state is still on: guid %s%s, kind %d, cut #%u)", gt, nm,
                g_lc.kind, g_lc.cut_no);
        else Log("[scene] host skipped: NOT skipped here after 3 s (guid %s%s; frame %u / %u)", gt, nm, g_lc.frame, g_lc.stop);
    } else {
        if (landed) Log("[scene] %s: the cutscene ended here within 3 s (guid %s%s; now kind %d, cut #%u)", g_mx.watch_who, gt, nm, g_lc.kind, g_lc.cut_no);
        else if (seeked)
            Log("[scene] %s: the cutscene still plays here after 3 s (guid %s%s; frame %u / %u), but the skip ran (the skip path's seek-all)", g_mx.watch_who,
                gt, nm, g_lc.frame, g_lc.stop);
        else Log("[scene] %s: the cutscene still plays here after 3 s (guid %s%s; frame %u / %u)", g_mx.watch_who, gt, nm, g_lc.frame, g_lc.stop);
    }
}

void MirrorTick(double now) {
    if (!g_hook_open && !g_hook_close && !g_hook_skip) return;
    OnHookEvents(now);
    if (g_mx.echo_open_until > 0 && now > g_mx.echo_open_until) {
        g_mx.echo_open_until = 0;
        Log("[scene] %s: no OnOpen within 2 s (the game did not open the pause)", g_mx.echo_for_skip ? "host skipped" : "partner PAUSE");
    }
    if (g_mx.echo_close_until > 0 && now > g_mx.echo_close_until) {
        g_mx.echo_close_until = 0;
        Log("[scene] partner RESUME: no OnClose within 2 s (the pause stays open)");
    }
    HeldPressTick(now);
    IntroSkipTick(now);  // round 34: the host's SKIP kept for this game's copy of its section intro
    SkipMirrorTick(now);
    WatchTick(now);
}

// After Presence: the guest's OnSkip refusal for the detour (and the Skip item's hiding at the next OnOpen).
void SkipRuleTick() {
    if (!g_skipctl_ok || g_cfg.role != 2) return;
    const R::Decision d = R::MaySkip(static_cast<R::GuestSkip>(g_cfg.guest_skip), true, g_cfg.host_save, g_ep.linked && g_lc.kind != 0);
    g_skip_refuse.store(d.act ? nullptr : d.why);
}

void FollowTick(double now) {
    SkipFinishTick(now);
    if (!g_follow.what || now < g_follow.at) return;
    char t[300];
    PauseBytes(t, sizeof(t));
    Log("[scene] 0.5 s after %s: %s", g_follow.what, t);
    g_follow.what = nullptr;
}

// ---------------------------------------------------------------- Stage E: linear sections (design section 7, section 46)
int Ar(std::uint16_t a) { return a == R::kNoArea ? -1 : static_cast<int>(a); }

// Round 34: this game is in a load or its setup: the host's kSecIn test (HostSectionTick), for the guest's arrival (the area
// manager already names the target area during the load and the loading screen's Accept wait; coop::WorldReady is "the
// player entity stable 5 s", not "the load is over": run 20261128-211912, true 6.5 s before the Accept). Review fix: also the
// switch itself (AreaChanging bit 29; the pending area is read only under it) and the loading screen's Accept wait
// (WaitCloseLoadingScreen bit 41, cleared by OnPressAccept; story_jump.cpp's Accept test sees Loading clear then).
bool LocalLoading(const Local& l) {
    constexpr std::uint64_t kLoadBits = (1ull << 22) | (1ull << 26) | R::kGsAreaChanging | (1ull << 41);  // Loading, Setup, AreaChanging, WaitCloseLs
    return !l.gs_ok || game::LoadOrSetup(nullptr, nullptr) != nullptr || ((l.cur | l.req) & kLoadBits) != 0;
}

// The area manager's pending area (RequestSwitchArea's store): kNoArea when none or its check failed.
std::uint16_t ReadPending() {
    if (!g_pending_ok) return R::kNoArea;
    const std::uintptr_t mgr = mem::Q(A(kAreaMgrGlobal));
    std::uint16_t p = R::kNoArea;
    return mgr && mem::Rd(mgr + kAreaMgrPending, p) ? p : R::kNoArea;
}

void BitsText(std::uint64_t gs, char* out, std::size_t cap) {
    static const struct {
        std::uint64_t bit;
        const char* name;
    } kBits[] = {{R::kGsSubspace, "Subspace"},          {R::kGsKnotSpace, "KnotSpace"},          {R::kGsGameOver, "GameOver"},
                 {R::kGsBossBattle, "BossBattle"},      {R::kGsNight, "Night"},                  {R::kGsWW1, "WW1"},
                 {R::kGsBeach, "M650Beach"},            {R::kGsHiggsFight, "HiggsFistfight"},    {R::kGsStaySubspace, "StaySubspace"},
                 {R::kGsCliffMemories, "MemoriesOfCliff"}, {R::kGsStaffRoll, "EndingStaffRoll"}, {R::kGsFiringRange, "FiringRange"}};
    out[0] = 0;
    std::size_t n = 0;
    for (const auto& e : kBits) {
        if (!(gs & e.bit) || n + 1 >= cap) continue;
        const int w = std::snprintf(out + n, cap - n, "%s%s", n ? ", " : "", e.name);
        if (w < 0) break;
        n += static_cast<std::size_t>(w);
        if (n >= cap) n = cap - 1;
    }
    if (!out[0]) std::snprintf(out, cap, "none");
}

// The host's area tracker (every tick, its own reads): the section edges for story follow (GetSectionEvents) and its AREA.
void HostSectionTick(double now, const Local& l) {
    if (g_cfg.role != 1 || !g_cfg.section) return;
    const std::uint64_t gs = g_lc.gs;
    constexpr std::uint64_t kLoadBits = (1ull << 22) | (1ull << 26);  // DSGameState Loading, Setup
    R::SectionIn in;
    in.now = now;
    in.loading = game::LoadOrSetup(nullptr, nullptr) != nullptr || (gs & kLoadBits) != 0;
    in.ok = l.area_ok;
    in.area = l.area;
    in.changing = (gs & R::kGsAreaChanging) != 0;
    in.pending_ok = g_pending_ok;
    g_pending_now = in.changing ? ReadPending() : R::kNoArea;
    in.pending = g_pending_now;
    const R::SectionOut o = R::StepSection(g_hs, in);
    const std::uint64_t named = gs & R::kAreaGsMask & ~R::kGsAreaChanging;
    if (l.gs_ok && named != g_bits_logged) {
        g_bits_logged = named;
        char t[200];
        BitsText(named, t, sizeof(t));
        Log("[scene] host state bits: %s (gs 0x%llX)", t, static_cast<unsigned long long>(gs));
    }
    if (o.edge == R::SectionEdge::none) return;
    ++g_sev.edges;
    g_sev.edge = static_cast<int>(o.edge);
    g_sev.story = o.story;
    g_sev.cancelled = o.cancelled;
    g_sev.from = o.from;
    g_sev.to = o.to;
    g_sev.section = o.section;
    const char* tail = o.first    ? " (the first reading: the session's own load carries it)"
                       : !o.story ? " (reached by a load: no story follow)"
                                  : "";
    const bool entering = g_hs.phase == R::kSecEntering;
    const int to = entering && o.edge != R::SectionEdge::end ? static_cast<int>(o.section) : Ar(o.to);
    switch (o.edge) {
        case R::SectionEdge::start:
            Log("[scene] host area %d -> %d: section start (%s, section #%u%s)%s", Ar(o.from), to, R::SectionName(o.section), g_hs.no,
                entering ? ", changing" : "", tail);
            break;
        case R::SectionEdge::moved:
            Log("[scene] host area %d -> %d: section moved to %s (section #%u)%s", Ar(o.from), to, R::SectionName(o.section), g_hs.no, tail);
            break;
        case R::SectionEdge::end:
            if (o.cancelled)
                Log("[scene] host area %d -> %d: section end (%s, %.1f s): the change to %d did not come within 3 s", Ar(o.from), Ar(o.to),
                    R::SectionName(o.section), o.lasted_ms / 1000.0, static_cast<int>(o.section));
            else
                Log("[scene] host area %d -> %d: section end (%s, %.1f s)%s", Ar(o.from), Ar(o.to), R::SectionName(o.section), o.lasted_ms / 1000.0,
                    tail);
            break;
        case R::SectionEdge::none: break;
    }
}

// The host's AREA: on a change and every 2 s, to a guest that can read it.
void AreaSendTick(double now) {
    if (g_cfg.role != 1 || !g_cfg.section || !g_hs.have || !PeerCan(R::kCapArea)) return;
    const R::AreaMsg m = R::AreaOf(g_hs, g_pending_now, g_lc.gs);
    if (g_al.sent_any && !R::AreaChanged(m, g_al.last) && now < g_al.next_ms) return;
    std::uint8_t b[R::kScnAreaSize];
    if (!Send(b, R::EncodeArea(g_ln.seq, m, b, sizeof(b)))) return;
    if (!g_al.tx)
        Log("[scene] AREA sent to the guest (area %d, %s%s%s; on a change and every 2 s)", Ar(m.area), R::PhaseName(m.phase), m.section ? ", " : "",
            m.section ? R::SectionName(m.section) : "");
    ++g_al.tx;
    g_al.sent_any = true;
    g_al.last = m;
    g_al.next_ms = now + R::kAreaRepeatMs;
}

// Round 33 S2 (round 32 E for the flashbacks): the guest of a host-held save session takes every area change of the host's
// itself (R::FollowDecide): once the host's area has differed from this game's for 2 s with no change under way on the host,
// this game requests the same area change (storyjump::FollowAreaAt) at the host's own position when that is fresh (< 1 s)
// and in the host's area, else at the area's arrival point, else (the way back) at its pose before its last follow, else it
// waits. Into each linear section (the flashbacks, the Beach, Frange, the nightmares), from one to the next, back out to the
// open world and across the open regions. Never while its own change runs, while a save of the host's is on its way to it
// (story follow: that load lands it there), within 10 s of its last area change, or into a load or a cutscene (the world
// gate); a refused try again after 3 s, each distinct reason logged once. An area entered this way has no mission on the
// guest: the host's next save there (story follow; for the flashbacks the exit save) brings the mission state.
void AreaFollowTick(double now, const Local& l, const R::AreaMsg& p, bool fresh, bool loading) {
    storyjump::FollowTick(now);
    if (g_cfg.role != 2) return;
    const char* incoming = coop::HostSaveIncoming();
    R::FollowIn in;
    in.on = g_cfg.host_save && coop::Active() && coop::SessionRole() == 2 && coop::WorldReady(nullptr);
    in.all = g_cfg.follow_area;
    in.fresh = fresh;
    in.host = p;
    in.local_ok = l.area_ok;
    in.local_area = l.area;
    in.running = storyjump::FollowBusy();
    in.incoming = incoming != nullptr;
    in.local_loading = loading;  // round 34: landed when out of the load, not at the request
    in.now = now;
    const R::FollowOut o = R::FollowDecide(g_af.st, in);
    g_af.stage = o.stage;
    g_af.target = o.target;
    if (o.landed)
        Log("[scene] section follow: in area %d with the host after %.1f s", static_cast<int>(l.area), o.landed_after_ms / 1000.0);
    if (o.stage == R::FollowStage::off && o.act == R::FollowAct::none) g_af.last[0] = 0;  // nothing to follow: a new wait logs again
    const int to = static_cast<int>(o.target), cur = static_cast<int>(l.area);
    auto wait = [&](const char* why) {
        if (std::strcmp(why, g_af.last) == 0) return;
        std::snprintf(g_af.last, sizeof(g_af.last), "%s", why);
        Log("[scene] section follow: the area change to %s (area %d) waits: %s", R::AreaLabel(to), to, why);
    };
    if (o.act == R::FollowAct::wait) return wait(incoming ? incoming : o.why);
    if (o.act != R::FollowAct::follow) return;
    // where it lands
    double hp[3] = {};
    float yaw = 0;
    bool riding = false;
    double rx = 0;
    const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
    storyrules::ArrivalPose ap{};
    R::FollowPoseIn pi;
    pi.host_ok = have;
    pi.host_age_ms = have ? now - rx : 1e18;
    pi.host_in_area = have && g_pa.since_area == o.target && R::HostPoseInArea(rx, g_pa.area_since);
    pi.host_riding = riding;
    pi.arrival_ok = storyrules::ArrivalPoint(to, &ap);
    pi.origin_ok = storyjump::FollowOriginArea() == to;
    const R::FollowPose pose = R::ChooseFollowPose(pi);
    if (pose == R::FollowPose::none) {
        R::FollowRefused(g_af.st, now);
        g_af.stage = R::FollowStage::waiting;
        return wait(have && riding ? "the host rides (no floor to land on) and the area has no arrival point"
                                   : "no fresh host position in that area and the area has no arrival point");
    }
    char m[200] = {};
    bool ok = false;
    switch (pose) {
        case R::FollowPose::host: ok = storyjump::FollowAreaAt(to, hp, yaw, m, sizeof(m)); break;
        case R::FollowPose::arrival: ok = storyjump::FollowArea(to, m, sizeof(m)); break;
        case R::FollowPose::origin: ok = storyjump::FollowArea(-1, m, sizeof(m)); break;
        case R::FollowPose::none: break;
    }
    if (!ok) {
        // review fix: a refusal of this game's own Sam (a ride, a menu: only the player's input clears it) waits without a hold
        const bool local = storyjump::FollowRefusedOnSam();
        R::FollowRefused(g_af.st, now, local);
        g_af.stage = R::RefusedStage(local);
        return wait(m[0] ? m : "the area change was refused");
    }
    R::FollowRequested(g_af.st, now, o.target);
    g_af.last[0] = 0;
    Log("[scene] section follow: the host is in %s (area %d): this game follows by the same area change (area %d -> %d, %s): %s", R::AreaLabel(to), to,
        cur, to, R::FollowPoseText(pose), m);
}

// Round 34: the section intro's anchors (R::StepIntroTrack): the host's section start seen live, then this game's arrival
// in it out of its load. A guest of a host_save=1 session with section_intro_link=1.
void IntroTrackTick(double now, const Local& l, const R::AreaMsg& p, bool fresh, bool loading) {
    if (!g_cfg.intro_link) return;
    if (l.area_ok) g_intro.area = l.area;
    g_intro.loading = loading;
    R::IntroTrackIn in;
    in.now = now;
    in.fresh = fresh;
    in.host = p;
    in.local_ok = l.area_ok;
    in.local_area = l.area;
    in.local_loading = loading;
    const R::IntroTrackOut o = R::StepIntroTrack(g_intro.t, in);
    if (o.host_in) Log("[scene] section intro: the host arrived in %s (section #%u)", R::SectionName(g_intro.t.section), g_intro.t.live_no);
    if (o.local_in && g_intro.t.host_in_ms > 0)
        Log("[scene] section intro: this game arrived in %s (area %d, out of its load) %.1f s after the host", R::SectionName(g_intro.t.section),
            static_cast<int>(l.area), (now - g_intro.t.host_in_ms) / 1000.0);
    else if (o.local_in)
        Log("[scene] section intro: this game arrived in %s (area %d, out of its load) before the host's arrival was seen", R::SectionName(g_intro.t.section),
            static_cast<int>(l.area));
}

// ---------------------------------------------------------------- round 35 S0: the guest in a section (rescue_rules.hpp)
// A guest of a host_save=1 session with section follow and section_rescue=1, in a linear section (docs/coop-session.md "The
// guest down in a section"). Hidden run 20261129-110523: her goto left her hanging over no ground at Cliff's z, she fell for
// 8 s, went down (PlayerDied, then the Seam) and her section follow waited for her Sam forever.
//   the fall rescue   falling (rescue::rules::FallStep) long enough, or far below the host / over no ground: placed at the
//                     host's fresh position in her area (PlaceOn mode 1), else at the game's own safe position (Unstuck)
//   the death guard   while she falls (and 3 s after a rescue): a lethal write to her health is dropped (ride_together's
//                     byte-checked health setter hook; off when that hook is off). Combat outside a fall stays lethal.
//   the down timeout  down (KnotSpace / bit 42) 20 s in a section: the host's story-follow save loads in the Seam (coop), else
//                     her section follow is forced past its Sam gate when the host is in another area, else one wait line.
namespace RR = rescue::rules;
constexpr std::uint64_t kGsPlayerDiedBit = 1ull << 42;  // the player's death state (0x1428FD570 sets it; bossrules::kGsPlayerDied)
constexpr double kRescueRayMs = 250;                    // the ground ray under her while she falls (4 Hz)
constexpr double kGuardAfterRescueMs = 3000;            // the death guard stays on this long after a rescue
struct GuestRescue {
    RR::FallTrack fall;
    double last_ms = -1;     // the newest rescue
    int rescues = 0;
    double ray_next = 0;
    bool no_ground = false;  // the newest ray while falling found nothing within kRayDownM
    char refused[160] = {};  // the newest refusal logged (each logged once)
    RR::DownTrack down;
    int section = -1;        // her linear section (kept while she is down: the Seam's area read is not hers)
    int guard = -3;          // the death guard's newest state (ride::SectionGuard; -3 never asked)
    bool down_force = false;
    double fall_x = 0, fall_y = 0;  // where the fall started (the log)
    double refused_ms = -1;  // review fix: the newest refused try in this fall (RescueIn::refused_ms)
    int host_refusals = 0;   // review fix: tries to the host refused in this fall
} g_rs;

void RescueRefused(const char* what, const char* why) {
    char line[160];
    std::snprintf(line, sizeof(line), "%s: %s", what, why && why[0] ? why : "refused");
    if (std::strcmp(line, g_rs.refused) == 0) return;
    std::snprintf(g_rs.refused, sizeof(g_rs.refused), "%s", line);
    Log("[rescue] %s", line);
}

void RescueGuard(std::uintptr_t sam) {
    const int st = ride::SectionGuard(sam);
    const int was = g_rs.guard;
    g_rs.guard = st;
    if (st == was || st == -2) return;
    if (st == 1) Log("[rescue] death guard on: she falls in %s (a lethal health write is dropped)", R::AreaLabel(g_rs.section));
    else if (st == 0 && was == 1) Log("[rescue] death guard off");
    else if (st == -1 && sam) Log("[rescue] death guard unavailable: the health setter hook is off (ride_together=0 or its byte check)");
}

void RescueTick(double now, const Local& l, game::Entity* local) {
    if (!g_cfg.rescue) return;
    // Review fix: only as the guest of a live co-op session (GuestSectionTick's in.session); a dropped link or a leftover
    // role=guest ini plays alone: the guard and the down force off, nothing tracked.
    if (!(coop::Active() && coop::SessionRole() == 2)) {
        RescueGuard(0);
        if (g_rs.down_force) {
            g_rs.down_force = false;
            coop::SetStoryDownForce(false);
            Log("[rescue] down: she is up again (or out of the section)");
        }
        g_rs.fall = RR::FallTrack{}, g_rs.down = RR::DownTrack{};
        g_rs.refused_ms = -1, g_rs.host_refusals = 0;
        return;
    }
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    const bool down = l.gs_ok && ((l.cur | l.req) & (R::kGsKnotSpace | kGsPlayerDiedBit)) != 0;
    if (l.area_ok && R::LinearArea(l.area)) g_rs.section = l.area;
    else if (l.area_ok && !down) g_rs.section = -1;
    const bool in_section = g_rs.section >= 0;
    // Review fix: a cutscene, her Sam bound to a sequence (a scripted move), a load or an area change: no fall is tracked, no
    // guard, no rescue (a scripted drop is the scene's); a goto placing her: its own tracker owns her falls.
    const bool scene = l.kind != 0 || (l.seq_ok && l.bound) || LocalLoading(l) || dev::GotoMoving();
    // ---- the fall
    double pos[3] = {};
    const bool have_pos = sam && !down && mem::Read(sam + game::entity_off::kPosition, pos, sizeof(pos)) && std::isfinite(pos[2]);
    double fall_ms = 0;
    if (in_section && have_pos && !scene) fall_ms = RR::FallStep(g_rs.fall, pos[2], now);
    else g_rs.fall = RR::FallTrack{};
    if (fall_ms <= 0) {
        g_rs.no_ground = false, g_rs.ray_next = 0;
        g_rs.refused_ms = -1, g_rs.host_refusals = 0;
        if (have_pos) g_rs.fall_x = pos[0], g_rs.fall_y = pos[1];
    } else if (now >= g_rs.ray_next) {
        g_rs.ray_next = now + kRescueRayMs;
        double gz = 0;
        g_rs.no_ground = dev::GroundUnder(pos[0], pos[1], pos[2] + RR::kRayUpM, pos[2] - RR::kRayDownM, &gz) == 0;
    }
    const bool guard_on = in_section && sam && !down && !scene && (fall_ms > 0 || (g_rs.last_ms >= 0 && now - g_rs.last_ms < kGuardAfterRescueMs));
    RescueGuard(guard_on ? sam : 0);
    if (fall_ms > 0) {
        double hp[3] = {};
        float yaw = 0;
        bool riding = false;
        double rx = 0;
        const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
        RR::RescueIn in;
        in.on = true;
        in.in_section = in_section;
        in.riding = ride::Carried();
        in.fall_ms = fall_ms;
        in.z = pos[2];
        in.host_ok = have && now - rx <= RR::kHostFreshMs && g_pa.since_area == g_rs.section && R::HostPoseInArea(rx, g_pa.area_since);
        in.host_riding = riding;
        in.host_z = hp[2];
        in.no_ground = g_rs.no_ground;
        in.now = now;
        in.last_ms = g_rs.last_ms;
        in.refused_ms = g_rs.refused_ms;
        in.host_refusals = g_rs.host_refusals;
        const RR::Rescue r = RR::RescueDecide(in);
        if (r != RR::Rescue::none) {
            char m[200] = {};
            // review fix: the placement gate first (a vehicle, carried, a ladder, a sequence, a save, a scene's wait): a refusal
            // is retried after kRescueRetryMs, and after kHostRefusalsMax to the host the safe position is tried instead
            const bool gate_ok = game::PlacementGate(m, sizeof(m)) == 0;
            const bool ok = gate_ok && (r == RR::Rescue::to_host ? game::TeleportLocalPlayer(hp[0], hp[1], hp[2] + 0.5, game::TeleportMode::place, m, sizeof(m))
                                                                 : game::Unstuck(m, sizeof(m)));
            const double drop = RR::FallDrop(g_rs.fall);
            if (ok) {
                g_rs.last_ms = now, ++g_rs.rescues, g_rs.refused[0] = 0;
                g_rs.refused_ms = -1, g_rs.host_refusals = 0;
                g_rs.fall = RR::FallTrack{};
                dev::EndGotoWatch("the fall rescue placed her");  // review fix: never sent back to a goto's start after it
                if (r == RR::Rescue::to_host)
                    Log("[rescue] fall rescue #%d: she fell %.0f m in %.1f s in %s (from (%.1f, %.1f), now z %.1f, the host at z %.1f%s): placed at the host's "
                        "position (%.2f, %.2f, %.2f): %s",
                        g_rs.rescues, drop, fall_ms / 1000.0, R::AreaLabel(g_rs.section), g_rs.fall_x, g_rs.fall_y, pos[2], hp[2],
                        g_rs.no_ground ? ", no ground under her" : "", hp[0], hp[1], hp[2], m);
                else
                    Log("[rescue] fall rescue #%d: she fell %.0f m in %.1f s in %s (from (%.1f, %.1f), now z %.1f%s; no fresh host position on foot in her "
                        "area): placed at the game's safe position: %s",
                        g_rs.rescues, drop, fall_ms / 1000.0, R::AreaLabel(g_rs.section), g_rs.fall_x, g_rs.fall_y, pos[2],
                        g_rs.no_ground ? ", no ground under her" : "", m);
            } else {
                g_rs.refused_ms = now;
                if (r == RR::Rescue::to_host) ++g_rs.host_refusals;
                RescueRefused(r == RR::Rescue::to_host ? "fall rescue to the host refused" : "fall rescue to the safe position refused", m);
            }
        }
    }
    // ---- down in a section
    RR::DownIn di;
    di.on = g_cfg.host_save;
    di.in_section = in_section;
    di.down = down;
    di.follow_busy = storyjump::FollowBusy();
    const bool fresh = g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs;
    const int target = fresh ? static_cast<int>(g_pa.msg.area) : -1;
    di.follow_due = fresh && target != g_rs.section && R::FollowableArea(target);
    di.save_here = coop::HostSaveIncoming() != nullptr;
    di.now = now;
    const RR::DownAct act = RR::DownStep(g_rs.down, di);
    const double down_ms = RR::DownFor(g_rs.down, now);
    const bool force = down_ms >= RR::kDownForceMs;
    if (force != g_rs.down_force) {
        g_rs.down_force = force;
        coop::SetStoryDownForce(force);
        if (force)
            Log("[rescue] down: she is down (KnotSpace|bit42) in %s for 20 s: her game is moved on (the host's save, else the forced follow)",
                R::AreaLabel(g_rs.section));
        else
            Log("[rescue] down: she is up again (or out of the section)");
    }
    const double secs = down_ms / 1000.0;
    if (act == RR::DownAct::follow) {
        double hp[3] = {};
        float yaw = 0;
        bool riding = false;
        double rx = 0;
        const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
        const bool at_host = have && !riding && g_pa.since_area == target && R::HostPoseInArea(rx, g_pa.area_since);
        char m[200] = {};
        const bool ok = storyjump::FollowAreaForced(target, at_host ? hp : nullptr, yaw, m, sizeof(m));
        if (ok) R::FollowRequested(g_af.st, now, static_cast<std::uint16_t>(target));
        Log("[rescue] down: she is down (KnotSpace|bit42) in %s for %.0f s: forcing the follow to %s (area %d, %s, try %d): %s%s", R::AreaLabel(g_rs.section),
            secs, R::AreaLabel(target), target, at_host ? "the host's position" : "the area's arrival point", g_rs.down.forces, ok ? "" : "REFUSED: ",
            m[0] ? m : "refused");
    } else if (act == RR::DownAct::load_save && !g_rs.down.told_wait) {
        g_rs.down.told_wait = true;
        Log("[rescue] down: she is down in %s for %.0f s: the host's story-follow save loads in the Seam", R::AreaLabel(g_rs.section), secs);
    } else if (act == RR::DownAct::wait_host && !g_rs.down.told_wait) {
        g_rs.down.told_wait = true;
        Log("[rescue] down: she is down in %s for %.0f s and the host is in her section: nothing to follow (she waits for his next save "
            "or her own input)",
            R::AreaLabel(g_rs.section), secs);
    }
}

// The guest: the host's section / moment, this game's own area, the hold and the banner.
void GuestSectionTick(double now, const Local& l) {
    if (g_cfg.role != 2 || !g_cfg.section) return;
    const R::SectionHoldOut prev = g_gx.out;
    const bool fresh = g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs;
    const R::AreaMsg& p = g_pa.msg;
    const bool loading = LocalLoading(l);
    AreaFollowTick(now, l, p, fresh, loading);
    IntroTrackTick(now, l, p, fresh, loading);
    // The host's section end first (review fix): this tick's SectionHold already sees it, so a hold through the section goes
    // on into the countdown without a free tick between. An entry that did not come (entering, then open) holds nothing.
    const bool sec_end = g_gx.p_in && fresh && p.phase == R::kSecOpen;
    const bool sec_cancel = sec_end && g_gx.p_phase == R::kSecEntering;
    if (sec_end) {
        g_gx.end_ms = now;
        g_gx.held_at_end = !sec_cancel && prev.what == R::Hold::hold && prev.text == R::SecText::in_section;  // held through it: no save inside
    }
    R::SectionHoldIn in;
    in.follow_on = true;
    in.hold_on = g_cfg.section_hold;
    in.local_guest = true;
    in.host_save = g_cfg.host_save;
    in.session = coop::Active() && coop::SessionRole() == 2;
    in.in_world = in.session && coop::WorldReady(nullptr);
    in.link_up = g_ln.up;
    in.fresh = fresh;
    in.partner = p;
    in.local_ok = l.area_ok;
    in.local_area = l.area;
    in.now = now;
    in.end_ms = g_gx.end_ms;
    in.held_at_end = g_gx.held_at_end;
    in.held_ms = prev.text != R::SecText::none && g_gx.hold_since > 0 ? now - g_gx.hold_since : 0;
    in.follow = g_af.stage;  // round 33 S2: the area follow runs / waits (AreaFollowTick above, this tick)
    const R::SectionHoldOut o = R::SectionHold(in);
    if (o.text == R::SecText::none) g_gx.hold_since = 0;
    else if (prev.text == R::SecText::none || !g_gx.hold_since) g_gx.hold_since = now;
    const double held_s = prev.what == R::Hold::hold && g_gx.held_from > 0 ? (now - g_gx.held_from) / 1000.0 : 0.0;
    const bool p_in = fresh && p.phase != R::kSecOpen && p.section != 0;
    const bool p_new = p_in && (!g_gx.p_in || p.section_no != g_gx.p_no);
    const std::uint8_t mom = fresh ? R::MomentOf(p.gs) : static_cast<std::uint8_t>(R::kMomNone);
    const bool entering = p.phase == R::kSecEntering;
    const int from = entering ? Ar(p.area) : Ar(p.prev), to = entering ? static_cast<int>(p.section) : Ar(p.area);
    bool told = false;  // a line below already says what the hold is
    // the host's section: its start, and its end
    if (p_new) {
        g_gx.followed = false;
        if (o.what == R::Hold::hold)
            Log("[scene] host area %d -> %d: guest held (%s, section #%u)", from, to, R::SectionName(p.section), p.section_no);
        else if (o.what == R::Hold::banner)
            Log("[scene] host area %d -> %d: banner only (%s, section #%u: %s)", from, to, R::SectionName(p.section), p.section_no, o.why);
        else
            Log("[scene] host area %d -> %d: not held (%s, section #%u: %s)", from, to, R::SectionName(p.section), p.section_no, o.why);
        told = true;
    }
    if (sec_end) {
        // the end's own hold was decided above (end_ms set before SectionHold): say what comes
        const bool by_change = g_cfg.host_save && (g_cfg.follow_area || (l.area_ok && R::NoSaveArea(l.area)));  // AreaFollowTick
        const char* what = l.area_ok && R::LinearArea(l.area) ? (by_change ? "this game follows by the same area change" : "this game follows at the host's next save")
                           : sec_cancel                       ? "the host's entry did not come: nothing held"
                           : g_gx.held_at_end && g_cfg.host_save ? "the guest goes on in 10 s (no save inside; the host's exit save follows)"
                                                                  : "nothing held";
        Log("[scene] host area %d -> %d: section over (%s): %s", Ar(p.prev), Ar(p.area), R::SectionName(g_gx.p_section), what);
        told = true;
    }
    // this game in the host's section (by the host's save there, or its own area change), out of its load (round 34)
    if (p_in && !g_gx.followed && l.area_ok && !loading && l.area == p.section) {
        g_gx.followed = true;
        if (prev.what == R::Hold::hold)
            Log("[scene] section: this game is in area %d with the host (%s): released after %.1f s", static_cast<int>(l.area),
                R::SectionName(p.section), held_s);
        else
            Log("[scene] section: this game is in area %d with the host (%s)", static_cast<int>(l.area), R::SectionName(p.section));
        told = true;
    }
    // the countdown, and this game back in the open world
    if (prev.text == R::SecText::countdown && o.text != R::SecText::countdown && o.text != R::SecText::moment) {
        Log("[scene] section countdown over: guest released after %.1f s (the host's exit save follows)", held_s);
        g_gx.held_at_end = false;
        told = true;
    }
    if (o.text == R::SecText::left && !g_gx.left_since) g_gx.left_since = now;
    if (g_gx.left_since && l.area_ok && R::OpenArea(l.area)) {  // after this game's load of the host's save (no hold during it)
        Log("[scene] section: this game is back in the open world (area %d): released after %.1f s", static_cast<int>(l.area),
            (now - g_gx.left_since) / 1000.0);
        g_gx.left_since = 0;
        g_gx.held_at_end = false;
        told = true;
    }
    // the host's moments
    if (mom != g_gx.p_mom) {
        if (g_gx.p_mom) Log("[scene] host %s over", R::MomentName(g_gx.p_mom));
        if (mom && o.text != R::SecText::moment && o.text != R::SecText::none)   // a moment that does not hold, inside a section's hold or banner
            Log("[scene] host %s: the section's %s stays (%s)", R::MomentName(mom), o.what == R::Hold::hold ? "hold" : "banner", o.why);
        else if (mom && o.what == R::Hold::hold) Log("[scene] host %s: guest held", R::MomentName(mom));
        else if (mom) Log("[scene] host %s: banner only (%s)", R::MomentName(mom), o.why);
        g_gx.p_mom = mom;
        told = true;
    }
    if (g_gx.fresh && !fresh && g_pa.have) {
        Log("[scene] section: no AREA from the host for 10 s%s", prev.what == R::Hold::hold ? ": guest released" : "");
        told = true;
    }
    if (!told && o.what != prev.what && (o.what == R::Hold::hold || prev.what == R::Hold::hold))
        Log("[scene] section hold %s (%s)", o.what == R::Hold::hold ? "on" : "off", o.why);
    if (o.what == R::Hold::hold && prev.what != R::Hold::hold) g_gx.held_from = now;
    if (o.what != R::Hold::hold) g_gx.held_from = 0;
    g_gx.fresh = fresh;
    g_gx.p_in = p_in;
    if (p_in) g_gx.p_no = p.section_no, g_gx.p_section = p.section, g_gx.p_phase = p.phase;
    g_gx.out = o;
    char name[64];
    PeerName(name, sizeof(name));
    R::SectionText(name, o, g_gx.banner, sizeof(g_gx.banner));
    // Round 35: the host's boss battle with her in the same synced fight (the shared Cliff, the puppet Higgs fed) shows no
    // banner: she is in it. The puppet's life line, when boss_puppet_life_line=1, takes the slot instead.
    // Held 2 s past the last synced tick (review fix: a short SBS1 gap would flash the banner and log a pair of lines).
    bool quiet = false;
    const bool boss_moment = o.text == R::SecText::moment && o.moment == R::kMomBoss;
    if (boss_moment && bosssync::GuestInSyncedFight(now)) g_gx.synced_ms = now;
    const bool synced = g_gx.synced_ms > 0 && now - g_gx.synced_ms < 2000.0;
    const bool life = boss_moment && bpuppet::LifeText(now, g_gx.banner, sizeof(g_gx.banner));
    if (boss_moment && !life && !R::MomentBannerShows(o.moment, synced)) {
        g_gx.banner[0] = 0;
        quiet = true;
    }
    if (quiet != g_gx.boss_quiet) {
        // review fix: "back" only when the boss-battle text really shows again; else the hide just ended (the battle over, the
        // life line in the slot)
        if (quiet) Log("[scene] host boss battle banner hidden: this game is in the same synced fight");
        else if (boss_moment && !life) Log("[scene] host boss battle banner back: no synced fight here any more");
        else Log("[scene] host boss battle banner hide over (%s)", boss_moment ? "the life line shows" : "the battle is over");
        g_gx.boss_quiet = quiet;
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
    if (g_installed) return;
    g_installed = true;
    g_cfg.sync = cfg.cutscene_sync;
    g_cfg.hold = cfg.cutscene_hold;
    g_cfg.host_save = cfg.host_save;
    g_cfg.role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_cfg.probes = automation::Enabled() || cfg.dev_tools;
    g_cfg.pause_sync = cfg.cutscene_pause_sync;
    g_cfg.guest_skip = cfg.cutscene_guest_skip == 0 ? 0 : 1;
    g_cfg.stage_c = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.host_save && g_cfg.sync;
    g_cfg.story_warn = (g_cfg.role == 1 || g_cfg.role == 2) && !g_cfg.host_save && g_cfg.sync && cfg.story_warn;
    g_cfg.section = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.sync && cfg.section_follow;
    g_cfg.section_hold = cfg.section_hold;
    g_cfg.follow_area = cfg.section_follow_area;
    g_cfg.cut_follow = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.host_save && g_cfg.sync && cfg.cut_follow;
    g_cfg.intro_link = g_cfg.role == 2 && g_cfg.host_save && g_cfg.section && cfg.section_intro_link;
    g_cfg.rescue = g_cfg.role == 2 && g_cfg.host_save && g_cfg.section && cfg.section_rescue;
    InstallChecks();
    if (g_cfg.probes || g_cfg.stage_c) InstallHooks();
    Log("[scene] cutscene presence %s (role %s, cutscene_hold=%d, host_save=%d)", g_cfg.sync ? "on" : "off (cutscene_sync=0)", RoleText(g_cfg.role),
        g_cfg.hold ? 1 : 0, g_cfg.host_save ? 1 : 0);
    // Stage C (section 45): host_save=1 only.
    const char* off = g_cfg.role != 1 && g_cfg.role != 2 ? "solo"
                      : !g_cfg.host_save                 ? "host_save=0"
                      : !g_cfg.sync                      ? "cutscene_sync=0"
                                                         : nullptr;
    g_mirror_ok = !off && g_cfg.pause_sync && g_hook_open && g_hook_close && g_open_ok && g_continue_ok;
    g_skipctl_ok = !off && g_hook_skip;
    if (g_mirror_ok) Log("[scene] pause mirror on (cutscene_pause_sync=1; a held guest's START pauses / resumes the host's cutscene)");
    else
        Log("[scene] pause mirror off (%s)", off                      ? off
                                             : !g_cfg.pause_sync      ? "cutscene_pause_sync=0"
                                             : !g_hook_open || !g_hook_close ? "the OnOpen / OnClose detour is off"
                                                                       : "the open request / OnContinue byte check");
    if (g_skipctl_ok) Log("[scene] skip: the host's alone (cutscene_guest_skip=%s)", R::GuestSkipName(g_cfg.guest_skip));
    else Log("[scene] skip control off (%s)", off ? off : "the OnSkip detour is off");
    // Stage E (section 46): the linear sections.
    if (g_cfg.section)
        Log("[scene] section follow on (role %s, section_hold=%d, host_save=%d%s; pending area %s)", RoleText(g_cfg.role), g_cfg.section_hold ? 1 : 0,
            g_cfg.host_save ? 1 : 0, g_cfg.host_save ? "" : ": a banner only", g_pending_ok ? "ok" : "off");
    else
        Log("[scene] section follow off (%s)", g_cfg.role != 1 && g_cfg.role != 2 ? "solo" : !g_cfg.sync ? "cutscene_sync=0" : "section_follow=0");
    // Round 33 S2: the guest's own area change after the host's (AreaFollowTick).
    if (g_cfg.section && g_cfg.role == 2)
        Log("[scene] section area follow %s (section_follow_area=%d)",
            !g_cfg.host_save       ? "off: host_save=0"
            : g_cfg.follow_area    ? "on: every section and open region"
                                   : "on: the flashbacks only",
            g_cfg.follow_area ? 1 : 0);
    // Round 34: the guest's section intro link (IntroLinked, the kept SKIP).
    if (g_cfg.role == 2)
        Log("[scene] section intro link %s (section_intro_link=%d)",
            g_cfg.intro_link          ? "on: the host's skip of a section's intro also ends this game's copy"
            : !g_cfg.host_save        ? "off: host_save=0"
            : !g_cfg.section          ? "off: section follow is off"
                                      : "off",
            cfg.section_intro_link ? 1 : 0);
    // Round 35 S0: the guest's fall rescue, death guard and down timeout in the linear sections (RescueTick).
    if (g_cfg.role == 2)
        Log("[scene] section rescue %s (section_rescue=%d)",
            g_cfg.rescue              ? "on: a fall out of a section is caught, and 20 s down there moves her game on"
            : !g_cfg.host_save        ? "off: host_save=0"
            : !g_cfg.section          ? "off: section follow is off"
                                      : "off",
            cfg.section_rescue ? 1 : 0);
}

void Tick(double now_ms, game::Entity* local) noexcept {
    if (!g_installed) return;
    const bool want_local = g_cfg.sync || g_probe.on;
    Local l;
    if (want_local) {
        l = ReadLocal(local);
        UpdateLocal(l, now_ms);
        ProbeTick(l, now_ms);
        HostSectionTick(now_ms, l);  // Stage E: the host's area tracker (section_follow=1 needs cutscene_sync=1)
    }
    LinkTick(now_ms);
    if (want_local) {
        AreaSendTick(now_ms);
        GuestSectionTick(now_ms, l);
        RescueTick(now_ms, l, local);  // round 35 S0: the guest's fall rescue and down timeout in a section
    }
    StoryTagTick(now_ms);  // Stage D: the story warning (host_save=0, story_warn=1)
    MirrorTick(now_ms);  // Stage C: the detours' events, the held guest's START, the skip mirror and its 3 s check
    if (g_cfg.role == 1 || g_cfg.role == 2) Presence(now_ms);
    SkipRuleTick();
    FollowTick(now_ms);
    if (g_cfg.cut_follow) cutfollow::Tick(now_ms);  // round 33 S3: the host's plan, the guest's start and its drift line
}

LocalCutView GetLocalCut() noexcept {
    LocalCutView v;
    v.kind = g_lc.kind;
    v.cut_no = g_lc.cut_no;
    v.frame = g_lc.frame;
    v.stop = g_lc.stop;
    std::memcpy(v.guid, g_lc.guid, 16);
    return v;
}

CutSync GetCutSync() noexcept {
    CutSync c;
    const double now = link::NowMsPrecise();
    c.kind = g_lc.kind;
    c.cut_no = g_lc.cut_no;
    c.begin_ms = g_lc.kind ? g_lc.kind_since : 0;
    std::memcpy(c.guid, g_lc.guid, 16);
    c.bound = g_lc.bound;
    c.root = g_lc.root;
    c.frame = g_lc.frame;
    c.stop = g_lc.stop;
    c.root_frame_ok = g_lc.root_frame_ok;
    c.root_frame = g_lc.root_frame;
    c.area = g_lc.area;
    c.pause_open = g_pause_open.load();
    c.link_up = g_ln.up;
    c.peer_plan = PeerCan(R::kCapCutPlan);
    c.partner_cut = g_ln.up && g_ln.peer_hello && g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs;
    c.partner_kind = g_pc.cut.kind;
    c.partner_flags = g_pc.cut.flags;
    c.partner_cut_no = g_pc.cut.cut_no;
    c.partner_frame = g_pc.cut.frame;
    c.partner_rx_ms = g_pc.rx_ms;
    std::memcpy(c.partner_guid, g_pc.cut.guid, 16);
    c.linked = g_ep.on && g_ep.linked && g_lc.kind != 0;
    c.linked_ms = c.linked ? g_link_ms : 0;
    return c;
}

bool SendCutPlan(const scenerules::CutPlanMsg& m, const char** why) noexcept {
    const char* w = !g_cfg.cut_follow             ? "cut follow is off here"
                    : !g_ln.up                    ? "no link"
                    : !g_ln.peer_hello            ? "no partner SCN1 hello yet"
                    : !PeerCan(R::kCapCutPlan)    ? "the partner does not take CUTPLAN (an older build, or its cut_follow / host_save is off)"
                                                  : nullptr;
    if (!w) {
        std::uint8_t b[R::kScnCutPlanSize];
        const std::size_t n = R::EncodeCutPlan(g_ln.seq, m, b, sizeof(b));
        if (!n) w = "the plan does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
        else ++g_ln.tx_plan;
    }
    if (why) *why = w;
    return w == nullptr;
}

SectionEvents GetSectionEvents() noexcept { return g_sev; }
const char* SectionLabel(std::uint16_t area) noexcept { return R::SectionName(area); }

View GetView() noexcept {
    AcquireSRWLockShared(&g_view_lock);
    View v = g_view;
    ReleaseSRWLockShared(&g_view_lock);
    return v;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    const double now = link::NowMsPrecise();
    if (!g_installed) return std::snprintf(msg, cap, "scene: not installed"), false;
    switch (op) {
        case 0: {
            char gl[40], gp[40];
            R::GuidText(g_lc.guid, gl, sizeof(gl));
            R::GuidText(g_pc.cut.guid, gp, sizeof(gp));
            Log("[scene] state: local kind %d (%s) flags %u cut #%u guid %s frame %u / %u; partner %s kind %d cut #%u guid %s (%.1f s ago); episode %s%s%s; "
                "sequence reads %s; link %s gen %u hello %s/%s; tx hello %llu cut %llu, rx hello %llu cut %llu reserved %llu bad %llu stale %llu, unsent %llu",
                g_lc.kind, R::KindName(g_lc.kind), g_lc.flags, g_lc.cut_no, gl, g_lc.frame, g_lc.stop, g_pc.have ? "seen" : "none", g_pc.cut.kind,
                g_pc.cut.cut_no, gp, g_pc.have ? (now - g_pc.rx_ms) / 1000.0 : 0.0, g_ep.on ? "on" : "off", g_ep.held ? ", held" : "",
                g_ep.linked ? ", linked" : "", g_detect_ok ? "ok" : g_detect_off, g_ln.up ? "up" : "down", g_ln.gen, g_ln.hello_sent ? "sent" : "-",
                g_ln.peer_hello ? "got" : "-", static_cast<unsigned long long>(g_ln.tx_hello), static_cast<unsigned long long>(g_ln.tx_cut),
                static_cast<unsigned long long>(g_ln.rx_hello), static_cast<unsigned long long>(g_ln.rx_cut), static_cast<unsigned long long>(g_ln.rx_reserved),
                static_cast<unsigned long long>(g_ln.rx_bad), static_cast<unsigned long long>(g_ln.rx_stale), static_cast<unsigned long long>(g_ln.unsent));
            if (g_probe.on) LogLocal("state (probe)", g_probe.last, now);
            {
                const char* refuse = g_skip_refuse.load();
                Log("[scene] state: pause mirror %s, skip control %s (cutscene_guest_skip=%s%s%s); pause %s%s; partner flags %u, caps 0x%X; tx pause %llu resume %llu "
                    "skip %llu, rx pause %llu resume %llu skip %llu; guest skips refused %ld",
                    g_mirror_ok ? "on" : "off", g_skipctl_ok ? "on" : "off", R::GuestSkipName(g_cfg.guest_skip), refuse ? "; refused now: " : "", refuse ? refuse : "",
                    g_pause_open.load() ? "open" : "closed", g_mx.by_partner ? " (by the partner)" : "", g_pc.cut.flags, g_ln.peer.caps,
                    static_cast<unsigned long long>(g_mx.tx_pause), static_cast<unsigned long long>(g_mx.tx_resume), static_cast<unsigned long long>(g_mx.tx_skip),
                    static_cast<unsigned long long>(g_mx.rx_pause), static_cast<unsigned long long>(g_mx.rx_resume), static_cast<unsigned long long>(g_mx.rx_skip),
                    static_cast<long>(g_refused_n));
            }
            std::snprintf(msg, cap, "scene: kind %d, partner kind %d, %s", g_lc.kind, g_pc.cut.kind, g_ep.held ? "held" : g_ep.on ? "banner" : "idle");
            return true;
        }
        case 1: {
            const bool on = v[1] != 0;
            if (on && !g_probe.on) {
                g_probe = Probe{};
                g_probe.on = true;
                g_probe.t0 = now;
                Log("[scene] probe on (every change logged; frame progress at 2 Hz; a frame stall of 300 ms once)");
            } else if (!on && g_probe.on) {
                g_probe.on = false;
                Log("[scene] probe off after %.1f s", (now - g_probe.t0) / 1000.0);
            }
            std::snprintf(msg, cap, "scene probe %s", on ? "on" : "off");
            return true;
        }
        case 2: {
            if (!OpsAllowed()) return std::snprintf(msg, cap, "scene 2: hidden runs or dev_tools only"), false;
            if (!g_ui_ok || !g_open_ok) return std::snprintf(msg, cap, "scene 2: off (%s)", g_ui_ok ? "the open request's byte check" : g_pause_off), false;
            const int mode = v[1] == 0 ? 3 : static_cast<int>(v[1]);
            if (mode < 1 || mode > 4) return std::snprintf(msg, cap, "scene 2: mode %d is not 1..4", mode), false;
            const std::uintptr_t dp = DemoPause();
            if (!dp) return std::snprintf(msg, cap, "scene 2: no DemoPause object (the UI is not up)"), false;
            if (mem::Q(dp) != A(kDemoPauseVt)) return std::snprintf(msg, cap, "scene 2: UIG +0x298 is not a DemoPause (vtable)"), false;
            char before[300], after[300];
            PauseBytes(before, sizeof(before));
            const bool ok = CallOpen(dp, static_cast<std::uint8_t>(mode));
            PauseBytes(after, sizeof(after));
            Log("[scene] pause open (mode %d) %s: before %s; after %s", mode, ok ? "called" : "FAULTED", before, after);
            g_follow = {now + 500, "the pause open"};
            std::snprintf(msg, cap, "scene pause open (mode %d) %s", mode, ok ? "called" : "faulted");
            return ok;
        }
        case 3: {
            if (!OpsAllowed()) return std::snprintf(msg, cap, "scene 3: hidden runs or dev_tools only"), false;
            if (!g_ui_ok) return std::snprintf(msg, cap, "scene 3: off (%s)", g_pause_off), false;
            char before[300], after[300];
            PauseBytes(before, sizeof(before));
            bool ok = false;
            const char* how = "";
            if (g_continue_ok) {
                ok = CallVoid(kOnContinue);
                how = "OnContinue";
            } else if (g_page_ok) {
                // The research's other resume (title_wait's PageFinished(menu system)); 630A is NOT set here: that byte is the skip
                // confirm (r-pause-skip.md section 4), so a close must never write it.
                const std::uintptr_t ms = mem::Q(A(kMenuSysGlobal));
                ok = ms && CallPage(ms);
                how = "PageFinished";
            } else {
                return std::snprintf(msg, cap, "scene 3: OnContinue and PageFinished are both off (byte checks)"), false;
            }
            PauseBytes(after, sizeof(after));
            Log("[scene] pause close (%s) %s: before %s; after %s", how, ok ? "called" : "FAULTED", before, after);
            g_follow = {now + 500, "the pause close"};
            std::snprintf(msg, cap, "scene pause close (%s) %s", how, ok ? "called" : "faulted");
            return ok;
        }
        case 4: {
            if (!OpsAllowed()) return std::snprintf(msg, cap, "scene 4: hidden runs or dev_tools only"), false;
            if (!g_ui_ok || !g_skip_ok) return std::snprintf(msg, cap, "scene 4: off (%s)", g_ui_ok ? "OnSkip's byte check" : g_pause_off), false;
            const std::uintptr_t dp = DemoPause();
            // open: the OnOpen detour's state (Stage C), else DemoPause +0x18
            if (!g_pause_open.load() && (!dp || B(dp + 0x18) <= 0))
                return std::snprintf(msg, cap, "scene 4: the cutscene pause is not open (OnOpen / DemoPause +0x18)"), false;
            char before[300], after[300];
            PauseBytes(before, sizeof(before));
            const LONG refused = g_refused_n;
            const bool ok = CallVoid(kOnSkip);  // through the OnSkip detour when it is in: a guest's refusal applies
            PauseBytes(after, sizeof(after));
            const bool was_refused = g_refused_n != refused;
            Log("[scene] pause skip (OnSkip) %s: before %s; after %s", !ok ? "FAULTED" : was_refused ? "refused" : "called", before, after);
            if (ok && !g_hook_skip && dp) ArmSkipFinish(dp, now);  // through the detour, its skip event arms it
            g_follow = {now + 500, "the skip"};
            std::snprintf(msg, cap, "scene skip %s", !ok ? "faulted" : was_refused ? "refused (the guest's skip rule)" : "called");
            return ok;
        }
        case 5:
        case 6: {
            // Stage C: what the player's Options / Resume does, for a test: 5 pause, 6 resume. In a cutscene of our own: our pause
            // opened (the scene 2 call) / closed (OnContinue), and the OnOpen / OnClose detours tell the partner; a guest held
            // behind the host's cutscene (no cutscene of its own): PAUSE / RESUME to the host, as its START does.
            if (!OpsAllowed()) return std::snprintf(msg, cap, "scene %d: hidden runs or dev_tools only", op), false;
            if (!g_mirror_ok) return std::snprintf(msg, cap, "scene %d: the pause mirror is off (the log's [scene] pause mirror line)", op), false;
            const bool pause = op == 5;
            const bool open = g_pause_open.load();
            if (g_lc.kind != 0) {
                if (pause == open) return std::snprintf(msg, cap, "scene %d: the pause is already %s", op, open ? "open" : "closed"), false;
                bool ok = false;
                if (pause) {
                    const char* why = "";
                    const std::uintptr_t dp = PauseTarget(&why);
                    if (!dp) return std::snprintf(msg, cap, "scene 5: %s", why), false;
                    ok = CallOpen(dp, 3);
                } else {
                    ok = CallVoid(kOnContinue);
                }
                Log("[scene] %s (scene %d, cut #%u) %s", pause ? "pause open (kind 3)" : "pause close (OnContinue)", op, g_lc.cut_no, ok ? "called" : "FAULTED");
                std::snprintf(msg, cap, "scene %s %s", pause ? "pause" : "resume", ok ? "called" : "faulted");
                return ok;
            }
            if (!SendHeld(pause ? R::Press::pause : R::Press::resume, pause ? "scene 5" : "scene 6", now))
                return std::snprintf(msg, cap, "scene %d: no cutscene here and not held behind the host's", op), false;
            std::snprintf(msg, cap, "scene %s sent to the host", pause ? "PAUSE" : "RESUME");
            return true;
        }
        case 7: {
            // Stage E: the linear section state, any mode.
            const R::AreaMsg& p = g_pa.msg;
            Log("[scene] section state: follow %s (section_hold=%d, pending area %s); host tracker %s area %d prev %d %s %s (#%u), pending %d; "
                "edges %u (last %s %d -> %d, story %d); AREA tx %llu rx %llu; partner %s area %d %s %s (#%u, gs 0x%llX, %.1f s ago); guest %s (%s)%s%s",
                g_cfg.section ? "on" : "off", g_cfg.section_hold ? 1 : 0, g_pending_ok ? "ok" : "off", g_hs.have ? "read" : "none", Ar(g_hs.area),
                Ar(g_hs.prev), R::PhaseName(g_hs.phase), g_hs.section ? R::SectionName(g_hs.section) : "-", g_hs.no, Ar(g_pending_now), g_sev.edges,
                R::EdgeName(static_cast<R::SectionEdge>(g_sev.edge)), Ar(g_sev.from), Ar(g_sev.to), g_sev.story ? 1 : 0,
                static_cast<unsigned long long>(g_al.tx), static_cast<unsigned long long>(g_al.rx), g_pa.have ? "seen" : "none", Ar(p.area),
                R::PhaseName(p.phase), p.section ? R::SectionName(p.section) : "-", p.section_no, static_cast<unsigned long long>(p.gs),
                g_pa.have ? (now - g_pa.rx_ms) / 1000.0 : 0.0, g_gx.out.what == R::Hold::hold ? "held" : g_gx.out.what == R::Hold::banner ? "banner" : "free",
                g_gx.out.why, g_gx.banner[0] ? ": " : "", g_gx.banner);
            std::snprintf(msg, cap, "scene section: host %s, guest %s", g_hs.have ? R::PhaseName(g_hs.phase) : "-",
                          g_gx.out.what == R::Hold::hold ? "held" : g_gx.out.what == R::Hold::banner ? "banner" : "free");
            return true;
        }
    }
    std::snprintf(msg, cap, "scene: op %d is not 0..7", op);
    return false;
}

}  // namespace st::scene
