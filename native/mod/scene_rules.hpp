// Round 32 B, the scene presence (docs/real-partner-body.md section 44), the pure part: the cutscene kind from the game state,
// the SCN1 wire (channel 6), "linked" (both games play the same cutscene), the guest's hold, the banner and GUID text. No game
// memory, no Windows: unit-tested in tests/scene_rules_tests.cpp. Round 32 C (section 45): the pause mirror and the host-only
// skip (MaySkip, the PAUSE / RESUME / SKIP decisions). Round 32 E (section 46): the linear sections (AREA, StepSection, the
// guest's SectionHold and its banner). Round 33 S2: the guest follows every area change of the host's by its own area change
// (FollowDecide, ChooseFollowPose, FollowTransform), into every linear section, between them, back out and across the open
// regions; SectionHold holds it only while that follow cannot run.
//
// The kind comes from DSGameState current | requested (0x147BF6E88 +8 / +0x10; requested leads current by a tick, so the edges
// are exact to one tick): 3 Movie (1 << 18), 2 InGameCutscene (1 << 19), 1 Cutscene (0x40) outside the playable private room
// (Stage A's rule, roomoutfit::CutsceneState: PrivateRoom|Cutscene|StayPrivateRoom is the room you walk in, not a cutscene),
// else 0. The root GUID is the cutscene's own (the root Sequence's resource, scene_sync.cpp): the same archive data on both
// games, so two games playing the same scene give the same GUID (design unknown 3, settled by cutscene-signals-probe).
//
// SCN1 (8-byte header "SCN1", u8 version 1, u8 type, u16 seq; little-endian; strict decoders, exact sizes, pads zero):
//   0 HELLO    {u16 caps, u8 role 1 host / 2 guest, u8 pad}                                 12 B
//   1 CUT      {u8 kind 0..3, u8 flags (bit0 Sam bound, bit1 in the private room, bit2 our cutscene pause is open,
//               bit3 held behind the partner's cutscene), u8[16] root guid, u32 frame, u32 stop frame, u32 cut_no,
//               u32 kind_ms, u32 guid_ms}                                                     46 B
//   2 PAUSE    {u32 cut_no, u8 page kind 0..4, u8 flags (bit0 held), u8[2] pad}               16 B  (Stage C)
//   3 RESUME   {u32 cut_no, u8 flags (bit0 held), u8[3] pad}                                  16 B  (Stage C)
//   4 SKIP     {u32 cut_no, u8[16] guid}                                                      28 B  (Stage C)
//   5 AREA     {u16 area (0xFFFF unknown), u16 prev, u16 pending (0xFFFF none), u8 phase 0..3, u8 pad, u16 section
//               (0 none, else a linear area), u32 section_no, u64 gs (kAreaGsMask bits only)}  30 B  (Stage E, the host's)
//   6 STORYTAG {u8 episode, u8 pad, u16 main_done, u16 sub_done, u16 highest_order, u32 crc}  20 B  (Stage D: host_save=0 story_warn)
//   7 CUTPLAN  {u32 cut_no, u8 kind 1 idle start / 2 play fact, u8 pad, u16 area (0xFFFF unknown), u8[16] network GUID,
//               u8[16] play fact GUID (zero for kind 1), f32 x, y, z the host's Sam}          60 B  (round 33 S3: the host's)
//   8 DOWN     {u8 code 0 up / 1 died / 2 Seam / 3 Game Over, u8 flags (bit0 she asks for the host's newest save), u16 area
//               (her last known area, 0xFFFF unknown), u32 down_ms, u32 request_no}     20 B  (round 38 G31: the guest's)
// Round 33 S3 grows the message set rather than the header version: CUTPLAN goes only to a partner whose HELLO has kCapCutPlan,
// and an older build that got one anyway refuses it cleanly (an unknown type: rx_bad). A version 2 header would have turned the
// whole presence off between this build and an older one.
// The partner's SCN1 HELLO advertises SCN1: nothing else is sent before it (an older build never sees a CUT). kind_ms / guid_ms
// are how long the sender has been in this cutscene / seen this GUID, so a CUT that arrives late (the link came up mid-scene)
// still gives the right first-seen time.
// PAUSE / RESUME name the cutscene they are about by its cut number on the game that plays it: the sender's own (flags 0), or,
// from a guest held behind the host's cutscene (flags bit0 kPauseHeld, page kind 0: it has no pause of its own), the host's
// cut number from the host's CUT. SKIP: the host's cut number and root GUID (the guest matches the GUID).
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "room_outfit_rules.hpp"

namespace st::scenerules {

enum Kind : std::uint8_t { kNone = 0, kCutscene = 1, kInGameCut = 2, kMovie = 3 };
inline std::uint8_t KindOf(std::uint64_t gs) {
    if (gs & roomoutfit::kGsMovie) return kMovie;
    if (gs & roomoutfit::kGsInGameCut) return kInGameCut;
    if (roomoutfit::CutsceneState(gs)) return kCutscene;
    return kNone;
}
inline const char* KindName(std::uint8_t k) {
    switch (k) {
        case kNone: return "none";
        case kCutscene: return "cutscene";
        case kInGameCut: return "in-game cutscene";
        case kMovie: return "movie";
    }
    return "?";
}
// kFlagPaused: this game's cutscene pause (DemoPause) is open; kFlagHeld: this game (a guest) is held behind the partner's
// cutscene (Stage C: the held guest's START toggles the host's pause by this bit, the host sends PAUSE to a held guest).
enum CutFlag : std::uint8_t { kFlagBound = 1, kFlagInRoom = 2, kFlagPaused = 4, kFlagHeld = 8 };
inline constexpr std::uint8_t kCutFlagMask = 15;
inline std::uint8_t FlagsOf(std::uint64_t gs, bool bound) {
    return static_cast<std::uint8_t>((bound ? kFlagBound : 0) | ((gs & roomoutfit::kGsPrivateRoom) ? kFlagInRoom : 0));
}

// ---------------------------------------------------------------- wire
inline constexpr std::size_t kScnHeader = 8, kScnMax = 64;
enum ScnType : std::uint8_t { kScnHello = 0, kScnCut = 1, kScnPause = 2, kScnResume = 3, kScnSkip = 4, kScnArea = 5, kScnStoryTag = 6, kScnCutPlan = 7, kScnDown = 8,
                      kScnNode = 9, kScnFast = 10, kScnCaps = 11, kScnLike = 12, kScnLook = 13, kScnSets = 14,
                      kScnCutAsk = 15, kScnCutAns = 16 };
inline constexpr std::size_t kScnHelloSize = 12, kScnCutSize = 46, kScnPauseSize = 16, kScnResumeSize = 16, kScnSkipSize = 28,
                             kScnAreaSize = 30, kScnStoryTagSize = 20, kScnCutPlanSize = 60, kScnDownSize = 20,
                             kScnNodeSize = 28, kScnFastSize = 44, kScnCapsSize = 16, kScnLikeSize = 20, kScnLookSize = 54,
                             kScnSetsSize = 16, kScnCutAskSize = 60, kScnCutAnsSize = 16;
// What a game takes part in: kCapCut (the presence, the banner and the hold); Stage C: kCapPause (it sends and answers
// PAUSE / RESUME: cutscene_pause_sync=1 in a host_save=1 session), kCapSkip (SKIP: a host_save=1 session); Stage E: kCapArea
// (section_follow=1: the host sends AREA, the guest shows its banner and, host_save=1, holds by it); round 33 S3: kCapCutPlan
// (cut_follow=1 in a host_save=1 session: the host sends CUTPLAN, the guest plays the host's cutscene by it); round 38 G31:
// kCapDown (a host_save=1 session: the guest sends DOWN, the host shows "<guest> is down" and answers her save request).
// Round 38 (G35): kCapFaint (faint_regroup=1): this game takes the Faint bit (14) in AREA, the DOWN code kDownFaint and the
// SEH1 beacon's faint code (erules::PlayerDown::faint); an older build's decoders refuse all three, so none goes to it.
// Round 39 (G40): kCapOrders (order_relay=1): this game takes ORD1 (the host's orders, order_rules.hpp) on channel 6; an older
// build would hand it to its SCB1 consumers as a bad message, so the host sends ORD1 only to a guest that says this.
// Round 39 (G45): kCapNode (mission_watch=1 in a host_save=1 session with cutscene_sync=1): this game takes NODE, the host's
// mission graph steps (mission_watch.cpp); the host sends them only to a guest that says this.
// Round 39 (G48): kCapSub (sub_relay=1 with cutscene_sync=1): this game takes SUB1 (the host's subtitle lines, sub_rules.hpp) on
// channel 6; the host sends SUB1 only to a guest that says this.
// Round 40 (M6 G51-G53): kCapCargo (order_relay=1, with kCapOrders): this game takes ORD1's kFlagCargo trailer (the host's
// story cargo: body bags, bombs, living cargo; order_rules.hpp); an older decoder refuses the flag, so the host sets it only
// for a guest that says this.
// Round 41 (M7 G57): kCapFast (ft_follow=1): this game takes FAST, a fast travel's start and end (each game sends its own);
// an older build counts the type as reserved, and FAST goes only to a partner that says this.
// Round 41 (M7 G60): kCapPing (ping_relay=1): this game takes PNG1, the partner's pings (ping_rules.hpp; a tag of its own on
// channel 6, which an older build drops); PNG1 goes only to a partner that says this.
// Round 42 (M8 G63): kCapLedger (resource_ledger=1, host_save=1): this game takes LDG1, the resource ledger (ledger_rules.hpp:
// the guest's spend records, the host's answers); LDG1 goes only to a partner that says this (an old host pays nothing, logged).
// Round 42 (M8 G64): kCapBb (bb_state=1): this game takes BBS1, the partner's BB state (bb_rules.hpp: shown only as the partner
// body's pod look); BBS1 goes only to a partner that says this. The last bit of the u16 caps.
enum ScnCap : std::uint16_t { kCapCut = 1, kCapPause = 2, kCapSkip = 4, kCapArea = 8, kCapStoryTag = 0x10, kCapCutPlan = 0x20, kCapDown = 0x40,
                              kCapFaint = 0x80, kCapOrders = 0x100, kCapNode = 0x200, kCapSub = 0x400, kCapCargo = 0x800,
                              kCapFast = 0x1000, kCapPing = 0x2000, kCapLedger = 0x4000, kCapBb = 0x8000 };
// Round 42 (M7 G60 follow-up, the Hey relay): the HELLO's u16 caps are full and its pad byte must stay 0 for an older decoder, so
// more caps go in CAPS (type 11, 16 B: the header, u32 caps2, u32 0), sent right after each HELLO. An older build's header decoder
// refuses the unknown type (its rx_bad count; nothing else), so to it the partner says no caps2.
// kCap2Hey (hey_relay=1 in a host or guest): this game takes HEY1, the partner's 'Hey' call (hey_rules.hpp); HEY1 goes only to a
// partner that says this.
// kCap2WorldCargo (round 43 M9 G68; world_cargo=1 in a host or guest with host_save=1): this game takes BAG1, the partner's census
// of cargo on the ground and the cargo table's pick-up requests / answers (world_cargo_rules.hpp); BAG1 goes only to a partner
// that says this.
// kCap2Handover (round 43 M9 G69; handover=1 with world_cargo on): this game takes the hand-over's BAG1 types 4 / 5 (a grant made a
// proxy on the guest, her proxy's state: handover_rules.hpp); the host grants a piece only to a guest that says this.
// kCap2Delivery (round 43 M9 G67; delivery=1 with the hand-over on): this game takes the delivery's BAG1 types 6 / 7 (her delivery
// of the host's piece completed in his world: delivery_rules.hpp); she asks only a host that says this (else her proxy stays out
// of her delivery and the refusal is logged).
// kCap2VehicleCargo (round 43 M9 G71; vehicle_cargo=1 with the world cargo on): this game takes VCAR, BAG1 type 8 (the host's
// census of his shared vehicles' carriers: vehicle_cargo_rules.hpp); the host sends it only to a guest that says this (an old
// guest is sent nothing, and that is logged).
// kCap2MuleTheft (round 43 M9 G73; mule_theft=1 with the hand-over on): this game takes THEFT, BAG1 type 9 (a host MULE stole her
// proxy into his MULE post: mule_theft_rules.hpp); the host steals her proxy only from a guest that says this (an old guest: no
// theft, nothing sent, logged).
// kCap2Bots (round 44 M10 G75; bot_sync=1 with host_save=1): this game takes BOT1, the host's bots out of their hangars
// (bot_rules.hpp); the host sends BOT1 only to a guest that says this (an old guest is sent nothing, logged; her own hold of her
// sandbox's bots does not need it).
enum ScnCap2 : std::uint32_t {
    kCap2Hey = 1,
    kCap2WorldCargo = 2,
    kCap2Handover = 4,
    kCap2Delivery = 8,
    kCap2VehicleCargo = 16,
    kCap2MuleTheft = 32,
    kCap2Bots = 64,
    kCap2Carriers = 128,
    kCap2VehicleBattery = 256,
    kCap2Garage = 512,
    kCap2OnlineVehicles = 1024,
    kCap2WorldPods = 2048,
    kCap2Roads = 4096,
    kCap2EnemyIdtab = 8192,
    kCap2EnemyCorpse = 16384,
    kCap2EnemyCarry = 32768,
    kCap2EnemyMelee = 0x10000,
    kCap2EnemyAlert = 0x20000,
    kCap2TruckRam = 0x40000,
    kCap2Throw = 0x80000,
    kCap2BtSense = 0x100000,
    kCap2CatcherLink = 0x200000,
    kCap2LinkCensus = 0x400000,
    kCap2TitanLink = 0x800000,
    kCap2WarShells = 0x1000000,
    kCap2BtHunt = 0x2000000,
    kCap2Time = 0x4000000,
    kCap2Like = 0x8000000,
    kCap2Look = 0x10000000,
    kCap2Settings = 0x20000000,
    kCap2NewGameTogether = 0x40000000,
    kCap2CutRelay = 0x80000000u
};
// kCap2Carriers (round 44 M10 G76; carrier_sync=1 with host_save=1): this game takes CAR1, the floating carriers' frames / claims
// (carrier_rules.hpp); neither game sends CAR1 to a partner that does not say this (an old peer is sent nothing, logged).
// kCap2VehicleBattery (round 44 M10 G83; vehicle_battery_sync=1 with host_save=1): this game takes VBT1, the VOWN owner's battery
// (vehicle_battery_rules.hpp); neither game sends VBT1 to a partner that does not say this (an old peer is sent nothing, logged).
// kCap2Garage (round 44 M10 G82; garage_sync=1 with host_save=1): this game takes PARK, the host's parking-slot census
// (garage_rules.hpp); the host sends it only to a guest that says this (an old guest is sent nothing, logged).
// kCap2OnlineVehicles (round 44 M10 G85; vehicle_online_share=1 in a guest with the shared vehicles on): this guest mirrors the
// host's online vehicles (other players', request flag 0x800) his ADD announces; the host admits them only while no partner is
// known yet or the partner says this (an old guest: dropped on both games as before, logged).
// kCap2WorldPods (round 44 M10 G77; world_sync with world_pods=1): this guest mirrors the host's landed cargo pods (type 37) his
// world sync ADD announces, empty (their cargo stays his); the host shares his pods only with a guest that says this (an old
// guest: his pods stay in his world, logged).
// kCap2Roads (round 45 M10 G80 phase B; road_contrib=1 with the resource ledger on): this game takes road devotes (the ledger's
// Kind::road spends: the guest sends her auto-paver devotes, the host applies them to his paver and pays them); the guest sends
// a road devote only to a host that says this (an old host: not sent, not paid, one native info-log line on her side).
// kCap2EnemyIdtab (round 45 M11 G87; enemy sync on with enemy_idtab=1): this game keys the open world's enemy mirrors by the
// per-GUID id table (SCB1 IDMP, type 13: the host sends its {actor id, GUID} pairs; the guest binds a host id only when her actor of
// the same id has the same GUID, and adopts the host's print). Both games must say this; an old peer: the equal-print gate as
// before (keyed by the id alone), logged once.
// kCap2EnemyCorpse (round 45 M11 G90; enemy sync on with enemy_corpses=1): this game takes CORPSE (SCB1 type 14: the host's corpses
// lying, carried, hidden, unloaded or gone); the host sends it only to a guest that says this. An old peer: nothing sent (her dead
// mirror is hidden at its release, the old rule), logged once.
// kCap2EnemyCarry (round 45 M11 G100; enemy sync on with enemy_corpses=1 and enemy_carry=1): this game takes the CORPSE entries
// flagged kCorpseDown (a knocked-out, asleep or tied MULE the host's Sam carries: her mirror hidden while carried, shown at the
// drop); the host sends them only to a guest that says this (the G90 decoder refuses the flag). An old peer: nothing sent, logged.
// kCap2EnemyMelee (round 45 M11 G93; enemy_partner_melee on with enemy_melee_more=1): this game takes the PHIT relay's more strikes
// (SCB1 type 12: a MULE's push 0x15E, its ElectricZone 0x17B, and kind 4, a paired grab at her partner body relayed as a 'held'
// escape); the host sends them only to a guest that says this (the round-28 decoder refuses them). An old peer: nothing sent, logged.
// kCap2EnemyAlert (round 45 M11 G95; enemy sync on with enemy_camp_alert=1): this game takes ALERT (SCB1 type 15: her world's camp
// alert on a camp the host owns, raised on the host's members); the guest sends it only to a host that says this (an older decoder
// refuses type 15). An old peer: nothing sent, logged.
// kCap2TruckRam (round 45 M11 G99; the vehicle hits' STH1 handler registered): this game takes STH1 with crash 2 (kHitRam: the
// guest's report that a truck the host's MULE drives hit her Sam; tackle_rules.hpp); the guest sends it only to a host that says
// this (a round-44 decoder refuses crash 2). An old peer: nothing sent (the hit itself is her game's own), logged once.
// kCap2Throw (round 46 M12 G101; throw_sync=1 in a host or guest): this game takes THR1 (the partner's throws: samples of a grenade's,
// shell's or spear's flight and its end, throw_rules.hpp), drawn as collision-off props; neither game sends THR1 to a partner that does
// not say this (an old peer: nothing sent, logged once).
// kCap2BtSense (round 46 M12 G103 / G104; bt_sense=1 with bt_sync in a host or guest): this game takes HGZ, BTS1 type 17 (the host's live
// gazers near the guest's body, bt_sense_rules.hpp; the BTS1 hello's u16 caps are full); the host sends HGZ only to a guest that says
// this (an older guest's BTS1 decoder refuses the type).
// kCap2CatcherLink (round 46 M12 G105; catcher_link=1 with bt_sync in a host or guest): this game takes the catcher link's BHT1
// (class catcher / quad, kBhtMeasured: bt_catlink_rules.hpp): the guest relays her measured hits on a paired catcher only to a host
// that says this, and pairs / follows only then (an older host would refuse the class as not shared).
// kCap2LinkCensus (round 47 M13 G106, design35b S3-0; boss_sync on with boss_link_census=1 in a host or guest): this game takes the
// catcher records' entries in BST1 (class quad / titan / catcher, the census of its partner's catchers: life, place) and keeps them
// out of its Cliff / Higgs modes, banner and watchdog; neither game sends them to a partner that does not say this (an older build
// would treat them as Cliff-like bosses: host_only lines and health steps; not sent, logged once).
// kCap2TitanLink (round 47 M13 G108; the catcher link on with "titan" in catcher_link_types and the Titan byte checks passed, in a
// host or guest): this game takes BHT1 class titan on its Titan record (bt_catlink: the host applies her relayed hit on his Titan's
// own life, never across its current phase: bt_catlink_rules.hpp TitanHostApply); the guest sends a Titan hit only to a host that
// says this (an older host would refuse the class as not shared; not sent, logged).
// kCap2WarShells (round 47 M13 G111; war_gimmicks=1 with throw_sync=1 in a host or guest): this game takes THR1 of Kind::war_shell
// (the host's war-section shells: his launchers', airplanes' and mortars' DSShells, throw_rules.hpp, drawn as collision-off props);
// the host sends them only to a guest that says this (an older THR1 decoder refuses the kind; not sent, logged).
// kCap2BtHunt (round 47 M13 D3; bt_sense=1 with bt_sync in a host or guest): this game takes HGZ's flag kHfHunt (bt_sense_rules.hpp:
// a hunt the host's world started from her body is up there); the host sets the flag only for a guest that says this (an older
// HGZ decoder refuses an unknown flag; not set, the hunt itself runs all the same).
// kCap2Time (round 48 M14 G115; time_sync=1 with bt_sync in a host or guest): this game takes WXCLK (BTS1 type 18, bt_clock_rules.hpp:
// the host's clock of day, which a sandboxed guest follows); the host sends it only to a guest that says this (an older BTS1 decoder
// refuses the type; not sent, logged).
// kCap2Like (round 48 M14 G123; like_relay=1 in a host): this game takes LIKE (SCN1 type 12, like_rules.hpp: the guest's likes, shown on
// the host as a presentation-only like: the game's like counter pop and Sam's ReceivedLike line, never a saved count or a server
// write); the guest sends her likes only to a host that says this (an older build counts the type as reserved; nothing sent, logged).
// kCap2Look (round 48 M14 G120 / G128; look_sync=1 in a host or guest): this game takes LOOK (SCN1 type 13, look_rules.hpp: the
// partner's skeleton light, suit battery, timefall wear and paint amounts, shown on the partner body as the game's own shader values);
// neither game sends LOOK to a partner that does not say this (an older build counts the type as reserved; nothing sent, logged).
// kCap2Settings (round 48 M14 G126; settings_match=1 in a host or guest): this game takes SETS (SCN1 type 14, settings_rules.hpp: the
// partner's game difficulty, compared with ours: one native info-log line on a mismatch); neither game sends SETS to a partner that
// does not say this (an older build counts the type as reserved; nothing sent, logged).
// kCap2CutRelay (GitHub issue #2; cut_follow=1 and cut_relay=1 in a host_save=1 session): this game takes CUTASK / CUTANS (SCN1 types
// 15 / 16: the guest's held trigger of a demo cutscene, the host's answer). The guest holds her mission's play fact set only for a
// host that says this (an older host: she plays her trigger alone, as before). The CAPS message's second u32 cannot carry caps: an
// older DecodeCaps refuses the whole message when it is not 0.
// kCap2NewGameTogether (GitHub issue #3; newgame_together=1 in a host_save=1 session, every byte check of newgame_together.cpp
// passed): this game takes STX1 kind 10 NGT (save_xfer.hpp). The host invites only a guest that says this; without it (an older
// build, the key off, a byte check failed on either side) the guest joins at the host's first save as before.
inline constexpr std::uint32_t kCap2Known = kCap2Hey | kCap2WorldCargo | kCap2Handover | kCap2Delivery | kCap2VehicleCargo | kCap2MuleTheft |
                                            kCap2Bots | kCap2Carriers | kCap2VehicleBattery | kCap2Garage | kCap2OnlineVehicles |
                                            kCap2WorldPods | kCap2Roads | kCap2EnemyIdtab | kCap2EnemyCorpse | kCap2EnemyCarry | kCap2EnemyMelee |
                                            kCap2EnemyAlert | kCap2TruckRam | kCap2Throw | kCap2BtSense | kCap2CatcherLink | kCap2LinkCensus |
                                            kCap2TitanLink | kCap2WarShells | kCap2BtHunt | kCap2Time | kCap2Like | kCap2Look |
                                            kCap2Settings | kCap2NewGameTogether | kCap2CutRelay;

struct ScnHeader {
    std::uint8_t type = 0;
    std::uint16_t seq = 0;
};
struct HelloMsg {
    std::uint16_t caps = 0;
    std::uint8_t role = 0;  // 1 host, 2 guest
};
struct CutMsg {
    std::uint8_t kind = 0, flags = 0;
    std::uint8_t guid[16] = {};
    std::uint32_t frame = 0, stop = 0, cut_no = 0, kind_ms = 0, guid_ms = 0;
};
enum PauseFlag : std::uint8_t { kPauseHeld = 1 };
inline constexpr std::uint8_t kPageKindMax = 4;  // DemoPause +0x28: 1..4 (3 the plain pause; 0 in a held guest's PAUSE)
struct PauseMsg {
    std::uint32_t cut_no = 0;
    std::uint8_t kind = 0;   // the page kind the sender opened (0: a held guest's request)
    std::uint8_t flags = 0;  // kPauseHeld
};
struct ResumeMsg {
    std::uint32_t cut_no = 0;
    std::uint8_t flags = 0;  // kPauseHeld
};
struct SkipMsg {
    std::uint32_t cut_no = 0;
    std::uint8_t guid[16] = {};
};
// Stage E (design section 7): the linear worlds (the area table 0x143EA5A60): WW1 500, WW2 510, Vietnam 520, the Beach /
// Higgs / the ending 600, Frange (the firing range) 700, the nightmares 1100 / 1200 / 1400; the open world 0..400.
inline constexpr std::uint16_t kNoArea = 0xFFFF;  // the area manager's +0x4C while no change is pending; AREA: not read
inline bool LinearArea(int a) {
    switch (a) {
        case 500: case 510: case 520: case 600: case 700: case 1100: case 1200: case 1400: return true;
    }
    return false;
}
inline bool OpenArea(int a) { return a == 0 || a == 100 || a == 200 || a == 300 || a == 400; }
// The flashbacks have no save at all: the game's save refusal 0x40 is "the area is 500, 510 or 520" (0x142630260, the
// reasons 0x1433FEA20; run 20261128-145639). The guest follows the host into them by the same area change (round 32 E; round
// 33 S2: into every area, FollowDecide); there the host's next save out of them carries the story.
inline bool NoSaveArea(int a) { return a == 500 || a == 510 || a == 520; }
// DSGameState bits AREA carries (the first enum, and the second at base 31 [R naming]: Night 31 set by area 520, WW1 32 by 500,
// FiringRangeMode 57 by 700; the others are logged and, the hold ones, acted on).
inline constexpr std::uint64_t kGsSubspace = 1ull << 8, kGsKnotSpace = 1ull << 9, kGsGameOver = 1ull << 13, kGsFaint = 1ull << 14, kGsBossBattle = 1ull << 15,
                               kGsAreaChanging = 1ull << 29, kGsNight = 1ull << 31, kGsWW1 = 1ull << 32, kGsBeach = 1ull << 33,
                               kGsHiggsFight = 1ull << 34, kGsStaySubspace = 1ull << 50, kGsCliffMemories = 1ull << 51, kGsStaffRoll = 1ull << 52,
                               kGsFiringRange = 1ull << 57;
// Round 38 (G35): kGsFaint goes only to a guest whose HELLO has kCapFaint (AreaGsFor): an older decoder refuses it.
inline constexpr std::uint64_t kAreaGsMask = kGsSubspace | kGsKnotSpace | kGsGameOver | kGsFaint | kGsBossBattle | kGsAreaChanging | kGsNight | kGsWW1 |
                                             kGsBeach | kGsHiggsFight | kGsStaySubspace | kGsCliffMemories | kGsStaffRoll | kGsFiringRange;
inline constexpr std::uint64_t AreaGsFor(std::uint64_t gs, bool peer_faint) { return gs & kAreaGsMask & (peer_faint ? ~0ull : ~kGsFaint); }
enum SectionPhase : std::uint8_t { kSecOpen = 0, kSecEntering = 1, kSecIn = 2, kSecLeaving = 3 };
struct AreaMsg {
    std::uint16_t area = kNoArea, prev = kNoArea, pending = kNoArea;
    std::uint8_t phase = kSecOpen;
    std::uint16_t section = 0;      // the section's linear area (entering: the target), 0 in the open world
    std::uint32_t section_no = 0;   // the host's sections so far (a new one: a new number)
    std::uint64_t gs = 0;           // DSGameState current | requested, kAreaGsMask bits only
};
struct StoryTagMsg {
    std::uint8_t episode = 0;
    std::uint16_t main_done = 0, sub_done = 0, highest_order = 0;
    std::uint32_t done_crc = 0;
};
// Round 33 S3: how the host's cutscene was started (the guest starts its copy the same way): kPlanIdle, DSNotifyStartSequence
// and the network's Start on an idle network; kPlanFact, the Global BooleanFact a network waits for in its Wait_Sequence loop.
enum CutPlanKind : std::uint8_t { kPlanIdle = 1, kPlanFact = 2 };
struct CutPlanMsg {
    std::uint32_t cut_no = 0;          // the host's cut number (its CUT's)
    std::uint8_t kind = 0;             // CutPlanKind
    std::uint16_t area = kNoArea;      // the host's area
    std::uint8_t net[16] = {};         // the SequenceNetworkResource GUID (instance +0x50 -> +8)
    std::uint8_t play[16] = {};        // kPlanFact: the play fact's GUID (ObjectUUID); kPlanIdle: zero
    float pos[3] = {};                 // the host's Sam (world, Z up)
};

namespace detail {
inline void P8(std::uint8_t* p, std::size_t& at, std::uint8_t v) { p[at++] = v; }
inline void P16(std::uint8_t* p, std::size_t& at, std::uint16_t v) { p[at++] = static_cast<std::uint8_t>(v), p[at++] = static_cast<std::uint8_t>(v >> 8); }
inline void P32(std::uint8_t* p, std::size_t& at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) p[at++] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void P64(std::uint8_t* p, std::size_t& at, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) p[at++] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void PB(std::uint8_t* p, std::size_t& at, const std::uint8_t* b, std::size_t n) {
    std::memcpy(p + at, b, n);
    at += n;
}
inline std::uint8_t G8(const std::uint8_t* p, std::size_t& at) { return p[at++]; }
inline std::uint16_t G16(const std::uint8_t* p, std::size_t& at) {
    const std::uint16_t v = static_cast<std::uint16_t>(p[at] | (p[at + 1] << 8));
    at += 2;
    return v;
}
inline std::uint32_t G32(const std::uint8_t* p, std::size_t& at) {
    std::uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | p[at + static_cast<std::size_t>(i)];
    at += 4;
    return v;
}
inline std::uint64_t G64(const std::uint8_t* p, std::size_t& at) {
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[at + static_cast<std::size_t>(i)];
    at += 8;
    return v;
}
inline void GB(const std::uint8_t* p, std::size_t& at, std::uint8_t* b, std::size_t n) {
    std::memcpy(b, p + at, n);
    at += n;
}
inline std::size_t Head(std::uint8_t* out, std::uint8_t type, std::uint16_t seq) {
    std::size_t at = 0;
    out[at++] = 'S', out[at++] = 'C', out[at++] = 'N', out[at++] = '1';
    P8(out, at, 1);
    P8(out, at, type);
    P16(out, at, seq);
    return at;
}
}  // namespace detail

inline bool LooksLikeScn(const std::uint8_t* d, std::size_t n) { return d && n >= kScnHeader && d[0] == 'S' && d[1] == 'C' && d[2] == 'N' && d[3] == '1'; }
inline std::size_t ScnSizeOf(std::uint8_t type) {
    switch (type) {
        case kScnHello: return kScnHelloSize;
        case kScnCut: return kScnCutSize;
        case kScnPause: return kScnPauseSize;
        case kScnResume: return kScnResumeSize;
        case kScnSkip: return kScnSkipSize;
        case kScnArea: return kScnAreaSize;
        case kScnStoryTag: return kScnStoryTagSize;
        case kScnCutPlan: return kScnCutPlanSize;
        case kScnDown: return kScnDownSize;
        case kScnNode: return kScnNodeSize;
        case kScnFast: return kScnFastSize;
        case kScnCaps: return kScnCapsSize;
        case kScnLike: return kScnLikeSize;
        case kScnLook: return kScnLookSize;
        case kScnSets: return kScnSetsSize;
        case kScnCutAsk: return kScnCutAskSize;
        case kScnCutAns: return kScnCutAnsSize;
    }
    return 0;
}
// The header, and the message's exact size for its type (an unknown type or version: false).
inline bool DecodeScnHeader(const std::uint8_t* d, std::size_t size, ScnHeader& h) {
    if (!LooksLikeScn(d, size) || size > kScnMax || d[4] != 1) return false;
    h.type = d[5];
    std::size_t at = 6;
    h.seq = detail::G16(d, at);
    const std::size_t want = ScnSizeOf(h.type);
    return want != 0 && size == want;
}

inline std::size_t EncodeHello(std::uint16_t seq, const HelloMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnHelloSize || (m.role != 1 && m.role != 2)) return 0;
    std::size_t at = detail::Head(out, kScnHello, seq);
    detail::P16(out, at, m.caps);
    detail::P8(out, at, m.role);
    detail::P8(out, at, 0);
    return at;
}
inline bool DecodeHello(const std::uint8_t* d, std::size_t size, HelloMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnHello) return false;
    std::size_t at = kScnHeader;
    m.caps = detail::G16(d, at);
    m.role = detail::G8(d, at);
    return detail::G8(d, at) == 0 && (m.role == 1 || m.role == 2);
}

