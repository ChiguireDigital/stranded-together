// Round 49 (M15 G131; M2 G07 / G15, docs/coop-session.md "Steam networking"): the link's diagnostics as pure rules: rates
// from two counter snapshots (total and per reliable channel), the 10 s '[link] stats' line, the plain-language text for a
// link rejection (the guest's title label and its one native info-log line) and the launcher's "connecting too long" rule.
// Header-only, no game or Windows dependency (tests/steam_transport_tests.cpp).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace st::netstats {

// Channel 0: the unreliable traffic (pose, joint, name, gear, sound, vehicle and drive frames, keepalives, acks and the
// link headers: the link's total minus the reliable payloads); 1..6 the reliable channels (link_protocol.hpp kPackOrder).
inline constexpr unsigned kChannels = 7;
inline const char* ChannelName(unsigned ch) noexcept {
    switch (ch) {
        case 0: return "frames";
        case 1: return "world";
        case 2: return "speech";
        case 3: return "vehicle";
        case 4: return "save";
        case 5: return "assets";
        case 6: return "combat";
        default: return "?";
    }
}

struct Counters {
    std::uint64_t tx_bytes = 0, rx_bytes = 0;        // the link session's DATA bytes (stcoop::link::SessionStats)
    std::uint64_t rel_bytes[kChannels] = {};        // reliable payload bytes sent per channel (index 0 unused)
    std::uint64_t retransmits = 0;                  // reliable retransmissions, all channels
};

struct Rates {
    bool valid = false;
    std::uint32_t tx_bps = 0, rx_bps = 0;           // bytes per second
    std::uint32_t ch_bps[kChannels] = {};           // [0] = frames (the rest of tx), [1..6] the reliable channels
    std::uint32_t retransmits_x10 = 0;              // retransmissions per second x10
};

inline std::uint32_t PerSecond(std::uint64_t delta, std::uint64_t dt_ms) noexcept {
    if (!dt_ms) return 0;
    const std::uint64_t v = delta * 1000u / dt_ms;
    return v > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(v);
}
// `b` taken dt_ms after `a`. A counter that went down (a new session's stats) reads as 0 for that window.
inline Rates RatesOf(const Counters& a, const Counters& b, std::uint64_t dt_ms) noexcept {
    Rates r;
    if (!dt_ms) return r;
    const auto d = [](std::uint64_t x, std::uint64_t y) noexcept { return y >= x ? y - x : 0; };
    r.valid = true;
    const std::uint64_t tx = d(a.tx_bytes, b.tx_bytes);
    r.tx_bps = PerSecond(tx, dt_ms);
    r.rx_bps = PerSecond(d(a.rx_bytes, b.rx_bytes), dt_ms);
    std::uint64_t reliable = 0;
    for (unsigned ch = 1; ch < kChannels; ++ch) {
        const std::uint64_t c = d(a.rel_bytes[ch], b.rel_bytes[ch]);
        reliable += c;
        r.ch_bps[ch] = PerSecond(c, dt_ms);
    }
    r.ch_bps[0] = PerSecond(tx > reliable ? tx - reliable : 0, dt_ms);
    r.retransmits_x10 = PerSecond(d(a.retransmits, b.retransmits) * 10u, dt_ms);
    return r;
}

// "12.3" for a bytes-per-second value in KB/s (one decimal).
inline std::string Kbs(std::uint32_t bps) {
    char b[24];
    std::snprintf(b, sizeof(b), "%u.%u", bps / 1024u, (bps % 1024u) * 10u / 1024u);
    return b;
}

