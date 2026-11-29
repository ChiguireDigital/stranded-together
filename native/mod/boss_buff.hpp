// Round 34 G (docs/enemy-sync.md "Bosses (round 34)"): the boss health buff, x boss_health_mult health = x 1/mult damage on the
// authoritative copy while both players can damage it.
//
// Two MinHook detours, installed at start-up (host or guest, or a hidden run; boss_buff=1), each prologue byte-checked first (a
// mismatch: "[enemy] boss buff OFF for <class>: byte check FAILED: <site>", that class passes through):
//   Cliff   the damage applier 0x142FB6FB0 (DSCliffDamageComponent, its queue entry): entry floats +0, +4, +8 scaled before the
//           original runs (it takes max(+0, +8) off the actor's life +0x168 and +8 off +0x164 [D]); the boss is comp+0x60's actor.
//   Higgs   the damage applier 0x142FEA2E0 (DSHiggsDamageComponent, its entry): +0x40 scaled (taken off the actor's +0x158 [D]); the
//           boss is the actor id at [comp+0x48]+0x314.
// Titan and Warrior hooks are not installed this round. Each value is scaled only when finite and 0 < v < 9999 (the kill
// sentinels stay, boss::ScaleValue), once per applier call (boss::Reentry). The scale per boss comes from boss_sync's tick
// (boss::Scale: boss_buff, the class in boss_buff_classes, this game authoritative, a partner present, boss_buff_when); a hook
// reads it lock-free (a seqlock; a torn read gives 1.0). A fault inside the hook's own work is caught (SEH), logged, and the buff
// stops (the detours pass through).
#pragma once

#include <cstdint>

#include "config.hpp"

namespace st::bossbuff {

// Bootstrap thread (bosssync::Install): the byte checks and the detours.
void Install(const Config& cfg) noexcept;
// One boss's scale as boss_sync decided it this tick (game thread).
struct Target {
    std::uint32_t id = 0;
    int cls = 0;              // boss::Class
    double scale = 1.0;       // boss::Scale
    const char* mode = "none";
    bool authoritative = false, partner = false, test_partner = false;
};
// Game thread, 1 Hz (bosssync::Tick): the scales the hooks use from now on, and their lines ("[enemy] boss buff: scale ...").
void Update(const Target* t, unsigned n) noexcept;
// Game thread, every frame (bosssync::Tick): the hooks' deferred lines and the 10 s summary.
void Tick(double now_ms) noexcept;
// The class's applier is detoured and the buff not stopped.
bool Hooked(int cls) noexcept;

}  // namespace st::bossbuff