// CAPS (round 42): u32 caps2 (bits this build does not know are kept: a newer partner's), u32 reserved 0.
inline std::size_t EncodeCaps(std::uint16_t seq, std::uint32_t caps2, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnCapsSize) return 0;
    std::size_t at = detail::Head(out, kScnCaps, seq);
    detail::P32(out, at, caps2);
    detail::P32(out, at, 0);
    return at;
}
inline bool DecodeCaps(const std::uint8_t* d, std::size_t size, std::uint32_t& caps2) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnCaps) return false;
    std::size_t at = kScnHeader;
    const std::uint32_t c = detail::G32(d, at);
    if (detail::G32(d, at) != 0) return false;
    caps2 = c;
    return true;
}

// LIKE (round 48 M14 G123, like_rules.hpp; the guest to a host whose CAPS say kCap2Like): u32 id (the guest's, never twice in a
// session), u16 likes (1..kLikeMax), u8 flags (kLikeFlag*), u8 0, u32 the sender's clock (ms). 20 B.
inline constexpr std::uint16_t kLikeMax = 99;
enum LikeFlag : std::uint8_t { kLikeFlagGame = 1, kLikeFlagTest = 2 };
inline constexpr std::uint8_t kLikeFlagMask = 3;
struct LikeMsg {
    std::uint32_t id = 0;
    std::uint16_t likes = 0;
    std::uint8_t flags = 0;
    std::uint32_t sender_ms = 0;
};
inline std::size_t EncodeLike(std::uint16_t seq, const LikeMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnLikeSize || !m.id || m.likes == 0 || m.likes > kLikeMax || (m.flags & ~kLikeFlagMask) || !m.flags) return 0;
    std::size_t at = detail::Head(out, kScnLike, seq);
    detail::P32(out, at, m.id);
    detail::P16(out, at, m.likes);
    detail::P8(out, at, m.flags);
    detail::P8(out, at, 0);
    detail::P32(out, at, m.sender_ms);
    return at;
}
inline bool DecodeLike(const std::uint8_t* d, std::size_t size, LikeMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnLike) return false;
    std::size_t at = kScnHeader;
    LikeMsg r;
    r.id = detail::G32(d, at);
    r.likes = detail::G16(d, at);
    r.flags = detail::G8(d, at);
    if (detail::G8(d, at) != 0) return false;
    r.sender_ms = detail::G32(d, at);
    if (!r.id || r.likes == 0 || r.likes > kLikeMax || !r.flags || (r.flags & ~kLikeFlagMask)) return false;
    m = r;
    return true;
}

// LOOK (round 48 M14 G120 / G128, look_rules.hpp; either game to a partner whose CAPS say kCap2Look): what the sender's Sam looks
// like beyond his outfit. u8 flags (kLook*), u8 lights (0..kLookMaxLights), u16 battery (permille, 0..1000), u16 blood, u16 mud,
// u16 tar (the game's paint amounts x 1000), u16 wear (the suit's timefall wear 0x32D5AE44, 0..65535 = 0..1), u16 gauge (the
// battery gauge 0x43FC0EA7 on part 13, x 10), then kLookMaxLights x {u8 part, u8 0, u16 r, g, b (x 10000), u16 intensity (x 100)}
// (unused entries all 0), u16 0. 54 B. A field whose flag is clear is 0.
inline constexpr unsigned kLookMaxLights = 3;
enum LookFlag : std::uint8_t {
    kLookBattery = 1,  // battery (and gauge) valid
    kLookPaint = 2,    // blood / mud / tar valid
    kLookWear = 4,     // wear valid
    kLookLight = 8,    // the lights valid (lights 0 with it: the sender's suit shows no skeleton light)
    kLookTest = 16,    // a test look (look_sync 4): the lights were forced by the sender's debug op
};
inline constexpr std::uint8_t kLookFlagMask = 31;
struct LookLight {
    std::uint8_t part = 0;
    std::uint16_t rgb[3] = {};
    std::uint16_t intensity = 0;
    bool operator==(const LookLight& o) const { return part == o.part && rgb[0] == o.rgb[0] && rgb[1] == o.rgb[1] && rgb[2] == o.rgb[2] && intensity == o.intensity; }
};
struct LookMsg {
    std::uint8_t flags = 0;
    std::uint8_t lights = 0;
    std::uint16_t battery = 0, blood = 0, mud = 0, tar = 0, wear = 0, gauge = 0;
    LookLight light[kLookMaxLights];
};
inline std::size_t EncodeLook(std::uint16_t seq, const LookMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnLookSize || (m.flags & ~kLookFlagMask) || m.lights > kLookMaxLights || m.battery > 1000) return 0;
    if (m.lights && !(m.flags & kLookLight)) return 0;
    std::size_t at = detail::Head(out, kScnLook, seq);
    detail::P8(out, at, m.flags);
    detail::P8(out, at, m.lights);
    detail::P16(out, at, m.battery);
    detail::P16(out, at, m.blood);
    detail::P16(out, at, m.mud);
    detail::P16(out, at, m.tar);
    detail::P16(out, at, m.wear);
    detail::P16(out, at, m.gauge);
    for (unsigned i = 0; i < kLookMaxLights; ++i) {
        const LookLight l = i < m.lights ? m.light[i] : LookLight{};
        detail::P8(out, at, l.part);
        detail::P8(out, at, 0);
        for (unsigned c = 0; c < 3; ++c) detail::P16(out, at, l.rgb[c]);
        detail::P16(out, at, l.intensity);
    }
    detail::P16(out, at, 0);
    return at;
}
inline bool DecodeLook(const std::uint8_t* d, std::size_t size, LookMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnLook) return false;
    std::size_t at = kScnHeader;
    LookMsg r;
    r.flags = detail::G8(d, at);
    r.lights = detail::G8(d, at);
    r.battery = detail::G16(d, at);
    r.blood = detail::G16(d, at);
    r.mud = detail::G16(d, at);
    r.tar = detail::G16(d, at);
    r.wear = detail::G16(d, at);
    r.gauge = detail::G16(d, at);
    if ((r.flags & ~kLookFlagMask) || r.lights > kLookMaxLights || r.battery > 1000 || (r.lights && !(r.flags & kLookLight))) return false;
    if (!(r.flags & kLookBattery) && (r.battery || r.gauge)) return false;
    if (!(r.flags & kLookPaint) && (r.blood || r.mud || r.tar)) return false;
    if (!(r.flags & kLookWear) && r.wear) return false;
    for (unsigned i = 0; i < kLookMaxLights; ++i) {
        LookLight l;
        l.part = detail::G8(d, at);
        if (detail::G8(d, at) != 0) return false;
        for (unsigned c = 0; c < 3; ++c) l.rgb[c] = detail::G16(d, at);
        l.intensity = detail::G16(d, at);
        if (i < r.lights) r.light[i] = l;
        else if (l.part || l.rgb[0] || l.rgb[1] || l.rgb[2] || l.intensity) return false;  // unused entries are all 0
    }
    if (detail::G16(d, at) != 0) return false;
    m = r;
    return true;
}

// SETS (round 48 M14 G126, settings_rules.hpp; either game to a partner whose CAPS say kCap2Settings): the sender's settings that
// change shared rules. u8 flags (kSets*), u8 difficulty (the profile's GameDifficulty, EDSDifficulty 0 Very Easy .. 4 Very Hard),
// u8 effective (what the game plays by: the difficulty getter 0x142E1EF10, a forced value when kSetsForced), u8 0, u32 changes
// (the sender's own difficulty changes seen this process). 16 B. Without kSetsDifficulty both values are 0.
inline constexpr std::uint8_t kSetsDifficultyMax = 4;
enum SetsFlag : std::uint8_t {
    kSetsDifficulty = 1,  // difficulty / effective read
    kSetsForced = 2,      // the game forces another difficulty than the profile's (effective is that one)
    kSetsTest = 4,        // the difficulty was set by the sender's test op (settings_match 1)
    kSetsFollow = 8,      // the sender (a sandboxed guest with difficulty_follow=1) follows the host's difficulty
};
inline constexpr std::uint8_t kSetsFlagMask = 15;
struct SetsMsg {
    std::uint8_t flags = 0;
    std::uint8_t difficulty = 0, effective = 0;
    std::uint32_t changes = 0;
    bool operator==(const SetsMsg& o) const { return flags == o.flags && difficulty == o.difficulty && effective == o.effective && changes == o.changes; }
};
inline bool SetsValid(const SetsMsg& m) {
    if (m.flags & ~kSetsFlagMask) return false;
    if (!(m.flags & kSetsDifficulty)) return m.difficulty == 0 && m.effective == 0 && !(m.flags & (kSetsForced | kSetsTest));
    return m.difficulty <= kSetsDifficultyMax && m.effective <= kSetsDifficultyMax && ((m.flags & kSetsForced) != 0 || m.effective == m.difficulty);
}
inline std::size_t EncodeSets(std::uint16_t seq, const SetsMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnSetsSize || !SetsValid(m)) return 0;
    std::size_t at = detail::Head(out, kScnSets, seq);
    detail::P8(out, at, m.flags);
    detail::P8(out, at, m.difficulty);
    detail::P8(out, at, m.effective);
    detail::P8(out, at, 0);
    detail::P32(out, at, m.changes);
    return at;
}
inline bool DecodeSets(const std::uint8_t* d, std::size_t size, SetsMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnSets) return false;
    std::size_t at = kScnHeader;
    SetsMsg r;
    r.flags = detail::G8(d, at);
    r.difficulty = detail::G8(d, at);
    r.effective = detail::G8(d, at);
    if (detail::G8(d, at) != 0) return false;
    r.changes = detail::G32(d, at);
    if (!SetsValid(r)) return false;
    m = r;
    return true;
}

inline std::size_t EncodeCut(std::uint16_t seq, const CutMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnCutSize || m.kind > kMovie || m.flags > kCutFlagMask) return 0;
    std::size_t at = detail::Head(out, kScnCut, seq);
    detail::P8(out, at, m.kind);
    detail::P8(out, at, m.flags);
    detail::PB(out, at, m.guid, 16);
    detail::P32(out, at, m.frame);
    detail::P32(out, at, m.stop);
    detail::P32(out, at, m.cut_no);
    detail::P32(out, at, m.kind_ms);
    detail::P32(out, at, m.guid_ms);
    return at;
}
inline bool DecodeCut(const std::uint8_t* d, std::size_t size, CutMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnCut) return false;
    std::size_t at = kScnHeader;
    m.kind = detail::G8(d, at);
    m.flags = detail::G8(d, at);
    detail::GB(d, at, m.guid, 16);
    m.frame = detail::G32(d, at);
    m.stop = detail::G32(d, at);
    m.cut_no = detail::G32(d, at);
    m.kind_ms = detail::G32(d, at);
    m.guid_ms = detail::G32(d, at);
    return m.kind <= kMovie && m.flags <= kCutFlagMask;
}

inline std::size_t EncodePause(std::uint16_t seq, const PauseMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnPauseSize || m.kind > kPageKindMax || m.flags > kPauseHeld) return 0;
    std::size_t at = detail::Head(out, kScnPause, seq);
    detail::P32(out, at, m.cut_no);
    detail::P8(out, at, m.kind);
    detail::P8(out, at, m.flags);
    for (int i = 0; i < 2; ++i) detail::P8(out, at, 0);
    return at;
}
inline bool DecodePause(const std::uint8_t* d, std::size_t size, PauseMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnPause) return false;
    std::size_t at = kScnHeader;
    m.cut_no = detail::G32(d, at);
    m.kind = detail::G8(d, at);
    m.flags = detail::G8(d, at);
    return d[14] == 0 && d[15] == 0 && m.kind <= kPageKindMax && m.flags <= kPauseHeld;
}

inline std::size_t EncodeResume(std::uint16_t seq, const ResumeMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnResumeSize || m.flags > kPauseHeld) return 0;
    std::size_t at = detail::Head(out, kScnResume, seq);
    detail::P32(out, at, m.cut_no);
    detail::P8(out, at, m.flags);
    for (int i = 0; i < 3; ++i) detail::P8(out, at, 0);
    return at;
}
inline bool DecodeResume(const std::uint8_t* d, std::size_t size, ResumeMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnResume) return false;
    std::size_t at = kScnHeader;
    m.cut_no = detail::G32(d, at);
    m.flags = detail::G8(d, at);
    return d[13] == 0 && d[14] == 0 && d[15] == 0 && m.flags <= kPauseHeld;
}

inline std::size_t EncodeSkip(std::uint16_t seq, const SkipMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnSkipSize) return 0;
    std::size_t at = detail::Head(out, kScnSkip, seq);
    detail::P32(out, at, m.cut_no);
    detail::PB(out, at, m.guid, 16);
    return at;
}
inline bool DecodeSkip(const std::uint8_t* d, std::size_t size, SkipMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnSkip) return false;
    std::size_t at = kScnHeader;
    m.cut_no = detail::G32(d, at);
    detail::GB(d, at, m.guid, 16);
    return true;
}

