// Round 48 (M14 G120 / G128 / G86, docs/coop-session.md "The partner's look: dirt, wet, the skeleton's light"): what Sam looks
// like beyond his outfit, read on each game and shown on the partner body on the other (presentation only; no UI of the mod's).
//
// The sender reads (fault-free, byte-checked once): Sam's paint amounts the game's own exported getters return (DSPlayerSystem
// GetBloodAllPaintValue / GetMudsAllPaintValue / GetTarAllPaintValue: [Sam + 0x54F0] +0xA920 blood, +0xA924 + 0xA92C tar,
// +0xA928 + 0xA930 + 0xA934 mud), his suit battery (inventory [Sam + 0x54C8] +0x4810 / +0x4814) and the skeleton's light: the
// emission entries the game keeps on his porter suit's skeleton parts (ArtPartsShaderVariableComponent: colour 0x0978E0A1,
// intensity 0x2B11751D on the BatteryEmission / EmissionHeavy / EmissionSupport parts, look_rules.hpp). It goes as LOOK (SCN1
// type 13) to a partner whose scene CAPS say kCap2Look, at once on a change and every 5 s.
// The receiver puts the skeleton's light on the partner's skeleton pieces (the exo carrier, or the Sam body's own parts) with
// gear_look's byte-checked shader-variable set (the game's own values: dark when hers is empty); the paint amounts are logged
// (the game paints Sam through his mesh-paint textures: no path to the partner body found, look_rules.hpp).
// Wetness needs nothing: the game's rain wetness is a global shader constant (WeatherSystem "Wetness", the frame constants at
// 0xDC) that every character material reads, the partner body's included, and WXBEAT makes the weather the same.
// session.ini look_sync (default 1; the launcher writes none). Debug action look_sync.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"
#include "scene_rules.hpp"

namespace st::plook {

// Bootstrap thread (dllmain): the role, look_sync and the byte checks. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: this game shows the partner's look (scene_sync's CAPS say kCap2Look only then).
bool Takes() noexcept;
// Game thread (scene_sync's SCN1 drain): a LOOK from the partner (its link generation).
void OnPartnerLook(const scenerules::LookMsg& m, std::uint32_t gen, double now_ms) noexcept;
// Game thread, every tick (player_sync.cpp): our look read and sent; the partner's applied.
void Tick(game::Entity* local, bool local_ok, double now_ms) noexcept;
// Debug action look_sync (debug_actions.cpp; game thread): 0 the status; 1 the probe (our look and the partner body's shader
// variables in full, read only); 2 <fraction> our suit battery set to that fraction of its maximum (hidden runs, or dev tools
// with this game's saves redirected); 3 <0|1> the partner's look put on its body off / on; 4 <intensity | -1> (test, the same gate as
// 2): our skeleton lights sent at that intensity, flagged test (-1: as the game shows them).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::plook
