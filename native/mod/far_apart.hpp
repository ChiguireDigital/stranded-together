// Round 41 (M7 G61, docs/coop-session.md "Far apart"): the players far apart, native only.
//
// The guest of a host_save=1 session (far_notice=1, the default) is told in her game's own info log when the host is so far that
// his enemies and vehicles are no longer shared with her: beyond enemy_mirror_radius + 100 m (350 m by default) for 5 s, "<host>
// is far away: enemies and vehicles are not shared", or in another open region for 20 s (the region follow, when on, lands her
// there first), "<host> is in the West: enemies and vehicles are not shared"; and when he is back within enemy_mirror_radius for
// 1 s, "<host> is back in range: enemies and vehicles are shared again". The same line is not posted again within 2 min; 'back'
// only follows a posted far line. No banner, no overlay (the user's native-UI rule); the distance is the name tag's.
//
// On every return the shared vehicles ask the host for his table at once (vshare::Regroup: a vehicle he moved while she was far
// is re-placed onto his spot by the next binding, not up to 30 s later), and 5 s after it one line logs the enemy mirrors and the
// vehicle binding ("[far] guest: 5 s after back in range: ..."). The enemy mirrors need nothing: the host's frames resume within
// her radius and the mirrors enter as they always do.
//
// The host gets no line (his enemies and vehicles are his own whatever her distance; he has no AREA of hers): logged once.
// Pure part: far_rules.hpp (tests/far_rules_tests.cpp). No game call of its own: reads through game_api / sync / scene.
#pragma once
#include <cstddef>

#include "config.hpp"
#include "game_api.hpp"

namespace st::farapart {

// Bootstrap thread (dllmain): the role, the switch and the mirror radius; one log line.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp, after scene::Tick): the 1 Hz step on the guest.
void Tick(double now_ms, game::Entity* local) noexcept;
// Debug action "far_apart" (debug_actions.cpp; game thread): 0 the state in the log.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::farapart