inline bool AreaMsgOk(const AreaMsg& m) {
    return m.phase <= kSecLeaving && (m.section == 0 || LinearArea(m.section)) && (m.phase == kSecOpen) == (m.section == 0) && (m.gs & ~kAreaGsMask) == 0;
}
inline std::size_t EncodeArea(std::uint16_t seq, const AreaMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnAreaSize || !AreaMsgOk(m)) return 0;
    std::size_t at = detail::Head(out, kScnArea, seq);
    detail::P16(out, at, m.area);
    detail::P16(out, at, m.prev);
    detail::P16(out, at, m.pending);
    detail::P8(out, at, m.phase);
    detail::P8(out, at, 0);
    detail::P16(out, at, m.section);
    detail::P32(out, at, m.section_no);
    detail::P64(out, at, m.gs);
    return at;
}
inline bool DecodeArea(const std::uint8_t* d, std::size_t size, AreaMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnArea) return false;
    std::size_t at = kScnHeader;
    m.area = detail::G16(d, at);
    m.prev = detail::G16(d, at);
    m.pending = detail::G16(d, at);
    m.phase = detail::G8(d, at);
    const std::uint8_t pad = detail::G8(d, at);
    m.section = detail::G16(d, at);
    m.section_no = detail::G32(d, at);
    m.gs = detail::G64(d, at);
    return pad == 0 && AreaMsgOk(m);
}
// An AREA worth sending at once (the 2 s repeat carries the rest): the area, the pending change, the phase, the section or the
// named bits changed.
inline bool AreaChanged(const AreaMsg& a, const AreaMsg& b) {
    return a.area != b.area || a.pending != b.pending || a.phase != b.phase || a.section != b.section || a.section_no != b.section_no || a.gs != b.gs;
}

inline std::size_t EncodeStoryTag(std::uint16_t seq, const StoryTagMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnStoryTagSize) return 0;
    std::size_t at = detail::Head(out, kScnStoryTag, seq);
    detail::P8(out, at, m.episode);
    detail::P8(out, at, 0);
    detail::P16(out, at, m.main_done);
    detail::P16(out, at, m.sub_done);
    detail::P16(out, at, m.highest_order);
    detail::P32(out, at, m.done_crc);
    return at;
}
inline bool DecodeStoryTag(const std::uint8_t* d, std::size_t size, StoryTagMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnStoryTag) return false;
    std::size_t at = kScnHeader;
    m.episode = detail::G8(d, at);
    const std::uint8_t pad = detail::G8(d, at);
    m.main_done = detail::G16(d, at);
    m.sub_done = detail::G16(d, at);
    m.highest_order = detail::G16(d, at);
    m.done_crc = detail::G32(d, at);
    return pad == 0;
}

// Round 33 S3: a CUTPLAN worth sending / taking: a known kind, a network, a play fact exactly for kPlanFact, a sane position
// (review fix: all zero is no position: the host's Sam was not read).
inline bool CutPlanOk(const CutPlanMsg& m) {
    auto zero = [](const std::uint8_t (&g)[16]) {
        for (std::uint8_t b : g)
            if (b) return false;
        return true;
    };
    if (m.kind != kPlanIdle && m.kind != kPlanFact) return false;
    if (zero(m.net) || zero(m.play) != (m.kind == kPlanIdle)) return false;
    for (float v : m.pos)
        if (!std::isfinite(v) || std::fabs(v) > 1.0e6f) return false;
    if (m.pos[0] == 0.0f && m.pos[1] == 0.0f && m.pos[2] == 0.0f) return false;
    return true;
}
inline std::size_t EncodeCutPlan(std::uint16_t seq, const CutPlanMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnCutPlanSize || !CutPlanOk(m)) return 0;
    std::size_t at = detail::Head(out, kScnCutPlan, seq);
    detail::P32(out, at, m.cut_no);
    detail::P8(out, at, m.kind);
    detail::P8(out, at, 0);
    detail::P16(out, at, m.area);
    detail::PB(out, at, m.net, 16);
    detail::PB(out, at, m.play, 16);
    for (float v : m.pos) {
        std::uint32_t u = 0;
        std::memcpy(&u, &v, 4);
        detail::P32(out, at, u);
    }
    return at;
}
inline bool DecodeCutPlan(const std::uint8_t* d, std::size_t size, CutPlanMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnCutPlan) return false;
    std::size_t at = kScnHeader;
    m.cut_no = detail::G32(d, at);
    m.kind = detail::G8(d, at);
    const std::uint8_t pad = detail::G8(d, at);
    m.area = detail::G16(d, at);
    detail::GB(d, at, m.net, 16);
    detail::GB(d, at, m.play, 16);
    for (float& v : m.pos) {
        const std::uint32_t u = detail::G32(d, at);
        std::memcpy(&v, &u, 4);
    }
    return pad == 0 && CutPlanOk(m);
}

// Round 38 G31: the guest's DOWN (docs/coop-session.md "The guest down in the open world"). code: why she is down (0 up again);
// flags bit0: she asks for the host's newest save (request_no counts her asks this down episode, 0 none); area: her last known
// area (0xFFFF unknown); down_ms: how long she has been down.
// Round 38 (G35): kDownFaint: she fainted (knocked out by MULEs; gs bit 14). Not a down for the rescue rules (no save ask, no
// force): the host's banner only, and only to a host whose HELLO has kCapFaint (DownCodeFor).
enum DownCode : std::uint8_t { kDownUp = 0, kDownDied = 1, kDownSeam = 2, kDownGameOver = 3, kDownFaint = 4 };
inline constexpr std::uint8_t kDownWantsSave = 1, kDownFlagMask = 1;
struct DownMsg {
    std::uint8_t code = kDownUp;
    std::uint8_t flags = 0;
    std::uint16_t area = 0xFFFF;
    std::uint32_t down_ms = 0;
    std::uint32_t request_no = 0;
};
inline bool DownMsgOk(const DownMsg& m) {
    if (m.code > kDownFaint || (m.flags & ~kDownFlagMask)) return false;
    if (m.code == kDownUp && (m.flags || m.request_no || m.down_ms)) return false;  // up: nothing else
    if (m.code == kDownFaint && m.flags) return false;                               // a faint asks for no save
    return ((m.flags & kDownWantsSave) != 0) == (m.request_no != 0);                 // an ask has its number
}
// The down code from the guest's game state bits (KnotSpace bit 9, GameOver bit 13, PlayerDied bit 42; cur | req): the Seam first
// (she is in it), then Game Over, then the death itself.
inline std::uint8_t DownCodeOf(std::uint64_t gs) {
    if (gs & (1ull << 9)) return kDownSeam;
    if (gs & (1ull << 13)) return kDownGameOver;
    if (gs & (1ull << 42)) return kDownDied;
    return kDownUp;
}
inline const char* DownCodeName(std::uint8_t code) {
    switch (code) {
        case kDownUp: return "up";
        case kDownDied: return "died";
        case kDownSeam: return "in the Seam";
        case kDownGameOver: return "Game Over";
        case kDownFaint: return "fainted";
        default: return "?";
    }
}
// Round 38 (G35): the code DOWN carries: a down's own code; else kDownFaint while she is fainted (gs bit 14) and the host takes it
// (kCapFaint); else up.
inline std::uint8_t DownCodeFor(std::uint8_t down_code, bool fainted, bool peer_faint) {
    if (down_code != kDownUp) return down_code;
    return fainted && peer_faint ? static_cast<std::uint8_t>(kDownFaint) : static_cast<std::uint8_t>(kDownUp);
}
inline bool DownChanged(const DownMsg& a, const DownMsg& b) { return a.code != b.code || a.flags != b.flags || a.request_no != b.request_no || a.area != b.area; }
inline std::size_t EncodeDown(std::uint16_t seq, const DownMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnDownSize || !DownMsgOk(m)) return 0;
    std::size_t at = detail::Head(out, kScnDown, seq);
    detail::P8(out, at, m.code);
    detail::P8(out, at, m.flags);
    detail::P16(out, at, m.area);
    detail::P32(out, at, m.down_ms);
    detail::P32(out, at, m.request_no);
    return at;
}
inline bool DecodeDown(const std::uint8_t* d, std::size_t size, DownMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnDown) return false;
    std::size_t at = kScnHeader;
    m.code = detail::G8(d, at);
    m.flags = detail::G8(d, at);
    m.area = detail::G16(d, at);
    m.down_ms = detail::G32(d, at);
    m.request_no = detail::G32(d, at);
    return DownMsgOk(m);
}

// Round 39 (G45): the host's NODE, one mission graph step his game ran this world (docs/coop-session.md "Mission steps and the
// guest's hold"; mission_watch.cpp): the mission id, the message hash, his run count, his world's number (a new world: her
// table of his steps starts again), the Order No. (0 unknown) and how many steps his table holds. kNodeReset: a world's
// announcement (no step: mission, msg and count 0; sent first in each new world and before each whole-table resend).
inline constexpr std::uint8_t kNodeReset = 1, kNodeMain = 2, kNodeFlagMask = 3;
struct NodeMsg {
    std::uint32_t mission = 0, msg = 0, count = 0;
    std::uint16_t world = 0, order_no = 0;
    std::uint8_t flags = 0;
    std::uint16_t total = 0;
};
inline bool NodeMsgOk(const NodeMsg& m) {
    if (m.flags & ~kNodeFlagMask) return false;
    if (m.flags & kNodeReset) return !m.mission && !m.msg && !m.count && !m.order_no && !(m.flags & kNodeMain);
    return m.mission != 0 && m.count != 0;
}
inline std::size_t EncodeNode(std::uint16_t seq, const NodeMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnNodeSize || !NodeMsgOk(m)) return 0;
    std::size_t at = detail::Head(out, kScnNode, seq);
    detail::P32(out, at, m.mission);
    detail::P32(out, at, m.msg);
    detail::P32(out, at, m.count);
    detail::P16(out, at, m.world);
    detail::P16(out, at, m.order_no);
    detail::P8(out, at, m.flags);
    detail::P8(out, at, 0);
    detail::P16(out, at, m.total);
    return at;
}
inline bool DecodeNode(const std::uint8_t* d, std::size_t size, NodeMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnNode) return false;
    std::size_t at = kScnHeader;
    m.mission = detail::G32(d, at);
    m.msg = detail::G32(d, at);
    m.count = detail::G32(d, at);
    m.world = detail::G16(d, at);
    m.order_no = detail::G16(d, at);
    m.flags = detail::G8(d, at);
    const std::uint8_t pad = detail::G8(d, at);
    m.total = detail::G16(d, at);
    return pad == 0 && NodeMsgOk(m);
}

// Round 41 (M7 G57): FAST, a player's own fast travel (DSGameState bit 12; docs/coop-session.md "Fast travel"): kFastStart when
// the bit comes on (from: the last position before it), kFastEnd once it settled 2 s after the bit's end (to: the position
// then; jump_m from -> to, flat; -1 unknown). kFastFlagGuest: the guest's own (her game sent it); kFastFlagMoved: the end of
// one that moved him more than kFastJumpM. no: this game's fast travels so far; area: its area (kNoArea unknown).
inline constexpr std::uint8_t kFastStart = 1, kFastEnd = 2;
inline constexpr std::uint8_t kFastFlagGuest = 1, kFastFlagMoved = 2, kFastFlagMask = 3;
struct FastMsg {
    std::uint8_t phase = 0, flags = 0;
    std::uint16_t area = 0xFFFF;
    std::uint32_t no = 0;
    float from[3] = {}, to[3] = {};
    float jump_m = -1;
};
inline bool FastMsgOk(const FastMsg& m) {
    if ((m.phase != kFastStart && m.phase != kFastEnd) || (m.flags & ~kFastFlagMask) || m.no == 0) return false;
    if (m.phase == kFastStart && (m.flags & kFastFlagMoved)) return false;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(m.from[i]) || !std::isfinite(m.to[i]) || std::fabs(m.from[i]) > 1.0e6f || std::fabs(m.to[i]) > 1.0e6f) return false;
    return std::isfinite(m.jump_m) && m.jump_m >= -1.0f && m.jump_m <= 1.0e6f;
}
inline std::size_t EncodeFast(std::uint16_t seq, const FastMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnFastSize || !FastMsgOk(m)) return 0;
    std::size_t at = detail::Head(out, kScnFast, seq);
    detail::P8(out, at, m.phase);
    detail::P8(out, at, m.flags);
    detail::P16(out, at, m.area);
    detail::P32(out, at, m.no);
    auto pf = [&](float v) {
        std::uint32_t u = 0;
        std::memcpy(&u, &v, 4);
        detail::P32(out, at, u);
    };
    for (float v : m.from) pf(v);
    for (float v : m.to) pf(v);
    pf(m.jump_m);
    return at;
}
inline bool DecodeFast(const std::uint8_t* d, std::size_t size, FastMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnFast) return false;
    std::size_t at = kScnHeader;
    m.phase = detail::G8(d, at);
    m.flags = detail::G8(d, at);
    m.area = detail::G16(d, at);
    m.no = detail::G32(d, at);
    auto gf = [&]() {
        const std::uint32_t u = detail::G32(d, at);
        float v = 0;
        std::memcpy(&v, &u, 4);
        return v;
    };
    for (float& v : m.from) v = gf();
    for (float& v : m.to) v = gf();
    m.jump_m = gf();
    return FastMsgOk(m);
}

// ---------------------------------------------------------------- presence rules
inline bool GuidZero(const std::uint8_t (&g)[16]) {
    for (std::uint8_t b : g)
        if (b) return false;
    return true;
}
inline bool GuidEq(const std::uint8_t (&a)[16], const std::uint8_t (&b)[16]) { return std::memcmp(a, b, 16) == 0; }
// A CUT worth sending at once (the 2 Hz repeat carries the frame): kind, flags, GUID or cut number changed.
inline bool CutChanged(const CutMsg& a, const CutMsg& b) {
    return a.kind != b.kind || a.flags != b.flags || a.cut_no != b.cut_no || !GuidEq(a.guid, b.guid);
}

inline constexpr double kLinkWindowMs = 5000;    // the same GUID first seen on both games within 5 s
inline constexpr double kHoldCapMs = 600000;     // a hold never lasts more than 10 min
// The sender's fall debounce: a kind of 0 goes out only after 300 ms of none (Stage A's roomoutfit::kCutHoldMs), so a one-tick
// gap between back-to-back sequences is not a release and a new hold on the guest.
inline constexpr double kCutFallMs = 300;
inline constexpr double kPartnerStaleMs = 3000;  // a partner in a cutscene repeats its CUT at 2 Hz: silent for 3 s = over
// Round 33 S3: while a cut follow runs for this cutscene (the host sent its CUTPLAN, the guest started its copy by it) the
// guest's copy begins after the plan's trip, its teleport and its network's start: up to 30 s apart is still the same scene.
inline constexpr double kFollowLinkWindowMs = 30000;
// Linked: both games play the same cutscene (the same non-zero root GUID), first seen within kLinkWindowMs of each other (on the
// local clock; the partner's first-seen time is its CUT's arrival minus its guid_ms); `window` kFollowLinkWindowMs for a
// followed cutscene.
inline bool Linked(const std::uint8_t (&a)[16], double a_first_ms, const std::uint8_t (&b)[16], double b_first_ms, double window = kLinkWindowMs) {
    if (GuidZero(a) || GuidZero(b) || !GuidEq(a, b)) return false;
    const double d = a_first_ms - b_first_ms;
    return d <= window && d >= -window;
}

enum class Hold : std::uint8_t { none, banner, hold };
struct HoldIn {
    bool sync_on = true;        // session.ini cutscene_sync
    bool hold_on = true;        // session.ini cutscene_hold
    bool local_guest = false;   // this game is the guest (only a guest is ever held)
    bool host_save = false;     // a host_save=1 session is configured
    bool session = false;       // ... and it is active (coop::Active)
    bool in_world = false;      // ... and this game is in the session's world (coop::WorldReady: not the title, not a load)
    bool link_up = false;
    std::uint8_t partner_kind = 0;  // the partner's CUT kind (0 when stale)
    bool linked = false;
    double partner_ms = 0;      // how long the partner has been in it
    // Round 38 (M4 G33): 'Keep playing'. release_ms: session.ini cutscene_hold_max_s in ms (0: only the 10 min cap); keep: the
    // player chose Keep playing for this cutscene (the F9 menu's button, or the scene 9 test op).
    double release_ms = 0;
    bool keep = false;
    // Round 38 review fix (G33): the host is down (his fresh AREA's Knot Space / Game Over, until he is back: the cutscenes of
    // his death and his wake-up, kind 1, the GUID zero at first, run 20261204-025829) and neither he nor this game is in a
    // linear section (linear): a banner only, as SectionHold's moment (MomentHoldsIn).
    bool host_down = false;
    bool linear = false;
};
struct HoldOut {
    Hold what = Hold::none;
    const char* why = "";
    bool keep = false;          // round 38: released by Keep playing (the choice or cutscene_hold_max_s): "you keep playing"
};
// Round 38 (G33): the default and the range of session.ini cutscene_hold_max_s (0: no release before the 10 min cap).
inline constexpr int kHoldMaxDefaultS = 60, kHoldMaxMinS = 10, kHoldMaxMaxS = 600;
// session.ini cutscene_hold_max_s: 0, or 10..600; anything else: -1 (the caller keeps its default).
inline int ParseHoldMaxS(const char* v) {
    if (!v || !*v) return -1;
    char* end = nullptr;
    const long s = std::strtol(v, &end, 10);
    if (!end || *end) return -1;
    if (s == 0) return 0;
    return s >= kHoldMaxMinS && s <= kHoldMaxMaxS ? static_cast<int>(s) : -1;
}
// What this game shows while the partner is in a cutscene: nothing, the banner, or the banner and the guest's input held.
// Round 38 (G33): a cutscene the guest cannot follow holds her at most cutscene_hold_max_s (her world keeps running behind
// the hold: BTs, timefall, replayed rounds), or until she chooses Keep playing; then a banner only, her input free (the host's
// next save still brings his story).
inline HoldOut HoldGuest(const HoldIn& in) {
    if (!in.sync_on) return {Hold::none, "cutscene_sync=0"};
    if (!in.link_up) return {Hold::none, "no link"};
    if (in.partner_kind == kNone) return {Hold::none, "not in a cutscene"};
    if (in.linked) return {Hold::none, "linked"};  // both watch the same scene: nothing to wait for
    if (!in.local_guest) return {Hold::banner, "host (never held)"};
    if (!in.host_save) return {Hold::banner, "host_save=0"};
    if (!in.hold_on) return {Hold::banner, "cutscene_hold=0"};
    if (!in.session) return {Hold::banner, "the co-op save session is off"};
    // A guest at the title screen (EXIT GAME, the menus) or in a load is never held: it re-holds when it is back in the world.
    if (!in.in_world) return {Hold::banner, "not in the world"};
    // round 38 review fix (G33): the host's death in the open world never holds her (her world keeps running: BTs, timefall, a ride)
    if (in.host_down && !in.linear) return {Hold::banner, "the host is down in the open world"};
    if (in.partner_ms >= kHoldCapMs) return {Hold::banner, "the 10 min cap"};
    if (in.keep) return {Hold::banner, "Keep playing (the player's choice)", true};
    if (in.release_ms > 0 && in.partner_ms >= in.release_ms) return {Hold::banner, "Keep playing (cutscene_hold_max_s)", true};
    return {Hold::hold, "held"};
}

// ---------------------------------------------------------------- Stage C: the pause mirror and the skip (section 45)
// Either player pauses, only the host skips. host_save=1 only: with host_save=0 the guest is on its own real save and nothing
// here acts (no pause opened or closed, no skip refused or mirrored).
//
// The skip. The guest skips its own copy of a cutscene only when it is not linked to the host's (a linked scene is skipped by
// the host alone) and session.ini cutscene_guest_skip allows it (never: not even its own scenes; solo, the default: its own
// scenes only, its world is disposable and the next story follow overwrites it).
enum class GuestSkip : std::uint8_t { never = 0, solo = 1 };
// session.ini cutscene_guest_skip: "never" / "0", "solo" / "1"; anything else: -1 (the caller keeps its default).
inline int ParseGuestSkip(const char* v) {
    if (!v) return -1;
    if (std::strcmp(v, "never") == 0 || std::strcmp(v, "0") == 0) return 0;
    if (std::strcmp(v, "solo") == 0 || std::strcmp(v, "1") == 0) return 1;
    return -1;
}
inline const char* GuestSkipName(int m) { return m == 0 ? "never" : m == 1 ? "solo" : "?"; }
struct Decision {
    bool act = false;
    const char* why = "";
};
// May this game's OnSkip run? The host always; a guest in a host_save=0 session always (its own save: cosmetic rules only);
// else not while its cutscene is linked to the host's, nor ever with cutscene_guest_skip=never.
inline Decision MaySkip(GuestSkip mode, bool local_guest, bool host_save, bool linked) {
    if (!local_guest) return {true, "host"};
    if (!host_save) return {true, "host_save=0"};
    if (linked) return {false, "linked to the host's cutscene"};
    if (mode == GuestSkip::never) return {false, "cutscene_guest_skip=never"};
    return {true, "solo cutscene"};
}
inline bool GuestMaySkip(GuestSkip mode, bool local_guest, bool linked) { return MaySkip(mode, local_guest, true, linked).act; }

inline constexpr double kEchoMs = 2000;          // our own open / close request's OnOpen / OnClose comes within 2 s
inline constexpr double kSkipOpenWaitMs = 2000;  // the guest's skip mirror: its pause open within 2 s
inline constexpr double kSkipSettleMs = 300;     // ... then OnSkip 300 ms after the page opened
inline constexpr double kSkipCheckMs = 3000;     // ... and whether the cutscene ended, 3 s after OnSkip
inline constexpr double kPressGapMs = 600;       // a held guest's START: one press per 600 ms

