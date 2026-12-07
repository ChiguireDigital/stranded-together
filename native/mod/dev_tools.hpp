// Dev tools: spawning, world control and player cheats for play-testing and hidden test runs (docs/debug-actions.md
// "Dev tools"). The rules are dev_rules.hpp (which tool runs in which session); the vehicles are vehicle_share.cpp's
// DevSpawn / DevRemove / DevRepair; this file is the rest (refill, god mode, infinite ammo, weather, MULEs, BTs, boots,
// chiral crystals, the place list, the goto tracker, the map markers) and the one entry the debug actions call.
//
// Threads: Command and Tick on the game thread (st::debug::OnTick); GetView on any thread (the overlay's Dev tools page).
// Every game address is byte-checked on the first tick; a mismatch turns that tool off with one log line and the reason on
// the page. Game calls are SEH-wrapped as a last resort only: every object is validated (vtable / RTTI / non-null) first.
#pragma once
#include <cstddef>
#include <cstdint>

#include "dev_rules.hpp"

namespace st {
struct Config;
}

namespace st::dev {

// Bootstrap thread, once: dev_tools=1 in session.ini (or a hidden run, automation=1) turns the tools on.
void Install(const Config& config) noexcept;
bool Enabled() noexcept;
// Host (vehicle_share's HostServeRequest): whether a guest's dev vehicle request may spawn in this world: the dev tools on
// here too and this game's saves sandboxed (the hidden-run real-save override counts). nullptr = yes, else why not.
const char* HostRefusesGuestDev() noexcept;
// Any thread: nullptr when this game's saves are sandboxed (automation::SavesRedirected(), the hidden-run real-save override
// counts as a real save), else devrules::kRealSaveReason. For the actions outside the dev tools that change world state a save
// keeps (the Player tab's time of day and day/night cycle): they run with the dev tools off too, but never on a real save.
const char* RealSaveRefusal() noexcept;
// Any thread: the dev rules' verdict for a tool class in this session now (world_share.cpp's structure tools).
devrules::Verdict DecideNow(devrules::Tool t) noexcept;

// Game thread, every tick (debug::OnTick): the byte checks (once), the place list and the view (2 Hz), the vehicle check.
void Tick(double now_ms) noexcept;

// Operations (the debug actions' handlers, docs/debug-actions.md "Dev tools"). v = the request's numbers.
enum class Op : std::uint8_t {
    status,          // v0 = 0 log; 1 v1 = 1 test: act as if this game played on its real save (hidden runs only), 0 back;
                     // 2 the open menu shows the Dev tools page (hidden runs); 3 v1 Sam v1 m up (a fall test, hidden runs)
    vehicle,         // v0 kind, v1 variant, v2 metres ahead (0 = 8)
    vehicle_remove,  // v0 max metres (0 = 15); v1 = 1: the newest dev vehicle instead of the nearest
    vehicle_fix,     // v0 max metres (0 = 10)
    refill,          // health, stamina, battery, blood (DSPlayerSystem RecoverFull)
    god,             // v0 = 0 off, 1 on, 2 invulnerable
    ammo,            // v0 = 0 / 1
    weather,         // v0 = 0 clear, 1 timefall, 2 heavy timefall, 3 the game's mix
    enemies,         // v0 = 1 resurrect every MULE / terrorist, 2 remove them from the world, 3 reset the BTs
    places,          // log the current area's places
    place,           // v0 = index among the places of kind v1 (0 any, -1 delivery base, 5 post box, 20 MULE post: dev_rules.hpp
                     // PlaceFilterMatches): Sam beside it (its stand point or the ring around it), through the goto tracker; outside
                     // every small structure's box or the next candidate, none left: back where he started. Hidden runs on a
                     // sandboxed save: v2 = 1 the place's own point (the old landing), 2 its own point first (tests the retry)
    items,           // v0 = 1 new boots, 2 chiral crystals +v1 (0 = 100)
    go_to,           // v0 x, v1 y, v2 z (0 = the topmost ground under x, y): Sam there, then waits for the ground (sandboxed saves
                     // only: a place anywhere in the world); "[dev] goto #n: settled ..." / "NOT settled" (GetGotoState)
    drop,            // v0 = 5..300 m: Sam straight up from where he stands (the raw placement dev_goto uses before its ground snap),
                     // no ground snap, no goto fall watch: he falls (round 35: tests the guest's fall rescue; sandboxed saves only)
    boots,           // v0 = 0 log the boots' life; 1 v1 = percent: set it (the game's SetShoesLifeByRate; sandboxed saves only);
                     // 2 v1 = 0/1: a 1 s "[dev] boots meter" line (hidden tests: the passenger's boots)
    marker_go,       // v0 = the map marker's id + 1 (0 = the newest on this map; ids start at 0): Teleport to map marker (the Player
                     // tab's teleport class: any session, no dev tools needed; through the goto tracker: "waitworld <s> goto")
    marker_test,     // v0 = 0 log the map's user markers; 1 add one v1 m east / v2 m north of Sam through the game's own add (hidden runs)
    give,            // v0 = group (1 weapons, 2 throwables, 3 tools, 4 equipment, 5 supplies, 6 late, 7 custom; give_rules.hpp) or
                     // 0: v1 = one baggage NameCode, v2 = count (1..5): the game's CreateAndAddBaggageToPlayer, a few a tick, within
                     // dev_give_max_kg (sandboxed saves only); "[dev] give <name>: n added, n skipped (why)", then "... k/n arrived"
    cargo,           // v0 = op (dev_cargo_rules.hpp): 1 <n> [count] give list entry n of delivery cargo, 6 <code> [count] by NameCode,
                     // 2 drop the newest given piece Sam carries, 3 pick the nearest given piece up, 4 status, 5 the game's cargo
                     // catalogue, 7 <percent> wear the newest given piece on Sam (round 40 G55: contents life +0x34 and coating
                     // +0x30 to percent of their durabilities); sandboxed saves only, dev_give's switch and budget; "[dev] cargo ..."
                     // (docs/debug-actions.md "Dev cargo")
    kill,            // round 38 (G31): Sam's health to 0 through the game's health setter (he dies; the guest's down test). Sandboxed
                     // saves only, never a real save; "[dev] kill #n: Sam's health a -> 0.0 / m (...): he dies"
                     // round 38 (G36): v0 > 0: his health to v0 (below the current value): "[dev] damage #n: ... he lives"
    gameover,        // round 38 (G32): the game's own GameOver request (DSMissionLogicCommand GameOver 0x1433C9A60: type 1, reason v0 or
                     // 13 as a voidout's, no mission): the Game Over screen follows. Sandboxed saves only, never a real save;
                     // "[dev] game over #n: ... posted: the Game Over screen follows"
    faint,           // round 38 (G35): the game's own Faint request (0x14341F3D0: the Faint flow, gs bit 14, Sam moved to the wake point):
                     // v0 v1 [v2] the wake point, else the game's own (the player system's first valid candidate). Sandboxed saves
                     // only, never a real save; "[dev] faint #n: the game's Faint request (0x14341F3D0) posted ... m away"
    fasttravel,      // round 41 (G57): the game's own FastTravel (DSMissionLogicCommand FastTravel 0x1433C9A10: flow record 8, gs bit 12,
                     // the fade, Sam put at the construction point, the fade in): v0 = the point's id (a delivery point's locator id),
                     // 0 the nearest listed place of this area over 1 km away. Sandboxed saves only, never a real save;
                     // "[dev] fast travel #n: the game's FastTravel request (0x1433C9A10) posted: point <id> '<name>' ... m away"
};
bool Command(Op op, const double (&v)[3], char* msg, std::size_t cap) noexcept;

// What the Dev tools page shows (a copy; published by Tick).
struct Place {
    char label[48] = {};
    double pos[3] = {};
    float dist_m = 0;
};
struct View {
    std::uint64_t serial = 0;
    bool enabled = false;
    bool test_real = false;         // the hidden-run override of status 1 is on
    char session[96] = {};          // "sandboxed save (Local test / hidden run)" / "real save"
    // per tool class (dev_rules.hpp Tool): ok and the reason when not
    bool ok[4] = {};
    char why[4][128] = {};
    char note[4][64] = {};          // the route's note when ok ("your world only", "the host decides", ...)
    // tools off by a byte check, with the first reason (e.g. "god mode: DebugSettings RTTI"; the vehicle tools' too)
    char off[160] = {};
    // the vehicle tools' byte checks (vshare::DevCheckResult): the pools (remove, repair), the spawn path, Repair
    bool veh_pools = true, veh_spawn = true, veh_repair = true;
    int god = -1;                   // -1 unknown
    int ammo = -1;
    int area = -1;
    bool give_on = true;            // session.ini dev_give (and its byte checks)
    bool give_busy = false;         // a press is still being sent or checked
    char give_line[160] = {};       // the newest give's result ("weapons: 8 added, 8/8 arrived")
    int place_count = 0;
    static constexpr int kMaxPlaces = 64;
    Place places[kMaxPlaces];
};
View GetView() noexcept;

// The map's user markers (Op::marker_go), any thread (the Player tab's Teleport to map marker). Calling it asks for the view:
// Tick publishes it at 2 Hz while it was asked for in the last 1.5 s (the menu shows the button), not otherwise.
struct MarkerView {
    std::uint64_t serial = 0;
    bool checked = false;  // the byte checks ran (on the first played tick)
    bool ok = false;       // reading the markers is on
    char off[96] = {};     // the failed byte check
    char block[96] = {};   // why nothing can be read now (title screen, loading, a menu)
    int area = -1;         // the current area (-1 unknown)
    int newest = -1;       // index in items
    static constexpr int kMax = 50;
    struct Item {
        char name[4] = {};  // "C0"
        std::uint64_t id = 0;
        double pos[3] = {};
        float dist_m = 0;   // flat, from Sam
        bool snapped = false;
        int area = -1;      // the area the mod first saw it in
        bool here = true;   // not seen in another area
    };
    int count = 0;
    Item items[kMax];
};
MarkerView GetMarkerView() noexcept;

// Round 41 (M7 G59, partner_map.cpp; game thread): the map's user-marker pool (the same byte checks as Teleport to map marker,
// plus the game's own remove 0x142F378B0). read / add / remove: each part's checks passed (a fault in the add or remove turns
// both off for the run); off: the first failed check ("" none).
struct MapPool {
    bool read = false, add = false, remove = false;
    const char* off = "";
};
MapPool MapMarkerPool() noexcept;
inline constexpr int kMapMarkerSlots = 50;  // 5 routes (A..E) x 10 numbers; slot = letter * 10 + number
// The active user markers (each with its slot, letter, number, id, position); -1 when the pool cannot be read.
int MapMarkersRead(devrules::Marker (&out)[kMapMarkerSlots]) noexcept;
// The game's own add 0x142F22C90 at (letter, number) with its ground snap (as the map screen adds one); an active marker in that
// slot is replaced by the game (removed first). False: off, a bad slot, no manager, a fault.
bool MapMarkerAdd(double x, double y, double z, int letter, int number) noexcept;
// The game's own remove of the marker in `slot` (true when it is gone or was not active).
bool MapMarkerRemove(int slot) noexcept;

// The newest goto (Op::go_to, place, marker_go), any thread (the automation thread's "waitworld <s> goto", the menu's line).
struct GotoState {
    enum Phase : std::uint8_t { none, moving, settled, failed };
    Phase phase = none;
    std::uint32_t serial = 0;  // 1, 2, ... per game; 0 = none asked
    char text[160] = {};       // the settle / failure line
};
GotoState GetGotoState() noexcept;
std::uint32_t GotoSerial() noexcept;
// Round 35 (enemy_look -13): a dev_goto to (x, y, z) with Sam facing (fx, fy) (the same gate, placement at a known z and tracker
// as Op::go_to; "[dev] goto #n (<tag>): ..."; 'waitworld <s> goto' waits on it). Game thread. False (msg) when refused.
bool GotoFacing(double x, double y, double z, double fx, double fy, const char* tag, char* msg, std::size_t cap) noexcept;
// Round 35 S0: the ground at (x, y) between `top` and `bottom` (one world ray straight down on the static layer 0x2F, the first
// hit = the topmost surface; ecombat::WorldRay). The hit count (0 none, < 0 the ray not cast: its byte checks, no physics world,
// a fault) and the hit's z (NaN without one). Game thread.
int GroundUnder(double x, double y, double top, double bottom, double* hit_z) noexcept;
// Round 35 S0 review fix: the fall watch after a goto settled ends now (scene_sync's fall rescue placed her: the watch must not
// send her back to the goto's start after it). Logged once when a watch was on. Game thread.
void EndGotoWatch(const char* why) noexcept;
// A goto (dev_goto, dev_place, a map marker teleport) is placing Sam now: its own tracker owns his falls. Game thread.
bool GotoMoving() noexcept;

}  // namespace st::dev
