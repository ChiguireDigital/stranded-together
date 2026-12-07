// Round 46 (M12 G103 + G104; docs/enemy-sync.md section 26.8, docs/coop-session.md "BTs that sense the partner"): bt_sense, a BT
// feature module on bt_sync's BTS1 relay (bt_feature.hpp). The pure part is bt_sense_rules.hpp (tests/bt_sense_rules_tests.cpp).
//
//   sense    both roles, 4 Hz, reads only: this game's own gazers (bt_sync's census) against the partner's body with the game's own
//            near rule (btrules::sense::Sense: live, not dead, not skipped by 0x400000, her body within the trigger radius,
//            released beyond it + 2 m). A rise / fall is logged; while one senses her, the entry goes to bt_mirror (LocalSense),
//            whose gate, writes and drops do the rest on this game's realized copy (agitation, kind, the turn toward her body,
//            FOUND / catch / caught dropped: no hunt, no catch, no GameOver from it). The host posts one info-log line on a rise
//            ("A BT senses <guest>", at most one per 30 s).
//   HGZ      the host only (BTS1 type 17, channel 6), once a second while any: his live gazers within 60 m of her body (the nearest
//            8; field, locator, place, "senses her", his own NEAR, realized), only to a guest whose scene CAPS carry kCap2BtSense
//            (the BTS1 hello's u16 is full). One last message with n 0 (flag end) when none is left.
//   guest    compares each entry with her own census (field + locator): live in her world too, or host only. A "senses her" rise
//            on a gazer whose own copy does not sense her: one info-log line ("A BT in <host>'s world senses you", 30 s). Host-only
//            gazers (a mission's scripted field her world lacks): one info-log line per episode and, on a host_save=1 guest with
//            bt_sense_marker=1, ONE of her game's own user markers (the map's route pins, as the ping and the partner marker) on the
//            nearest one, moved once it is 10 m off, removed 5 s after the last host-only gazer, on a load, link loss, a save of
//            hers, the session's end. Never on the host (his user markers are saved) or a real-save guest.
//   hunt     round 47 (M13 D3, the user's decision (b) of 2026-12-06), the host only: a gazer of his world that senses her body 5 s in
//            a row (or whose own FOUND the mirror dropped) starts a REAL hunt in his world through the game's own hunt start
//            FUN_1429B8D60 (the one its FOUND action calls) at her body's place, with the gazer's own arguments; once per sensing
//            episode (from the first gazer sensing her to 10 s after the last), at most one per 60 s, never with a hunt up there, in a
//            load / cutscene / carry, a section, nightmare, Frange or boss fight, while she is down, loading (no fresh pose), fast
//            travelling, in another area or hunted by her own world, nor for a real-save guest (bt_sense_rules.hpp HuntDecide). The
//            hunt runs natively in his world (the crowd, the hands, the tar, a catcher's bring act on HIS Sam: her drawn body is never
//            pulled); bt_hunt's HUNT carries it to her, whose bt_tar makes its tar; HGZ's flag kHfHunt (to a guest whose CAPS say
//            kCap2BtHunt) tells her it is hers: one log line and one info-log line ("BTs in <host>'s world found you").
//            Found in round 47's runs: the game's crowd targets the LOCAL player (his Sam); with him 16-50 m from her body the hunter
//            tick FUN_1429E29E0 ended the hunt itself after 0.3 s (logged "down after"), before any HUNT or tar reached her.
//   hold     round 48 (the M13 D3 carry-over), the host only, every BT tick while his hunt from her body is up: while her body is
//            within the crowd's reach, the crowd's target actor id (comp+0x140, the player's) holds the game's own "no actor"
//            0x1FFFFF, so the crowd hunts round its own place (her body's) and its radius end cannot fire; the player id goes back
//            when she leaves, is down / stale / elsewhere, after 2 min, on a link drop (bt_sense_rules.hpp HoldStep; 9 byte checks;
//            bt_sense_hunt_hold, default 1). His info-log line and kHfHunt only once the hunt lasted 3 s.
// No custom UI (the user's native-UI rule): log lines, the game's info log, the game's own user marker on her sandbox map.
// session.ini bt_sense (default 1; needs bt_sync), bt_sense_marker (default 1), bt_sense_hunt (default 1). Every log line starts "[bt] sense:".
#pragma once

#include <cstddef>
#include <cstdint>

#include "bt_feature.hpp"

namespace st::bt::sense {

void Install(const Config& config) noexcept;  // bootstrap thread, once, after bt_sync's own Install
void OnHello(const PeerHello& peer) noexcept;  // game thread: the partner's BTS1 hello
// Game thread: one BTS1 message of this module's type (kBtsHgz; header and size checked).
void OnMsg(std::uint8_t type, const std::uint8_t* msg, std::size_t n, double now_ms) noexcept;
void Tick(const TickCtx& ctx) noexcept;                    // game thread, every BT tick
void OnWorldEvent(WorldEvent e, double now_ms) noexcept;  // game thread: load start / end, link lost, partner gone
void EmergencyStop() noexcept;                            // any thread, synchronous: nothing more is sent or shown
void Status(char* out, std::size_t cap) noexcept;         // one line for the BT status (no "[bt]" prefix)

// Any thread: this game takes HGZ (bt_sense=1, bt_sync >= 1, a host or guest): scene_sync's CAPS say kCap2BtSense only then.
bool Takes() noexcept;
// Any thread: this game takes HGZ's flag kHfHunt (round 47 M13 D3): scene_sync's CAPS say kCap2BtHunt only then.
bool TakesHunt() noexcept;
// Game thread (ping_relay.cpp): the host-only marker's route letter while it is in her pool (the ping relay never sends it).
bool OurMarker(int* letter) noexcept;

// Debug action "bt_sense" (debug_actions.cpp; game thread): 0 the status and the sensing records in the log; 1 [m north] (hidden
// runs, the host) a test HGZ: one host-only entry (field 0, loc 7E570001, "senses her" + test) m north of her body (default 20),
// sent once a second for 10 s, then the end.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::bt::sense
