// Round 39 (M5 G45, docs/coop-session.md "Mission steps and the guest's hold"): the pure part of mission_watch.cpp. Each
// mission graph handler run (the game's 0x1433A5B50: one mission graph reacting to one message, e.g. an arrival, a pickup,
// a cutscene's end) is a "node" (mission id, message hash). The host relays the nodes his game ran this world (SCN1 NODE,
// scene_rules.hpp); the guest compares hers with them, counts the ones she ran ahead of him, and (mission_hold=1) refuses
// the run of a node of an order the host leads that his game has not run yet: her copy of his story does not move alone.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::missionrules {

// The node table: a world's distinct (mission, message) pairs with their run counts. Fixed size, no allocation.
struct Node {
    std::uint32_t mission = 0;
    std::uint32_t msg = 0;
    std::uint32_t count = 0;
    std::uint16_t order_no = 0;  // 0 unknown
    bool main = false;
    bool sent = false;  // the host: relayed in the current pass
    std::uint32_t refused = 0;  // the guest: its runs refused (the hold)
};
struct NodeSet {
    static constexpr int kCap = 256;
    Node n[kCap] = {};
    int size = 0;
    unsigned dropped = 0;  // pairs not kept (the table full)
    void Clear() noexcept {
        size = 0;
        dropped = 0;
    }
    int Find(std::uint32_t mission, std::uint32_t msg) const noexcept {
        for (int i = 0; i < size; ++i)
            if (n[i].mission == mission && n[i].msg == msg) return i;
        return -1;
    }
    bool Has(std::uint32_t mission, std::uint32_t msg) const noexcept { return Find(mission, msg) >= 0; }
    // One more run of the pair: its new count (1 = its first run), 0 when the table is full (counted in dropped).
    std::uint32_t Add(std::uint32_t mission, std::uint32_t msg) noexcept {
        const int i = Find(mission, msg);
        if (i >= 0) return ++n[i].count;
        if (size >= kCap) {
            ++dropped;
            return 0;
        }
        Node& x = n[size++];
        x = Node{};
        x.mission = mission, x.msg = msg, x.count = 1;
        return 1;
    }
    // The peer's count for the pair (a relayed node): kept at the higher one. false when the table is full.
    bool Put(std::uint32_t mission, std::uint32_t msg, std::uint32_t count, std::uint16_t order_no, bool main) noexcept {
        int i = Find(mission, msg);
        if (i < 0) {
            if (size >= kCap) {
                ++dropped;
                return false;
            }
            i = size++;
            n[i] = Node{};
            n[i].mission = mission, n[i].msg = msg;
        }
        if (count > n[i].count) n[i].count = count;
        if (order_no) n[i].order_no = order_no, n[i].main = main;
        return true;
    }
    int MissionNodes(std::uint32_t mission) const noexcept {
        int k = 0;
        for (int i = 0; i < size; ++i) k += n[i].mission == mission ? 1 : 0;
        return k;
    }
};

// A run's log line is written on its 1st, 2nd, 4th, 8th ... run (then every 1024th): a node that fires each frame does not
// flood the log, and every new node is there.
inline bool LogRun(std::uint32_t count) noexcept {
    if (!count) return false;
    if (count >= 1024) return count % 1024 == 0;
    return (count & (count - 1)) == 0;
}