// What one game knows when a pause event happens (scene_sync.cpp fills it on the game thread).
struct MirrorIn {
    bool pause_sync = true;          // session.ini cutscene_pause_sync
    bool host_save = false;          // a host_save=1 session
    bool partner = false;            // the link is up and the partner's SCN1 HELLO has kCapPause
    bool local_cut = false;          // this game plays a cutscene (kind != 0)
    std::uint32_t local_cut_no = 0;
    bool partner_cut = false;        // the partner's fresh CUT has kind != 0
    std::uint32_t partner_cut_no = 0;
    bool linked = false;             // both play the same cutscene
    bool partner_held = false;       // the partner's CUT has kFlagHeld (held behind our cutscene)
    bool held = false;               // this game is held behind the partner's cutscene (its input blocked)
    bool pause_open = false;         // this game's DemoPause is open
    bool menu_open = false;          // another menu or a system pause (gs PauseMenu | SystemPause)
};
inline Decision MirrorGate(const MirrorIn& in) {
    if (!in.pause_sync) return {false, "cutscene_pause_sync=0"};
    if (!in.host_save) return {false, "host_save=0"};
    if (!in.partner) return {false, "no partner with the pause mirror"};
    return {true, ""};
}
// Our DemoPause opened (the OnOpen hook): PAUSE to the partner unless it is our own echo of the partner's PAUSE, there is no
// cutscene here, or the partner neither plays the same one nor waits behind ours.
inline Decision LocalOpenSends(const MirrorIn& in, bool echo) {
    if (echo) return {false, "our echo of the partner's pause"};
    const Decision g = MirrorGate(in);
    if (!g.act) return g;
    if (!in.local_cut) return {false, "no cutscene here"};
    if (in.linked) return {true, "linked"};
    if (in.partner_held) return {true, "the partner waits behind our cutscene"};
    return {false, "the partner is not in this cutscene"};
}
// Our DemoPause closed (the OnClose hook; skip_bytes: DemoPause +0x29 or 0x147BE630A was set before it: a skip, not a resume):
// RESUME unless it was a skip or our echo of the partner's RESUME.
inline Decision LocalCloseSends(const MirrorIn& in, bool echo, bool skip_bytes) {
    if (skip_bytes) return {false, "a skip"};
    if (echo) return {false, "our echo of the partner's resume"};
    const Decision g = MirrorGate(in);
    if (!g.act) return g;
    if (in.linked) return {true, "linked"};
    if (in.partner_held) return {true, "the partner waits behind our cutscene"};
    if (in.local_cut) return {false, "the partner is not in this cutscene"};
    return {false, "no cutscene here"};
}
// Does a PAUSE / RESUME name the cutscene this game plays? A held guest's (kPauseHeld) names ours by our cut number; one from a
// partner in its own cutscene names that one by its number, and it must be ours too (linked).
inline Decision NamesOurs(const MirrorIn& in, std::uint32_t cut_no, std::uint8_t flags) {
    if (!in.local_cut) return {false, "no cutscene here"};
    if (flags & kPauseHeld) {
        if (cut_no != in.local_cut_no) return {false, "a stale request (another cut number)"};
        return {true, "the partner waits behind our cutscene"};
    }
    if (!in.linked) return {false, "not linked"};
    if (in.partner_cut && cut_no != in.partner_cut_no) return {false, "a stale request (another cut number)"};
    return {true, "linked"};
}
// The partner's PAUSE: open ours (as the scene 2 debug action does, kind 3) when it names our cutscene and no menu is open.
inline Decision RemotePauseOpens(const MirrorIn& in, const PauseMsg& m) {
    const Decision g = MirrorGate(in);
    if (!g.act) return g;
    const Decision n = NamesOurs(in, m.cut_no, m.flags);
    if (!n.act) return n;
    if (in.pause_open) return {false, "the pause is already open"};
    if (in.menu_open) return {false, "a menu is open"};
    return n;
}
// The partner's RESUME: close ours (OnContinue) when it is open and the RESUME names our cutscene.
inline Decision RemoteResumeCloses(const MirrorIn& in, const ResumeMsg& m) {
    const Decision g = MirrorGate(in);
    if (!g.act) return g;
    if (!in.pause_open) return {false, "no pause open here"};
    return NamesOurs(in, m.cut_no, m.flags);
}
// A guest held behind the host's cutscene has no cutscene (nor pause) of its own: its START (kept from the game by the hold)
// asks the host to pause, or, while the host's CUT says paused, to resume.
enum class Press : std::uint8_t { none, pause, resume };
inline Press HeldPress(const MirrorIn& in, bool partner_paused) {
    if (!MirrorGate(in).act || !in.held || !in.partner_cut) return Press::none;
    return partner_paused ? Press::resume : Press::pause;
}
// The host's SKIP on the guest: skip here too when this game plays the same cutscene (the same non-zero root GUID).
inline Decision RemoteSkipApplies(bool local_guest, bool host_save, bool local_cut, const std::uint8_t (&local_guid)[16], const SkipMsg& m) {
    if (!local_guest) return {false, "not a guest"};
    if (!host_save) return {false, "host_save=0"};
    if (!local_cut) return {false, "no cutscene here"};
    if (GuidZero(local_guid)) return {false, "no root GUID here"};
    if (!GuidEq(local_guid, m.guid)) return {false, "a different cutscene"};
    return {true, "the same cutscene"};
}
// 3 s after a skip: did the cutscene it was for end? (no cutscene now, another cut number, or another root GUID)
inline bool SkipLanded(std::uint32_t cut_no_before, const std::uint8_t (&guid_before)[16], std::uint8_t kind_now, std::uint32_t cut_no_now,
                       const std::uint8_t (&guid_now)[16]) {
    if (kind_now == kNone || cut_no_now != cut_no_before) return true;
    return !GuidEq(guid_before, guid_now);
}

// One partner cutscene, from its start to its end, as the presence tracker sees it (scene_sync.cpp steps it every tick).
struct Episode {
    bool on = false;
    double since = 0;           // local clock: the partner's cutscene start
    std::uint8_t kind = 0;
    std::uint8_t guid[16] = {};
    Hold what = Hold::none;
    bool held = false, ever_held = false, linked = false;
    bool keep = false;          // round 38: the player chose Keep playing during this cutscene (set by the caller)
    bool kept = false;          // round 38: this tick's decision is a Keep playing release ("you keep playing")
    bool down = false;          // round 38 review fix (G33): the host was down during this cutscene (latched to its end: his
                                // wake-up cutscene goes on after his down ends)
};
struct StepIn {
    double now = 0;
    bool partner_cut = false;   // the partner's latest CUT has kind != 0, is fresh and the link is up
    std::uint8_t kind = 0;
    std::uint8_t guid[16] = {};
    double partner_since = 0;   // local clock: when the partner's cutscene began (arrival - kind_ms)
    bool linked = false;
    HoldIn h;                   // partner_kind / partner_ms / linked filled here
};
struct StepOut {
    bool begin = false, end = false, hold_on = false, hold_off = false, linked = false, guid_changed = false;
    double lasted_ms = 0;
    HoldOut decision;
};
inline StepOut StepEpisode(Episode& e, const StepIn& in) {
    StepOut o;
    if (!in.partner_cut) {
        if (e.on) {
            o.end = true;
            o.lasted_ms = in.now - e.since;
            o.hold_off = e.held;
        }
        e = Episode{};
        return o;
    }
    if (!e.on) {
        e = Episode{};
        e.on = true;
        e.since = in.partner_since > 0 && in.partner_since <= in.now ? in.partner_since : in.now;
        e.kind = in.kind;
        std::memcpy(e.guid, in.guid, 16);
        o.begin = true;
    } else if (!GuidEq(e.guid, in.guid) || e.kind != in.kind) {
        std::memcpy(e.guid, in.guid, 16);
        e.kind = in.kind;
        o.guid_changed = true;
    }
    HoldIn h = in.h;
    h.partner_kind = in.kind;
    h.partner_ms = in.now - e.since;
    h.linked = in.linked;
    h.keep = h.keep || e.keep;
    if (h.host_down) e.down = true;
    h.host_down = e.down;
    o.decision = HoldGuest(h);
    e.what = o.decision.what;
    e.kept = o.decision.keep;
    if (in.linked && !e.linked) o.linked = true;
    e.linked = in.linked;
    const bool want = o.decision.what == Hold::hold;
    if (want != e.held) {
        e.held = want;
        (want ? o.hold_on : o.hold_off) = true;
        if (want) e.ever_held = true;
    }
    return o;
}

// ---------------------------------------------------------------- Stage E: linear sections (design section 7)
// The host's area manager (u16 [[0x147AE90E8]+0x48] while +0xA8, the pending change +0x4C with DSGameState AreaChanging) gives
// the section's start and end (StepSection, the host's tick); the host tells the guest (AREA); a start or end arms the host's
// story follow at once (coop_rules StorySectionArm: the game's next save there is offered without the 20 s spacing). Round 33
// S2: the guest takes the same area change itself as soon as the host's area has settled (FollowDecide: every linear area, a
// move between them, the way back and the open regions), at the host's own position; an area entered this way has no mission
// on the guest, so the host's next save there (story follow) still brings the mission state (the flashbacks never save: the
// exit save carries it). The guest is held only while that follow cannot run (SectionHold). The other linear moments: the
// host's Game Over and Knot Space hold the guest inside a linear section only (round 38: a banner only in the open world), the
// staff roll holds her, Subspace and a boss battle are a banner.
inline const char* SectionName(int a) {
    switch (a) {
        case 500: return "WW1";
        case 510: return "WW2";
        case 520: return "Vietnam";
        case 600: return "the Beach";
        case 700: return "Frange";
        case 1100: return "nightmare 1";
        case 1200: return "nightmare 2";
        case 1400: return "nightmare 4";
    }
    return "?";
}
// "<host> is in <phrase>"
inline const char* SectionPhrase(int a) {
    switch (a) {
        case 500: return "a flashback (WW1)";
        case 510: return "a flashback (WW2)";
        case 520: return "a flashback (Vietnam)";
        case 600: return "the Beach";
        case 700: return "Frange (the firing range)";
        case 1100:
        case 1200:
        case 1400: return "a nightmare";
    }
    return "a linear section";
}
inline const char* PhaseName(std::uint8_t p) {
    switch (p) {
        case kSecOpen: return "open world";
        case kSecEntering: return "entering";
        case kSecIn: return "in";
        case kSecLeaving: return "leaving";
    }
    return "?";
}

inline constexpr double kSectionSettleMs = 3000;     // an announced change that did not come, a leave that went back: 3 s
inline constexpr double kAreaRepeatMs = 2000;        // the host repeats its AREA every 2 s
inline constexpr double kAreaStaleMs = 10000;        // ... silent for 10 s: the guest lets its section hold go
inline constexpr double kSectionCountdownMs = 10000; // a guest held through the whole section: 10 s after its end

struct SectionState {
    bool have = false;
    std::uint8_t phase = kSecOpen;
    std::uint16_t area = kNoArea, prev = kNoArea;  // the last area read, the one before it
    std::uint16_t section = 0;                     // the section's linear area (entering: the target)
    std::uint32_t no = 0;                          // sections started (start and moved)
    double since = 0;                              // the section's start
    std::uint16_t announced = kNoArea;             // the last pending area seen with AreaChanging
    bool load_gap = false;                         // a load ran since the last reading
    bool change_seen = false;                      // AreaChanging seen without a pending area (its read off)
    double odd_since = 0;                          // entering without a change under way / leaving back in: since
};
struct SectionIn {
    double now = 0;
    bool ok = false;        // the area was read (the manager valid)
    bool loading = false;   // a load or setup now: nothing is read (the dev tools' load-hang rule)
    std::uint16_t area = kNoArea, pending = kNoArea;
    bool changing = false;  // DSGameState AreaChanging
    bool pending_ok = true; // the pending area is readable (its byte check)
};
enum class SectionEdge : std::uint8_t { none = 0, start = 1, end = 2, moved = 3 };
inline const char* EdgeName(SectionEdge e) {
    return e == SectionEdge::start ? "start" : e == SectionEdge::end ? "end" : e == SectionEdge::moved ? "moved" : "none";
}
struct SectionOut {
    SectionEdge edge = SectionEdge::none;
    bool area_changed = false;
    bool first = false;      // the first reading (the session began in a section: its own load carries it)
    bool story = false;      // the edge counts for story follow: an announced area change, or no load between the readings
    bool cancelled = false;  // end: the announced change did not come
    std::uint16_t from = kNoArea, to = kNoArea;
    std::uint16_t section = 0;  // start / moved: the new section; end: the one that ended
    double lasted_ms = 0;       // end: how long the section lasted
};
// One host reading (game thread, every tick). A start: the area enters the linear set, or AreaChanging is set with a linear
// pending area (entering). An end: the area is back in the open world (or an entering change did not come within 3 s). A
// move: another linear area. A real save load into a section is not the section's (not announced by AreaChanging: story
// false): the load's own M1 offer carries it.
inline SectionOut StepSection(SectionState& s, const SectionIn& in) {
    SectionOut o;
    // The announcement first: the area itself is unreadable during the change (the manager's valid byte) and a load follows.
    if (in.changing && in.pending != kNoArea) s.announced = in.pending;
    if (in.changing && !in.pending_ok) s.change_seen = true;
    if (in.loading) {
        s.load_gap = true;
        return o;
    }
    if (!in.ok) return o;
    const bool to_lin = in.changing && LinearArea(in.pending);
    const bool to_open = in.changing && OpenArea(in.pending);
    o.from = s.area;
    o.to = in.area;
    if (in.area != s.area) {
        o.area_changed = s.have;
        s.prev = s.area;
        s.area = in.area;
    }
    auto counts = [&](std::uint16_t a) { return !s.load_gap || s.announced == a || s.change_seen; };
    auto begin = [&](SectionEdge e, std::uint16_t sec, std::uint8_t ph) {
        o.story = counts(sec);
        s.phase = ph;
        s.section = sec;
        ++s.no;
        s.since = in.now;
        s.odd_since = 0;
        o.edge = e;
        o.section = sec;
    };
    auto finish = [&](bool cancelled) {
        o.story = !cancelled && counts(in.area);
        o.edge = SectionEdge::end;
        o.cancelled = cancelled;
        o.section = s.section;
        o.lasted_ms = in.now - s.since;
        s.phase = kSecOpen;
        s.section = 0;
        s.odd_since = 0;
    };
    if (!s.have) {
        s.have = true;
        o.first = true;
        o.from = kNoArea;
        if (LinearArea(in.area)) begin(SectionEdge::start, in.area, kSecIn);
        else if (to_lin) begin(SectionEdge::start, in.pending, kSecEntering);
        o.story = false;
    } else {
        switch (s.phase) {
            case kSecOpen:
                if (LinearArea(in.area)) begin(SectionEdge::start, in.area, kSecIn);
                else if (to_lin) begin(SectionEdge::start, in.pending, kSecEntering);
                break;
            case kSecEntering:
                if (in.area == s.section) {
                    s.phase = kSecIn;
                    s.odd_since = 0;
                } else if (LinearArea(in.area)) {
                    begin(SectionEdge::moved, in.area, kSecIn);
                } else if (!to_lin) {  // the change is no longer under way, the area still the old one
                    if (!s.odd_since) s.odd_since = in.now;
                    else if (in.now - s.odd_since >= kSectionSettleMs) finish(true);
                } else {
                    s.odd_since = 0;
                }
                break;
            case kSecIn:
            case kSecLeaving:
                if (OpenArea(in.area)) {
                    finish(false);
                } else if (LinearArea(in.area) && in.area != s.section) {
                    begin(SectionEdge::moved, in.area, kSecIn);
                } else if (to_open) {
                    s.phase = kSecLeaving;
                    s.odd_since = 0;
                } else if (s.phase == kSecLeaving && !in.changing) {  // a leave that did not come: still in it
                    if (!s.odd_since) s.odd_since = in.now;
                    else if (in.now - s.odd_since >= kSectionSettleMs) {
                        s.phase = kSecIn;
                        s.odd_since = 0;
                    }
                }
                break;
        }
    }
    if (o.edge != SectionEdge::none) s.announced = kNoArea, s.change_seen = false;
    s.load_gap = false;
    return o;
}
inline AreaMsg AreaOf(const SectionState& s, std::uint16_t pending, std::uint64_t gs) {
    AreaMsg m;
    m.area = s.have ? s.area : kNoArea;
    m.prev = s.have ? s.prev : kNoArea;
    m.pending = (gs & kGsAreaChanging) ? pending : kNoArea;
    m.phase = s.phase;
    m.section = s.phase == kSecOpen ? 0 : s.section;
    m.section_no = s.no;
    m.gs = gs & kAreaGsMask;
    return m;
}

// The other linear moments, from the host's state bits: the hold ones first.
// Round 38 (G35): kMomFaint, the host fainted (knocked out by MULEs; the game moves him to a wake point, often km away): a
// banner only, anywhere (MomentHolds false); the regroup offer follows its end (FaintStep, RegroupAfter).
enum Moment : std::uint8_t { kMomNone = 0, kMomGameOver, kMomKnotSpace, kMomStaffRoll, kMomSubspace, kMomBoss, kMomFaint };
inline std::uint8_t MomentOf(std::uint64_t gs) {
    if (gs & kGsGameOver) return kMomGameOver;
    if (gs & kGsKnotSpace) return kMomKnotSpace;
    if (gs & kGsStaffRoll) return kMomStaffRoll;
    if (gs & kGsFaint) return kMomFaint;
    if (gs & (kGsSubspace | kGsStaySubspace)) return kMomSubspace;
    if (gs & kGsBossBattle) return kMomBoss;
    return kMomNone;
}
inline bool MomentHolds(std::uint8_t m) { return m == kMomGameOver || m == kMomKnotSpace || m == kMomStaffRoll; }
// Round 38 (M4 G33): the host's Game Over and Knot Space hold the guest only inside a linear section (the host's, or one this
// game is still in): there the section follow and the host's retry inside it decide where she goes, and its scripted world
// is the host's. In the open world they are a banner only: her game is not paused (replayed rounds, BTs and timefall would
// hurt a held Sam, possibly on a vehicle), and the host's retry load or next save brings her along anyway. The staff roll
// holds anywhere (the ending).
inline bool MomentHoldsIn(std::uint8_t m, bool linear) { return MomentHolds(m) && (linear || m == kMomStaffRoll); }
// Round 35: the moment's banner on the guest. The host's boss battle shows none while she is in the same synced fight
// (bosssync::GuestInSyncedFight: the shared Cliff, or the puppet Higgs fed): she is there, the banner says nothing new.
inline bool MomentBannerShows(std::uint8_t m, bool guest_in_synced_fight) { return m != kMomNone && !(m == kMomBoss && guest_in_synced_fight); }
inline const char* MomentName(std::uint8_t m) {
    switch (m) {
        case kMomGameOver: return "Game Over";
        case kMomKnotSpace: return "Knot Space";
        case kMomStaffRoll: return "the staff roll";
        case kMomSubspace: return "Subspace";
        case kMomBoss: return "a boss battle";
        case kMomFaint: return "faint";
    }
    return "none";
}

// ---------------------------------------------------------------- Round 38 (M4 G35): the faint and the regroup after it
// The game's Faint flow (flow id 5, 0x1433EBB80; docs/coop-session.md "A faint"): gs bit 14 on, 4 s later the fade and the
// teleport to a wake point (the player system's first valid candidate, often km away), the fade in, then the bit off. Each game
// tracks its own Sam's faint, and the guest tracks the host's (his AREA's kGsFaint and his newest pose): FaintStep keeps the
// last position before the faint and measures the jump kFaintSettleMs after the bit's end (horizontal: x, y; z is up).
inline constexpr double kFaintJumpM = 200.0;          // a jump above it is "moved" (the regroup); below it "stayed"
inline constexpr double kFaintSettleMs = 2000.0;      // after the bit's end: the position read then
inline constexpr double kFaintEndWaitMs = 20000.0;    // no position that long after the end: "lost" (no regroup)
inline constexpr double kRegroupNearM = 30.0;         // within it of the host: no regroup (already together)
inline constexpr double kRegroupOfferMs = 60000.0;    // the guest's offer stays this long
inline constexpr double kRegroupHoldMs = 800.0;       // the key / pad button held this long accepts it
inline double FlatDistM(const double* a, const double* b) {
    const double dx = a[0] - b[0], dy = a[1] - b[1];
    return std::sqrt(dx * dx + dy * dy);
}
struct FaintTrack {
    bool on = false;          // a faint under way (the bit seen, its end not settled yet)
    bool have_last = false;
    double last[3] = {};      // the newest position while not fainted
    bool have_from = false;
    double from[3] = {};      // the last position before this faint
    double since = -1;        // its start (local clock)
    double end_ms = -1;       // the bit's end (-1: still on)
    std::uint32_t count = 0;  // faints seen
};
struct FaintIn {
    bool faint = false;       // gs bit 14 (this game's cur | req, or the host's AREA)
    bool pos_ok = false;
    double pos[3] = {};
    double now = 0;
};
enum class FaintEdge : std::uint8_t { none, start, moved, stayed, lost };
struct FaintOut {
    FaintEdge edge = FaintEdge::none;
    double jump_m = -1;       // moved / stayed: from the last position before it to the one after (-1 unknown)
    double faint_ms = 0;      // start to the bit's end
};
// Round 41 (G57): jump_min_m: the "moved" threshold (kFaintJumpM for a faint, kFastJumpM for a fast travel; the same tracker).
inline FaintOut FaintStep(FaintTrack& t, const FaintIn& in, double jump_min_m = kFaintJumpM) {
    FaintOut o;
    if (!t.on) {
        if (in.faint) {
            t.on = true, t.since = in.now, t.end_ms = -1, ++t.count;
            t.have_from = t.have_last;
            for (int i = 0; i < 3; ++i) t.from[i] = t.last[i];
            o.edge = FaintEdge::start;
            return o;
        }
        if (in.pos_ok) {
            t.have_last = true;
            for (int i = 0; i < 3; ++i) t.last[i] = in.pos[i];
        }
        return o;
    }
    if (in.faint) {
        t.end_ms = -1;  // on again within the settle (the flow's own flicker): one faint
        return o;
    }
    if (t.end_ms < 0) t.end_ms = in.now;
    o.faint_ms = t.end_ms - t.since;
    if (in.now - t.end_ms < kFaintSettleMs) return o;
    if (in.pos_ok) {
        t.on = false;
        t.have_last = true;
        for (int i = 0; i < 3; ++i) t.last[i] = in.pos[i];
        o.jump_m = t.have_from ? FlatDistM(t.from, in.pos) : -1;
        o.edge = o.jump_m > jump_min_m ? FaintEdge::moved : FaintEdge::stayed;
        return o;
    }
    if (in.now - t.end_ms >= kFaintEndWaitMs) {
        t.on = false, t.have_last = false;
        o.edge = FaintEdge::lost;
    }
    return o;
}
inline const char* FaintEdgeName(FaintEdge e) {
    switch (e) {
        case FaintEdge::start: return "start";
        case FaintEdge::moved: return "moved";
        case FaintEdge::stayed: return "stayed";
        case FaintEdge::lost: return "lost";
        default: return "none";
    }
}
// After a faint's end: the guest's own one moved her (a jump above kFaintJumpM) and she is more than kRegroupNearM from the host:
// she is taken back to him at once (teleport); the host's one moved him and she is that far from him: the one-time offer.
// gap_m < 0 (unknown: no pose from the host): nothing. on: session.ini faint_regroup.
enum class Regroup : std::uint8_t { none, teleport, offer };
inline Regroup RegroupAfter(bool on, bool guest_fainted, FaintEdge edge, double gap_m) {
    if (!on || edge != FaintEdge::moved || gap_m < 0 || gap_m <= kRegroupNearM) return Regroup::none;
    return guest_fainted ? Regroup::teleport : Regroup::offer;
}
inline const char* RegroupName(Regroup r) { return r == Regroup::teleport ? "teleport" : r == Regroup::offer ? "offer" : "none"; }
// Round 38 review fix (G35): may a regroup put her at the host's position (her own faint's at once, the accepted offer's)? Only
// when both are in the same open region: the host's fresh AREA in a section (entering, in or leaving it), naming another
// region or an area change under way means his coordinates belong to another map (the section / region follow decides where
// she goes); this game in a linear area of its own, or its area unknown, likewise. A stale AREA says nothing about him.
enum class RegroupWhere : std::uint8_t { ok, host_section, host_region, local_area };
inline RegroupWhere RegroupPlace(bool area_fresh, const AreaMsg& host, bool local_ok, std::uint16_t local_area) {
    if (area_fresh && (host.phase != kSecOpen || host.section)) return RegroupWhere::host_section;
    if (!local_ok || !OpenArea(local_area)) return RegroupWhere::local_area;
    if (area_fresh && (host.pending != kNoArea || (host.area != kNoArea && host.area != local_area))) return RegroupWhere::host_region;
    return RegroupWhere::ok;
}
inline const char* RegroupWhereText(RegroupWhere w) {
    switch (w) {
        case RegroupWhere::host_section: return "the host is in a section";
        case RegroupWhere::host_region: return "the host is in another region";
        case RegroupWhere::local_area: return "she is not in the open world";
        default: return "ok";
    }
}
// The guest's offer: open for kRegroupOfferMs; the key (F) or the pad's X held kRegroupHoldMs while it may run (can: in the
// open world, not loading, not carried, the host's pose known) accepts; the host within kRegroupNearM (she walked or rode
// there), or gone (no link, a section, the session off), closes it.
struct RegroupOffer {
    bool open = false;
    double since = 0;
    double held_since = -1;
    double jump_m = 0;        // the host's jump (the text)
    std::uint32_t no = 0;     // offers so far
    bool repat = false;       // round 38 (G34): after the host's death (a repatriation at his last save's place), not a faint
    bool fast = false;        // round 41 (G57): after the host's fast travel (the fallback of the automatic follow)
};
struct OfferIn {
    bool pressed = false;
    bool can = false;
    bool gone = false;
    double gap_m = -1;        // she to the host (-1 unknown)
    double now = 0;
};
enum class OfferAct : std::uint8_t { none, accept, expire, nearby, cancel };
inline void OfferOpen(RegroupOffer& o, double now, double jump_m, bool repat = false, bool fast = false) {
    o.open = true, o.since = now, o.held_since = -1, o.jump_m = jump_m, o.repat = repat, o.fast = fast && !repat, ++o.no;
}
inline double OfferLeftMs(const RegroupOffer& o, double now) {
    const double l = kRegroupOfferMs - (now - o.since);
    return o.open && l > 0 ? l : 0;
}
inline OfferAct OfferStep(RegroupOffer& o, const OfferIn& in) {
    if (!o.open) return OfferAct::none;
    auto close = [&](OfferAct a) {
        o.open = false, o.held_since = -1;
        return a;
    };
    if (in.gone) return close(OfferAct::cancel);
    if (in.gap_m >= 0 && in.gap_m <= kRegroupNearM) return close(OfferAct::nearby);
    if (in.now - o.since >= kRegroupOfferMs) return close(OfferAct::expire);
    if (!in.pressed || !in.can) {
        o.held_since = -1;
        return OfferAct::none;
    }
    if (o.held_since < 0) o.held_since = in.now;
    return in.now - o.held_since >= kRegroupHoldMs ? close(OfferAct::accept) : OfferAct::none;
}
inline const char* OfferActName(OfferAct a) {
    switch (a) {
        case OfferAct::accept: return "accepted";
        case OfferAct::expire: return "expired";
        case OfferAct::nearby: return "not needed (she is near the host)";
        case OfferAct::cancel: return "cancelled";
        default: return "none";
    }
}
inline void DistText(double m, char* out, std::size_t cap) {
    if (!out || !cap) return;
    if (m < 0) std::snprintf(out, cap, "far");
    else if (m >= 1000.0) std::snprintf(out, cap, "%.1f km", m / 1000.0);
    else std::snprintf(out, cap, "%.0f m", m);
}
// The offer's banner: "<name> fainted and woke up 2.1 km away: hold F or the pad's X to join them (52 s)".
// Round 38 (G34) repat: the host died and came back at his last save's place (run 20261204-025829: 3.0 km, no load request):
// "Alice died and was repatriated 3.0 km away: hold F or the pad's X to join them (52 s)".
// Round 41 (G57) fast: "Alice fast-travelled 2.1 km away: hold F or the pad's X to join them (52 s)".
inline void RegroupText(const char* name, double jump_m, double left_ms, char* out, std::size_t cap, bool repat = false, bool fast = false) {
    if (!out || !cap) return;
    char d[32];
    DistText(jump_m, d, sizeof(d));
    const int s = static_cast<int>((left_ms + 999.0) / 1000.0);
    const char* what = repat ? "died and was repatriated" : fast ? "fast-travelled" : "fainted and woke up";
    // round 40 (the info log's stable line): left_ms < 0 drops the seconds
    if (left_ms < 0) {
        std::snprintf(out, cap, "%s %s %s away: hold F or the pad's X to join them", name && name[0] ? name : "The host", what, d);
        return;
    }
    std::snprintf(out, cap, "%s %s %s away: hold F or the pad's X to join them (%d s)", name && name[0] ? name : "The host", what, d, s < 0 ? 0 : s);
}
// Her own faint's banner: "You fainted and woke up 2.1 km from <name>: you are taken back to them".
inline void FaintBackText(const char* name, double jump_m, char* out, std::size_t cap) {
    if (!out || !cap) return;
    char d[32];
    DistText(jump_m, d, sizeof(d));
    std::snprintf(out, cap, "You fainted and woke up %s away: you are taken back to %s", d, name && name[0] ? name : "the host");
}

