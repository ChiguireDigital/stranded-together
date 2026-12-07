// Round 35: the puppet Higgs (docs/enemy-sync.md section 33 "Round 35: the puppet Higgs"). Probe 1: read-only tools that answer
// whether the cutscene body (body 12, demo_hgs_body_def_new) can show the host's Higgs (op 0). Build 1: the solo loopback puppet
// (ops 1, 3, 4): body 12 spawned hidden below his first place, placed on his SBS1 track, posed from his SBS1 pose through a
// kPuppet enemy pose slot, shown once slot, pose and place hold; fed in this build by this game's own Higgs through the SBS1
// codec (no link, no wire change, no Mode::puppet: phase 2). Off by default: nothing runs until boss_puppet 1. No story or
// mission tool is touched; the calls are the spawner's (BeginByPathGuid / SpawnPoll / SpawnTeardown), SetWorldTransform
// (game::TrySetTransform), SetVisible, Wake, the pose slot functions and the forced model update.
//
//   boss_puppet 0   (the host or solo; never on the guest) this world's Higgs from the boss census (boss_sync's published
//                   census; else enemy::NearestBoss, the same byte-checked registry walk), his entity +0xB8 through real_body's
//                   ModelOf rule (realbody::ReadModelJoints), compared with our Sam's 77-joint BE39C83F skeleton (the pure
//                   bpup::CompareJoints / ModelRefusal):
//                     "[bpup] his model: actor <id> entity <p> sm <p>: <n> joints, layout <hash>, names match|differ, order
//                      <diff_order> (<k> differ)"
//                     "[bpup] ground under him: <gap> m" (dev::GroundUnder, one ray down the static layer; else "n/a (<why>)")
//                     "[bpup] model check: fit for the puppet ..." or "[bpup] model check refused: <why>"
//                   Refusals: "[bpup] boss_puppet 0 refused: <why>" (the guest, no Higgs in the census, no model at +0xB8).
//   boss_puppet 1 <dx>  (solo only, hidden runs or dev_tools) the loopback on: every 100 ms this game's Higgs (enemy::NearestBoss
//                   once, then esync::BossIsRealized) encoded as the host's sender encodes an SBS1 (bossshare::EncodeLoopback: his
//                   place, flags, life and, from one borrowed capture slot, his pose), moved dx metres sideways of his facing,
//                   decoded and fed to the puppet's own input path. The puppet: the spawn-and-keep gate held 2 s (the stop kind
//                   none, Sam up, within 200 m; the link-only inputs clear), at most 3 spawns per area then 60 s, none after a
//                   holo Disable; CheckBody (pure bpup::CheckBody: not Humanoid, body 12's GUID, no AI components, 77 joints,
//                   BE39C83F, names match, order 0); the alive checks every tick (SpawnAlive, its vtable, +0xB8, the model's
//                   vtable and back pointer, the destroy guard's kWatchPuppet); the place guard; the pose at now - 150 ms
//                   (BlendJoints of the pair of his four newest poses that brackets it; a pose older than 500 ms hides it); the
//                   forced update only when the game stalled 100 ms, shown, Sam up.
//                     "[bpup] loopback on: Higgs <id> entity <p>, ..."
//                     "[bpup] puppet live: body 12 entity <p> (spawn <t> s)"
//                     "[bpup] puppet shown" / "[bpup] puppet hidden: <why>"
//                     "[bpup] puppet removed: <why> (...)" (no SBS1 10 s, Sam asleep 1 s, boss_puppet 3, an unload or area change:
//                      forgotten without game calls and kept as an orphan, the entity gone: the spawner released)
//                     "[bpup] orphan <p> still there after the load: hidden and torn down (...)" / "[bpup] orphan <p> dropped: ..."
//                     "[bpup] puppet off: <why>" (a fault in a puppet path: no puppet call any more this session, entity leaked)
//   boss_puppet 3   the loopback off and the puppet removed ("[bpup] puppet removed: boss_puppet 3 (...)").
//   boss_puppet 4   one status line: "[bpup] status: state <s> visible <0|1> applies <n> place err <m> m (sets <n>, jumps <n>)
//                   pose slot <k> pushes <n> forced <n> game-drove <n> faults <n> absorbed <n>" (place err: the mean step from
//                   where it was set to where the next tick found it), then the loopback's counts and its lag err (the mean
//                   distance, while shown, from the set place to his live place moved the offset).
//   boss_puppet 2 <attack> [n]  (phase 3; the guest only, puppet live and shown, hidden runs or dev_tools) n test hits (default 1,
//                   at most 20, one per 400 ms) on the host's Higgs at the puppet's chest (its rendered root + 1.2 m), kind 4 (the
//                   host's tools needed): the same send as her real punches (bossshare::SendPuppetHit). Lines:
//                     "[bpup] hits test: <n> hit(s) of attack 0x<a> at the puppet's chest" / "[bpup] hits test <i>/<n>: ..."
//
// Phase 2 (the guest, boss_puppet_classes=higgs on both games; off by default): the puppet over the link. Her show capability goes
// into BST1 byte 18 (ShowMask: the class configured, the spawner and the pose functions usable, body 12 not refused in this area;
// up after 2 s stable, held up while a puppet exists); with the host's byte 18 the pair's mode is puppet (boss::Decide). In puppet
// mode the host's real SBS1 frames feed the same input path as the loopback (FeedLinkSbs: only his boss the view names, of its
// class), and the spawn-and-keep gate adds the link inputs (her area is the host's, not held behind the host's cutscene, her own
// census has no Higgs). Her census gaining a Higgs removes the puppet at once; the mode not puppet for 2 s removes it. The host's
// kSbsHidden while his player is down hides it ("host down"). The life line "<host>'s Higgs: N%" ("down" with his phase-2 latch)
// goes through the banner's notice at most once a second on a 1 % change:
//                     "[bpup] link: puppet mode on for <host's id> (...)" / "[bpup] link: puppet mode off (...)"
//                     "[bpup] life line: <text>"
// No story or mission call, on either game.
//
// Phase 3 (the guest, boss_puppet_hits=1, the default, with higgs in boss_puppet_classes): her hits on the puppet. enemy_phit's
// sphere / capsule detours (put in at start-up) test her own Sam's melee queries against the puppet's capsule (bpup::kHitRadiusM x
// kHitHeightM at its rendered root) while it is shown within 30 m (armed: ephit::SetPuppetTarget each tick). The tick drains them:
// one hit per attack within 300 ms (phrules::PhitDedupe), each one BHT1 to the host (bossshare::SendPuppetHit, kind 2 OnHit, the
// contact point from the puppet's root), which applies it on his Higgs through his own path. A result that landed adds " - hit"
// to the life line for 1.5 s (OnHitResult). Lines:
//                     "[bpup] hits armed (the puppet <d> m away)" / "[bpup] hits disarmed: <why>"
//                     "[bpup] her hit on the puppet: attack 0x<a> (<sphere|capsule> r <r>, gap <g> m): sent|NOT sent"
//                     "[bpup] her swing missed the puppet: attack 0x<a> (<sphere|capsule> r <r>, gap <g> m)"
//
// Round 47 (M13 G109, the story fight; docs/enemy-sync.md section 33 "Round 47: the story fight"): no phase hides the puppet (his
// phase 3 is one update of a reset, bpup::PhaseName); the tar mirror (boss_puppet_tar=1: while his phase is 2, the tar phase, a
// tar disc of boss_puppet_tar_m at his place in her world through bt_tar's boss source, bt::tar::BossTar, and its gate); the
// fistfight pair (his HiggsFight bit in his BST1: the puppet stays shown beside his body through her hold behind his cutscene; her
// hits not armed unless boss_puppet_fight_hits=1). Lines: "[bpup] his phase <a> -> <b> (change #n): the puppet stays shown|hidden:
// <why>", "[bpup] tar mirror on|off (#n): ...", "[bpup] fistfight on|over (#n): ...", and boss_puppet 4's "[bpup]   story fight: ...".
//   boss_puppet 5 <phase> <fight>  (the guest, hidden runs only) what her puppet reads as his phase (0..3, 9 his own) and his
//                   HiggsFight bit (0 / 1, 9 his own): a test of these rules with his real frames ("[bpup] boss_puppet 5: ...").
#pragma once

