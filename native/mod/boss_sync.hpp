// Round 34 F (docs/enemy-sync.md "Bosses (round 34)"): boss sync. Read only on the game: nothing is written to either world, no
// game function is called, nothing reaches a game server; NotifyBeatBoss / NotifyBossBattle and the game state bits 15 / 16 are
// never relayed into the guest's world (BST1 carries the host's bits for the logs only).
//
//   census   game thread, 1 Hz, both games (host, guest, or a hidden run): the Cliff and Higgs actors anywhere in this world
//            (enemy::BossActors: the census's byte-checked registry walk, a full walk every 5 s in a section or while a boss is
//            known, every 30 s otherwise; the kept actors read again in between). "[boss] census (<role>): <list>" on a change of
//            the bosses, their life or phase. Cliff's life is +0x168 (the applier takes the damage off it [D]); its max is the
//            highest value seen (1000 in runs 20261128-21xxxx); all three meters are in the line.
//   BST1     channel 6 (after the partner's SEH1 beacon): this game's census every 1 s while it sees a boss, else the header alone
//            (n 0: its area, its world ready) every 5 s. Received: "[boss] status from host|guest: <class> id <id> health <h>/<max>
//            phase <p>" on a change or every 10 s.
//   modes    per boss, both games the same rule (boss::HostMode / GuestMode over the two censuses, boss_shared_classes, ForceLocal):
//            "[boss] mode <mode> id <id> <class> (host <id|none>, guest <id|none>)" on a change. The peer's census is the newest
//            BST1 under 12 s old (older: none).
//   banner   the guest, boss_status_banner=1: the host's boss health while it is local or host_only, "<host>'s Cliff: 80%" in the
//            co-op banner (coop::SetVehicleNotice, info) at most every 20 s and on big changes (boss::BannerGate); never while
//            the watchdog's F3 banner is up (bosswatch::BannerUntil).
//   buff     boss_buff.hpp: each boss's scale (boss::Scale) is handed to the applier detours every tick.
#pragma once

#include <cstdint>

#include "config.hpp"

namespace st::bosssync {

// One boss as this game knows it: our own census (host_side: we are the host, or solo) and the partner's newest BST1 (host_side:
// the partner is the host). cls is boss::Class (1 Cliff, 2 Higgs); health / max -1 unknown; phase -1 unknown.
struct BossSeen {
    int cls;
    std::uint32_t id;
    float pos[3];
    float health, max;
    int phase;
    bool host_side;
};
// Game thread. Up to cap entries, both worlds; the count.
int Snapshot(BossSeen* out, int cap) noexcept;
// The mode of a boss id (either world's): "shared", "host_only", "local" or "none" (unknown ids too). Game thread.
const char* ModeName(std::uint32_t id) noexcept;
// Game thread (the watchdog's both_ready): this game's world ready (coop::WorldReady with the co-op session, else the local player
// has a transform) and the partner's: its newest BST1 under 12 s old (sent only from a ready world), or, before any BST1 or with
// boss sync off here, its SEH1 beacon under 20 s old.
bool BothWorldsReady(double now_ms) noexcept;
// Game thread: the partner's area from its newest BST1 under 12 s old (sent at once on each area change); false unknown.
bool PartnerArea(double now_ms, std::uint16_t* area) noexcept;
// Pins boss `id` to local until the next section edge (this game's area changes): mirroring / relay for it stop, the buff's
// scale for it drops to 1.0 under boss_buff_when=1. Game thread; logged once per id.
void ForceLocal(std::uint32_t id) noexcept;
// Bootstrap thread, after MH_Initialize (dllmain): the buff's byte checks and detours (boss_buff.hpp), the one "[boss] sync"
// line. Nothing for role none, or role solo outside a hidden run.
void Install(const Config&) noexcept;
// Game thread, every frame (player_sync's tick): the 1 Hz census, BST1 in and out, the modes, the banner, the buff's scales.
void Tick(double now_ms) noexcept;

}  // namespace st::bosssync