// The guest's decision for one handler run.
enum class Hold : std::uint8_t {
    run_off,        // mission_hold=0 / not the guest / the session not running
    run_global,     // no mission (a global handler) or the mission not resolved
    run_ret,        // the caller waits for a return value: never refused
    run_unsettled,  // her world (30 s) or the host's (10 s) just loaded
    run_no_feed,    // no NODE from the host (an older build, the link, the world not announced)
    run_not_led,    // the host does not have this order in progress (his ORD1)
    run_not_here,   // her game does not have it in progress either
    run_follows,    // the host's game ran this node already: she follows him
    refuse,         // an order the host leads, a step he has not taken: refused
};
struct HoldIn {
    bool on = false;          // mission_hold=1, the guest of a running host_save=1 session
    bool mission = false;     // the run's mission resolved (not a global handler)
    bool has_ret = false;     // the call has a return value pointer
    bool settled = false;     // her world and the host's announced world both settled
    bool feed = false;        // the host's NODE feed for his current world
    bool led = false;         // the mission is in the host's orders in progress (fresh ORD1)
    bool here = false;        // the mission is in progress in her game
    bool host_has = false;    // the host's game ran this (mission, message) this world
};
inline Hold HoldDecide(const HoldIn& in) noexcept {
    if (!in.on) return Hold::run_off;
    if (!in.mission) return Hold::run_global;
    if (in.has_ret) return Hold::run_ret;
    if (!in.settled) return Hold::run_unsettled;
    if (!in.feed) return Hold::run_no_feed;
    if (!in.led) return Hold::run_not_led;
    if (!in.here) return Hold::run_not_here;
    if (in.host_has) return Hold::run_follows;
    return Hold::refuse;
}
// Ahead of the host (a divergence, counted with the hold on or off): an order he leads, a node he has not run yet.
inline bool Ahead(const HoldIn& in) noexcept { return in.mission && in.feed && in.led && !in.host_has; }
inline const char* HoldName(Hold h) noexcept {
    switch (h) {
        case Hold::run_off: return "ran";
        case Hold::run_global: return "ran (no mission)";
        case Hold::run_ret: return "ran (a return value)";
        case Hold::run_unsettled: return "ran (the world just loaded)";
        case Hold::run_no_feed: return "ran (no host feed)";
        case Hold::run_not_led: return "ran (the host does not lead it)";
        case Hold::run_not_here: return "ran (not in progress here)";
        case Hold::run_follows: return "ran (the host ran it)";
        case Hold::refuse: return "REFUSED (the host leads this order)";
    }
    return "?";
}

// The host's table total on the wire (NODE total): kTotalOverflow when his table dropped a pair (full), so his feed is not
// complete and her hold must not read a missing pair as "he has not taken it" (review, round 39).
inline constexpr std::uint16_t kTotalOverflow = 0xFFFF;
inline std::uint16_t WireTotal(const NodeSet& s) noexcept {
    return s.dropped ? kTotalOverflow : static_cast<std::uint16_t>(s.size < kTotalOverflow ? s.size : kTotalOverflow - 1);
}
// Her copy of his feed is complete: his table and hers both kept every pair.
inline bool FeedComplete(unsigned host_total, unsigned her_dropped) noexcept { return host_total != kTotalOverflow && her_dropped == 0; }

inline constexpr double kSettleMs = 30000;      // her world: the load's own handler runs pass first
inline constexpr double kHostSettleMs = 10000;  // the host's announced world: his load's runs reach her first
inline constexpr double kNoteMs = 8000;         // the banner after a refusal
inline constexpr unsigned kSendPerTick = 4;     // the host's NODE sends per tick (the guest's scene queue is 16 deep)
inline constexpr double kResendMs = 30000;      // the host's whole table again (a lost message, a late guest)

inline bool Settled(double now, double world_ms, double host_world_ms) noexcept {
    return world_ms > 0 && host_world_ms > 0 && now - world_ms >= kSettleMs && now - host_world_ms >= kHostSettleMs;
}

// The guest's banner: "<host> leads this order (Order 5): its next step waits for them".
inline std::size_t HoldBanner(const char* host, int order_no, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    const char* h = host && *host ? host : "the host";
    if (order_no > 0) std::snprintf(out, cap, "%s leads this order (Order %d): its next step waits for them", h, order_no);
    else std::snprintf(out, cap, "%s leads this order: its next step waits for them", h);
    return std::strlen(out);
}

// "Order 5 (main, id 60)" / "id 1234" (not one of the orders in progress) / "no mission".
inline std::size_t MissionText(std::uint64_t mission, int order_no, bool main, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    if (!mission) std::snprintf(out, cap, "no mission");
    else if (order_no > 0) std::snprintf(out, cap, "Order %d (%s, id %llu)", order_no, main ? "main" : "sub", static_cast<unsigned long long>(mission));
    else std::snprintf(out, cap, "id %llu", static_cast<unsigned long long>(mission));
    return std::strlen(out);
}

}  // namespace st::missionrules