#include <cstddef>
#include <cstdint>

#include "boss_share_rules.hpp"
#include "config.hpp"
#include "game_api.hpp"

namespace st::bpuppet {

// Bootstrap thread (dllmain): the role and the tools gate. Nothing is hooked or byte-checked here (the destroy guard is installed
// when a puppet goes live; every other call reuses byte-checked modules).
void Install(const Config& cfg) noexcept;
// Game thread, every frame after bossshare::Tick: the loopback's frames and the puppet's life. Nothing until boss_puppet 1.
void Tick(double now_ms, game::Entity* local, bool local_active) noexcept;
// After a fault in the mod's tick (dllmain's guarded stops): nothing more this session. A fault inside a puppet tick or op:
// forgotten without game calls; a fault elsewhere: left for AfterStop.
void EmergencyStop() noexcept;
// Game thread, every frame after a whole-mod stop (dllmain): once the game is up (no unload, area change or cutscene) and the
// alive checks hold, the puppet EmergencyStop left is hidden and torn down; else forgotten. Once.
void AfterStop() noexcept;
// Game thread (debug action boss_puppet): v[0] the op. False (msg) when refused.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Phase 2, game thread. FeedLinkSbs (boss_share's DrainSbs on the guest, every decoded SBS1, its pose bytes still valid): fed to
// the puppet only in puppet mode and from the view's host boss (bpup::PuppetFeedOk). ShowMask: BST1 byte 18 on the guest (0 on
// the host and solo; Tick steps it).
void FeedLinkSbs(const bshare::Sbs& s, double now_ms) noexcept;
std::uint8_t ShowMask() noexcept;
// Phase 2, game thread (boss_sync's banner): true while puppet mode is on here and the host's SBS1 for the view's Higgs came within
// 1 s (the life line can speak); false: boss_sync's own "<host>'s Higgs: N%" banner shows instead.
bool FeedLive(double now_ms) noexcept;
// Phase 2, game thread (scene_sync's section banner): the newest life line ("<host>'s Higgs: N%") while FeedLive. The host's
// "<host> is in a boss battle" moment banner holds the banner slot for the whole fight, so the vehicle notice behind it never
// showed (run 20261129-193145): in puppet mode the moment banner shows this text instead.
bool LifeText(double now_ms, char* out, std::size_t cap) noexcept;
// Phase 3, game thread (boss_share's GuestResult): the host's result for one of her puppet hits; landed (applied or no change)
// turns the life line's hit marker on.
void OnHitResult(bool landed, double now_ms) noexcept;

}  // namespace st::bpuppet
