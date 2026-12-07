// Round 39 (M5 G46, docs/coop-session.md "Order timers"): the host's order timers relayed to the guest (her log), and her own
// copy of a timed order's timer held at its end while the host runs that order.
//
// The timers (both games, read only): the mission event timers of DSMissionSystem ([0x147C0AFF8]) +0x50: i32 count, +0x08
// the timer pointers (the lookup 0x1433CCDB0 / find 0x14333B830 behind the scripts' DSMissionEventTimerCommand); a timer is a
// plain C++ object (vtable 0x143EB8520, or 0x143EB85B0 for TimerControlMode 1): +0x10 its DSMissionEventTimerResource
// (+0x24 DisplayMethodType), +0x1C EventTimerId, +0x20 state (-1 not started, 0 running, 1 paused, 2 stand-by, 3 ended),
// +0x28 the mission id, +0x30 the limit (float s), +0x38 elapsed (double s), +0x58 the asked-for change's flag byte. And the
// scene count timers (DSCountTimerBase) of the game manager ([0x147BF83C0]) +0x480 / +0x488 (FindDSCountTimerFromHashCode
// 0x14345B2D0): +0x30 the hash resource (+0x20 its code), +0x28 the timer's data (+0x18 elapsed double, +0x10 state).
// The host puts them into ORD1 (orderrules::Timer, kFlagTimers; order_relay.cpp); the guest logs them (no panel: removed at
// the user's request, native UI only) and her hold reads each order's time left, counted on from the message's age.
//
// The hold (the guest, timer_hold=1): the game's per-timer update 0x143356720 (the only call: the timer loop 0x1433569F0
// from the mission system's tick) posts CountEnd (MsgMissionEventTimerNotify type 2: the order's graph fails or moves on)
// when a running timer's elapsed reaches its limit with no other change asked. The detour skips that update
// (orderrules::WouldEnd / TimerHold) while the host's fresh ORD1 lists the order (or did in the last 20 s) and his copy of
// the timer has not ended: her timer waits at its limit and nothing is posted; the hold is logged and is at most one line in
// her game's own info log ("<host> runs Order N's timer: yours waits for theirs"; round 40: no banner). Any other update runs
// as the game's.
//
// The sync (the guest, timer_sync=1): once a second her own copy of each of the host's mission timers (the same mission id and
// timer id, read from her game's timer manager) is compared with his (counted on by the ORD1's age; orderrules::TimerSync):
// in the same state, the same limit, an order he leads and more than 0.5 s off, her elapsed is set to his with the timer's own
// SetCurTime (vtable +0x28, byte-checked; it also moves the timer's notify index), so her game's own countdown reads his.
// Never within 2 s of his end, at most once per 5 s per timer; each set and each change of the outcome is a "[timers] guest:"
// line. Nothing is drawn.
//
// Byte checks at Install (the update, its CountEnd path, the tick's call, the lookup and find, the two vtables and their
// slots, the count timer find and getter); a failure turns the module (or only its count timer part) off with one log
// line. Every read is SEH-safe (partner::mem).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "order_rules.hpp"

namespace st::ordertimers {

// Bootstrap thread (dllmain, after orders::Install): a host or guest with cutscene_sync=1 and order_relay=1 (a solo game: the
// census lines only, for probes; nothing hooked).
void Install(const Config& cfg) noexcept;
bool Active() noexcept;  // the byte checks passed (the census reads)
// Game thread (order_relay.cpp, the host's 1 Hz read): this game's started timers into m (kFlagTimers). false when off.
bool Read(orderrules::Msg& m) noexcept;
// Game thread, every tick (player_sync.cpp, after orders::Tick): the guest's hold snapshot and its lines, her timer sync (1 Hz);
// this game's own timers' lines on a change.
void Tick(double now_ms) noexcept;
// The guest's hold notice now (while a hold is on, and 1.5 s after; coop_session's info-log line): true and the Order No. (0
// unknown). Any thread.
bool CurrentNote(int* order_no) noexcept;
unsigned HoldCount() noexcept;  // the holds so far (a new one each time a timer starts being held)
// Debug action "Timers" (debug_actions.cpp; game thread): 0 this game's timers (and the guest: the host's as ORD1 counts
// them) with the wall-clock time and when each one ends; hidden runs only: 1 <s left> [mission id] set this game's timer to
// s seconds left (its own SetCurTime); 3 <mission id> [timer id] start this game's idle timer of that mission (its own Start);
// hidden runs or dev_tools, the guest: 2 <1|0> her hold on / off, 4 <1|0> her timer sync on / off. Op 0 on the guest also
// compares her copy of each of the host's timers with his ("compare id .. #..: hers .. s left, his .. s left, diff ..").
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::ordertimers
