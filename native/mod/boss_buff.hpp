// Round 34 G (docs/enemy-sync.md "Bosses (round 34)"): the boss health buff, x boss_health_mult health = x 1/mult damage on the
// authoritative copy while both players can damage it.
//
// Two MinHook detours, installed at start-up (host or guest, or a hidden run; boss_buff=1), each prologue byte-checked first (a
// mismatch: "[enemy] boss buff OFF for <class>: byte check FAILED: <site>", that class passes through):
//   Cliff   the damage applier 0x142FB6FB0 (DSCliffDamageComponent, its queue entry): entry floats +0, +4, +8 scaled before the
//           original runs (it takes max(+0, +8) off the actor's endurance +0x168, +8 off +0x164 and, through 0x142FE9C10, +0
//           x a coefficient off the life +0x160 [D, round 35]); the boss is comp+0x60's actor.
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
// Round 35 review fix: the class's applier detour still skips her frozen copy (hooked, no fault in the mirror check itself). The
// skip runs even after the buff stopped (a fault elsewhere); boss_share releases a frozen copy once this is false.
bool MirrorSkipOk(int cls) noexcept;

// Round 35 S1 (boss_share.cpp; docs/enemy-sync.md "Round 35 S1: shared Cliff"), read by the Cliff applier detour (lock-free):
// The guest's frozen Cliff copy (its actor; 0 none): no entry the applier is handed for it is applied (the original is not called:
// its life function would run his phase / escape test on a life we write; his life is the host's; "[boss] her local damage on the
// mirror not applied (n)").
void SetMirrorActor(std::uintptr_t actor) noexcept;
// Round 35 S2: the same for her frozen Higgs copy, read by the Higgs applier detour (0x142FEA2E0): its entity ([comp+0x48]) or its
// actor id ([comp+0x48]+0x314); entity 0: none. Counted with the Cliff's in MirrorZeroed (the same log line).
void SetMirrorHiggs(std::uintptr_t entity, std::uint32_t id) noexcept;
unsigned MirrorZeroed() noexcept;
// The host, boss_hits_lethal=0: one guard per relayed hit (up to 8): until that hit's entry of `attack` on `actor` reaches the
// applier (and the rest of that queue flush, 2 ms; an entry the handler merged into counts) or `ms` pass, such entries are capped
// after the scale so his life stays >= 1 (bshare::LethalRoom; "[boss] lethal guard: ..."). Returns its token (0 none);
// DropLethalGuard(token) removes it (the apply did not deliver). actor 0 or ms 0: every guard off.
std::uint32_t SetLethalGuard(std::uintptr_t actor, std::uint16_t attack, unsigned ms) noexcept;
void DropLethalGuard(std::uint32_t token) noexcept;
unsigned LethalCapped() noexcept;

}  // namespace st::bossbuff
