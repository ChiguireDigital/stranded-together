// Story jump tools (docs/dev-tools.md "Story jump tools"): jumps inside one loaded world for story-sync testing, all on a
// sandboxed save only (storyrules::DecideJump): save here as a new story point, jump to another area (WW1, WW2, Vietnam,
// the Beach, ...) and back, log / go to / start an order (and, lab tier, complete or fail it), set the episode, the census
// of the loaded demo scenes and play one, play a movie of ds/movies/movie_list.
//
// Threads: Tick and Command on the game thread (story::Tick, the debug actions); GetView on any thread. Every game address
// is byte-checked on the first use (kSites in story_jump.cpp); a failed check turns only its tool off, with one log line
// ("[story] jump byte check FAILED: <site>") and the reason on the page. Every game call is SEH-wrapped (seh_guard is in
// first) and made behind the world gate after every pointer was checked.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "story_rules.hpp"

namespace st::storyjump {

// Bootstrap thread: story_lab (session.ini, default 0) for the lab tier outside hidden runs. No hooks.
void Install(const Config& cfg) noexcept;
// story::Tick (game thread, every tick while the dev tools are on): the byte checks (once), the pending saves / jumps /
// orders / cutscenes / movies, the page's view (2 Hz).
void Tick(double now_ms, const devrules::Session& session) noexcept;

// The debug actions (docs/debug-actions.md "Story tools"):
//   story_save    [type]   1 manual (default) / 4 autosave: a save of this world now, once it stands 3 s
//   story_area    area     jump to that area at its own start; -1 back to the area and pose before the jump; -2 log
//   story_order   op N     0 log Order N, 5 go to its order point, 1 start; lab: 2 [N] complete the running one, 4 N fail
//   story_episode E        SetEpisode(E) (facts only)
//   story_cut     op row   0 census of the loaded scenes, 1 row play demo scene `row`, 2 stop it, 3 restore Sam, 4 row log
//   story_movie   row      play movie `row` of the catalogue
enum class Op : std::uint8_t { save, area, order, episode, cut, movie };
bool Command(Op op, const double (&v)[3], char* msg, std::size_t cap) noexcept;

// Round 32 E, section follow into a flashback (scene_sync.cpp, the guest of a host-held save session only: its saves are
// always sandboxed). The game never saves in areas 500 / 510 / 520 (its save refusal 0x40, 0x142630260), so the guest takes
// the host's area change itself: story_area's jump (RequestAreaChange at the area's arrival point; -1 back to the pose
// before it) without the dev tools' tier gate (the caller's), behind the same world gate and byte checks. Game thread.
bool FollowArea(int area, char* msg, std::size_t cap) noexcept;
// Every tick (scene_sync, game thread): the jump's own steps (the loading screen's Accept, the arrival) when the dev tools'
// Tick does not run them this frame.
void FollowTick(double now_ms) noexcept;
bool FollowBusy() noexcept;  // a jump is under way (requested, not yet standing 3 s in the new area)

// What the Dev tools page shows (a copy; published by Tick).
struct View {
    std::uint64_t serial = 0;
    bool checked = false;
    unsigned features = 0;           // the kF* bits whose byte checks passed (story_jump.cpp)
    bool save_ok = false, area_ok = false, order_ok = false, order_lab_ok = false, episode_ok = false, census_ok = false, cut_ok = false,
         movie_ok = false;
    char off[160] = {};              // "story jump: <site>" of the first failed check, "" when all passed
    bool sandbox = false;            // DecideJump sandbox tier
    char sandbox_why[220] = {};
    bool lab = false;                // DecideJump lab tier
    char lab_why[220] = {};
    char gate[160] = {};             // the world gate now ("" = free)
    int area = -1;                   // the area manager's current area
    bool origin_held = false;
    int origin_area = -1;
    char save_line[200] = {};
    char area_line[200] = {};
    char order_line[240] = {};       // the newest story_order result
    char episode_line[160] = {};
    char cut_line[240] = {};
    char movie_line[200] = {};
    int census_scenes = -1;          // -1 no census yet
    std::uint64_t demo_loaded = 0;   // bit r: demo-scene row r was in the newest census
    bool cut_running = false;        // a story_cut play is being watched
    bool cut_restore = false;        // Sam moved > 30 m in our play: story_cut 3 offered
};
View GetView() noexcept;

}  // namespace st::storyjump
