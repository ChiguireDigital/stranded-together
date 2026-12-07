// Round 35 S1 (docs/enemy-sync.md "Round 35 S1: shared Cliff"): the shared Cliff. In a two-game session where Cliff is in both
// worlds, his class in boss_shared_classes and both games capable (bshare::Capability, BST1 kBstShareReady / kBstShareHost), he is
// ONE boss, the host's:
//   the host     sends SBS1 at 10 Hz (place, yaw, velocity, life, max, stamina, +0x1F8, state, phase, and his pose from one
//                borrowed enemy pose slot when free) on the unreliable combat frame kind 5, and applies the guest's relayed hits
//                (BHT1, reliable, channel 6) on his Cliff with the HIT apply's direct path (ecombat::BossApply; the credit stamp),
//                gated (bshare::HitGate), lethal per boss_hits_lethal, the result sent back
//   the guest    freezes her copy (MsgGameActorSequenceOccupied{1}, +0x1F8 bit 14 read back), places it on the host's SBS1 track
//                (his vt+0x10 + Entity_ExportedSetWorldTransform within 2 m, the actor teleport beyond), applies his pose, writes his
//                life (clamped to [1, max]) into her copy and posts the HUD gauge when its int value changes; her hits on the copy
//                are dropped at OnHit and relayed (ecombat::SetBossMirror), her other damage on it not applied (bossbuff::SetMirrorActor)
// Anything missing or failing gives back her copy (Occupied{0}) and the pair is local (round 34: each game its own Cliff).
// Round 35 S2 (docs/enemy-sync.md section 32): table-driven, one bshare::Profile per shareable class (boss_share_rules.hpp); Cliff
// as above, Higgs the second mirror profile, opt-in only (boss_shared_classes=higgs; the default is empty): his Occupied bit
// +0x150 0x20, life +0x158, max by his phase, the phases 0..2 held (3 and a change mid-fight give her copy back), the hidden follow,
// her copy shown after a release that left it hidden (X7), her local damage on it skipped (bossbuff::SetMirrorHiggs, X8). One pair
// is shared at a time. The other bosses are not shared. Game thread except where noted.
#pragma once

#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::ecombat {
struct BossHit;
}

namespace st::bossshare {

void PreHookChecks() noexcept;  // bootstrap, before wshare::Install: the gauge sites another module hooks (round 39 G49 hooks the post)
void Install(const Config& cfg) noexcept;  // bootstrap, after bosssync::Install: the keys, the byte checks
void Tick(double now_ms) noexcept;         // every frame, after bosssync::Tick
void EmergencyStop() noexcept;             // her copy given back where it is safe, nothing sent or applied any more
void AfterStop() noexcept;                 // game thread, every frame after the stop: a release left pending (a cutscene, not
                                           // realized) posted once it is safe, else dropped (the actor gone, 2 min, a fault)

// boss_sync's capability inputs: boss_share (and boss_sync) on in a linked session; this game's own checks passed (and no hold-off
// after a give-up). ChecksOk(cls): for that boss::Class (1 cliff, 2 higgs). AdvertiseFlag: BST1's flag for this game (0 unless
// a class is shared and both are true); AdvertiseMask: BST1 byte 7, the classes this game can share (bshare::AdvertiseMask).
bool ShareOn() noexcept;
// Round 35 puppet phase 2 (docs/enemy-sync.md section 33 "Phase 2"): the host's puppet capability, BST1 byte 18 (bit n = boss::Class
// n): higgs while it is in boss_puppet_classes, boss_share is on, no hold-off and his reads' byte checks passed (can feed); 0 on the
// guest and solo. The host then sends SBS1 for a puppet view (Mode::puppet) as for a shared one, with kSbsHidden while his player
// is down. Phase 3 (boss_puppet_hits=1): her hits on the puppet (BHT1 for his id) are taken as on a shared copy; with 0 they
// stay refused (not_shared).
std::uint8_t PuppetFeedMask() noexcept;
// The guest's side (review fix): her SBS1 drain hands frames to bpuppet::FeedLinkSbs (boss_puppet_classes=higgs with boss_share on,
// not stopped). False: nothing would ever feed her puppet, so her show capability (BST1 byte 18) stays 0.
bool PuppetDrainOn() noexcept;
// Round 35 puppet phase 3 (the guest; boss_puppet's tick): one of her hits on the puppet sent to the host as BHT1 for his Higgs
// host_id (the 20 m clamp measured from the puppet's rendered root; his allow-list refuses the rest, one line). Only in puppet
// mode with his id the view's, boss_puppet_hits=1, not stopped. test: kind 4 (boss_puppet 2; the host's tools needed). True: sent.
bool SendPuppetHit(const ecombat::BossHit& c, const double (&root)[3], std::uint32_t host_id, bool test) noexcept;
bool ChecksOk(int cls = 1) noexcept;
std::uint8_t AdvertiseFlag() noexcept;
std::uint8_t AdvertiseMask() noexcept;

// boss_watch: the shared Cliff counts as mirrored (the guest: her frozen copy, its newest SBS1's age, 0 in a defeat hold (round 47:
// held on purpose after his frames stop); the host: its sender, the last send's age). ReleaseId (F1): her copy of `id` given back
// (true: it was frozen).
bool MirrorWatch(std::uint32_t* id, double* age_ms) noexcept;
bool ReleaseId(std::uint32_t id, const char* why) noexcept;

// Debug actions (hidden runs, or dev_tools on a sandboxed save: round 47, dev::RealSaveRefusal): boss_hit <attack | 0> [count] [class]
// (the host or solo: credited hits on its Cliff, or Higgs with class 2, with the host's apply; attack 0: the profile's test attack),
// boss_hit_send <attack> [count] [amount] (the guest: test hits at her frozen copy's chest, relayed as BHT1; round 47: the amount, at
// most 500), boss_share (one status line).
bool HitTest(const double (&v)[3], char* msg, std::size_t cap) noexcept;
bool HitSend(const double (&v)[3], char* msg, std::size_t cap) noexcept;
bool Status(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// Round 35 puppet Build 1 (boss_puppet 1, the solo loopback; docs/enemy-sync.md section 33): one SBS1 of this game's boss as the
// host's sender builds it (the same code, EncodeHostSbs: his flags, place, velocity, life, max, stamina and, from `slot`'s newest
// capture, his pose), into out. 0 when his reads fail or nothing encodes. Game thread, after Tick (now_ms the same frame's clock).
struct LoopFeed {
    int cls = 2;                    // boss::Class (2 Higgs)
    std::uint32_t id = 0, seq = 0;  // his actor id; the last seq built
    std::uintptr_t actor = 0, entity = 0;
    int slot = -1;                  // his capture slot (esync::BorrowBossSlot(sm, true)); -1: frames without his pose
    std::uint32_t pose_seq = 0;     // the encoder's state: the last capture sent, the last place (the velocity)
    double last_pos[3] = {};
    double last_pos_ms = -1;
};
std::size_t EncodeLoopback(LoopFeed& f, double now_ms, std::uint8_t* out, std::size_t cap) noexcept;

}  // namespace st::bossshare