// ---------------------------------------------------------------- Round 41 (M7 G57): fast travel followed
// The game's FastTravel flow (flow record 8, DSMissionLogicCommand FastTravel 0x1433C9A10(construction point id); docs/coop-session.md
// "Fast travel"): gs bit 12 on, the fade, Sam put at the point (same area) or an area change (another region), the fade in, the
// bit off. Each game tracks its own (FaintStep with kFastJumpM) and sends FAST start / end. The guest takes the host's end
// (one that moved him more than kFastJumpM): one info-log line, then she is taken to him (the regroup's teleport, its ground
// snap) once his pose is fresh (a live one, after the travel, within kFastDestM of his FAST's `to`), he is on foot and both are
// in one open region; not within kFastAutoMs: the hold-F / pad X offer. Her own fast travel is never refused: the host's info
// log says so, and she rejoins him by the usual means (walking, the late-join teleport, the Teleport to partner action).
inline constexpr double kFastJumpM = 500.0;       // a fast travel that moved a player more than this is followed / announced
inline constexpr double kFastAutoMs = 90000.0;    // the automatic follow waits this long for its conditions, then the offer
inline constexpr double kFastDestM = 100.0;       // his pose within this of his FAST's `to`: a pose from after the travel
inline constexpr double kFastHoldMaxMs = 60000.0; // the partner's travel hold (mirrors kept) lasts at most this long
inline constexpr std::uint64_t kGsFastTravel = 1ull << 12;  // DSGameState bit 12, FastTravel
// The guest's step after the host's FAST end (moved).
enum class FastAct : std::uint8_t { wait, teleport, nearby, offer, elsewhere, off };
struct FastFollowIn {
    bool on = false;          // ft_follow=1, a host_save=1 guest in a live session
    RegroupWhere where = RegroupWhere::ok;
    bool where_known = true;  // her area read (a read gap: wait)
    bool host_fresh = false;  // a live pose of his within kFaintPoseFreshMs
    bool host_riding = false;
    double host_to_dest_m = -1;  // his pose to his FAST's `to` (-1 unknown)
    bool can = false;         // she may be placed now (not loading, not carried, the world ready, the placement gate)
    double gap_m = -1;        // she to him (-1 unknown)
    double since_ms = 0;      // since his FAST end arrived
};
inline FastAct FastFollow(const FastFollowIn& in) {
    if (!in.on) return FastAct::off;
    if (in.where_known && in.where != RegroupWhere::ok) return FastAct::elsewhere;
    if (in.gap_m >= 0 && in.gap_m <= kRegroupNearM) return FastAct::nearby;
    if (in.since_ms >= kFastAutoMs) return FastAct::offer;
    if (!in.where_known || !in.host_fresh || in.host_riding || in.host_to_dest_m < 0 || in.host_to_dest_m > kFastDestM || !in.can || in.gap_m < 0)
        return FastAct::wait;
    return FastAct::teleport;
}
inline const char* FastActName(FastAct a) {
    switch (a) {
        case FastAct::wait: return "wait";
        case FastAct::teleport: return "teleport";
        case FastAct::nearby: return "nearby";
        case FastAct::offer: return "offer";
        case FastAct::elsewhere: return "elsewhere";
        default: return "off";
    }
}
// Why the automatic follow waits (the log's words; the first reason only).
inline const char* FastWaitText(const FastFollowIn& in) {
    if (!in.where_known) return "her area unknown";
    if (!in.host_fresh) return "no live pose of the host yet";
    if (in.host_riding) return "the host is in a vehicle";
    if (in.host_to_dest_m < 0 || in.host_to_dest_m > kFastDestM) return "the host's pose is not from after the travel yet";
    if (!in.can) return "she cannot be placed now";
    if (in.gap_m < 0) return "her position unknown";
    return "ready";
}
// The partner's travel hold (enemy mirrors not released as "host far / hidden / unrealized" meanwhile): from his FAST start to
// his FAST end, at most kFastHoldMaxMs (a lost end).
struct TravelHold {
    double start_ms = -1;
    double end_ms = -1;
};
inline bool TravelHeld(const TravelHold& h, double now) {
    if (h.start_ms < 0 || now < h.start_ms || now - h.start_ms > kFastHoldMaxMs) return false;
    return h.end_ms < h.start_ms;
}
// The guest's info-log line on the host's fast travel: "Alice fast-travelled 2.1 km: you are taken to them".
inline void FastFollowText(const char* name, double jump_m, char* out, std::size_t cap) {
    if (!out || !cap) return;
    char d[32];
    DistText(jump_m, d, sizeof(d));
    std::snprintf(out, cap, "%s fast-travelled %s: you are taken to them", name && name[0] ? name : "The host", d);
}
// The host's info-log line on the guest's own fast travel: "Bob fast-travelled 2.1 km away".
inline void FastAwayText(const char* name, double jump_m, char* out, std::size_t cap) {
    if (!out || !cap) return;
    char d[32];
    DistText(jump_m, d, sizeof(d));
    std::snprintf(out, cap, "%s fast-travelled %s away", name && name[0] ? name : "Your partner", d);
}

// ---------------------------------------------------------------- Round 33 S2: the guest follows the host's area
// The guest of a host-held save session (its saves always sandboxed) takes every area change of the host's itself
// (scene_sync.cpp AreaFollowTick, storyjump::FollowAreaAt: story_area's RequestAreaChange without the dev tools' tier gate,
// behind the same world gate and byte checks): into each linear area (500 / 510 / 520 / 600 / 700 / 1100 / 1200 / 1400), from
// one to the next ("moved"), back out to the open world, and across the open regions (0 / 100 / 200 / 400; 300 is a stub).
// It follows once the host's area has differed from this game's for kFollowSettleMs with no change under way on the host,
// never while its own change runs or a host save is on its way to it (story follow: that load brings it there anyway),
// never within kFollowLandedMs of this game's last area change (no ping-pong), and a refused request is tried again after
// kFollowRetryMs (the reason logged once). section_follow_area=0: the flashbacks only (round 32: in from the open world, out to
// it).
inline constexpr double kFollowSettleMs = 2000;     // the host's area differs this long, settled
inline constexpr double kFollowRetryMs = 3000;      // a refused request: again after 3 s
inline constexpr double kFollowLandedMs = 10000;    // this game's area changed less than 10 s ago: no new request
inline constexpr double kFollowPoseMaxMs = 1000;    // the host's position counts when received within 1 s ...
inline constexpr double kFollowPoseAfterMs = 500;   // ... and 0.5 s after its AREA first named that area (not the old area's)
inline constexpr double kFollowBehindM = 1.0;       // the guest lands this far behind the host (its forward row) ...
inline constexpr double kFollowLiftM = 1.0;         // ... and this high above it (the arrival points' +1 m; the spawn adds 0.2)
// The areas an area change can take this game to (the area table less the stub 300).
inline bool FollowableArea(int a) { return (OpenArea(a) && a != 300) || LinearArea(a); }
// "WW1", "the Beach", "nightmare 1"; the open regions "East", "Central", "West", "area00".
inline const char* RegionName(int a) {
    switch (a) {
        case 0: return "area00";
        case 100: return "East";
        case 200: return "Central";
        case 300: return "area03";
        case 400: return "West";
    }
    return "?";
}
inline const char* AreaLabel(int a) { return LinearArea(a) ? SectionName(a) : RegionName(a); }
// "<host> is in <phrase>: you follow them there"
inline const char* RegionPhrase(int a) {
    switch (a) {
        case 100: return "the East";
        case 200: return "the Central region";
        case 400: return "the West";
    }
    return "another region";
}

enum class FollowAct : std::uint8_t { none, wait, follow };
// What the follow is doing for the host's area now (SectionHold reads it): off (no follow for it: not a session guest in the
// world, section_follow_area=0 for a non-flashback, or the same area), settling (the host's change under way, the 2 s settle,
// this game's last change under 10 s ago), running (this game's change requested and under way, or a host save on its way),
// waiting (it cannot run: the world gate shut, no pose to land on), waiting_local (review fix: it cannot run for a reason of
// this game's own Sam that only the player's input clears: a ride, a menu, asleep, a ground snap; never held, a banner only).
enum class FollowStage : std::uint8_t { off, settling, running, waiting, waiting_local };
inline const char* FollowStageName(FollowStage s) {
    switch (s) {
        case FollowStage::off: return "off";
        case FollowStage::settling: return "settling";
        case FollowStage::running: return "running";
        case FollowStage::waiting: return "waiting";
        case FollowStage::waiting_local: return "waiting for this game's Sam";
    }
    return "?";
}
struct FollowIn {
    bool on = false;            // the guest of a host_save=1 session, active, in the session's world (coop::WorldReady)
    bool all = true;            // session.ini section_follow_area (0: the flashbacks only)
    bool fresh = false;         // the host's AREA arrived within kAreaStaleMs
    AreaMsg host;
    bool local_ok = false;      // this game's area was read
    std::uint16_t local_area = kNoArea;
    bool running = false;       // this game's own area change runs (storyjump::FollowBusy)
    bool incoming = false;      // a host save is on its way to this game or loading (coop::HostSaveIncoming)
    // Round 34: this game is in a load or its setup (game::LoadOrSetup, or DSGameState Loading | Setup: the host's kSecIn test).
    // The area manager names the target area during the load and the loading screen's Accept wait, so the landing waits for it.
    bool local_loading = false;
    // Round 41 (M7 G58): session.ini frange_follow (default 0, the safe default): Frange (700, the firing range) is not followed
    // (FollowOut::not_followed; no stuck-free entry into it is proven); 1: followed at its entrance (storyrules::FrangeArrival).
    bool frange = false;
    double now = 0;
};
inline constexpr std::uint16_t kFrangeArea = 700;
inline constexpr const char* kFrangeOffWhy = "Frange is not followed (frange_follow=0, the safe default: no stuck-free entry is proven)";
struct FollowState {
    std::uint16_t local = kNoArea;      // this game's area at the last reading
    double landed_ms = -1e18;           // ... it last changed (our follow, a load)
    std::uint16_t differ = kNoArea;     // the host's settled area this game differs from
    double differ_since = 0;
    std::uint16_t target = kNoArea;     // the last request's area
    bool awaiting = false;              // ... not reached yet (the "in area A with the host" line)
    double first_ms = 0;                // ... the host's area differed since (the lag)
    double next_ms = 0;                 // no request before this
    bool refused = false;               // the last try was refused (waiting until next_ms)
    bool refused_local = false;         // ... for a reason of this game's own Sam (FollowStage::waiting_local)
};
struct FollowOut {
    FollowAct act = FollowAct::none;
    FollowStage stage = FollowStage::off;
    std::uint16_t target = kNoArea;     // the host's area (follow / wait)
    bool landed = false;                // this game reached the requested area, the host's
    double landed_after_ms = 0;         // ... this long after the host's area first differed
    bool not_followed = false;          // round 41 (G58): the host's area is one this game does not follow (Frange, frange_follow=0)
    const char* why = "";
};
// One guest reading (game thread, every tick).
inline FollowOut FollowDecide(FollowState& s, const FollowIn& in) {
    FollowOut o;
    if (in.local_ok && in.local_area != s.local) {
        if (s.local != kNoArea) s.landed_ms = in.now;
        s.local = in.local_area;
    }
    const AreaMsg& p = in.host;
    // Landed once this game is in the target area out of its load (round 34: not at the request, while the load still runs).
    if (s.awaiting && in.fresh && in.local_ok && !in.local_loading && in.local_area == s.target && p.area == s.target) {
        s.awaiting = false;
        o.landed = true;
        o.landed_after_ms = in.now - s.first_ms;
    }
    auto reset = [&]() {
        s.differ = kNoArea;
        s.refused = s.refused_local = false;
        s.next_ms = 0;
    };
    if (in.running) return o.stage = FollowStage::running, o.target = s.target, o.why = "this game's area change runs", o;
    if (!in.on) return reset(), o.why = "not a session guest in the world", o;
    if (!in.fresh) return reset(), o.why = "no AREA from the host", o;
    if (p.area == kNoArea) return reset(), o.why = "the host's area is not known", o;
    if (!in.local_ok) return o.why = "this game's area is not known", o;
    // The host's change under way (announced, loading, entering / leaving a section): where it goes. Settling from its start
    // when that is another area this game follows to, so a section's start shows the follow, not a hold.
    const bool changing = (p.gs & kGsAreaChanging) || p.pending != kNoArea || p.phase == kSecEntering || p.phase == kSecLeaving;
    const std::uint16_t dest = p.pending != kNoArea ? p.pending : (p.phase == kSecEntering && p.section != 0) ? p.section : p.area;
    const bool dest_ok = FollowableArea(dest) && (in.all || NoSaveArea(dest) || (OpenArea(dest) && NoSaveArea(in.local_area))) &&
                         (dest != kFrangeArea || in.frange);
    if (changing && dest == in.local_area) return reset(), o.why = "the host comes to this game's area", o;
    if (changing && dest_ok) return reset(), o.target = dest, o.stage = FollowStage::settling, o.why = "the host's area change is under way", o;
    if (p.area == in.local_area) return reset(), o.why = "the same area", o;
    o.target = p.area;
    if (!FollowableArea(p.area)) return reset(), o.why = "not an area this game can follow to", o;
    if (p.area == kFrangeArea && !in.frange) return reset(), o.not_followed = true, o.why = kFrangeOffWhy, o;
    if (!in.all && !NoSaveArea(p.area) && !(OpenArea(p.area) && NoSaveArea(in.local_area)))
        return reset(), o.why = "section_follow_area=0: the flashbacks only", o;
    if ((p.gs & kGsAreaChanging) || p.pending != kNoArea || p.phase == kSecEntering || p.phase == kSecLeaving)
        return reset(), o.stage = FollowStage::settling, o.why = "the host's area change is under way", o;
    if (s.differ != p.area) {
        s.differ = p.area;
        s.differ_since = in.now;
        s.refused = s.refused_local = false;
        s.next_ms = 0;
    }
    if (in.incoming) return o.act = FollowAct::wait, o.stage = FollowStage::running, o.why = "a save of the host's is on its way to this game (it lands there)", o;
    if (in.now - s.differ_since < kFollowSettleMs) return o.stage = FollowStage::settling, o.why = "the host's area settles", o;
    if (in.now - s.landed_ms < kFollowLandedMs) return o.stage = FollowStage::settling, o.why = "this game's area changed less than 10 s ago", o;
    if (in.now < s.next_ms)
        return o.stage = !s.refused ? FollowStage::running : s.refused_local ? FollowStage::waiting_local : FollowStage::waiting, o.why = "the next try", o;
    o.act = FollowAct::follow;
    o.stage = FollowStage::running;
    o.why = "follow";
    return o;
}
// The caller's request was taken (the area change runs) / refused (why logged by the caller; tried again in 3 s).
inline void FollowRequested(FollowState& s, double now, std::uint16_t target) {
    s.target = target;
    s.awaiting = true;
    s.first_ms = s.differ == target ? s.differ_since : now;
    s.refused = s.refused_local = false;
    s.next_ms = now + kFollowRetryMs;
}
// `local`: refused for a reason of this game's own Sam (storyjump::FollowRefusedOnSam: a ride, a menu, asleep, a ground snap),
// which only the player's own input clears: the follow waits without holding (FollowStage::waiting_local).
inline void FollowRefused(FollowState& s, double now, bool local = false) {
    s.refused = true;
    s.refused_local = local;
    s.next_ms = now + kFollowRetryMs;
}
inline FollowStage RefusedStage(bool local) { return local ? FollowStage::waiting_local : FollowStage::waiting; }

// ---------------------------------------------------------------- Round 34: the section intro link (the guest's side only)
// A linear section's mission intro (WW1 after order 39, runs 20261128-211912 / -212618) starts on each game at the end of its
// own load into the area: the mission starts it (no catalogued network start: no CUTPLAN), it is not bound to Sam (root GUID
// 0), and the guest's copy begins 8-14 s after the host's (her request delay, her load, the loading screen's Accept). So the
// GUID link (Linked) never matches it and the host's one-shot SKIP reaches her during her load. The rule: the guest's
// cutscene is a copy of the host's when both games are in the same linear section and each cutscene began at that game's own
// arrival there (the host's: its AREA's first kSecIn for a section start seen live; hers: her first tick in the area out of
// any load, after a load or another area since that start), at most 60 s apart, and the GUIDs agree (IntroLinked). The host's
// SKIP is kept up to 60 s for her copy and run through the skip mirror 3 s into it (a pause opened in a load does not take).
// session.ini section_intro_link (default 1).
inline constexpr double kIntroLeadMs = 3000;       // a cutscene may begin up to 3 s before its game's arrival is seen
inline constexpr double kIntroBeginMs = 10000;     // ... and up to 10 s after it (measured: host -16 ms, guest 0 ms)
inline constexpr double kIntroApartMs = 60000;     // the two begins at most 60 s apart (measured 7.9 s and 13.9 s)
inline constexpr double kIntroSkipKeepMs = 60000;  // the host's SKIP waits this long for this game's copy
inline constexpr double kIntroSkipDelayMs = 3000;  // ... and runs 3 s into the copy

// The anchors, from the host's AREA and this game's own reads (scene_sync.cpp GuestSectionTick, every tick).
struct IntroTrack {
    bool seen = false;              // a fresh AREA last tick (a stale gap: the next start is not seen live)
    std::uint32_t seen_no = 0;      // ... its section_no while in a section (0: the open world)
    std::uint32_t live_no = 0;      // the host's section whose start this game saw live (0 none)
    std::uint16_t section = 0;      // ... its area
    double host_in_ms = 0;          // local clock: the host's AREA first said kSecIn for it (0 not yet)
    bool moved = false;             // this game was in a load or another area since that start
    double local_in_ms = 0;         // local clock: then its first tick in the section out of any load (0 not yet)
};
struct IntroTrackIn {
    double now = 0;
    bool fresh = false;             // the host's AREA arrived within kAreaStaleMs
    AreaMsg host;
    bool local_ok = false;
    std::uint16_t local_area = kNoArea;
    bool local_loading = false;     // FollowIn::local_loading
};
struct IntroTrackOut {
    bool host_in = false;           // host_in_ms set this tick
    bool local_in = false;          // local_in_ms set this tick
};
inline IntroTrackOut StepIntroTrack(IntroTrack& t, const IntroTrackIn& in) {
    IntroTrackOut o;
    if (!in.fresh) {
        t.seen = false;
        return o;
    }
    const AreaMsg& p = in.host;
    const bool p_in = p.phase != kSecOpen && LinearArea(p.section);
    const std::uint32_t no = p_in ? p.section_no : 0;
    if (no != t.live_no) {  // the host left its section, or a new one began
        const bool live = no != 0 && t.seen && t.seen_no != no;
        const bool seen = t.seen;
        const std::uint32_t seen_no = t.seen_no;
        t = IntroTrack{};
        t.seen = seen, t.seen_no = seen_no;
        if (live) t.live_no = no, t.section = p.section;
    }
    t.seen = true;
    t.seen_no = no;
    if (!t.live_no) return o;
    if (t.host_in_ms <= 0 && p.phase == kSecIn) {
        t.host_in_ms = in.now;
        o.host_in = true;
    }
    const bool here = in.local_ok && in.local_area == t.section && !in.local_loading;
    if (!here) {
        if (in.local_loading || (in.local_ok && in.local_area != t.section)) t.moved = true;
        return o;
    }
    if (t.moved && t.local_in_ms <= 0) {
        t.local_in_ms = in.now;
        o.local_in = true;
    }
    return o;
}

