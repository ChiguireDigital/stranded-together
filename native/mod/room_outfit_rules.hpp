// The self view in the private room (docs/real-partner-body.md section 34), the pure part: when the game is changing
// Sam's clothes (his body variant switch), which body the guest's Fragile wears (her porter suit, or her black suit in
// the private room) and when a change of body may happen. No game memory, no Windows: unit-tested in
// tests/room_outfit_tests.cpp.
//
// Sam's look is one of 8 body variants (DSPlayerStreamingControlComponentResource.Variants): 0 suit (the porter suit),
// 1 private (the private room's clothes), 2 suit_mule, 3 suit_cdt, 4 naked, 5 wear (casual), 6 suit_beach,
// 7 skeleton_only. His streaming control (player +0x54F8, update 0x1427CAAE0) keeps:
//   +0x70 the switch state: 0 idle, 1 streaming the new variant, 2 apply (+0x74 = +0x75, the model and the inventory
//         swapped), 3 wait (1 s, then until his paint effect reports ready, or 120 s);
//   +0x74 the current variant, +0x75 the wanted one (state 0 rewrites it every tick from the request +0x76, or from a
//         node-graph variable when +0x76 is 8), +0x76 the request.
// The paint wait never ends while Sam is hidden (reason 63): the paint effect's init only progresses while he is drawn,
// and its own 60 s fallback releases it. That was the private room's 60 s black screen (round 10). So: while the game
// is changing his clothes, the self view shows Sam (the game's own fade covers it), and the body comes back after
// 0.5 s of quiet.
#pragma once
#include <cstdint>
#include <cstring>

