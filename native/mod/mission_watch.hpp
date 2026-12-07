// Round 39 (M5 G45, docs/coop-session.md "Mission steps and the guest's hold"): the mission graph's steps, logged on both
// games of a host_save=1 session, relayed by the host, compared and (mission_hold=1) held on the guest.
//
// The choke point: the game's handler run 0x1433A5B50, u64 (HandlerEntry*, args, ret): one mission graph reacting to one
// message (the mission graph service DSMissionGraphService, [0x147C0AFF8]+0x38, keeps per mission id a graph whose handler
// array (+0x28, count +0x20, 0x28-byte entries) maps a message hash (the handler resource's +0x20) to a graph program;
// every path to a handler ends here: the broadcast 0x1433A5C20 to the missions in progress, the queue drain 0x1433C1C70,
// the message service 0x1433C4D80, the targeted call 0x1433A5E70 (CallByMissionId / CallByMissionResource), the global
// handlers 0x1433A6160). A run is a "node": (mission id, message hash). An arrival at an order's destination, a cutscene's
// end, a pickup each reach the mission's graph as such a message. The run returns 1 when run, 0 when the program could
// not be instantiated (the game's own "not run" answer, which its callers take as "not handled").
//
// The hook resolves the entry to its mission (a scan of the service's map, cached per entry), then:
//  - both games: the run is queued for Tick, which logs each node ("[mission] node: Order 5 (main, id 60) msg 0x.. run #1:
//    ran ... (story crc 0x.. done 0x..)"; a node's 1st, 2nd, 4th ... run) and each cutscene start ("[mission] cutscene
//    start: ...");
//  - the host relays each new node of his world as SCN1 NODE (scene_rules.hpp; to a guest whose HELLO says kCapNode), his
//    whole table again when she joins and every 30 s;
//  - the guest counts the nodes she runs ahead of him (an order he leads, a node his game has not run this world) and, with
//    mission_hold=1, refuses such a run (returns 0 without calling the game) with the banner "<host> leads this order":
//    missionrules::HoldDecide (never a call that waits for a return value, never in the first 30 s of her world or 10 s of
//    his announced one, only with his NODE feed and a fresh ORD1 that lists the order).
//
// Byte checks at Install (the entry, the two layout reads of the broadcast, the service load and its global); a mismatch or
// a hook failure turns the whole module off with one log line. Every read in the detour is SEH-safe (partner::mem).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "scene_rules.hpp"

namespace st::missionwatch {

// Bootstrap thread (dllmain, after storylock::Install): a host or guest of a host_save=1 session with mission_watch=1.
void Install(const Config& cfg) noexcept;
bool Active() noexcept;  // the hook is in
// Game thread, every tick (player_sync.cpp, after storylock::Tick): the node lines, the host's NODE sends, the guest's hold
// state, the cutscene start lines.
void Tick(double now_ms) noexcept;
// Game thread (scene_sync.cpp's drain), the guest: one NODE of the host's.
void OnHostNode(const scenerules::NodeMsg& m, double now_ms) noexcept;
// The guest's hold banner now (8 s after a refusal): true and the Order No. (0 unknown). Any thread.
bool CurrentNote(int* order_no) noexcept;
unsigned RefusedCount() noexcept;
// Debug action "Mission" (debug_actions.cpp; game thread): 0 the status line; 1 <1|0> the guest's hold on / off (hidden runs
// or dev_tools); 2 the node tables to the log.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::missionwatch