struct Line {
    const char* state = "off";
    const char* transport = "udp";
    std::uint32_t window_s = 10;
    std::uint32_t rtt_ms = 0, jitter_ms = 0, loss_permille = 0;
    Rates rates;
    // Steam only (transport == "steam")
    bool steam = false;
    const char* route = "";
    std::int64_t pending = -1;                       // bytes Steam has not sent yet (-1 unknown)
    std::int32_t send_rate = -1;                     // Steam's estimate, bytes per second (-1 unknown)
    std::int32_t ping_ms = -1, quality_permille = -1;
    std::uint64_t send_fail = 0, send_limit = 0, ring_full = 0, paced = 0;
    std::uint32_t restarts = 0;
};
// One '[link] stats' line (without the "[link] " area tag): the window, the state, RTT, jitter, loss, retransmissions per
// second, the KB/s sent per channel and received, and on Steam the pending bytes, Steam's send rate and the failed sends.
inline std::string StatsLine(const Line& l) {
    char head[192];
    std::snprintf(head, sizeof(head), "stats %us: %s over %s, rtt %u ms, jitter %u ms, loss %u.%u %%, retransmits %u.%u/s", l.window_s, l.state,
                  l.transport, l.rtt_ms, l.jitter_ms, l.loss_permille / 10u, l.loss_permille % 10u, l.rates.retransmits_x10 / 10u,
                  l.rates.retransmits_x10 % 10u);
    std::string s = head;
    s += ", tx " + Kbs(l.rates.tx_bps) + " KB/s (";
    for (unsigned ch = 0; ch < kChannels; ++ch) {
        if (ch) s += ", ";
        s += ChannelName(ch);
        s += ' ';
        s += Kbs(l.rates.ch_bps[ch]);
    }
    s += "), rx " + Kbs(l.rates.rx_bps) + " KB/s";
    if (l.steam) {
        char st[256];
        std::snprintf(st, sizeof(st), "; steam route %s, pending %lld B, send rate %d B/s, ping %d ms, quality %d, send_fail %llu (limit %llu), "
                                      "ring_full %llu, paced ticks %llu, restarts %u",
                      l.route && l.route[0] ? l.route : "none", static_cast<long long>(l.pending), l.send_rate, l.ping_ms, l.quality_permille,
                      static_cast<unsigned long long>(l.send_fail), static_cast<unsigned long long>(l.send_limit),
                      static_cast<unsigned long long>(l.ring_full), static_cast<unsigned long long>(l.paced), l.restarts);
        s += st;
    }
    return s;
}

// G11: a link rejection in plain words. `reason` is stcoop::link::RejectReasonName (bad_code, build_mismatch, busy,
// pinned, role_mismatch, proto_mismatch, mode_mismatch); "" or "none" gives "".
inline std::string RejectText(const char* reason) {
    if (!reason || !reason[0] || !std::strcmp(reason, "none")) return std::string();
    const std::string r = reason;
    if (r == "build_mismatch" || r == "proto_mismatch") return "Can't join: different Stranded Together versions (update both)";
    if (r == "bad_code") return "Can't join: the join code does not match the host's game";
    if (r == "busy") return "Can't join: the host already has a partner";
    if (r == "pinned") return "Can't join: the host's game took another partner this session";
    if (r == "role_mismatch") return "Can't join: both games are set up as the same role";
    if (r == "mode_mismatch") return "Can't join: the two games run different co-op modes";
    return "Can't join: the host refused the connection (" + r + ")";
}

// The same for the guest's title label (at most 46 characters, coop_rules.hpp TitleLabel).
inline std::string RejectTitle(const char* reason) {
    if (!reason || !reason[0] || !std::strcmp(reason, "none")) return std::string();
    const std::string r = reason;
    if (r == "build_mismatch" || r == "proto_mismatch") return "Can't join: versions differ, update both";
    if (r == "bad_code") return "Can't join: the join code does not match";
    if (r == "busy") return "Can't join: the host already has a partner";
    if (r == "pinned") return "Can't join: the host took another partner";
    if (r == "role_mismatch") return "Can't join: both games set up as the same role";
    if (r == "mode_mismatch") return "Can't join: different co-op modes";
    return "Can't join: the host refused the connection";
}

// G15: the guest's link has been connecting (never linked, or reconnecting) for `connecting_s` seconds: from
// kConnectingSlowS on the launcher shows its checklist instead of "a few seconds".
inline constexpr std::uint32_t kConnectingSlowS = 60;
inline bool ConnectingTooLong(const char* state, std::uint32_t connecting_s) noexcept {
    if (!state) return false;
    const bool waiting = !std::strcmp(state, "connecting") || !std::strcmp(state, "reconnecting") || !std::strcmp(state, "handshake");
    return waiting && connecting_s >= kConnectingSlowS;
}

}  // namespace st::netstats