struct IntroIn {
    bool local_guest = false, host_save = false;
    std::uint16_t host_section = 0;   // IntroTrack::section (0 none)
    double host_in_ms = 0;            // IntroTrack::host_in_ms
    double host_cut_ms = 0;           // local clock: the host's cutscene began (its CUT's arrival - kind_ms; 0 none)
    std::uint8_t host_guid[16] = {};
    std::uint16_t local_area = kNoArea;
    double local_in_ms = 0;           // IntroTrack::local_in_ms
    double local_cut_ms = 0;          // local clock: this game's cutscene began (0 none)
    std::uint8_t local_guid[16] = {};
};
// A cutscene that began close to its game's arrival: from kIntroLeadMs before it to kIntroBeginMs after it.
inline bool NearArrival(double in_ms, double cut_ms) {
    if (in_ms <= 0 || cut_ms <= 0) return false;
    const double d = cut_ms - in_ms;
    return d >= -kIntroLeadMs && d <= kIntroBeginMs;
}
inline bool HostIntro(const IntroIn& in) { return LinearArea(in.host_section) && NearArrival(in.host_in_ms, in.host_cut_ms); }
// This game's cutscene is its copy of the host's section intro.
inline bool IntroLinked(const IntroIn& in) {
    if (!in.local_guest || !in.host_save || !HostIntro(in) || in.local_area != in.host_section) return false;
    if (!NearArrival(in.local_in_ms, in.local_cut_ms)) return false;
    const double d = in.local_cut_ms - in.host_cut_ms;
    if (d > kIntroApartMs || d < -kIntroApartMs) return false;
    // A host GUID of 0 (the intro before it binds) matches only a 0 here: a bound story cutscene is never the copy (review
    // fix). A non-zero host GUID matches an equal one or a 0 (her copy binds later: the host's about 4.5 s in, run 212618).
    if (GuidZero(in.host_guid)) return GuidZero(in.local_guid);
    return GuidZero(in.local_guid) || GuidEq(in.host_guid, in.local_guid);
}
// The host's SKIP that RemoteSkipApplies refused: keep it for this game's copy of the host's section intro? `following`:
// this game's area follow runs (or settles) into the host's section; `host_cut_no`: the host's current cut number (its CUT).
// While this game's arrival is not seen (its load, or a cutscene of its own before the follow could run) the SKIP is kept:
// a cutscene that begins before the arrival's tick may still be the copy (review fix: never dropped on that race).
inline Decision IntroSkipKeep(const IntroIn& in, bool following, std::uint32_t skip_cut_no, std::uint32_t host_cut_no) {
    if (!in.local_guest) return {false, "not a guest"};
    if (!in.host_save) return {false, "host_save=0"};
    if (skip_cut_no != host_cut_no) return {false, "not the host's current cutscene"};
    if (!HostIntro(in)) return {false, "not the host's section intro"};
    if (in.local_area != in.host_section && !following) return {false, "this game does not follow into the section"};
    if (in.local_cut_ms > 0 && in.local_in_ms > 0) {
        if (!IntroLinked(in)) return {false, "this game plays another cutscene"};
        return {true, "this game's copy plays"};
    }
    return {true, in.local_in_ms > 0 ? "this game's copy has not begun" : "this game's arrival is not seen yet"};
}
enum class KeptSkip : std::uint8_t { wait, run, drop };
// Each tick while a kept SKIP waits (the host's fields are the ones kept with the SKIP, not the live CUT).
inline KeptSkip IntroSkipDue(const IntroIn& in, double kept_ms, double now, const char** why) {
    if (now - kept_ms > kIntroSkipKeepMs)
        return *why = in.local_cut_ms > 0 ? "60 s passed before it could run (this game's cutscene had begun)" : "no copy began within 60 s", KeptSkip::drop;
    if (in.local_in_ms <= 0) return *why = "this game's arrival is not seen yet", KeptSkip::wait;
    if (in.local_cut_ms <= 0) return *why = "this game's copy has not begun", KeptSkip::wait;
    if (!IntroLinked(in)) return *why = "this game's cutscene is not the host's intro", KeptSkip::drop;
    if (now - in.local_cut_ms < kIntroSkipDelayMs) return *why = "3 s into the copy", KeptSkip::wait;
    return *why = "the host's section intro", KeptSkip::run;
}
inline const char* KeptSkipName(KeptSkip k) { return k == KeptSkip::run ? "run" : k == KeptSkip::drop ? "drop" : "wait"; }

// Where the follow lands: the host's own position when it is fresh and in the target area (not a vehicle's: a seat is no
// floor), else the area's arrival point (storyrules::ArrivalPoint), else this game's pose before its last follow when that is
// in the target area (the way back), else nothing (the follow waits).
// Round 41 (M7 G58, docs/coop-session.md "Arrival points"): the host's fresh pose on a vehicle lands her kVehicleSideM beside
// it (vehicle: VehicleSideTransform; the arrival snap after the landing puts her beside him again when he drove on); with no
// fresh pose of his in an open region, the facility nearest his last pose there (facility: storyrules::FacilityNear); in a
// linear area without an arrival point (the nightmares), his last on-foot pose there when under kFollowLastMaxMs old
// (host_last); with no pose of his in that open region at all and no way back, the region's default facility
// (facility_default). The order: host, vehicle, facility, arrival, host_last, origin, facility_default, none. So a host who
// drives off no longer leaves her waiting (and held up to 10 min): the vehicle landing replaces that wait.
enum class FollowPose : std::uint8_t { none, host, arrival, origin, vehicle, facility, host_last, facility_default };
inline constexpr double kFollowLastMaxMs = 300000;  // host_last: his last on-foot pose in a linear area counts this long (5 min)
struct FollowPoseIn {
    bool host_ok = false;        // a pose received from the host (sync::PartnerNewestPose)
    double host_age_ms = 1e18;   // its age
    bool host_in_area = false;   // it came kFollowPoseAfterMs after the host's AREA first named the target area (HostPoseInArea)
    bool host_riding = false;    // it is a vehicle's (kPoseInVehicle)
    bool arrival_ok = false;     // the target area has an arrival point
    bool origin_ok = false;      // this game's pose before its last follow is in the target area
    bool facility_ok = false;    // round 41 (G58): the target (an open region) has a facility near the host's last pose in it
    bool facility_default_ok = false;  // ... the target has a default facility (no pose of the host's in it needed)
    bool linear = false;         // ... the target is a linear area (host_last)
};
inline FollowPose ChooseFollowPose(const FollowPoseIn& in) {
    const bool in_area = in.host_ok && in.host_age_ms >= 0 && in.host_in_area;
    const bool fresh = in_area && in.host_age_ms <= kFollowPoseMaxMs;
    if (fresh && !in.host_riding) return FollowPose::host;
    if (fresh && in.host_riding) return FollowPose::vehicle;
    if (in.facility_ok && in_area) return FollowPose::facility;
    if (in.arrival_ok) return FollowPose::arrival;
    if (in_area && in.linear && !in.host_riding && in.host_age_ms <= kFollowLastMaxMs) return FollowPose::host_last;
    if (in.origin_ok) return FollowPose::origin;
    if (in.facility_default_ok) return FollowPose::facility_default;
    return FollowPose::none;
}
inline const char* FollowPoseText(FollowPose p) {
    switch (p) {
        case FollowPose::host: return "at the host's position";
        case FollowPose::arrival: return "at the arrival point";
        case FollowPose::origin: return "at the pose before";
        case FollowPose::vehicle: return "beside the host's vehicle";
        case FollowPose::facility: return "at the facility nearest the host";
        case FollowPose::host_last: return "at the host's last position";
        case FollowPose::facility_default: return "at the region's default facility";
        case FollowPose::none: break;
    }
    return "nowhere";
}
// The poses that land her somewhere other than at the host himself: the arrival snap runs after them (ArrivalSnapDecide).
inline bool ArrivalSnapAfter(FollowPose p) {
    return p == FollowPose::vehicle || p == FollowPose::facility || p == FollowPose::facility_default || p == FollowPose::host_last;
}
// A pose received at rx_ms (local clock) belongs to the host's area that its AREA first named at area_since_ms (0: not now).
inline bool HostPoseInArea(double rx_ms, double area_since_ms) { return area_since_ms > 0 && rx_ms >= area_since_ms + kFollowPoseAfterMs; }
// The arrival transform from the host's pose (Z up): kFollowBehindM behind it along its forward row, kFollowLiftM up, turned
// its way. The rotation rows as the WorldTransform stores them (right, forward, up; story_rules ArrivalPose.rot): a yaw about
// Z, yaw = atan2(right.y, right.x) of the host's own rows.
inline void FollowTransform(const double (&pos)[3], float yaw, double (&out_pos)[3], float (&out_rot)[9]) {
    const double c = std::cos(static_cast<double>(yaw)), s = std::sin(static_cast<double>(yaw));
    // right (c, s, 0), forward (-s, c, 0), up (0, 0, 1)
    out_pos[0] = pos[0] + s * kFollowBehindM;
    out_pos[1] = pos[1] - c * kFollowBehindM;
    out_pos[2] = pos[2] + kFollowLiftM;
    const float fc = static_cast<float>(c), fs = static_cast<float>(s);
    const float rot[9] = {fc, fs, 0.0f, -fs, fc, 0.0f, 0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 9; ++i) out_rot[i] = rot[i];
}
inline float YawOfRows(const float (&m)[3][3]) { return static_cast<float>(std::atan2(static_cast<double>(m[0][1]), static_cast<double>(m[0][0]))); }

// ---------------------------------------------------------------- Round 41 (M7 G58): the vehicle landing and the arrival snap
// Beside the host's vehicle: kVehicleSideM to his left (the right row's negative: the driver's door side; his pose is his seat
// on it), kFollowLiftM up, turned his way. The ground under it is not known before her area is loaded: the arrival snap below
// checks it after the landing.
inline constexpr double kVehicleSideM = 3.0;
inline void VehicleSideTransform(const double (&pos)[3], float yaw, double (&out_pos)[3], float (&out_rot)[9]) {
    const double c = std::cos(static_cast<double>(yaw)), s = std::sin(static_cast<double>(yaw));
    out_pos[0] = pos[0] - c * kVehicleSideM;
    out_pos[1] = pos[1] - s * kVehicleSideM;
    out_pos[2] = pos[2] + kFollowLiftM;
    const float fc = static_cast<float>(c), fs = static_cast<float>(s);
    const float rot[9] = {fc, fs, 0.0f, -fs, fc, 0.0f, 0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 9; ++i) out_rot[i] = rot[i];
}
// Where the arrival snap puts her by the host's live pose: on foot 1 m behind him (FollowTransform), riding kVehicleSideM
// beside him (VehicleSideTransform); z without the lift (the placement's own ground probe takes it from there).
inline void BesideHost(const double (&pos)[3], float yaw, bool riding, double (&out)[3]) {
    float rot[9];
    if (riding) VehicleSideTransform(pos, yaw, out, rot);
    else FollowTransform(pos, yaw, out, rot);
    out[2] = pos[2];
}
// The arrival snap (the guest, after a follow landing of ArrivalSnapAfter's kinds, for kArrivalSnapMs): once the spawn has
// settled (kArrivalSettleMs) and she can be placed, farther than kArrivalNearM from the host's fresh pose in her area: placed
// beside him (to_host: the vehicle drove on, or the facility was far from him); else, when a ray under her says she is under
// the ground (more than kGroundUnderM below its top) or hanging (more than kGroundHangM above it): placed on it (ground, once);
// else, with his fresh pose and her within kArrivalNearM: done; with no fresh pose of his: wait (until the window is over).
inline constexpr double kArrivalNearM = 20.0;
inline constexpr double kArrivalSnapMs = 60000.0;
inline constexpr double kArrivalSettleMs = 1500.0;
inline constexpr double kArrivalCheckMs = 3000.0;
inline constexpr double kGroundRayUpM = 5.0, kGroundRayDownM = 60.0;  // the ray under her: z + 5 .. z - 60
inline constexpr double kGroundUnderM = 0.5, kGroundHangM = 3.0;
// The ground top at gz is off for her z: she is inside it (gz above z) or hangs over it.
inline bool GroundOff(double z, double gz) { return gz > z + kGroundUnderM || gz < z - kGroundHangM; }
enum class ArrivalSnap : std::uint8_t { none, wait, to_host, ground, done };
struct ArrivalSnapIn {
    bool armed = false;         // a landing of ArrivalSnapAfter's kinds, not finished
    double landed_ms = 0;       // when she was in the area out of her load (FollowOut::landed)
    double now = 0;
    bool can = false;           // she can be placed now (in the world, not loading, the placement gate free)
    bool host_fresh = false;    // a fresh pose of the host's (kFollowPoseMaxMs), in her area
    double gap_m = -1;          // her distance to it (3D; -1 unknown)
    bool ground_off = false;    // the newest ray under her: GroundOff
    bool ground_fixed = false;  // the ground placement ran already
    bool placed_host = false;   // a to_host placement ran already: once per landing (he may drive on faster than she is placed)
};
inline ArrivalSnap ArrivalSnapDecide(const ArrivalSnapIn& in, const char** why) {
    const char* w = "";
    ArrivalSnap a = ArrivalSnap::wait;
    if (!in.armed) w = "not armed", a = ArrivalSnap::none;
    else if (in.now - in.landed_ms > kArrivalSnapMs) w = "60 s passed without a fresh host position near her", a = ArrivalSnap::done;
    else if (in.now - in.landed_ms < kArrivalSettleMs) w = "the spawn settles";
    else if (in.placed_host) w = "placed beside the host once already", a = ArrivalSnap::done;
    else if (!in.can) w = "she cannot be placed now";
    else if (in.host_fresh && in.gap_m > kArrivalNearM) w = "farther than 20 m from the host", a = ArrivalSnap::to_host;
    else if (in.ground_off && !in.ground_fixed) w = "not on the ground", a = ArrivalSnap::ground;
    else if (in.host_fresh && in.gap_m >= 0) w = "within 20 m of the host", a = ArrivalSnap::done;
    else w = "no fresh host position in her area yet";
    if (why) *why = w;
    return a;
}
inline const char* ArrivalSnapName(ArrivalSnap a) {
    switch (a) {
        case ArrivalSnap::none: return "none";
        case ArrivalSnap::wait: return "wait";
        case ArrivalSnap::to_host: return "to the host";
        case ArrivalSnap::ground: return "to the ground";
        case ArrivalSnap::done: return "done";
    }
    return "?";
}

enum class SecText : std::uint8_t { none, in_section, left, countdown, moment, region };
struct SectionHoldIn {
    bool follow_on = true;      // session.ini section_follow
    bool hold_on = true;        // session.ini section_hold
    bool local_guest = false;
    bool host_save = false;
    bool session = false;       // coop::Active, the guest
    bool in_world = false;      // coop::WorldReady
    bool link_up = false;
    bool fresh = false;         // the host's AREA arrived within kAreaStaleMs
    AreaMsg partner;
    bool local_ok = false;      // this game's area was read
    std::uint16_t local_area = kNoArea;
    double now = 0;
    double end_ms = 0;          // the host's last section end, local clock (0: none)
    bool held_at_end = false;   // this guest was held by that section when it ended
    double held_ms = 0;         // how long the current hold has lasted
    FollowStage follow = FollowStage::off;  // round 33 S2: this game's own area follow for the host's area (FollowDecide)
    // Round 41 (M7 G58): this game does not follow the host into Frange (FollowIn::frange false, a follow guest): his Frange is
    // a banner only, never held ("<host> is in Frange (the firing range): you stay here"; one line in the game's info log).
    bool frange_stay = false;
};
struct SectionHoldOut {
    Hold what = Hold::none;
    SecText text = SecText::none;
    std::uint8_t moment = kMomNone;
    std::uint16_t section = 0;
    double left_ms = 0;         // countdown: what is left
    bool follow = false;        // round 33 S2: this game follows the host by its own area change ("you follow them in")
    bool stay = false;          // round 41 (G58): the host's section is not followed (Frange): "you stay here"
    std::uint16_t region = kNoArea;  // region: the host's open region
    const char* why = "";
};
// What the guest shows and whether it is held, for the host's AREA. Held while the host is in a section and this game is not
// in the same area; while this game is still in a linear area the host has left; for kSectionCountdownMs after the end of a
// section it was held through (no save inside); and through the host's Game Over and Knot Space in a linear section (round
// 38, G33: in the open world those are a banner only, MomentHoldsIn) and his staff roll. host_save=0:
// the banner only, and nothing about this game's own linear areas (its own save). A moment that does not hold (Subspace, a
// boss battle) never releases a section / left / countdown hold: its banner shows only when none of those applies.
// Round 33 S2: while this game follows the host's area by its own area change (follow settling or running), a section or left
// is a banner only ("you follow them in" / "out"); it is held only while that follow waits (it cannot run), with the same
// 10 min cap; the host in another open region: a banner only ("you follow them there"). follow off: the round 32 rules (held
// until the host's next save brings this game there).
inline SectionHoldOut SectionHold(const SectionHoldIn& in) {
    SectionHoldOut o;
    if (!in.follow_on) return o.why = "section_follow=0", o;
    if (!in.link_up) return o.why = "no link", o;
    if (!in.fresh) return o.why = "no AREA from the host", o;
    auto gate = [&](SecText t) {
        o.text = t;
        o.what = Hold::banner;
        if (!in.local_guest) o.why = "host (never held)";
        else if (!in.host_save) o.why = "host_save=0";
        else if (!in.hold_on) o.why = "section_hold=0";
        else if (!in.session) o.why = "the co-op save session is off";
        else if (!in.in_world) o.why = "not in the world";
        else if (in.held_ms >= kHoldCapMs) o.why = "the 10 min cap";
        else o.what = Hold::hold, o.why = "held";
        return o;
    };
    const bool follows = in.follow != FollowStage::off;
    auto follow_gate = [&](SecText t) {
        if (in.follow == FollowStage::waiting) gate(t);  // it cannot run: held (the gate's own reasons and the cap)
        else if (in.follow == FollowStage::waiting_local)  // only the player can clear it (off the bike, out of a menu): never held
            o.text = t, o.what = Hold::banner, o.why = "the follow waits for this game's Sam (a banner only: the input stays free)";
        else o.text = t, o.what = Hold::banner, o.why = "the follow runs";
        o.follow = true;
        return o;
    };
    const AreaMsg& p = in.partner;
    const std::uint8_t m = MomentOf(p.gs);
    o.moment = m;
    // round 38 (G33): Game Over / Knot Space hold only in a linear section (the host's, or this game's own); the staff roll anywhere
    const bool linear = (p.phase != kSecOpen && p.section) || (in.local_ok && LinearArea(in.local_area));
    if (m != kMomNone && MomentHoldsIn(m, linear)) return gate(SecText::moment);
    // a moment that does not hold: its banner only when the section rules below give nothing
    auto open = [&](const char* why) {
        if (m == kMomNone) return o.why = why, o;
        o.what = Hold::banner;
        o.text = SecText::moment;
        o.section = 0;
        o.why = MomentHolds(m) ? "the host is in the open world (a banner only: the input stays free)" : "a banner only";
        return o;
    };
    if (p.phase != kSecOpen && p.section) {
        o.section = p.section;
        if (in.local_ok && in.local_area == p.section) return open("this game is in the same section");
        if (in.frange_stay && p.section == kFrangeArea) {
            o.text = SecText::in_section, o.what = Hold::banner, o.stay = true;
            return o.why = "Frange is not followed (frange_follow=0): a banner only", o;
        }
        return follows ? follow_gate(SecText::in_section) : gate(SecText::in_section);
    }
    if (!in.host_save) return open("the host is in the open world");
    if (in.local_ok && LinearArea(in.local_area)) {
        o.section = in.local_area;
        return follows ? follow_gate(SecText::left) : gate(SecText::left);
    }
    if (in.held_at_end && in.end_ms > 0 && in.now >= in.end_ms && in.now - in.end_ms < kSectionCountdownMs) {
        o.left_ms = kSectionCountdownMs - (in.now - in.end_ms);
        return gate(SecText::countdown);
    }
    if (follows && in.local_ok && OpenArea(in.local_area) && OpenArea(p.area) && in.local_area != p.area) {
        o.text = SecText::region;   // another open region: never held (this game's own world is still a world)
        o.what = Hold::banner;
        o.follow = true;
        o.region = p.area;
        o.why = in.follow == FollowStage::waiting || in.follow == FollowStage::waiting_local ? "a banner only (another region; the follow waits)" : "the follow runs";
        return o;
    }
    return open("the host is in the open world");
}

// ---------------------------------------------------------------- text
// Decima's GGUUID text (GearGuidText's order): the first three groups little-endian.
inline void GuidText(const std::uint8_t (&g)[16], char* out, std::size_t cap) {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", g[3], g[2], g[1], g[0], g[5], g[4], g[7],
                  g[6], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}
