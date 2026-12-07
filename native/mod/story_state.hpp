// Story tools (docs/dev-tools.md "Story tools"): the game's story state read and logged (episode, the missions in progress,
// what is done), shown on the Dev tools page, and "go to a story point": a save of the story library loaded in a sandboxed
// session. Nothing here writes a fact or a mission state (the research found no safe way to start or skip a story mission:
// docs/dev-tools.md "Why no mission jump").
//
// Threads: Tick and Command on the game thread (dev::Tick, the debug actions); GetView / GetSummary on any thread.
// Every game address is byte-checked on the first tick; a mismatch turns the probe (or the load) off with one log line and
// the reason on the page. The two game reads (the FactDatabase int getter and the mission info lookup) are pure lookups,
// called only behind the in-world gate after every pointer was checked; SEH-wrapped as a last resort only.
#pragma once
#include <cstddef>
#include <cstdint>

#include "story_rules.hpp"

namespace st::story {

// dev::Tick (game thread), every tick: the byte checks (once), the probe (1 Hz while in a world), the slot list, a pending load.
void Tick(double now_ms, bool enabled, const devrules::Session& session) noexcept;

// The debug actions (docs/debug-actions.md "Story tools"):
//   story       v0 = 0 the summary to the log, 1 every main / sub mission with its state, 2 the story-point slots,
//               3 whether story_load is allowed in this session (and why not), 4 the world progress (each place's
//               connection level and points, the Q-pid units; round 39 G44), 5 n raise place n's connection level by one
//               (n 0: the first connected one below 5; the sandbox tier, the game's own setter)
//   story_load  v0 = manual slot (the library's are 10..19): the game's own Load of manualsave<v0>, sandboxed saves only
enum class Op : std::uint8_t { show, load };
bool Command(Op op, const double (&v)[3], char* msg, std::size_t cap) noexcept;

// For future story sync: the newest summary read in this world (valid = false outside a world).
storyrules::Summary GetSummary() noexcept;
// Game thread (story_jump.cpp): a summary read now (false outside a world or with the probe off), and a slot rescan on
// the next tick (logged: a new story point was saved).
bool ReadNow(storyrules::Summary* out) noexcept;
// Round 39 (G40, game thread, order_relay.cpp): the localized name of mission `id` (the mission list's resource, its
// DescriptionText's MissionName) as UTF-8 on one line. false outside a world, for an unknown id, or with the name's byte
// checks off ('order names OFF' in the story tools line).
bool MissionName(std::uint64_t id, char* out, std::size_t cap) noexcept;
// Round 40 (game thread, order_relay.cpp): mission `id`'s DSMissionInfo in this world (the lookup 0x14333B210, the probe's
// byte checks) and what the cuff's order list reads of it: +0x2C the attempt's state (4 in progress), +0x2A the order state
// (4 completed), +0x30 the flags (bit 19 hidden from the HUD, bit 4 never toggled), its mission resource (+0) and that
// resource's kind byte (+0x46). false outside a world, with the probe off, or for an id this game does not know.
struct InfoView {
    std::uintptr_t info = 0, res = 0;
    std::uint16_t state = 0;
    std::uint8_t order_state = 0;
    std::uint32_t flags = 0;
    std::uint8_t res_kind = 0;
    bool res_read = false;
};
bool MissionInfoOf(std::uint64_t id, InfoView* out) noexcept;
// Round 39 (G44, game thread, coop_session.cpp / order_relay.cpp): this world's progress beyond the orders, read now (the
// residents' friendship table: each place's connection level and points; the Q-pid units' states: storyrules::Progress).
// false outside a world or with its byte checks off ('world progress OFF' in the story tools line). Read only.
bool ReadProgress(storyrules::Progress* out) noexcept;
bool ProgressOk() noexcept;
void RescanSlots() noexcept;
// The save slot (manualsave<n>, autosave<n>, quicksave<n>) of the sandbox whose checkpoint.dat was written last, if after
// `since` (a GetSystemTimeAsFileTime value): its name into `out`. false when none (or no sandboxed save folder).
bool NewestSlotSince(unsigned long long since, char* out, std::size_t cap) noexcept;
// Round 32 D (story follow, coop_session.cpp): the probe's byte checks run now (once) and passed. Game thread.
bool ProbeOk() noexcept;

// What the Dev tools page shows (a copy; published by Tick).
struct Slot {
    int index = -1;            // manualsave<index>
    char title[96] = {};
    char detail[96] = {};
};
struct View {
    std::uint64_t serial = 0;
    bool probe_ok = false;     // the probe's byte checks passed
    bool load_ok = false;      // the load's byte checks passed
    char off[160] = {};        // what is off and why ("" = all on)
    storyrules::Summary summary;
    char line[320] = {};       // FormatSummary of `summary`
    bool load_allowed = false;
    char load_why[200] = {};   // why story_load is refused here
    char load_state[160] = {}; // the last / pending load
    int slot_count = 0;
    static constexpr int kMaxSlots = storyrules::kMaxManualSlot + 1;  // every manual slot of the sandbox
    Slot slots[kMaxSlots];
};
View GetView() noexcept;

}  // namespace st::story
