// <mod dir>\link-status.json, read by the launcher's In-game page.
#pragma once
#include <cstdint>
#include <string>

namespace st::status {

struct Snapshot {
    const char* state = "idle";
    const char* transport = "";
    const char* route = "";
    const char* role = "none";
    const char* remote = "none";  // none | spawning | visible | failed
    char peer[48] = {};
    char reason[96] = {};
    char code[96] = {};
    char features_off[240] = {};  // the co-op features off on this game, with the reason ("" = all on)
    std::uint32_t rtt_ms = 0;
    // M1 (round 36): the online gate is in, and the game-server writes it failed locally (a host_save guest: all of hers)
    bool gate_on = false;
    std::uint32_t server_writes_blocked = 0;
    std::uint64_t rx = 0, tx = 0;
    // Round 49 (M15 G131; M2 G07 / G10 / G11 / G15): the link's diagnostics (link::Info): "net":{loss_permille, jitter_ms,
    // retransmits_per_s, tx_kbs, rx_kbs, kbs:{frames, world, speech, vehicle, save, assets, combat}, connecting_s, reject,
    // restarts, paced} and on Steam "steam":{pending, send_rate, ping_ms, quality, send_fail, send_limit, send_config}.
    bool net_valid = false;
    std::uint32_t loss_permille = 0, jitter_ms = 0, retransmits_x10 = 0, tx_bps = 0, rx_bps = 0, ch_bps[7] = {};
    std::uint32_t connecting_s = 0, restarts = 0;
    std::uint64_t paced = 0;
    char reject[24] = {};
    bool steam = false;
    std::int64_t steam_pending = -1;
    std::int32_t steam_send_rate = -1, steam_ping_ms = -1, steam_quality = -1;
    std::uint64_t steam_send_fail = 0, steam_send_limit = 0;
    const char* steam_send_config = "";
    bool local_valid = false;
    double local_pos[3] = {};
};

void Init(const std::wstring& mod_dir) noexcept;
// Game thread: hands the snapshot to a background writer (no file I/O here).
void Publish(const Snapshot& s) noexcept;
// Writer: atomic replace (tmp + MoveFileEx). Exposed for tools/tests.
void Write(const Snapshot& s) noexcept;

}  // namespace st::status
