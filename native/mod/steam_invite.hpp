// Round 48 (M14 G25): Steam invites and rich presence (steam_invite_rules.hpp for the rules and the file format;
// docs/coop-session.md "Link security and Steam invites"). No game UI of its own: Steam's friends list shows the
// presence; the only in-game text is one native info-log line when a running game hands a join request to the launcher.
#pragma once
#include <string>

#include "config.hpp"

namespace st::invite {

// Bootstrap (the mod's start-up thread, before LoadConfig): Steam's Join Game started this ds.exe with
// "+stranded_join <code>" on its command line. Writes <game>\stranded_together\join-request.txt and starts
// <game>\StrandedTogether.exe, whose Join tab takes the code. True when the launcher was started: the caller then ends this
// game (a co-op guest needs the launcher's set-up first). False (logged): no such argument, a bad code, or no launcher.
bool RelayCommandLineJoin(const std::wstring& game_dir) noexcept;

// After LoadConfig, before link::Start (game thread or the start-up thread): what this game advertises and takes.
void Init(const Config& cfg, const std::wstring& game_dir) noexcept;
// Game thread, every frame after steam::Pump (player_sync): rich presence on change, 337 join requests, and the link's
// worker-thread lines (LogFlushLater).
void Tick() noexcept;
// Game thread, the whole-mod emergency stop (dllmain GuardedEmergencyStop; Tick never runs again after it): takes the
// rich presence down ('connect' with the host's DST1 code, and 'status') and marks this module stopped.
void EmergencyStop() noexcept;

}  // namespace st::invite
