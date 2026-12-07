// Round 39 (M5 G40 phase 1, docs/coop-session.md "The host's orders relayed to the guest"): the host's orders in progress
// and the order pieces his Sam carries, relayed to the guest's game. Read only on both games: nothing in either world changes.
//
// The host (order_relay=1, cutscene_sync=1) reads, once a second while in a world, his orders in progress as 'story 0' reads
// them (story::ReadNow: the Order No., main / sub, the mission id) and the NameCodes of the baggage pieces his Sam holds that
// belong to an order (the baggage manager's array: +0x80 == 1 held by Sam, +0xB0 the order; byte-checked here, the same
// sites as actor_census.cpp). He sends them as ORD1 (order_rules.hpp; link channel 6) on a change and once a second, only to a
// guest whose SCN1 HELLO says kCapOrders (scene::PeerTakesOrders). The guest logs each change ("[orders] host: Order 5 (main,
// id 60), Order 6 (sub, id 65)") and logs each order's localized name in her own game (story::MissionName). Nothing is drawn:
// the "Host's orders" panel was removed at the user's request (native UI only; her own game's order list holds the host's
// orders after each follow). The follow-wait flag, the world progress and the order list feed coop_session, mission_watch and
// order_timers (below).
//
// Round 40 (native UI, docs/coop-session.md "The host's orders in her native order list"): ORD1 also carries each order's
// hidden bit (DSMissionInfo +0x30 bit 19, the cuff order list's show / hide) and the orders he just completed. On the guest
// (order_track_mirror=1), her own copy of each relayed order that is in progress in her game follows his bit through the
// game's own setter 0x143344CE0 (which refreshes the destination markers: her map, compass and order HUD show what his do),
// on the game thread, byte-checked, at most 3 sets of one value per order a minute; and an order newly in his list or in his
// done list is one line in her game's own info log ('Order undertaken: "<name>."' / 'Order completed: "<name>."', the
// game's localized items, the name from her own game), once per order for the game's life (a reconnect or reload posts
// nothing twice), only while she is in the world. Nothing else in either world changes.
//
// Every game read is SEH-safe (partner::mem); a failed byte check turns off only the pieces part, with one log line.
#pragma once
#include "config.hpp"
#include "game_api.hpp"
#include "order_rules.hpp"

namespace st::orders {

// Bootstrap thread (dllmain, after scene::Install): the role and the switch; the byte checks run on the first host tick.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp, right after scene::Tick).
void Tick(double now_ms, game::Entity* local) noexcept;
// Round 39 (G41), game thread, either role: the order pieces this game's Sam holds for order `id` (FormatPieces' text: "2: 0x..
// (id 60) x2" / "0"; "not read" when the byte checks failed). Returns their count, -1 when not read. One baggage-array scan.
int OwnPiecesOf(std::uint32_t id, char* out, std::size_t cap) noexcept;
// Round 39 (G47), game thread, either role: every piece this game's Sam holds (+0x80 == 1): the count, those of an order,
// and an order-free CRC (storyrules::HeldPieceHash summed). false when not read (the byte checks failed). One baggage-array scan.
bool SamHeld(int* held, int* order_pieces, std::uint32_t* crc) noexcept;
// Round 39 (G42), game thread, the guest: the host's newest ORD1 is fresh (5 s) and says his story follow waits for his save
// (kFlagFollowWait: coop::StoryFollowWaiting on his side). coop_session's banner "Waiting for <host> to save".
bool HostFollowWait(double now_ms) noexcept;
// Round 39 (G44), game thread, the guest: the host's world progress from his newest fresh (5 s) ORD1 (kFlagProgress: his
// storyrules::Progress crc, stars, joined Q-pid units). false when none (an older build, his progress not read, no news).
bool HostProgress(double now_ms, std::uint32_t* crc, int* stars, int* joined) noexcept;
// Round 39 (G45), game thread, the guest: order `id` is one of the host's orders in progress in his newest fresh (5 s) ORD1
// (mission_watch's hold: the host leads it); its Order No. and main / sub. false when not, or no fresh ORD1.
bool HostHasOrder(double now_ms, std::uint32_t id, int* order_no, bool* main) noexcept;
// Round 39 (G46), game thread, the guest: a copy of the host's newest ORD1 (his orders in progress, his order timers) and its
// age in ms, when it is fresh (5 s). false when none. order_timers.cpp's hold reads it.
bool HostOrders(double now_ms, orderrules::Msg* out, double* age_ms) noexcept;
// Round 40, debug action "Order track" (debug_actions.cpp; game thread, any role): 0 this game's orders in progress with their
// hidden bit, flags and kind (the guest: the host's bit too), the destination marker count and the mirror's counts; 1 <id>
// <1|0> hide / show this game's order `id` with the game's setter (dev_tools=1 or a hidden run, sandboxed saves only).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::orders
