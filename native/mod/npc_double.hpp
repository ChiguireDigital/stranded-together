// Round 48 (M14 G129): NPC doubles (docs/coop-session.md "Partner activity, the tag's gates, lifts and doubles"). When a story
// NPC of the partner's chosen character (an in-engine scene's own Fragile, a hologram of Die-Hardman, ...) stands within 30 m
// of the partner body, the receiver shows the partner as the Bridges porter body instead, and goes back once none has been
// within 40 m for 5 s (presence_rules.hpp DoubleGuard). Only this game's view of the partner changes: nothing is sent, nothing
// is written to the game, no UI of the mod's.
//
// Game thread only (st::sync::Tick). The world walk reads the World's entity list (World::AddEntity byte-checked, as the
// hologram catalog's census; ReadProcessMemory only), once a second while a partner body is shown whose character is a story NPC.
#pragma once
#include <cstddef>

#include "body_table.hpp"
#include "config.hpp"
#include "game_api.hpp"

namespace st::npcdouble {

void Init(const Config& config) noexcept;
// Every tick. partner = the live partner real body (nullptr: none shown); chosen = the body the partner has without the guard.
void Tick(game::Entity* partner, const bodies::Body* chosen, double now_ms) noexcept;
// Every tick: an entity of the mod's own (the partner's hologram stand-in, refused ones too): never a double, nor its parts.
// Remembered until Forget. (A double must also be shown: entity flag 0x2.)
void NoteOurs(game::Entity* e) noexcept;
// A new world (the local player changed, a load): the remembered entities and the guard start over.
void Forget() noexcept;
// The guard is on (a double near the partner body).
bool Active() noexcept;
// The guard is on for this body's character (player_sync's RealBodyToShow then shows the porter body).
bool Guards(const bodies::Body* body) noexcept;
// Debug action npc_double (docs/debug-actions.md "Npc double"): 0 status; 1 <m> (hidden runs or dev tools on redirected saves)
// the next scans see a test double m metres from the partner body (-1 off); 2 one scan's near entities to the log.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::npcdouble
