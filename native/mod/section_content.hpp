// Round 47 (M13 G112 + G113, docs/coop-session.md "Story content and rematches"): the story content beyond the follow and the DC
// rematches for two games. The pure part is content_rules.hpp, unit-tested in tests/content_rules_tests.cpp.
//
//  * The watch (both games, read only; section_content=1, default): the catalogued missions (Heartman's lab m510, the tar belt m590,
//    the last order m660, the Ruined Factory m800 / m810 / m820, the DC rematches 20xxx / 25xxx) in the host's orders in progress:
//    on the host his own story probe (story::ReadNow), on the guest his ORD1 (orders::HostOrders). Each start and end is one
//    "[content] ..." line with the item's row and, a rematch, its co-op path from this game's session.ini (contentrules::ProfileOf:
//    the shared Cliff, the puppet Higgs, the catcher link and its puppet, the Titan link, or his world only). A host_save=1 guest also
//    gets one line in her game's own info log when he starts one (nativeui::Post; the user's native-UI rule: no banner, no box).
//  * The post-game return (the host, postgame_follow=1, default): his staff roll (EndingStaffRoll, gs bit 52) seen and ended, then
//    the first 5 s out of the private room, cutscenes and loads: coop_session arms his story follow whatever the story and (with
//    story_follow_quicksave=1) asks his game for its own autosave (coop::HostPostGameReturn), so the guest's story follow lands her in
//    his post-game world. Nothing is written by the mod; his game decides, writes and may refuse its save.
// No ds.exe call or hook of its own (the reads go through story_state, order_relay and game_actions, byte-checked there). Neither
// save changes through this module.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::content {

// Bootstrap thread (dllmain, after the config): the role and the switches. Logged either way.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp, after orders::Tick).
void Tick(double now_ms) noexcept;
// Any thread: the game-state bits the test stand-in adds on the host (section_content 2 1: EndingStaffRoll), 0 when none. The host's
// follow save (coop_session) ORs them into its safe-point read, so the stand-in holds it as the real staff roll would.
std::uint64_t TestGs() noexcept;
// Debug action "section_content" (debug_actions.cpp; game thread): 0 the status line (the watch, the post-game state, counters);
// 1 <id> one mission id's catalogue row and its co-op path here; 2 <0|1> the host, hidden runs or dev tools on redirected saves: a
// stand-in staff roll on / off (only this module's watch and the follow save's safe point see it; nothing in the game changes).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::content