namespace st::roomoutfit {

// ---------------------------------------------------------------- the setting (session.ini room_outfit)
// black (default): Fragile wears her black suit (demo_fgl_new, body 3 "fragile") in the private room; suit: her porter
// suit there too (the v0.25 look).
enum class Choice : std::uint8_t { black = 0, suit = 1 };

// "black" / "fragile" / "1" and "suit" / "porter" / "off" / "0". False for anything else.
inline bool ParseChoice(const char* s, Choice* out) {
    if (!s || !out) return false;
    if (std::strcmp(s, "black") == 0 || std::strcmp(s, "fragile") == 0 || std::strcmp(s, "1") == 0) return *out = Choice::black, true;
    if (std::strcmp(s, "suit") == 0 || std::strcmp(s, "porter") == 0 || std::strcmp(s, "off") == 0 || std::strcmp(s, "0") == 0)
        return *out = Choice::suit, true;
    return false;
}
inline const char* ChoiceName(Choice c) { return c == Choice::black ? "black" : "suit"; }

// Body table ids (body_table.cpp).
inline constexpr std::uint8_t kBodyFragile = 3;       // demo_fgl_new: her black Fragile Express suit
inline constexpr std::uint8_t kBodyFragileSuit = 16;  // demo_fgl_body_suiti: the porter suit

// The room body for a base body, 0 when it has none (only her porter suit has one).
inline std::uint8_t RoomBodyFor(std::uint8_t base_id, Choice c) {
    return base_id == kBodyFragileSuit && c == Choice::black ? kBodyFragile : 0;
}

// ---------------------------------------------------------------- Sam's body variant
inline constexpr std::uint8_t kVariantSuit = 0, kVariantPrivate = 1, kVariantWear = 5, kVariantGraph = 8;
inline constexpr std::uint8_t kVariantUnknown = 0xFF;
inline constexpr int kStateIdle = 0, kStateStream = 1, kStateApply = 2, kStateWait = 3;

// The game is changing Sam's clothes: a switch runs (+0x70 != 0) or one is wanted (+0x75 != +0x74).
inline bool ClothesBusy(int state, std::uint8_t cur, std::uint8_t wanted) { return state != kStateIdle || wanted != cur; }

// The variant Sam is on his way to: the wanted one until the switch applied it (state 3 has +0x74 = the new one).
inline std::uint8_t EffectiveVariant(std::uint8_t cur, std::uint8_t wanted, int state) {
    if (state < kStateIdle || state > kStateWait) return kVariantUnknown;
    return state == kStateWait ? cur : wanted;
}

// ---------------------------------------------------------------- GitHub issue #6: Sam's story suit
// Which suit Sam wears in the story (docs/real-partner-body.md section 9.4): the starting suit (variant 2, suit_mule,
// DSPlayerBodyVariant d888897b-...: the prologue and Episode 1) or the porter suit (variant 0, 80279532-...: from story
// point 13 on). `unknown`: not readable (no player, the byte checks failed). The caller identifies the variant by its GUID
// when it is loaded and idle, else by the index the switch is heading for (EffectiveVariant).
enum class SuitKind : std::uint8_t { unknown = 0, porter = 1, start = 2, other = 3 };
inline constexpr std::uint8_t kVariantStart = 2;
inline SuitKind SuitKindForVariant(std::uint8_t v) {
    if (v == kVariantUnknown) return SuitKind::unknown;
    return v == kVariantSuit ? SuitKind::porter : v == kVariantStart ? SuitKind::start : SuitKind::other;
}
inline const char* SuitKindName(SuitKind k) {
    return k == SuitKind::porter ? "porter" : k == SuitKind::start ? "start" : k == SuitKind::other ? "other" : "unknown";
}

// Body table ids of Sam's two suits.
inline constexpr std::uint8_t kBodySam = 1;      // demo_sam_clean: the porter suit
inline constexpr std::uint8_t kBodySamMule = 15; // demo_sam_body_suitmule_demo_new: the starting (MULE) suit
// The body id a sender whose character is `base_id` sends while its Sam wears `kind` (session.ini partner_sam_variant=1):
// a Sam in the starting suit is the sam_mule body; every other character, and Sam in any other suit, keeps its id.
// `prev_id` is what was sent last: an unreadable suit keeps it (no respawn on the receiver while a load runs).
inline std::uint8_t SamSuitBodyId(std::uint8_t base_id, SuitKind kind, std::uint8_t prev_id) {
    if (base_id != kBodySam) return base_id;
    if (kind == SuitKind::start) return kBodySamMule;
    if (kind == SuitKind::unknown) return prev_id == kBodySamMule ? kBodySamMule : kBodySam;
    return kBodySam;
}

enum class Look : std::uint8_t { base = 0, room = 1, keep = 2 };
// Outside the room: the private clothes and the casual wear are the room look; the suits are the base look; naked
// (the onsen), skeleton only (init) and unknown keep whatever is worn.
inline Look LookForVariant(std::uint8_t v) {
    switch (v) {
        case kVariantPrivate:
        case kVariantWear: return Look::room;
        case kVariantSuit:
        case 2:
        case 3:
        case 6: return Look::base;
        default: return Look::keep;
    }
}

// `self_view 18 <mode>` (tests): 0 never the room body, 1 the rule (default), 2 always the room body, 3 always the base.
enum class Force : std::uint8_t { off = 0, rule = 1, room = 2, base = 3 };

struct LookInput {
    std::uint8_t base_id = 0;           // the configured character (my_character)
    Choice choice = Choice::black;      // session.ini room_outfit
    Force force = Force::rule;
    bool in_private_room = false;       // the DSGameState flag PrivateRoom (0x8), current or requested
    bool variant_ok = false;            // the variant fields were read (byte checks passed, the player checked out)
    std::uint8_t cur = kVariantUnknown, wanted = kVariantUnknown;
    int state = -1;
    std::uint8_t current_id = 0;        // the body worn now (0: none yet)
};

// The body id the self view (and STJ1 body_id) wants now. Sticky in the room: the uniform menu's preview switches Sam
// to the porter suit (variant 0) while PrivateRoom stays set, and that must not swap her body twice.
inline std::uint8_t WantedBodyId(const LookInput& in) {
    const std::uint8_t room = RoomBodyFor(in.base_id, in.force == Force::room ? Choice::black : in.choice);
    if (!room || in.force == Force::off || in.force == Force::base) return in.base_id;
    if (in.force == Force::room || in.in_private_room) return room;
    const Look l = in.variant_ok ? LookForVariant(EffectiveVariant(in.cur, in.wanted, in.state)) : Look::keep;
    if (l == Look::room) return room;
    if (l == Look::base) return in.base_id;
    return in.current_id == room ? room : in.base_id;
}

// ---------------------------------------------------------------- when her body may change
inline constexpr double kVisibleSwapAfterMs = 3000;  // a wanted change that found no hidden moment this long: done visibly
enum class Swap : std::uint8_t { hidden = 0, wait = 1, visible = 2 };
// `shown`: the self body is shown now (a change then shows Sam for about 0.12 s); `blocked`: a cutscene, a menu, the
// pause menu or the subspace (never a visible change there); `forced`: self_view 18 2 / 3 (tests: at once).
inline Swap SwapDecision(bool shown, double differs_for_ms, bool blocked, bool forced) {
    if (!shown) return Swap::hidden;
    if (blocked) return Swap::wait;
    return forced || differs_for_ms >= kVisibleSwapAfterMs ? Swap::visible : Swap::wait;
}

// ---------------------------------------------------------------- the clothes-change window
inline constexpr double kClothesIdleMs = 500;  // the body is shown again only after this long without a switch

struct ClothesWatch {
    bool busy = false;
    double from_ms = 0;               // the switch started
    double idle_from_ms = -1e18;      // the last switch ended
    std::uint8_t from_variant = kVariantUnknown, to_variant = kVariantUnknown;
    int state = -1;                   // the last state seen while busy (a step is logged on change)
    double last_ms = 0;               // the last switch's duration (ms)
};
enum class ClothesEvent : std::uint8_t { none = 0, start = 1, step = 2, end = 3 };

// One tick. `read_ok` false (unreadable, the rule off): a running switch ends there.
inline ClothesEvent ClothesStep(ClothesWatch& w, bool read_ok, int state, std::uint8_t cur, std::uint8_t wanted, double now_ms) {
    const bool b = read_ok && ClothesBusy(state, cur, wanted);
    if (b && !w.busy) {
        w.busy = true;
        w.from_ms = now_ms;
        w.from_variant = cur;
        w.to_variant = wanted;
        w.state = state;
        return ClothesEvent::start;
    }
    if (!b && w.busy) {
        w.busy = false;
        w.idle_from_ms = now_ms;
        w.last_ms = now_ms - w.from_ms;
        w.state = read_ok ? state : -1;
        return ClothesEvent::end;
    }
    if (b && state != w.state) {
        w.state = state;
        if (wanted != w.to_variant) w.to_variant = wanted;
        return ClothesEvent::step;
    }
    return ClothesEvent::none;
}
// The body stays off: a switch runs, or one ended less than kClothesIdleMs ago.
inline bool ClothesHold(const ClothesWatch& w, double now_ms) { return w.busy || now_ms - w.idle_from_ms < kClothesIdleMs; }

// ---------------------------------------------------------------- the cutscene rule (round 32, section 43)
// While the game plays a cutscene the self view shows Sam, as the vanilla game does: before round 32 nothing read the
// cutscene flags, so a cutscene that binds Sam's own awake, visible player entity (the private room's bed scene, run
// 20261122-191916; section 33.3) showed Fragile acting it out in his place. The DSGameState flags (current | requested,
// EDSGameStateForScript values; the second enum's names start at bit 31): Cutscene 0x40, Movie 1 << 18, InGameCutscene
// 1 << 19, PrivateRoom 0x8, StayPrivateRoom 1 << 39. The playable private room runs in PrivateRoom|Cutscene|bit39 (section
// 33.3), so that state is NOT a cutscene here (Fragile stays there, in her room outfit); the bed close-ups before and
// after the room load (PrivateRoom|Cutscene without bit 39) are.
inline constexpr std::uint64_t kGsPrivateRoom = 0x8ull, kGsCutscene = 0x40ull, kGsMovie = 1ull << 18, kGsInGameCut = 1ull << 19,
                               kGsStayRoom = 1ull << 39;
inline bool CutsceneState(std::uint64_t gs) {
    if (gs & (kGsInGameCut | kGsMovie)) return true;
    return (gs & kGsCutscene) != 0 && !((gs & kGsPrivateRoom) && (gs & kGsStayRoom));
}

// session.ini self_cutscene (`self_view 24 <mode>`): 1 the state rule (default), 2 the state rule or Sam bound to a
// sequence for every body (ControlledEntity_ExportedIsBoundToSequence, polled at most every 20 ms). 0 (v0.45: Fragile through
// every cutscene) is parsed but never applied since the character choice: either player may be Fragile, and cutscenes never
// show her in place of Sam (ClampSelfCutscene). The partner body's removal (player_sync) uses the same detection.
inline constexpr int kSelfCutOff = 0, kSelfCutState = 1, kSelfCutBound = 2;
inline constexpr int kSelfCutDefault = kSelfCutState;
// The mode in force for a parsed or asked value: 0 (and anything below) becomes 1, anything above 2 becomes 2.
inline int ClampSelfCutscene(int m) { return m < kSelfCutState ? kSelfCutState : m > kSelfCutBound ? kSelfCutBound : m; }
// "0" / "off", "1" / "state" / "on", "2" / "bound". `keep` for anything else.
inline int ParseSelfCutscene(const char* s, int keep) {
    if (!s) return keep;
    if (!std::strcmp(s, "0") || !std::strcmp(s, "off") || !std::strcmp(s, "false") || !std::strcmp(s, "no")) return kSelfCutOff;
    if (!std::strcmp(s, "1") || !std::strcmp(s, "state") || !std::strcmp(s, "on") || !std::strcmp(s, "true") || !std::strcmp(s, "yes"))
        return kSelfCutState;
    if (!std::strcmp(s, "2") || !std::strcmp(s, "bound")) return kSelfCutBound;
    return keep;
}
inline const char* SelfCutsceneName(int m) { return m == kSelfCutOff ? "off" : m == kSelfCutState ? "state" : m == kSelfCutBound ? "state+bound" : "?"; }

// The cutscene invariant (character choice D5): either player may be Fragile, and no cutscene shows her in place of Sam, on
// either screen (the self view and the partner body). A body "shows Sam" when it is one of Sam's two suits; every other
// body (Fragile in either suit, her black room suit, a debug character) is held to the stricter rules below.
inline bool ShowsSam(std::uint8_t body_id) { return body_id == kBodySam || body_id == kBodySamMule; }

// One tick's inputs of the cutscene rule.
struct CutInput {
    bool read_ok = true;   // the DSGameState read worked (game::ReadGameState: false when its byte check failed)
    std::uint64_t gs = 0;  // current | requested
    bool bound = false;    // the local Sam is bound to a sequence (polled only where it can count: CutPollBound)
    bool riding = false;   // the local Sam has a parent entity (a vehicle) or the partner carries him: the game binds him there
    bool non_sam = false;  // our own body or the partner's body on this screen is not Sam
    bool forced = false;   // the mod has just started or pulled this game into a cutscene (realbody::ForceCutscene)
};
enum class CutWhy : std::uint8_t { none = 0, state = 1, bound = 2, forced = 3, unreadable = 4 };
// Why this tick is a cutscene, or none. The run logs (docs/real-partner-body.md section 43.5) saw every story scene and
// in-game cutscene raise Cutscene or InGameCutscene, never InGameActing, and Sam bound to a sequence only inside them; the
// bound signal still counts for a non-Sam body (a scene that binds Sam without the flags, also in the playable private room),
// but not while Sam rides (a vehicle or the partner's carry bind him too). The state unreadable fails closed for a non-Sam
// body: Sam shown, her body hidden (a game update that moved the state must not let Fragile act out every cutscene).
inline CutWhy CutRaw(const CutInput& in, int mode) {
    if (in.forced) return CutWhy::forced;
    if (!in.read_ok) return in.non_sam ? CutWhy::unreadable : CutWhy::none;
    if (CutsceneState(in.gs)) return CutWhy::state;
    if (in.bound && (mode >= kSelfCutBound || (in.non_sam && !in.riding))) return CutWhy::bound;
    return CutWhy::none;
}
// Whether the bound poll is needed this tick (it takes Sam's entity lock with TryEnterCriticalSection).
inline bool CutPollBound(int mode, bool non_sam) { return mode >= kSelfCutBound || non_sam; }
inline const char* CutWhyName(CutWhy w) {
    return w == CutWhy::state        ? "the game's cutscene flags"
           : w == CutWhy::bound      ? "Sam bound to a sequence"
           : w == CutWhy::forced     ? "the mod started this game's copy of a cutscene"
           : w == CutWhy::unreadable ? "the game state is unreadable (fails closed)"
                                     : "none";
}

// The edges: the rising one at once (no Fragile frame in the cutscene's first shot), the falling one only after the hold
// with neither signal (back-to-back sequences and the camera blend after one do not flip her in and out). The hold is
// kCutHoldMs with Sam on both bodies, kCutHoldNonSamMs otherwise: coming back late is invisible, coming back early inside a
// chain of shots breaks the invariant.
inline constexpr double kCutHoldMs = 300;
inline constexpr double kCutHoldNonSamMs = 1000;
inline double CutHoldMs(bool non_sam) { return non_sam ? kCutHoldNonSamMs : kCutHoldMs; }
inline constexpr double kCutBoundPollMs = 20;  // the bound check at most this often (it takes a lock)
// Review fix: a poll with no answer (the entity's lock busy, or no player) keeps the last answer for up to kCutBoundKeepMs, then
// reads "not bound" (fails open only after that: a check that never answers is logged once by the caller).
inline constexpr double kCutBoundKeepMs = 100;
constexpr bool CutBoundNow(bool answered, bool bound, bool last, double now_ms, double last_answer_ms) {
    return answered ? bound : last && now_ms - last_answer_ms <= kCutBoundKeepMs;
}
struct CutWatch {
    bool on = false;
    double from_ms = 0;        // the rising edge
    double last_ms = -1e18;    // the last tick either signal was set
    double last_len_ms = 0;    // the last cutscene's length (rising edge to the end of the hold)
};
enum class CutEvent : std::uint8_t { none = 0, start = 1, end = 2 };
inline CutEvent CutStep(CutWatch& w, bool raw, double now_ms, double hold_ms = kCutHoldMs) {
    if (raw) {
        w.last_ms = now_ms;
        if (w.on) return CutEvent::none;
        w.on = true;
        w.from_ms = now_ms;
        return CutEvent::start;
    }
    if (!w.on || now_ms - w.last_ms < hold_ms) return CutEvent::none;
    w.on = false;
    w.last_len_ms = now_ms - w.from_ms;
    return CutEvent::end;
}

// The partner body on this screen while a cutscene runs here, or while the partner's hidden poses come (D5 a, b). It is
// hidden (SetVisible false) at once, so it never stands in the cutscene's first shots, and removed only after the spike
// guard (kPartnerCutRemoveMs here; the receiver's 200 ms of hidden poses); when the cutscene ends before that, the body we
// hid is shown again (no respawn, no flicker). `hidden_by_us`: the live body is the one we hid and is still hidden.
inline constexpr double kPartnerCutRemoveMs = 300;
enum class PartnerCut : std::uint8_t { none = 0, hide = 1, show = 2 };
inline PartnerCut PartnerCutStep(bool want_hidden, bool body, bool hidden_by_us) {
    if (!body) return PartnerCut::none;
    if (want_hidden) return hidden_by_us ? PartnerCut::none : PartnerCut::hide;
    return hidden_by_us ? PartnerCut::show : PartnerCut::none;
}
// The sender: hidden poses from the cutscene's rising edge when our own body is not Sam (the partner must never show our
// Fragile in it), else after kPartnerCutRemoveMs (v1.0.2: a one-tick state spike never takes a Sam away on the other screen).
inline bool SendCutHidden(bool cut, double in_ms, bool own_non_sam) { return cut && (own_non_sam || in_ms >= kPartnerCutRemoveMs); }
// session.ini partner_cutscene_hide=0 is a debug switch for Sam only: it never applies to a body that is not Sam.
inline bool CutHideOn(bool setting, bool body_non_sam) { return setting || body_non_sam; }

// ---------------------------------------------------------------- `self_view 17 <mask>` (before / after runs)
// bit 1 the load rule and the fresh show (section 33), bit 2 the private room's close-up hold and the stall guard
// (section 33, retired in round 11: off by default), bit 4 the clothes rule (section 34).
inline constexpr int kRuleLoad = 1, kRuleHold = 2, kRuleClothes = 4;
inline constexpr int kDefaultRules = kRuleLoad | kRuleClothes;

// The rules in force: when the clothes rule is asked for but its byte checks failed (another game build), the close-up
// hold and the stall guard come back, so the private room falls back to v0.25's behaviour, never to v0.24's 60 s black
// screen.
inline int EffectiveRules(int rules, bool clothes_available) {
    return (rules & kRuleClothes) && !clothes_available ? rules | kRuleHold : rules;
}

// ---------------------------------------------------------------- DSPlayerLoadingModel (diagnostics)
// The game's named-flag table (0x1422AF7B0) keys a name by its CRC-32C (the SSE4.2 crc32 instruction from 0, no final
// xor) with bit 31 set.
inline std::uint32_t Crc32c(const char* s, std::uint32_t init = 0) {
    std::uint32_t c = init;
    for (; s && *s; ++s) {
        c ^= static_cast<std::uint8_t>(*s);
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0x82F63B78u & (0u - (c & 1u)));
    }
    return c;
}

}  // namespace st::roomoutfit
