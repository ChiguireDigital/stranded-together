// Round 48 (M14 G115; docs/coop-session.md "The host's clock of day"): bt_clock, a BT feature module on bt_sync's BTS1 relay
// (bt_feature.hpp). The pure part is bt_clock_rules.hpp (tests/bt_clock_rules_tests.cpp).
//
//   read     both roles, 4 Hz, reads only: this game's GameWorldTimeState (game::ReadTimeOfDay: hours, day, the cycle flag, the
//            script's hold, a scripted transition) and its area (game::ReadArea).
//   host     WXCLK (BTS1 type 18, channel 6, 40 B) every 5 s with the WX beat, and at once (at most one a second) when his clock
//            jumped (his own set, a rest, a mission's set: a step more than 2 game minutes off its own run), only to a guest whose
//            scene CAPS carry kCap2Time (the BTS1 hello's u16 is full). To an older guest nothing is sent (logged once per link).
//   guest    a sandboxed guest (host_save=1, a hidden run; never a guest on her own real save, who compares and logs only) follows
//            the host's clock (his sample moved on by his own rate) when she is more than 2 game minutes off, at most one step per
//            3 s, only while her world is played (no cutscene, menu, pause, load), with no scripted transition on either side and
//            both games in the same area (bt_clock_rules.hpp Decide): forward through the game's own SetTimeOfDay (instant; the
//            day rolls past midnight), back by writing the hours (and one day less across midnight). Her cycle flag follows his
//            while she follows; her own goes back when the following stops (link lost, partner gone, stale, EmergencyStop; a load
//            reads her save). 1.5 s after each step one check line: the drift and the time since the host's change.
// No new ds.exe call site: SetTimeOfDay and the time state's fields are game_actions' (its byte checks: the function's bytes, the
// SetTimeOfDay event's +0x2C / +0x2D reads, the vtable and RTTI); a failed check turns this module off (logged). No UI (the user's
// native-UI rule): log lines only. Neither save is written by it beyond her sandbox's clock. session.ini time_sync (default 1;
// needs bt_sync). Every log line starts "[bt] clock:".
#pragma once

#include <cstddef>
#include <cstdint>

#include "bt_feature.hpp"

namespace st::bt::clock {

void Install(const Config& config) noexcept;  // bootstrap thread, once, after bt_sync's own Install
void OnHello(const PeerHello& peer) noexcept;  // game thread: the partner's BTS1 hello
// Game thread: one BTS1 message of this module's type (kBtsClock; header and size checked).
void OnMsg(std::uint8_t type, const std::uint8_t* msg, std::size_t n, double now_ms) noexcept;
void Tick(const TickCtx& ctx) noexcept;                    // game thread, every BT tick
void OnWorldEvent(WorldEvent e, double now_ms) noexcept;  // game thread: load start / end, link lost, partner gone
void EmergencyStop() noexcept;                            // any thread, synchronous: nothing more is stepped; her cycle flag back
void Status(char* out, std::size_t cap) noexcept;         // one line for the BT status (no "[bt]" prefix)

// Any thread: this game takes WXCLK (time_sync=1, bt_sync >= 1, a host or guest): scene_sync's CAPS say kCap2Time only then.
bool Takes() noexcept;

}  // namespace st::bt::clock
