// Story guest lock (round 32 D, docs/coop-session.md "Story follow"): with story_guest_lock=1 (default 0) the guest of a
// host_save=1 session cannot start or complete a MAIN order in its own game: the host leads the story and the guest follows
// it (story follow). Two MinHook detours on the game's order producers, the start 0x1433B80A0 and the success 0x1433B82D0
// (both u8 (DSMissionSystem*, u64 MissionId, u8, u8); callers: the order terminal, the delivery and the story graph's
// StartMission / CompleteMission wrappers 0x1433C9C30 / 0x1433C9C80). A main order (resource +0x44 category 0, +0x46 kind
// 0 or 1) is refused by returning 0, the game's own "not now" answer; sub orders and standard orders run unchanged.
//
// Byte checks at Install (mem::CodeMatches, call displacements wildcarded); a mismatch or a hook failure turns the lock off
// with one log line. Every read in the detour is mem::Rd (SEH-safe); the detour runs on the game's thread that called it.
#pragma once
#include "config.hpp"

namespace st::storylock {

void Install(const Config& cfg) noexcept;
bool Active() noexcept;            // the detours are in (guest, host_save=1, story_guest_lock=1)
unsigned RefusedCount() noexcept;  // main order starts / completions refused so far (any thread)

}  // namespace st::storylock
