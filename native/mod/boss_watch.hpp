// Round 34 H (docs/enemy-sync.md "Sections (round 34)"): the boss watchdog and its fallbacks. Game thread, 1 Hz, both games of a
// running session (role host or guest), only while this game is in a linear section (enemy_sync's section awareness) or a boss
// is known (boss_sync's census); otherwise every watch starts again.
//
//   watches  one boss::Watch per mirror (esync::MirrorAges: B1 statue; the guest's HIT / HITRES events, ecombat::DrainHitEvents:
//            B3 hits lost) and per boss (bosssync::Snapshot: B2 two bosses, B4 host stall, B5 divergence). A cutscene here or on
//            the partner, its 2 s tail and a world not ready suppress everything (boss::Watch).
//   logs     "[enemy] boss watch on: id <id> <class> at (x, y, z), authority <mode>, partner <m> m" once per boss;
//            "[enemy] boss watch: <BROKEN|warning|note> <B1 statue|...> id <id> (<evidence>)" on each verdict's rising edge.
//   fallback boss::Escalation: F1 (B1) the mirror released now (boss_watch=1); F2 (a BROKEN B2, B3) that id local until the next
//            section edge (bosssync::ForceLocal for a boss, esync::SectionLocal) and F3 (F2 twice in a section, or a watchdog
//            FAULT) enemy sync off for the section with the banner, both only with boss_fallback=1. The next section edge
//            (GetSectionEvents' edges, which move on the host only, plus this game's own area changes: on the guest her own area
//            changes alone) ends them: "[enemy] boss fallback ended: ...". After a FAULT only the edge check still runs.
// Nothing calls a game function here; no game address. Never touched: the host's mission, saves, the game state bits.
#pragma once

#include "config.hpp"

namespace st::bosswatch {

// Bootstrap thread (dllmain, after bosssync::Install): the keys; the one "[enemy] boss watch" line.
void Install(const Config& cfg) noexcept;
// Game thread, every frame (player_sync's tick, after bosssync::Tick): the 1 Hz step. SEH-guarded: a fault stops the watch
// (F3 first when boss_fallback=1; the next section edge still ends it).
void Tick(double now_ms) noexcept;
// Game thread: until when F3's banner holds the co-op notice slot (0: never shown); boss_sync's banner waits for it.
double BannerUntil() noexcept;

}  // namespace st::bosswatch