// "<name> is in a cutscene (12 s)"; held: "<name> is in a cutscene: you wait until it ends (12 s)"; paused (the partner's
// CUT has kFlagPaused): "<name> is in a cutscene (paused)...". name: the partner's Steam name (a nullptr or empty one:
// "Your partner"). Round 38 (G33): held with a release time (go_in_s >= 0, cutscene_hold_max_s): "...: you wait until it ends
// (12 s; you go on in 48 s)"; released by Keep playing (kept): "<name> is in a cutscene: you keep playing (75 s)".
inline void BannerText(const char* name, double secs, bool held, char* out, std::size_t cap, bool paused = false, double go_in_s = -1,
                       bool kept = false) {
    if (!out || !cap) return;
    const char* n = name && name[0] ? name : "Your partner";
    const char* p = paused ? " (paused)" : "";
    if (secs < 0) secs = 0;
    if (held && go_in_s >= 0)
        std::snprintf(out, cap, "%s is in a cutscene%s: you wait until it ends (%.0f s; you go on in %d s)", n, p, secs,
                      static_cast<int>(go_in_s + 0.999));
    else if (held) std::snprintf(out, cap, "%s is in a cutscene%s: you wait until it ends (%.0f s)", n, p, secs);
    else if (kept) std::snprintf(out, cap, "%s is in a cutscene%s: you keep playing (%.0f s)", n, p, secs);
    else std::snprintf(out, cap, "%s is in a cutscene%s (%.0f s)", n, p, secs);
}
// Stage E: the section / moment banner. name: the host's Steam name ("" / nullptr: "The host").
//   in a section:  "<name> is in a flashback (WW1)", held: "...: you join at their next save there" (a flashback, which
//                  has no save: "...: you follow them in"); round 33 S2, this game follows by its own area change (held
//                  or not): "...: you follow them in"
//   left:          "<name> is back in the open world: you follow at their next save" (following: "...: you follow them out")
//   region:        "<name> is in the East: you follow them there" (round 33 S2: another open region)
//   countdown:     "<name> is back in the open world: you go on in 7 s"
//   moments:       "<name>'s game is over: you wait for the retry", "<name> is in Knot Space", "<name> watches the staff roll",
//                  "<name> is in Subspace", "<name> is in a boss battle" (round 38: the open world's Game Over / Knot Space
//                  are banners only: "<name>'s game is over", "<name> is in Knot Space")
inline void SectionText(const char* name, const SectionHoldOut& o, char* out, std::size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    const char* n = name && name[0] ? name : "The host";
    const bool held = o.what == Hold::hold;
    switch (o.text) {
        case SecText::none: return;
        case SecText::in_section:
            std::snprintf(out, cap, "%s is in %s%s", n, SectionPhrase(o.section),
                          o.stay     ? ": you stay here"
                          : o.follow ? ": you follow them in"
                          : !held  ? ""
                          : NoSaveArea(o.section) ? ": you follow them in"
                                                  : ": you join at their next save there");
            return;
        case SecText::left:
            std::snprintf(out, cap, "%s is back in the open world: %s", n, o.follow ? "you follow them out" : "you follow at their next save");
            return;
        case SecText::region: std::snprintf(out, cap, "%s is in %s: you follow them there", n, RegionPhrase(o.region)); return;
        case SecText::countdown: {
            const int s = static_cast<int>((o.left_ms + 999.0) / 1000.0);
            std::snprintf(out, cap, "%s is back in the open world: you go on in %d s", n, s < 0 ? 0 : s);
            return;
        }
        case SecText::moment:
            switch (o.moment) {
                case kMomGameOver: std::snprintf(out, cap, "%s's game is over%s", n, held ? ": you wait for the retry" : ""); return;
                case kMomKnotSpace: std::snprintf(out, cap, "%s is in Knot Space%s", n, held ? ": you wait until they are back" : ""); return;
                case kMomStaffRoll: std::snprintf(out, cap, "%s watches the staff roll%s", n, held ? ": you wait until it ends" : ""); return;
                case kMomSubspace: std::snprintf(out, cap, "%s is in Subspace", n); return;
                case kMomBoss: std::snprintf(out, cap, "%s is in a boss battle", n); return;
                case kMomFaint: std::snprintf(out, cap, "%s fainted (knocked out)", n); return;
            }
            return;
    }
}
// Round 40 (native UI): the section / moment situation for the game's info log (coop's NoticeEvents): SectionText without
// the countdown's seconds ("<name> is back in the open world: you go on shortly").
inline void SectionEventText(const char* name, const SectionHoldOut& o, char* out, std::size_t cap) {
    if (!out || !cap) return;
    if (o.text == SecText::countdown) {
        std::snprintf(out, cap, "%s is back in the open world: you go on shortly", name && name[0] ? name : "The host");
        return;
    }
    SectionText(name, o, out, cap);
}
// Stage C: "Paused by <name>" while our cutscene pause is open because the partner paused.
inline void PausedByText(const char* name, char* out, std::size_t cap) {
    if (!out || !cap) return;
    std::snprintf(out, cap, "Paused by %s", name && name[0] ? name : "your partner");
}

// ---------------------------------------------------------------- Round 33 S3: cut follow (cut_follow.cpp)
// The host's cutscene start (its network's Start, or story_cut's play fact) names the cutscene that begins on the host within
// kCutPlanMatchMs after it (or kCutPlanLateMs before it: DSNotifyStartSequence raises gs 0x40 a tick before the network's Start);
// the host sends CUTPLAN for it. The guest starts the same network the same way within kCutFollowStartMs of the plan (or of its
// teleport to the host: an out-of-range network streams in first), else it is held as before (the presence's banner and hold).
// Once both play the same root sequence (linked: kFollowLinkWindowMs) the linked branches run: the host alone skips, either
// pauses both. A guest more than kCatchUpFrames behind the host's frame is logged (CatchUp; review fix: no seek is made: the
// seek-all 0x1424AE820 runs the event tracks' +0x80 at a frame and never sets the playhead +0x378, so it is no frame seek).
// Review fix, the plan's binding: only a start of a catalogued demo scene's root network (storycat::FindDemoNet) names a
// cutscene; a play fact start (story_cut's) is preferred over idle starts; an idle start counts only within kCutPlanIdleMs
// before the cutscene's begin and only while its network still runs (PickPlanStart).
inline constexpr double kCutPlanMatchMs = 10000;
inline constexpr double kCutPlanLateMs = 2000;
inline constexpr double kCutPlanIdleMs = 2000;    // an idle network's Start begins its cutscene within ticks
inline constexpr double kCutFollowStartMs = 3000;
inline constexpr double kCutFollowRetryMs = 250;
inline constexpr double kCutFollowNearM = 40;       // farther from the host's Sam than this: teleported next to the host first
inline constexpr std::uint32_t kCatchUpFrames = 30;  // 1 s at 30 frames a second
inline constexpr double kCatchUpGapMs = 2000;
inline constexpr double kCatchUpAfterMs = 1000;      // the guest's copy runs (linked) this long before the first seek
inline constexpr double kSeqFramesPerMs = 0.03;      // the sequences' 30 frames a second

inline const char* PlanKindName(std::uint8_t k) { return k == kPlanIdle ? "idle start" : k == kPlanFact ? "play fact" : "?"; }

// Does the host's start at `start_ms` name the cutscene that began at `begin_ms`? (both local clock; start_ms <= 0: none)
inline bool PlanStartMatches(double start_ms, double begin_ms) {
    if (start_ms <= 0 || begin_ms <= 0) return false;
    return start_ms >= begin_ms - kCutPlanMatchMs && start_ms <= begin_ms + kCutPlanLateMs;
}
// One network start the host saw (cut_follow.cpp: the Start detour's idle starts, story_cut's play fact starts), stamped
// with the time it happened (the detour's own clock read, not the tick's that drained it).
struct PlanCand {
    double at = 0;           // local clock; <= 0 none
    std::uint8_t kind = 0;   // CutPlanKind
    int row = -1;            // its demo-scene catalogue row (storycat::FindDemoNet; -1: not a catalogued scene's root network)
    bool running = true;     // an idle start: its instance still holds that network and is no longer idle
};
struct PlanPick {
    int index = -1;          // the start that names the cutscene, -1 none
    const char* why = "";
};
// Which captured start names the cutscene that began at begin_ms: the latest play fact start within kCutPlanMatchMs before
// it (kCutPlanLateMs after); else the latest idle start within kCutPlanIdleMs before it (kCutPlanLateMs after) whose
// network still runs, when every such idle start is of the same catalogued network (two: no plan, it cannot be told which).
inline PlanPick PickPlanStart(const PlanCand* c, int n, double begin_ms) {
    PlanPick o;
    int fact = -1, idle = -1, idle_row = -1, outside = 0;
    bool two = false;
    for (int i = 0; c && i < n; ++i) {
        const PlanCand& k = c[i];
        if (!PlanStartMatches(k.at, begin_ms)) continue;
        if (k.kind == kPlanIdle && k.at < begin_ms - kCutPlanIdleMs) continue;
        if (k.kind != kPlanIdle && k.kind != kPlanFact) continue;
        if (k.row < 0) {
            ++outside;
            continue;
        }
        if (k.kind == kPlanFact) {
            if (fact < 0 || k.at >= c[fact].at) fact = i;
            continue;
        }
        if (!k.running) continue;
        if (idle_row >= 0 && k.row != idle_row) two = true;
        idle_row = k.row;
        if (idle < 0 || k.at >= c[idle].at) idle = i;
    }
    if (fact >= 0) return o.index = fact, o.why = "a play fact start", o;
    if (two) return o.why = "more than one catalogued network started at its begin (it cannot be told which)", o;
    if (idle >= 0) return o.index = idle, o.why = "an idle start", o;
    return o.why = outside ? "only starts of networks outside the demo-scene catalogue (no plan: it cannot be bound to the cutscene)"
                           : "no catalogued network start at its begin",
           o;
}

enum class CutFollowStep : std::uint8_t { start, wait, held };
struct CutFollowIn {
    bool enabled = true;       // cut_follow=1 (cutscene_sync=1)
    bool local_guest = false;
    bool host_save = false;
    bool session = false;      // a co-op save session is active with this game as its guest
    bool in_world = false;     // coop::WorldReady
    bool area_change = false;  // an area change (the section follow's, a load) is under way here
    int host_area = -1, local_area = -1;  // -1 unknown
    bool local_cut = false;    // this game plays a cutscene of its own
    bool catalogued = true;    // the plan's network (and its play fact) is a catalogued demo scene's (storycat::FindDemoNet)
};
struct CutFollowVerdict {
    CutFollowStep step = CutFollowStep::held;
    const char* why = "";
};
// The guest's gate for one CUTPLAN: held (final, logged), wait (tried again until kCutFollowStartMs), or start.
inline CutFollowVerdict CutFollowGate(const CutFollowIn& in) {
    if (!in.enabled) return {CutFollowStep::held, "cut_follow=0"};
    if (!in.local_guest) return {CutFollowStep::held, "not a guest"};
    if (!in.host_save) return {CutFollowStep::held, "host_save=0"};
    if (!in.session) return {CutFollowStep::held, "the co-op save session is off"};
    if (!in.catalogued) return {CutFollowStep::held, "its network is not a catalogued demo scene's (the plan cannot be bound to a cutscene)"};
    if (!in.in_world) return {CutFollowStep::wait, "not in the world"};
    if (in.area_change) return {CutFollowStep::wait, "an area change is under way"};
    if (in.host_area >= 0 && in.local_area >= 0 && in.host_area != in.local_area) return {CutFollowStep::wait, "the host is in another area"};
    if (in.local_cut) return {CutFollowStep::wait, "this game plays a cutscene of its own"};
    return {CutFollowStep::start, "start"};
}
// The start window: kCutFollowStartMs from the plan's arrival, or from the teleport when one was made after it. Issue #2:
// window_ms cut_follow_stream_s instead while this game's own copy of the host's cut runs its lead-in (the pull fired for it:
// her mission's play fact set comes seconds later and is made into the plan, CutRelayMerge).
inline bool CutFollowExpired(double rx_ms, double teleport_ms, double now, double window_ms = kCutFollowStartMs) {
    const double from = teleport_ms > rx_ms ? teleport_ms : rx_ms;
    return now - from > window_ms;
}
// Review fix: what the guest does with a plan, from its own registry first (storyjump::FollowCutsceneHere, read only): the
// network startable here -> start (no teleport); here but never startable (it runs, it has played, its wait loop without
// a play fact) -> held; the registry unreadable -> wait; not here -> its scene must stream in: the scene's origin known in
// this world (storyjump::FollowCutsceneScene) and Sam outside the scene's radius (at least kCutFollowNearM) -> teleport once
// to the ground at that origin (never to the host's in-cutscene Sam), inside it or after the teleport -> wait for the
// stream-in (until kCutFollowStartMs), the origin unknown -> held.
enum class CutNetHere : std::uint8_t { present, absent, never, unknown };
enum class CutGo : std::uint8_t { start, teleport, wait, hold };
struct CutGoIn {
    CutNetHere here = CutNetHere::unknown;
    bool scene_known = false;  // the plan's scene is in this world's scene array (its origin and radius)
    double dist_m = -1;        // Sam to that origin (-1 unknown)
    double radius_m = 0;       // the scene's streaming radius
    bool tried = false;        // the teleport was made for this plan
};
struct CutGoOut {
    CutGo go = CutGo::wait;
    const char* why = "";
};
inline CutGoOut CutFollowNext(const CutGoIn& in) {
    switch (in.here) {
        case CutNetHere::present: return {CutGo::start, "the network is here"};
        case CutNetHere::never: return {CutGo::hold, "the network is here but cannot be started"};
        case CutNetHere::unknown: return {CutGo::wait, "the registry is unreadable"};
        case CutNetHere::absent: break;
    }
    if (!in.scene_known) return {CutGo::hold, "the network is not here and its scene is not in this world"};
    if (in.tried) return {CutGo::wait, "its scene streams in (after the teleport)"};
    if (in.dist_m < 0) return {CutGo::wait, "Sam's position is unknown"};
    const double near_m = in.radius_m > kCutFollowNearM ? in.radius_m : kCutFollowNearM;
    if (in.dist_m <= near_m) return {CutGo::wait, "its scene streams in (Sam is within its radius)"};
    return {CutGo::teleport, "Sam is outside its scene's radius"};
}

// The host's frame now, from its last CUT: extrapolated at 30 frames a second while it plays (not paused), at most
// kPartnerStaleMs past the CUT's arrival.
inline std::uint32_t HostFrameNow(std::uint32_t frame, double rx_ms, double now, bool paused) {
    if (paused || now <= rx_ms) return frame;
    double age = now - rx_ms;
    if (age > kPartnerStaleMs) age = kPartnerStaleMs;
    const double f = static_cast<double>(frame) + std::floor(age * kSeqFramesPerMs);
    return f >= 4294967295.0 ? 0xFFFFFFFFu : static_cast<std::uint32_t>(f);
}
struct CatchUpIn {
    bool linked = false;         // both play the same root sequence (the presence)
    bool partner_fresh = false;  // the host's CUT is fresh, kind != 0
    bool paused = false;         // a cutscene pause is open here or on the host
    double now = 0, linked_ms = 0, last_seek_ms = 0;  // last_seek_ms 0: none yet
    std::uint32_t local_frame = 0, local_stop = 0;    // this game's sequence (Sam's); stop 0 / 0xFFFFFFFF: unknown
    std::uint32_t host_frame = 0;                     // HostFrameNow
};
// seek: the guest is far enough behind to act on. Review fix: cut_follow.cpp only logs it (the drift), at most every
// kCatchUpLogMs: no frame seek is known (the seek-all 0x1424AE820 does not move the playhead).
inline constexpr double kCatchUpLogMs = 10000;
struct CatchUpOut {
    bool seek = false;
    std::uint32_t target = 0;  // the frame Sam's sequence would have to be at
    std::uint32_t behind = 0;
    const char* why = "";
};
inline CatchUpOut CatchUp(const CatchUpIn& in) {
    CatchUpOut o;
    if (!in.linked) return o.why = "not linked", o;
    if (!in.partner_fresh) return o.why = "no fresh CUT from the host", o;
    if (in.paused) return o.why = "a pause is open", o;
    if (in.now - in.linked_ms < kCatchUpAfterMs) return o.why = "just started", o;
    if (in.host_frame <= in.local_frame) return o.why = "not behind (never seeked back)", o;
    o.behind = in.host_frame - in.local_frame;
    if (o.behind <= kCatchUpFrames) return o.why = "within 30 frames", o;
    if (in.last_seek_ms > 0 && in.now - in.last_seek_ms < kCatchUpGapMs) return o.why = "seeked less than 2 s ago", o;
    o.target = in.host_frame;
    if (in.local_stop != 0 && in.local_stop != 0xFFFFFFFFu && o.target >= in.local_stop) {
        if (in.local_stop <= in.local_frame + 1) return o.why = "at its end", o;
        o.target = in.local_stop - 1;
    }
    o.seek = true;
    o.why = "behind the host";
    return o;
}

// ---------------------------------------------------------------- round 35 puppet phase 2: the boss-fight cutscenes
// cut_follow on the guest (and storyjump::FollowCutscene) refuses the host's cutscene of a boss-fight mission in every boss mode:
// its network sets the mission's facts (ldfp_00615_start, higgs_gunmode, demo_finished_*) in her FactDatabase (design-final 4.2;
// the guest never runs a story or mission step). The mission comes from the catalogue row's play fact name
// ("ldfn_00615_demo_playing_Cs07s00800": ldfn_ / ldfp_ then five digits then '_'). 615 (Higgs, order 65), 20615 (his rematch)
// and 20610 (its nightmare area 1400). 0: not one of them (or not parsed).
inline constexpr int kBossFightMissions[] = {615, 20615, 20610};
inline int BossFightCutMission(const char* play_name) noexcept {
    if (!play_name || std::strncmp(play_name, "ldf", 3) != 0 || (play_name[3] != 'n' && play_name[3] != 'p') || play_name[4] != '_') return 0;
    int id = 0;
    for (int i = 5; i < 10; ++i) {
        const char c = play_name[i];
        if (c < '0' || c > '9') return 0;
        id = id * 10 + (c - '0');
    }
    if (play_name[10] != '_') return 0;
    for (int m : kBossFightMissions)
        if (m == id) return id;
    return 0;
}
// The refusal's text: "<name> is mission <id>'s boss-fight cutscene (never followed on the guest)".
inline void BossFightCutText(const char* name, int mission, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%s is mission %d's boss-fight cutscene (never followed on the guest)", name && name[0] ? name : "?", mission);
}

// ---------------------------------------------------------------- GitHub issue #2: a late demo, the guest's held trigger
// (cut_follow.cpp, docs/coop-session.md "Cutscenes together")
//
// A. The host plans once per cut, kCutPlanLateMs after its begin. An in-game cutscene (kind 2) that runs straight into a demo
// (kind 1) is one cut (scene_sync keeps the cut number across a gap under kCutFallMs), and the demo's play fact rises when the
// in-game cutscene hands over, seconds after the decision (the prologue's rain: the cut began at 234.53, the decision at 236.53,
// the demo state at 243.25, the play fact at 243.44). PlanReopen opens the decision again, once per demo segment, for (a) a
// new demo segment (a kind change into kind 1 inside the cut; never a root GUID change: sub-sequences churn inside one demo)
// or (b) a catalogued play fact start stamped after the decision; (c) one retry of a plan whose CUTPLAN the link refused.
// Once a plan went out for the cut, only (d) (issue #2, 3e): a catalogued play fact start after the decision of a network no plan
// of this cut named yet (a chained second demo: cs00_s00200 runs on into the prologue's next one): at most one plan per network
// per cut.
enum class Reopen : std::uint8_t { none, segment, fact, retry };
struct PlanReopenIn {
    bool decided = true;           // this cut's decision is made
    bool cut_on = false;           // the cut still runs (kind != 0, the same cut number)
    bool plan_sent = false;        // a CUTPLAN went out for this cut
    std::uint32_t seg_no = 0;      // scene::CutSync::seg_no (the demo segments so far, every cut)
    std::uint32_t decided_seg = 0; // seg_no when the decision was made
    std::uint32_t reopen_seg = 0;  // seg_no of the last re-open (0: none this cut)
    bool reopened = false;         // a re-open was made this cut (reopen_seg valid)
    double seg_ms = 0;             // the newest segment's begin (local clock; 0 none)
    double fact_at = 0;            // the newest catalogued play fact start still queued (0 none)
    double decided_ms = 0;         // when the decision was made
    double begin_ms = 0;           // the decision's begin (the retry keeps it)
    bool send_failed = false;      // the last decision picked a start but its CUTPLAN did not go
    bool retried = false;          // the one retry was made this cut
    bool fact_new_net = false;     // fact_at is the start of a network no plan of this cut named (3e)
};
struct PlanReopenOut {
    Reopen why = Reopen::none;
    double begin_ms = 0;  // the begin PickPlanStart is asked about
    double after_s = 0;   // the segment's begin after the cut's / the fact after the decision (the log line)
};
inline PlanReopenOut PlanReopen(const PlanReopenIn& in) {
    PlanReopenOut o;
    if (!in.decided || !in.cut_on) return o;
    if (in.plan_sent) {  // 3e: a chained demo of another network only
        if (!in.fact_new_net || in.fact_at <= 0 || in.fact_at <= in.decided_ms) return o;
        o.why = Reopen::fact;
        o.begin_ms = in.fact_at;
        o.after_s = (in.fact_at - in.decided_ms) / 1000.0;
        return o;
    }
    if (in.send_failed && !in.retried) return o.why = Reopen::retry, o.begin_ms = in.begin_ms, o;
    if (in.reopened && in.reopen_seg == in.seg_no) return o;  // at most one re-open per segment
    if (in.seg_no != in.decided_seg && in.seg_ms > 0) {
        o.why = Reopen::segment;
        o.begin_ms = in.seg_ms;
        o.after_s = in.begin_ms > 0 ? (in.seg_ms - in.begin_ms) / 1000.0 : 0;
        return o;
    }
    if (in.fact_at > 0 && in.fact_at > in.decided_ms) {
        o.why = Reopen::fact;
        o.begin_ms = in.fact_at;
        o.after_s = (in.fact_at - in.decided_ms) / 1000.0;
        return o;
    }
    return o;
}
inline const char* ReopenName(Reopen r) {
    switch (r) {
        case Reopen::none: return "none";
        case Reopen::segment: return "a demo segment began";
        case Reopen::fact: return "a catalogued play fact start came";
        case Reopen::retry: return "the last CUTPLAN was not sent";
    }
    return "?";
}

