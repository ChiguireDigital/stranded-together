// Round 44 (M10 G75, docs/coop-session.md "Bots"): buddy bots and delivery bots (Director's Cut) in a host_save=1 session. The
// pure part: bot_rules.hpp (the gate, the hold bits, the dispatch rule, BOT1, the match, the place error).
//
// The guest (her sandbox only): while linked, every bot of her world that is out of its hangar is a copy of one of the host's bots:
// it is held hidden and asleep (the bot's own SetHidden vt+0x48 and the actors' SetSleeping vt+0x50; only the bits not already
// set, released again when the link goes, only on the same in-use actor), so none follows her Sam or runs a route in her world. A
// bot that comes out after her world settled is her own dispatch: held the same way, and ONE line in her game's own info log (no
// banner: native UI only). Her copy that matches a bot the host has out (BOT1: the locator GUID, then the id it matched before,
// then the nearest out copy within 25 m) is shown, kept asleep and posed every tick at his place through the game's actor teleport
// (0x1422F8D90): a frozen mirror. The place error is logged (p50 / p95 / max).
// The host: 5 times a second his bots that are out (nearest first, at most 8) go to a guest whose scene CAPS says kCap2Bots. He
// changes nothing in his world (the dev op 'bots 2' calls a bot to follow him with the game's own AI-mode setter, redirected saves
// only).
// Every ds.exe site is byte-checked at Install; a failed check turns the part that needs it off with a line. Every game call is
// SEH-guarded (a fault: logged, the bot left alone).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::botshare {

// Bootstrap thread (dllmain, after mtheft::Install): the gate and the byte checks. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes BOT1 (scene_sync's CAPS says kCap2Bots only then).
bool Takes() noexcept;
// Game thread, every tick (player_sync.cpp, after mtheft::Tick): the host's BOT1; the guest's hold, dispatch refusal and mirrors.
void Tick(double now_ms) noexcept;
// Debug action "Bots" (debug_actions.cpp; game thread): 0 status; 1 the bot census of this world (read only); 2 [radius m] the
// host: call his nearest bot to follow him (a bot in his hangar is placed beside him and launched with the game's own launch first;
// dev tools and redirected saves only); 3 the place-error summary (v[1] = 1 resets it); 4 [radius m] the guest: her own dispatch,
// simulated (her nearest bot in her hangar launched beside her; refused by the next scan; dev tools and redirected saves only).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::botshare
