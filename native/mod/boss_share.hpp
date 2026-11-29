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

namespace st::bossshare {

void Install(const Config& cfg) noexcept;  // bootstrap, after bosssync::Install: the keys, the byte checks
void Tick(double now_ms) noexcept;         // every frame, after bosssync::Tick
void EmergencyStop() noexcept;             // her copy given back where it is safe, nothing sent or applied any more
void AfterStop() noexcept;                 // game thread, every frame after the stop: a release left pending (a cutscene, not
                                           // realized) posted once it is safe, else dropped (the actor gone, 2 min, a fault)

// boss_sync's capability inputs: boss_share (and boss_sync) on in a linked session; this game's own checks passed (and no hold-off
// after a give-up). ChecksOk(cls): for that boss::Class (1 cliff, 2 higgs). AdvertiseFlag: BST1's flag for this game (0 unless
// a class is shared and both are true); AdvertiseMask: BST1 byte 7, the classes this game can share (bshare::AdvertiseMask).
bool ShareOn() noexcept;
bool ChecksOk(int cls = 1) noexcept;
std::uint8_t AdvertiseFlag() noexcept;
std::uint8_t AdvertiseMask() noexcept;

// boss_watch: the shared Cliff counts as mirrored (the guest: her frozen copy, its newest SBS1's age; the host: its sender, the
// last send's age). ReleaseId (F1): her copy of `id` given back (true: it was frozen).
bool MirrorWatch(std::uint32_t* id, double* age_ms) noexcept;
bool ReleaseId(std::uint32_t id, const char* why) noexcept;

// Debug actions (hidden runs or dev_tools): boss_hit <attack | 0> [count] [class] (the host or solo: credited hits on its Cliff,
// or Higgs with class 2, with the host's apply; attack 0: the profile's test attack), boss_hit_send <attack> [count] (the guest: test hits at her frozen copy's chest, relayed as BHT1), boss_share
// (one status line).
bool HitTest(const double (&v)[3], char* msg, std::size_t cap) noexcept;
bool HitSend(const double (&v)[3], char* msg, std::size_t cap) noexcept;
bool Status(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::bossshare