// B. The guest's own trigger (phase 1: hold her start until the host's copy starts; the host's save is never written for her).
// Her mission sets a catalogued demo network's play fact (the FactDatabase bool set 0x141AFD260) while that network waits in its
// loop: cut_follow's detour keeps the set back (the fact stays 0, the network keeps waiting) and she sends CUTASK; the host
// answers CUTANS (wait: his copy is not played yet, he leads; refused: it cannot be his). The host's own trigger later sends his
// CUTPLAN by path A, and her held set is made then (the same call, later: no restore after it). Released alone (the held set
// made at once) on a refusal, after cut_relay_wait_s, the link down, the host down or in another area; dropped (never made) when
// her world changes under it (a load, the host's save coming) or the session ends.
// CUTASK (guest -> host): u32 ask_no (counts up per session), i16 her catalogue row, u16 her area, net[16], play[16], f32 x3 her
// Sam. 60 B. CUTANS (host -> guest): u32 ask_no, u8 verdict (CutAnsVerdict), u8 reason (CutAnsReason), u8 his copy
// (CutNetHere), u8 0. 16 B.
enum CutAnsVerdict : std::uint8_t { kAnsWait = 1, kAnsRefused = 2 };
// kAnsWhyLeads (issue #2, 3b): a wait too: his copy runs for his own cut (his plan for it went out or follows)
enum CutAnsReason : std::uint8_t { kAnsWhyNone = 0, kAnsWhyPlayed = 1, kAnsWhyArea = 2, kAnsWhyBoss = 3, kAnsWhyRow = 4, kAnsWhyOff = 5, kAnsWhyLeads = 6 };
struct CutAskMsg {
    std::uint32_t ask_no = 0;
    std::int16_t row = -1;
    std::uint16_t area = kNoArea;
    std::uint8_t net[16] = {}, play[16] = {};
    float pos[3] = {};
};
struct CutAnsMsg {
    std::uint32_t ask_no = 0;
    std::uint8_t verdict = kAnsWait;
    std::uint8_t reason = kAnsWhyNone;
    std::uint8_t here = 3;  // CutNetHere (3 unknown)
};
inline bool CutAskOk(const CutAskMsg& m) {
    if (m.ask_no == 0 || m.row < 0 || GuidZero(m.net) || GuidZero(m.play)) return false;
    for (float v : m.pos)
        if (!std::isfinite(v) || std::fabs(v) > 1.0e6f) return false;
    return true;
}
inline std::size_t EncodeCutAsk(std::uint16_t seq, const CutAskMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnCutAskSize || !CutAskOk(m)) return 0;
    std::size_t at = detail::Head(out, kScnCutAsk, seq);
    detail::P32(out, at, m.ask_no);
    detail::P16(out, at, static_cast<std::uint16_t>(m.row));
    detail::P16(out, at, m.area);
    detail::PB(out, at, m.net, 16);
    detail::PB(out, at, m.play, 16);
    for (float v : m.pos) {
        std::uint32_t u = 0;
        std::memcpy(&u, &v, 4);
        detail::P32(out, at, u);
    }
    return at;
}
inline bool DecodeCutAsk(const std::uint8_t* d, std::size_t size, CutAskMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnCutAsk) return false;
    std::size_t at = kScnHeader;
    m.ask_no = detail::G32(d, at);
    m.row = static_cast<std::int16_t>(detail::G16(d, at));
    m.area = detail::G16(d, at);
    detail::GB(d, at, m.net, 16);
    detail::GB(d, at, m.play, 16);
    for (float& v : m.pos) {
        const std::uint32_t u = detail::G32(d, at);
        std::memcpy(&v, &u, 4);
    }
    return CutAskOk(m);
}
inline std::size_t EncodeCutAns(std::uint16_t seq, const CutAnsMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnCutAnsSize || m.ask_no == 0 || (m.verdict != kAnsWait && m.verdict != kAnsRefused) || m.reason > kAnsWhyLeads || m.here > 3)
        return 0;
    std::size_t at = detail::Head(out, kScnCutAns, seq);
    detail::P32(out, at, m.ask_no);
    detail::P8(out, at, m.verdict);
    detail::P8(out, at, m.reason);
    detail::P8(out, at, m.here);
    detail::P8(out, at, 0);
    return at;
}
inline bool DecodeCutAns(const std::uint8_t* d, std::size_t size, CutAnsMsg& m) {
    ScnHeader h;
    if (!DecodeScnHeader(d, size, h) || h.type != kScnCutAns) return false;
    std::size_t at = kScnHeader;
    m.ask_no = detail::G32(d, at);
    m.verdict = detail::G8(d, at);
    m.reason = detail::G8(d, at);
    m.here = detail::G8(d, at);
    const std::uint8_t pad = detail::G8(d, at);
    return pad == 0 && m.ask_no != 0 && (m.verdict == kAnsWait || m.verdict == kAnsRefused) && m.reason <= kAnsWhyLeads && m.here <= 3;
}
inline const char* CutHereName(std::uint8_t h) {
    switch (h) {
        case 0: return "present";
        case 1: return "absent";
        case 2: return "never";
    }
    return "unknown";
}
inline const char* CutAnsReasonText(std::uint8_t r) {
    switch (r) {
        case kAnsWhyNone: return "his copy is not played yet: he leads";
        case kAnsWhyPlayed: return "his copy has already played or runs (it cannot start for both)";
        case kAnsWhyArea: return "the host is in another area";
        case kAnsWhyBoss: return "a boss-fight mission's cutscene (never followed)";
        case kAnsWhyRow: return "not a catalogued demo scene on the host";
        case kAnsWhyOff: return "the host's cut follow or cut relay is off";
        case kAnsWhyLeads: return "his copy runs for his own cutscene: he leads, his plan follows";
    }
    return "?";
}

// The guest's hold gate (cut_follow.cpp publishes it as one atomic flag; the detour reads only that and the armed table).
struct CutRelayHoldIn {
    bool enabled = false;      // cut_relay=1 with cut_follow on (host_save=1, cutscene_sync=1), the detour in
    bool local_guest = false;
    bool session = false;      // a co-op save session with this game as its guest
    bool link_up = false;
    bool peer_cap = false;     // the host's CAPS say kCap2CutRelay
    bool in_world = false;     // coop::WorldReady
    bool area_change = false;  // a follow's area change, or the host's save coming
    bool following = false;    // a followed cutscene of the host's runs here (its own fact set is the mod's)
    bool fact_ok = true;       // story_jump's play fact step (its byte checks, no fault)
};
inline CutFollowVerdict CutRelayHoldGate(const CutRelayHoldIn& in) {
    if (!in.enabled) return {CutFollowStep::held, "cut_relay is off"};
    if (!in.local_guest) return {CutFollowStep::held, "not a guest"};
    if (!in.fact_ok) return {CutFollowStep::held, "the play fact step is off (a byte check or a fault)"};
    if (!in.session) return {CutFollowStep::held, "the co-op save session is off"};
    if (!in.link_up) return {CutFollowStep::held, "no link"};
    if (!in.peer_cap) return {CutFollowStep::held, "the host does not take CUTASK (an older build, or its cut_relay is off)"};
    if (!in.in_world) return {CutFollowStep::held, "not in the world"};
    if (in.area_change) return {CutFollowStep::held, "an area change or the host's save is under way"};
    if (in.following) return {CutFollowStep::held, "a followed cutscene runs"};
    return {CutFollowStep::start, "open"};
}

// What becomes of a held set: kept, made now (she plays it alone), or dropped (never made: her world is gone under it).
enum class RelayAct : std::uint8_t { keep, replay, drop };
struct CutRelayReleaseIn {
    double now = 0, held_at = 0;
    int wait_s = 120;              // cut_relay_wait_s (0: no timeout)
    bool session = true;
    bool world_changed = false;    // coop::LocalWorldSerial moved since the hold
    bool host_save_coming = false; // coop::HostSaveIncoming
    bool link_up = true;
    bool refused = false;          // the host's CUTANS said refused
    bool host_down = false;        // the host is down (his AREA's Knot Space / Game Over)
    int host_area = -1, local_area = -1;  // -1 unknown
    // issue #2 (3c): the host's cutscene runs (his CUT fresh, kind != 0, same area): the timeout waits for it, up to extra_s more.
    // A late pull's lead-in on his side (run 20261207-110514: 6.5 s from his kind 2 to his CUTPLAN) must not release her alone
    // just before his plan comes.
    bool host_cut = false;
    int extra_s = 60;
    // issue #2 (3d): she already watched this network with the host in this world (a followed run of it): never made again
    bool followed_here = false;
};
struct RelayOut {
    RelayAct act = RelayAct::keep;
    const char* why = "";
};
inline RelayOut CutRelayRelease(const CutRelayReleaseIn& in) {
    if (in.world_changed) return {RelayAct::drop, "her world changed under the hold (a load)"};
    if (in.host_save_coming) return {RelayAct::drop, "the host's save is on its way (a load)"};
    if (!in.session) return {RelayAct::drop, "the co-op save session ended"};
    if (in.followed_here) return {RelayAct::drop, "she already watched it with the host in this world"};
    if (!in.link_up) return {RelayAct::replay, "the link is down"};
    if (in.refused) return {RelayAct::replay, "the host refused"};
    if (in.host_down) return {RelayAct::replay, "the host is down"};
    if (in.host_area >= 0 && in.local_area >= 0 && in.host_area != in.local_area) return {RelayAct::replay, "the host is in another area"};
    if (in.wait_s > 0 && in.now - in.held_at > in.wait_s * 1000.0) {
        if (!in.host_cut) return {RelayAct::replay, "the host did not reach it within cut_relay_wait_s"};
        if (in.now - in.held_at > (in.wait_s + (in.extra_s > 0 ? in.extra_s : 0)) * 1000.0)
            return {RelayAct::replay, "the host did not reach it within cut_relay_wait_s and the extra time his cutscene got"};
        return {RelayAct::keep, "held: the host's cutscene runs (past cut_relay_wait_s)"};
    }
    return {RelayAct::keep, "held"};
}

// issue #2 (3d): the networks she followed (started with the host's plan) in each world (coop::LocalWorldSerial), newest kept.
struct FollowedNets {
    static constexpr int kMax = 8;
    int row[kMax] = {};
    std::uint32_t world[kMax] = {};
    int n = 0;
    void Add(int r, std::uint32_t w) {
        if (r < 0 || Has(r, w)) return;
        if (n == kMax) {
            for (int i = 1; i < kMax; ++i) row[i - 1] = row[i], world[i - 1] = world[i];
            --n;
        }
        row[n] = r, world[n] = w, ++n;
    }
    bool Has(int r, std::uint32_t w) const {
        for (int i = 0; i < n; ++i)
            if (row[i] == r && world[i] == w) return true;
        return false;
    }
};

// The host's answer to a CUTASK (read only: his registry probe, his area, the row).
struct CutAskIn {
    bool enabled = false;             // the host's cut_follow (with its detours) and cut_relay
    int row = -1;                     // storycat::FindDemoNet on the host
    bool boss = false;                // BossFightCutMission of the row's play fact
    CutNetHere here = CutNetHere::unknown;
    int host_area = -1, ask_area = -1;  // -1 unknown
    // issue #2 (3b): his own cutscene runs for this network: his plan for it went out in this cut, a start of it waits for his
    // plan, or the pull put him into her cutscene (his own copy's lead-in runs): he leads, never 'refused (his copy runs)'
    bool leads = false;
};
inline CutAnsMsg CutAskVerdict(const CutAskIn& in, std::uint32_t ask_no) {
    CutAnsMsg a;
    a.ask_no = ask_no;
    a.here = static_cast<std::uint8_t>(in.here);
    a.verdict = kAnsRefused;
    if (!in.enabled) return a.reason = kAnsWhyOff, a;
    if (in.row < 0) return a.reason = kAnsWhyRow, a;
    if (in.boss) return a.reason = kAnsWhyBoss, a;
    if (in.host_area >= 0 && in.ask_area >= 0 && in.host_area != in.ask_area) return a.reason = kAnsWhyArea, a;
    if (in.leads) {
        a.verdict = kAnsWait;
        a.reason = kAnsWhyLeads;
        return a;
    }
    if (in.here == CutNetHere::never) return a.reason = kAnsWhyPlayed, a;
    a.verdict = kAnsWait;
    a.reason = kAnsWhyNone;
    return a;
}

// ---------------------------------------------------------------- GitHub issue #2: the pull (1:1 cutscenes, whoever triggers)
// (cut_follow.cpp, docs/coop-session.md "Cutscenes together", "The pull")
//
// A story cutscene in DS is started by a positional walk-in trigger that the trigger's own scene script runs (no mission handler
// starts it): the in-game lead-in (kind 2), then the mission's nodes, then the demo's play fact. So when the partner's cutscene
// begins and this game plays none, this game's Sam is put where the partner's Sam stood at that begin, kCutPullLead (0.75 m by
// default) on along its heading (it was crossing the trigger's edge there), facing the same way: this game's own trigger fires
// its own copy (its own mission, exactly as on a walk-in; a trigger this game's story has not armed does not fire, and nothing is
// written but Sam's position). If no cutscene of its own begins within cut_pull_fire_s, Sam goes back where he was. The two
// copies are then linked by the cut follow (the host's CUTPLAN; the guest's held play fact set made into it at once).
inline constexpr double kCutPullTryMs = 1000;        // a transient refusal is tried again at 1 Hz ...
inline constexpr double kCutPullRetryMs = 10000;     // ... for the partner's lead-in at most (from its begin), then given up
inline constexpr double kCutPullNearM = 2.0;         // this close to the place already: its own trigger fires by itself
inline constexpr double kCutPullPoseMs = 1500;       // the partner's pose used must be this close to its cut's begin
inline constexpr double kCutPullHeadingMs = 1000;    // its heading: its move over the last second before the begin
inline constexpr double kCutPullMinMoveM = 0.2;      // a smaller move has no heading (its facing is taken)
inline constexpr double kCutPullFollowMs = 10000;    // the partner's cut began this soon after ours ended: it follows ours
inline constexpr double kCutPullFarM = 300;          // a pull farther than this gets kCutPullFarExtraMs more to fire
inline constexpr double kCutPullFarExtraMs = 10000;  //   (the trigger's scene streams in around the new place first)
inline constexpr double kCutPullLandDzM = 5.0;       // the landing check: Sam within this of the place's height

// The mission of a demo's play fact name: "ldf_" / "ldfn_" / "ldfp_", five digits, '_' ("ldf_00010_Cs00S00200_play": 10,
// "ldfn_00615_demo_playing_Cs07s00800": 615). 0: not parsed (BossFightCutMission takes only ldfn_ / ldfp_).
inline int DemoMissionId(const char* play_name) noexcept {
    if (!play_name || std::strncmp(play_name, "ldf", 3) != 0) return 0;
    int at = 3;
    if (play_name[at] == 'n' || play_name[at] == 'p') ++at;
    if (play_name[at] != '_') return 0;
    ++at;
    int id = 0;
    for (int i = 0; i < 5; ++i, ++at) {
        const char c = play_name[at];
        if (c < '0' || c > '9') return 0;
        id = id * 10 + (c - '0');
    }
    return play_name[at] == '_' ? id : 0;
}
// Is mission `id` in progress on this game's summary? 1 yes, 0 no, -1 unknown (id 0, no valid summary, or a full list: the
// summary keeps at most `max` missions, so a missing one may have been cut off).
inline int MissionInProgress(int id, bool valid, const std::uint64_t* ids, int count, int max) noexcept {
    if (id <= 0 || !valid || !ids || count < 0 || count >= max) return -1;
    for (int i = 0; i < count; ++i)
        if (ids[i] == static_cast<std::uint64_t>(id)) return 1;
    return 0;
}

enum class PullStep : std::uint8_t { go, wait, no };
struct CutPullIn {
    bool enabled = false;          // cut_pull=1 with the cut follow on (host_save=1, cutscene_sync=1) for this role
    bool session = false;          // a co-op save session, this game its host or guest, in the world
    bool link_up = false;
    bool from_ask = false;         // the host's fallback: the guest's CUTASK (her trigger is held), not her cut's begin
    int partner_kind = 0;          // the partner's cut: 2 an in-game cutscene (the story triggers' lead-in) pulls; 1 a cutscene
                                   // with no lead-in does not (a death's is one too, and its root GUID names no catalogue row:
                                   // the demo's runtime root 23495c0d is not cs00_s00200's catalogued f5f9c19d), 3 a movie, 0 none
    bool partner_follows = false;  // the partner's cut follows ours: ours ran when it began or ended under kCutPullFollowMs before
    bool released = false;         // from_ask: the partner's demo began after the ask (her hold ended: she plays it alone)
    bool partner_down = false;     // the partner is down, dead, in Game Over, the Seam, Knot Space or a faint
    bool partner_boss = false;     // the partner is in a boss battle (or the cut is a boss-fight mission's)
    bool partner_room = false;     // the partner is in its private room
    int partner_area = -1, local_area = -1;  // -1 unknown
    bool place_ok = false;         // the trigger place is known (a pose of the partner's within kCutPullPoseMs of its begin)
    double dist_m = -1;            // this game's Sam to that place (-1 unknown)
    double max_m = 0;              // cut_pull_max_m (0: no limit)
    int mission = -1;              // from_ask: the row's mission in progress here (MissionInProgress: 1 / 0 / -1 unknown)
    bool local_cut = false;        // this game plays a cutscene of its own
    bool relay_held = false;       // this game holds a demo trigger for the host (the cut relay), or follows his plan
    bool local_boss = false;       // this game is in a boss battle
    bool local_down = false;       // this game is down: Game Over, Knot Space, a faint (transient)
    bool area_change = false;      // an area change or a load is under way here (transient)
    bool carried = false;          // this game's Sam rides as a passenger (transient)
    int placement = 0;             // game::PlacementGate: 0 yes, 1 not yet (a menu, asleep, a save), 2 the game has Sam, 3 off
    double age_ms = 0;             // since the partner's begin (from_ask: since the ask)
    double give_up_ms = kCutPullRetryMs;  // a transient refusal is given up after this
};
struct CutPullVerdict {
    PullStep step = PullStep::no;
    const char* why = "";
};
// The partner's area for the pull's gate (CutPullIn::partner_area; -1 unknown: the gate does not refuse for it). The guest
// (role 2): the host's fresh AREA. The host: a CUTASK's area (hers at the hold), else her fresh DOWN's (review fix: an up DOWN
// names her area, so a pull at her cut's begin is refused while she is in another area: the host is never put at her
// coordinates in his own area), else unknown (an older guest while up).
inline int CutPullPartnerArea(int role, std::uint16_t host_area, bool from_ask, int ask_area, std::uint16_t guest_area) {
    if (role == 2) return host_area == kNoArea ? -1 : host_area;
    if (from_ask && ask_area >= 0) return ask_area;
    return guest_area == kNoArea ? -1 : guest_area;
}
// The pull's gate: no (final, logged once), wait (transient: tried again at 1 Hz until give_up_ms, then no), go.
inline CutPullVerdict CutPullGate(const CutPullIn& in) {
    if (!in.enabled) return {PullStep::no, "cut_pull is off"};
    if (!in.session) return {PullStep::no, "no co-op save session in the world"};
    if (!in.link_up) return {PullStep::no, "no link"};
    if (!in.from_ask) {
        if (in.partner_follows) return {PullStep::no, "the partner's cutscene follows this game's own"};
        if (in.partner_kind == 1)
            return {PullStep::no, "a cutscene with no in-game lead-in (a death's is one too; a story demo of this kind is linked by the plan or the held trigger)"};
        if (in.partner_kind != 2) return {PullStep::no, "not an in-game cutscene (a movie, or none)"};
    } else if (in.mission == 0) {
        return {PullStep::no, "its mission is not in progress here (this game's story is elsewhere)"};
    } else if (in.released) {
        return {PullStep::no, "the partner plays it alone now (its hold ended)"};
    }
    if (in.partner_down) return {PullStep::no, "the partner is down (death, Game Over, the Seam, Knot Space or a faint)"};
    if (in.partner_boss) return {PullStep::no, "the partner is in a boss battle"};
    if (in.partner_room) return {PullStep::no, "the partner is in its private room"};
    if (in.partner_area >= 0 && in.local_area >= 0 && in.partner_area != in.local_area) return {PullStep::no, "the partner is in another area"};
    if (!in.place_ok) return {PullStep::no, "the partner's place at its cutscene's begin is not known"};
    if (in.local_cut) return {PullStep::no, "this game plays a cutscene of its own"};
    if (in.relay_held) return {PullStep::no, "this game holds a cutscene for the partner or follows its plan"};
    if (in.local_boss) return {PullStep::no, "this game is in a boss battle"};
    if (in.placement == 3) return {PullStep::no, "the teleport is off (a byte check)"};
    if (in.dist_m >= 0 && in.dist_m < kCutPullNearM) return {PullStep::no, "Sam is at the place already (his own trigger decides)"};
    if (in.max_m > 0 && in.dist_m > in.max_m) return {PullStep::no, "the place is farther than cut_pull_max_m"};
    const char* wait = in.dist_m < 0       ? "Sam's position is not known"
                       : in.area_change    ? "an area change or a load is under way"
                       : in.local_down     ? "this game is down (Game Over, Knot Space or a faint)"
                       : in.carried        ? "Sam rides as a passenger"
                       : in.placement == 1 ? "Sam cannot be placed yet (a menu, asleep, or a save)"
                       : in.placement == 2 ? "the game has Sam (a load, a vehicle, a sequence or a warp)"
                                           : nullptr;
    if (!wait) return {PullStep::go, "go"};
    if (in.age_ms > in.give_up_ms) return {PullStep::no, wait};
    return {PullStep::wait, wait};
}

// Where the pull puts Sam: the partner's pose at its cut's begin, lead_m on along its heading (its move over the second before;
// a move under kCutPullMinMoveM: its facing, yaw being its right row's angle, so forward is (-sin, cos)), facing that way, at
// its height (TeleportMode::place probes the ground 2 m around it).
struct CutPullPlaceOut {
    double pos[3] = {};
    double face[2] = {0, 1};
    bool from_move = false;
};
inline CutPullPlaceOut CutPullPlace(const double (&begin)[3], const double (&before)[3], bool have_before, float yaw, double lead_m) {
    CutPullPlaceOut o;
    double fx = -std::sin(static_cast<double>(yaw)), fy = std::cos(static_cast<double>(yaw));
    if (have_before) {
        const double dx = begin[0] - before[0], dy = begin[1] - before[1];
        const double d = std::sqrt(dx * dx + dy * dy);
        if (d >= kCutPullMinMoveM && std::isfinite(d)) fx = dx / d, fy = dy / d, o.from_move = true;
    }
    if (!(lead_m > 0) || !std::isfinite(lead_m)) lead_m = 0;
    o.pos[0] = begin[0] + fx * lead_m;
    o.pos[1] = begin[1] + fy * lead_m;
    o.pos[2] = begin[2];
    o.face[0] = fx, o.face[1] = fy;
    return o;
}
// The host's fallback: does a CUTASK that arrived at ask_ms belong to the partner's cut that began at begin_ms (and ended at
// end_ms, 0 still on)? Yes when it came while that cut ran or at most 2 s after it ended, and that cut began at most 30 s before
// (run 20261207-110514: her cut began at 46.250, CUTASK at 52.813, her cut over at 53.157). Else CUTASK's own position is used.
inline bool CutPullLink(double ask_ms, double begin_ms, double end_ms, bool on) {
    if (begin_ms <= 0 || ask_ms < begin_ms || ask_ms - begin_ms > 30000) return false;
    if (on) return true;
    return end_ms > 0 && ask_ms <= end_ms + 2000;
}
// After the placement: fired (a cutscene of this game's own began), back (none within fire_s, +kCutPullFarExtraMs for a far
// pull: Sam goes back where he was), or wait.
enum class PullWatch : std::uint8_t { wait, fired, back };
inline PullWatch CutPullWatch(double now, double placed_ms, int fire_s, double dist_m, bool local_cut_began) {
    if (local_cut_began) return PullWatch::fired;
    const double window = fire_s * 1000.0 + (dist_m > kCutPullFarM ? kCutPullFarExtraMs : 0);
    return now - placed_ms > window ? PullWatch::back : PullWatch::wait;
}
// The landing (the pull's and the cut follow's teleport, place mode at a known height): Sam within kCutPullLandDzM of it.
inline bool LandedOk(double target_z, double z) { return std::isfinite(z) && std::fabs(z - target_z) <= kCutPullLandDzM; }

// 3a (the guest): her mission's set of a demo's play fact while the host's plan for that network is open (received within
// cut_follow_stream_s, not started here yet) is made into that follow at once: no CUTASK (the host leads, his plan is here).
struct CutRelayMergeIn {
    bool plan = false;             // a plan of the host's was received (the newest)
    bool same_net = false;         // for the held set's network and play fact
    bool started = false;          // its follow already started here (its own fact set is the mod's)
    double plan_rx_ms = 0, now = 0;
    int stream_s = 15;             // cut_follow_stream_s
    bool plan_cut_on = false;      // 3b: the plan's cut still runs on the host (his CUT fresh with that number): no age limit
};
inline bool CutRelayMerge(const CutRelayMergeIn& in) {
    return in.plan && in.same_net && !in.started && (in.plan_cut_on || in.now - in.plan_rx_ms <= in.stream_s * 1000.0);
}

}  // namespace st::scenerules
