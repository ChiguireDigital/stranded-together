// Round 34 F (docs/enemy-sync.md "Bosses (round 34)"): boss sync. Read only on the game: nothing is written to either world, no
// game function is called, nothing reaches a game server; NotifyBeatBoss / NotifyBossBattle and the game state bits 15 / 16 are
// never relayed into the guest's world (BST1 carries the host's bits for the logs only).
//
//   census   game thread, 1 Hz, both games (host, guest, or a hidden run): the Cliff and Higgs actors anywhere in this world
//            (enemy::BossActors: the census's byte-checked registry walk, a full walk every 5 s in a section or while a boss is
//            known, every 30 s otherwise; the kept actors read again in between). "[boss] census (<role>): <list>" on a change of
//            the bosses, their life or phase. Cliff's life is +0x160 (round 35: ForceReset fills it from his DSCliffConfig +0x20,
//            0x142FE9C10 takes the hits off it, death at 0 [D]; +0x168 is his endurance); its max is that config's +0x20 (14000
//            at WW1) when read, else the highest value seen (boss::LifeOf); all three meters are in the line.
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
// Round 35 S1 (boss_share.cpp), game thread: the Cliff pair as boss_sync saw it at its last 1 Hz step. have: a Cliff in both
// censuses, paired; shared: its mode shared now (both games capable, not forced local). our_id / actor / entity: this game's
// Cliff (the census'; re-check before use); peer_*: the partner's (its BST1). why: the capability's reason text.
struct ShareView {
    int cls = 1;  // round 35 S2: boss::Class of the pair (1 cliff, 2 higgs)
    bool have = false, shared = false, host_side = true;
    bool puppet = false;  // round 35 puppet phase 2: Mode::puppet (her world has none; the host feeds her puppet: host our_id his, guest peer_id his)
    std::uint32_t our_id = 0, peer_id = 0;
    std::uintptr_t actor = 0, entity = 0;
    double peer_pos[3] = {};
    bool peer_pos_ok = false;
    // Round 47 (M13 G109): the partner's DSGameState bits on its newest BST1 entry for peer_id (boss::kGs*: the host's HiggsFight
    // 8 is his fistfight); for the guest's puppet only (the logs and her puppet's show rule: nothing is set in her world).
    std::uint8_t peer_gs = 0;
    bool peer_gs_ok = false;
    int area = -1;
    bool same_area = false;
    double at_ms = 0;
};
bool CliffShare(ShareView* out, const char** why) noexcept;
// Round 35 puppet probe 1 (docs/enemy-sync.md section 33; shot_sync's boss-round diag, boss_probe's zero amount, boss_puppet 0):
// this game's own census bosses as its last 1 Hz step published them, lock free (atomics only: any thread, a hook included; no
// lock, no game read). Empty with boss sync off, before the first census, or with the world not ready. A slot's entity and its
// id / class are two atomics (a census step between the two reads can pair them wrongly once: log-only and test-only users).
// BossOfEntity: `entity` is one of them (its actor id, masked 0x1FFFFF, and boss::Class out). BossOfActor: the same by actor id
// (cls 0 any). AnyBoss: the first of class cls (0 any) with its id and entity.
bool BossOfEntity(std::uintptr_t entity, std::uint32_t* id, int* cls) noexcept;
bool BossOfActor(std::uint32_t id, int cls) noexcept;
bool AnyBoss(int cls, std::uint32_t* id, std::uintptr_t* entity) noexcept;
// Round 35 S2: the same for any shareable class (bshare::ProfileOf; CliffShare is ClassShare(1, ...)).
bool ClassShare(int cls, ShareView* out, const char** why) noexcept;
// Round 35, game thread (scene_sync's boss-battle banner): the guest, the host's newest BST1 fresh, and one of his bosses is in a
// synced fight with her (B::SyncedFight: shared with both in the same area, or puppet with bpuppet::FeedLive). False on the host
// and solo.
bool GuestInSyncedFight(double now_ms) noexcept;
// Bootstrap thread, after MH_Initialize (dllmain): the buff's byte checks and detours (boss_buff.hpp), the one "[boss] sync"
// line. Nothing for role none, or role solo outside a hidden run.
void Install(const Config&) noexcept;
// Round 47 (M13 G106, design35b S3-0): this game's census lists its catcher records and takes the partner's in BST1 (boss sync on,
// boss_link_census=1): the scene CAPS say kCap2LinkCensus only then. Any thread (set once at Install).
bool TakesLinkCensus() noexcept;
// Game thread, every frame (player_sync's tick): the 1 Hz census, BST1 in and out, the modes, the banner, the buff's scales.
void Tick(double now_ms) noexcept;

}  // namespace st::bosssync
