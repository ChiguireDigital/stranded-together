// Round 49 (M15 G131): the one-PC proofs of the Steam path (steam_selftest.hpp). Ported from Diamond Dogs Together's
// steam_online self-test stage P (the in-process pair), plus stage M: Messages to our own SteamID.
#include "steam_selftest.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "dev_tools.hpp"
#include "log.hpp"
#include "steam_owner.hpp"
#include "stcoop/link_crypto.hpp"
#include "stcoop/steam_link_harness.hpp"
#include "stcoop/steam_net_abi.hpp"
#include "stcoop/steam_transport.hpp"

namespace st::steamtest {
namespace {
namespace lab = stcoop::lab;
namespace sn = stcoop::steam_net;
namespace lk = stcoop::link;

constexpr std::int32_t kTestChannel = 0x5354;   // "ST": never the link's channel (0x4D47) nor the game's (0)
constexpr std::int32_t kSendReliable = 0x08;    // k_nSteamNetworkingSend_Reliable

std::int32_t g_rate_min = 0, g_rate_max = 0, g_buffer = 0;
std::atomic<bool> g_running{false};
char g_last[200] = "not run";

lab::SteamTransport g_ta, g_tb;
lab::LinkHarnessEnd g_ha, g_hb;
lab::SteamNetApi g_api{};

std::uint64_t Ms() noexcept { return GetTickCount64(); }

int TestResolve(void*, lab::SteamNetApi& out, const char*& reason) noexcept {
    out = g_api;
    reason = nullptr;
    return 1;
}
bool SendA(void*, const lab::Endpoint& to, const std::uint8_t* data, std::size_t size) noexcept {
    const lab::WireChunk chunk{data, size};
    return g_ta.transmit_to(to, &chunk, 1, true);
}
bool SendB(void*, const lab::Endpoint& to, const std::uint8_t* data, std::size_t size) noexcept {
    const lab::WireChunk chunk{data, size};
    return g_tb.transmit_to(to, &chunk, 1, true);
}
void DatagramA(void*, const std::uint8_t* d, std::size_t n, const lab::Endpoint& f) noexcept { g_ha.OnDatagram(d, n, f, Ms()); }
void DatagramB(void*, const std::uint8_t* d, std::size_t n, const lab::Endpoint& f) noexcept { g_hb.OnDatagram(d, n, f, Ms()); }
void IdleA(void*) noexcept { g_ha.OnIdle(Ms()); }
void IdleB(void*) noexcept { g_hb.OnIdle(Ms()); }
void TransportLog(const char* line) noexcept {  // transport lines end with \r\n
    char buf[512];
    std::strncpy(buf, line ? line : "", sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    for (char* p = buf; *p; ++p)
        if (*p == '\r' || *p == '\n') *p = 0;
    Log("[steamtest] %s", buf);
}

// ---- SEH thunks (no C++ objects with destructors inside __try)
bool TryCreatePair(sn::ISteamNetworkingSockets012Abi* s, std::uint32_t* a, std::uint32_t* b, bool* fault) noexcept {
    __try {
        return s->CreateSocketPair(a, b, false, nullptr, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
        return false;
    }
}
void TryCloseConnection(sn::ISteamNetworkingSockets012Abi* s, std::uint32_t h, bool* fault) noexcept {
    __try {
        s->CloseConnection(h, 0, nullptr, false);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
    }
}
std::int32_t TrySendSelf(sn::ISteamNetworkingMessages002Abi* m, const sn::Identity* id, const void* d, std::uint32_t n, bool* fault) noexcept {
    __try {
        return m->SendMessageToUser(*id, d, n, kSendReliable | sn::kSendAutoRestartBrokenSession, kTestChannel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
        return -1;
    }
}
std::int32_t TryReceive(sn::ISteamNetworkingMessages002Abi* m, void** out, std::int32_t max, bool* fault) noexcept {
    __try {
        return m->ReceiveMessagesOnChannel(kTestChannel, out, max);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
        return -1;
    }
}
void TryRelease(void* message, bool* fault) noexcept {
    __try {
        const sn::MessageReleaseFn release = sn::MessageRelease(message);
        if (release) release(message);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
    }
}
std::int32_t TryInfo(sn::ISteamNetworkingMessages002Abi* m, const sn::Identity* id, void* info, bool* fault) noexcept {
    __try {
        return m->GetSessionConnectionInfo(*id, info, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
        return -1;
    }
}
bool TryCloseSession(sn::ISteamNetworkingMessages002Abi* m, const sn::Identity* id, bool* fault) noexcept {
    __try {
        return m->CloseSessionWithUser(*id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
        return false;
    }
}

void RandomSecret(char (&out)[lk::kSecretChars]) noexcept {
    std::uint8_t bytes[lk::kSecretChars]{};
    BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    for (std::size_t i = 0; i < lk::kSecretChars; ++i) out[i] = lk::kCrockford[bytes[i] & 31];
    lk::SecureZero(bytes, sizeof(bytes));
}

void Fault(const char* where) noexcept {
    if (g_api.on_fault) g_api.on_fault(g_api.fault_ctx, where);
}

// Stage P: two of our transports on the connection leg of an in-process pair (no network).
const char* RunPair(std::uint64_t deadline) noexcept {
    const std::uint32_t frames = 500, rel = 64;
    bool fault = false;
    std::uint32_t a = 0, b = 0;
    if (!TryCreatePair(g_api.sockets, &a, &b, &fault) || fault || !a || !b) {
        if (fault) Fault("selftest_pair");
        return fault ? "fault" : "pair_create";
    }
    lab::SteamTransportConfig ca{}, cb{};
    ca.role = lab::SteamRole::host;
    cb.role = lab::SteamRole::guest;
    ca.leg = cb.leg = lab::SteamLeg::connection;
    ca.conn = a;
    cb.conn = b;
    ca.resolve = cb.resolve = &TestResolve;
    ca.log = &TransportLog;   // one end logs its steam= lines (the send config among them)
    cb.log = nullptr;
    ca.send_rate_min = g_rate_min;
    ca.send_rate_max = g_rate_max;
    ca.send_buffer = g_buffer;
    lab::SteamSink sa{}, sb{};
    sa.on_datagram = &DatagramA;
    sa.on_idle = &IdleA;
    sb.on_datagram = &DatagramB;
    sb.on_idle = &IdleB;
    char secret[lk::kSecretChars]{};
    RandomSecret(secret);
    const std::uint64_t start = Ms();
    g_ha.Start(lk::Role::host, false, lab::Endpoint{}, secret, "selftest", &SendA, nullptr, start);
    g_hb.Start(lk::Role::guest, false, lab::kConnectionEndpoint, secret, "selftest", &SendB, nullptr, start);
    lk::SecureZero(secret, sizeof(secret));
    const char* reason = nullptr;
    if (!g_ta.start(ca, sa) || !g_tb.start(cb, sb)) reason = "pair_thread";
    while (!reason && !(g_ha.Connected() && g_hb.Connected()) && Ms() - start < 3000 && Ms() < deadline) Sleep(2);
    if (!reason && !(g_ha.Connected() && g_hb.Connected())) reason = "pair_handshake";
    std::uint64_t hs_ms = 0, frames_rx = 0, rel_rx = 0;
    if (!reason) {
        hs_ms = Ms() - start;
        for (std::uint32_t i = 0; i < frames && Ms() < deadline; ++i) {
            while (g_tb.steam_stats().ring_depth > 32 && Ms() < deadline) Sleep(1);
            g_hb.SendFrame(i, Ms());
        }
        const std::uint64_t wait = Ms();
        while (g_ha.GetCounters().frames_rx < frames && Ms() - wait < 3000 && Ms() < deadline) Sleep(2);
        for (std::uint32_t i = 0; i < rel && Ms() < deadline;) {
            const lk::ReliableResult q = g_ha.SendReliable(2, i);
            if (q == lk::ReliableResult::queued || q == lk::ReliableResult::replaced) ++i;
            else Sleep(5);
        }
        const std::uint64_t rel_wait = Ms();
        while (g_hb.GetCounters().rel_rx < rel && Ms() - rel_wait < 5000 && Ms() < deadline) Sleep(5);
        frames_rx = g_ha.GetCounters().frames_rx;
        rel_rx = g_hb.GetCounters().rel_rx;
    }
    g_ta.stop();
    g_tb.stop();
    const lab::SteamTransportStats x = g_ta.steam_stats(), y = g_tb.steam_stats();
    TryCloseConnection(g_api.sockets, a, &fault);
    TryCloseConnection(g_api.sockets, b, &fault);
    if (fault) Fault("selftest_close");
    Log("[steamtest] P: pair handshake %llu ms, frames %llu/%u, reliable %llu/%u, released %llu/%llu, bad identity %llu, send_fail %llu, "
        "faults %llu, send config %s",
        static_cast<unsigned long long>(hs_ms), static_cast<unsigned long long>(frames_rx), frames, static_cast<unsigned long long>(rel_rx), rel,
        static_cast<unsigned long long>(x.release + y.release), static_cast<unsigned long long>(x.received + y.received),
        static_cast<unsigned long long>(x.bad_identity + y.bad_identity), static_cast<unsigned long long>(x.send_fail + y.send_fail),
        static_cast<unsigned long long>(x.faults + y.faults), lab::SendConfigStateName(g_ta.send_config_state()));
    if (fault || x.faults || y.faults) return "fault";
    if (reason) return reason;
    if (x.bad_identity + y.bad_identity) return "pair_identity";
    if (frames_rx != frames || g_ha.GetCounters().frames_bad) return "pair_frames";
    if (rel_rx != rel || g_hb.GetCounters().rel_bad) return "pair_reliable";
    if (x.release + y.release != x.received + y.received) return "pair_release";
    if ((g_rate_min || g_rate_max || g_buffer) && g_ta.send_config_state() != lab::SendConfigState::ok) return "send_config";
    return nullptr;
}

// Stage E (only after M delivered): two of OUR transports on the Messages leg (the link's real leg), both addressed to our
// own SteamID on two test channels (host rx 0x5355 / tx 0x5356, guest the other way), two link v2 ends: the handshake,
// frames and reliable messages through SendMessageToUser / ReceiveMessagesOnChannel, the host's poll-accept, the guest's
// host filter and the quick status (GetSessionConnectionInfo's third argument) on the real steamclient. nullptr = ok.
const char* RunMessagesPair(std::uint64_t self, std::uint64_t deadline) noexcept {
    const std::uint32_t frames = 300, rel = 32;
    lab::SteamTransportConfig ca{}, cb{};
    ca.role = lab::SteamRole::host;
    cb.role = lab::SteamRole::guest;
    ca.leg = cb.leg = lab::SteamLeg::messages;
    ca.self_id = cb.self_id = 0;   // our own id IS the peer here (never in a real link: self_id filters it)
    cb.host_id = self;
    ca.channel_rx = cb.channel_tx = 0x5355;
    ca.channel_tx = cb.channel_rx = 0x5356;
    ca.resolve = cb.resolve = &TestResolve;
    ca.log = &TransportLog;
    cb.log = nullptr;
    lab::SteamSink sa{}, sb{};
    sa.on_datagram = &DatagramA;
    sa.on_idle = &IdleA;
    sb.on_datagram = &DatagramB;
    sb.on_idle = &IdleB;
    char secret[lk::kSecretChars]{};
    RandomSecret(secret);
    const std::uint64_t start = Ms();
    g_ha.Start(lk::Role::host, false, lab::Endpoint{}, secret, "selftest", &SendA, nullptr, start);
    g_hb.Start(lk::Role::guest, false, lab::SteamEndpoint(self), secret, "selftest", &SendB, nullptr, start);
    lk::SecureZero(secret, sizeof(secret));
    const char* reason = nullptr;
    if (!g_ta.start(ca, sa) || !g_tb.start(cb, sb)) reason = "messages_thread";
    if (!reason) g_ta.add_known(self, lab::KnownKind::guest);
    while (!reason && !(g_ha.Connected() && g_hb.Connected()) && Ms() - start < 8000 && Ms() < deadline) Sleep(5);
    if (!reason && !(g_ha.Connected() && g_hb.Connected())) reason = "messages_handshake";
    std::uint64_t hs_ms = 0, frames_rx = 0, rel_rx = 0;
    if (!reason) {
        hs_ms = Ms() - start;
        for (std::uint32_t i = 0; i < frames && Ms() < deadline; ++i) {
            while (g_tb.steam_stats().ring_depth > 32 && Ms() < deadline) Sleep(1);
            g_hb.SendFrame(i, Ms());
            if ((i & 15) == 15) Sleep(2);
        }
        const std::uint64_t wait = Ms();
        while (g_ha.GetCounters().frames_rx < frames && Ms() - wait < 4000 && Ms() < deadline) Sleep(5);
        for (std::uint32_t i = 0; i < rel && Ms() < deadline;) {
            const lk::ReliableResult q = g_ha.SendReliable(2, i);
            if (q == lk::ReliableResult::queued || q == lk::ReliableResult::replaced) ++i;
            else Sleep(5);
        }
        const std::uint64_t rel_wait = Ms();
        while (g_hb.GetCounters().rel_rx < rel && Ms() - rel_wait < 6000 && Ms() < deadline) Sleep(5);
        frames_rx = g_ha.GetCounters().frames_rx;
        rel_rx = g_hb.GetCounters().rel_rx;
        const std::uint64_t quick_wait = Ms();   // the quick status is read every kRouteMs
        while (!g_tb.steam_stats().quick_valid && Ms() - quick_wait < 1500) Sleep(20);
    }
    const lab::SteamTransportStats x = g_ta.steam_stats(), y = g_tb.steam_stats();
    g_ta.stop();
    g_tb.stop();
    bool fault = false;
    sn::Identity id{};
    sn::MakeSteamIdentity(self, id);
    TryCloseSession(g_api.messages, &id, &fault);
    if (fault) Fault("selftest_messages_close");
    Log("[steamtest] E: messages-leg handshake %llu ms, frames %llu/%u (lost %llu: unreliable), reliable %llu/%u, released %llu/%llu, "
        "accepted %llu, bad identity %llu, send_fail %llu, faults %llu; quick status %s (polls %llu, ping %d ms, send rate %d B/s, "
        "pending %d B, quality %d)",
        static_cast<unsigned long long>(hs_ms), static_cast<unsigned long long>(frames_rx), frames,
        static_cast<unsigned long long>(frames > frames_rx ? frames - frames_rx : 0), static_cast<unsigned long long>(rel_rx), rel,
        static_cast<unsigned long long>(x.release + y.release), static_cast<unsigned long long>(x.received + y.received),
        static_cast<unsigned long long>(x.accepted), static_cast<unsigned long long>(x.bad_identity + y.bad_identity),
        static_cast<unsigned long long>(x.send_fail + y.send_fail), static_cast<unsigned long long>(x.faults + y.faults),
        y.quick_valid ? "read" : "NOT read", static_cast<unsigned long long>(y.quick_polls), y.ping_ms, y.send_rate,
        y.pending_reliable + y.pending_unreliable, y.quality_local);
    if (fault || x.faults || y.faults) return "fault";
    if (reason) return reason;
    if (frames_rx * 10 < frames * 9 || g_ha.GetCounters().frames_bad) return "messages_frames";   // unreliable: 90 % is the bar
    if (rel_rx != rel || g_hb.GetCounters().rel_bad) return "messages_reliable";
    if (x.release + y.release != x.received + y.received) return "messages_release";
    if (!y.quick_valid) return "quick_status";
    return nullptr;
}

// Stage M: SendMessageToUser to our own SteamID on the test channel; delivered back in this process or not.
// Returns "delivered", "not_delivered" or "fault".
const char* RunSelfMessages(std::uint64_t self) noexcept {
    bool fault = false;
    sn::Identity id{};
    sn::MakeSteamIdentity(self, id);
    const char payload[16] = "ST-SELFTEST-M01";
    const std::int32_t sent = TrySendSelf(g_api.messages, &id, payload, sizeof(payload), &fault);
    std::uint32_t got = 0, matched = 0, from_self = 0;
    const std::uint64_t start = Ms();
    while (!fault && Ms() - start < 6000 && !got) {
        void* msgs[8]{};
        const std::int32_t n = TryReceive(g_api.messages, msgs, 8, &fault);
        for (std::int32_t i = 0; !fault && i < n && i < 8; ++i) {
            const sn::MessageView v = sn::ReadMessage(msgs[i]);
            ++got;
            if (v.size == static_cast<std::int32_t>(sizeof(payload)) && v.data && std::memcmp(v.data, payload, sizeof(payload)) == 0) ++matched;
            std::uint64_t from = 0;
            if (v.identity && sn::IdentitySteamId(*v.identity, from) && from == self) ++from_self;
            TryRelease(msgs[i], &fault);
        }
        if (!got) Sleep(50);
    }
    static std::uint8_t info[sn::kConnInfoSize];
    std::memset(info, 0, sizeof(info));
    const std::int32_t state = fault ? -1 : TryInfo(g_api.messages, &id, info, &fault);
    const bool closed = fault ? false : TryCloseSession(g_api.messages, &id, &fault);
    if (fault) {
        Fault("selftest_messages");
        Log("[steamtest] M: a call into steamclient faulted (the fault latch is set)");
        return "fault";
    }
    Log("[steamtest] M: SendMessageToUser(self) result %d (1 = ok), received %u (matching %u, from our own id %u) in %llu ms, "
        "session state %d, closed %d",
        sent, got, matched, from_self, static_cast<unsigned long long>(Ms() - start), state, closed ? 1 : 0);
    return matched ? "delivered" : "not_delivered";
}

DWORD WINAPI SelftestThread(void*) {
    const std::uint64_t deadline = Ms() + 45000;
    Log("[steamtest] start: the one-PC proofs of the Steam path (no partner; nothing leaves this PC but our own Steam client's calls)");
    steam::WantPump(true);
    if (steam::GetPhase() == steam::Phase::failed) steam::RetryAfterFailure(false);
    while (steam::GetPhase() == steam::Phase::waiting_for_steam && Ms() < deadline) Sleep(50);
    const char* verdict = "fail";
    const char* why = nullptr;
    const char* m = "not_run";
    const char* e = "not_run";
    if (steam::GetPhase() != steam::Phase::ready) {
        why = steam::FailReason();
        if (!why || !why[0]) why = "steam_not_ready";
    } else {
        g_api = steam::Api();
        Log("[steamtest] G: Steam ready (Messages002 %s, Sockets012 %s, Utils004 %s)", g_api.messages ? "yes" : "no",
            g_api.sockets ? "yes" : "no", g_api.utils ? "yes" : "no");
        if (!g_api.sockets || !g_api.messages || !g_api.utils) {
            why = "iface_missing";
        } else if ((why = RunPair(deadline)) == nullptr) {
            m = RunSelfMessages(steam::SelfId());
            if (std::strcmp(m, "fault") == 0) {
                why = "fault";
            } else if (std::strcmp(m, "delivered") == 0) {
                // Stage E: our Messages-leg transports end to end through our own SteamID.
                why = RunMessagesPair(steam::SelfId(), deadline);
                e = why ? why : "ok";
                if (!why) verdict = "pass";
            } else {
                verdict = "pass";   // P passed; Messages to self is not delivered: E cannot run (logged)
            }
        }
    }
    std::snprintf(g_last, sizeof(g_last), "verdict %s%s%s; messages to self %s; messages-leg pair %s", verdict, why ? ", reason " : "",
                  why ? why : "", m, e);
    Log("[steamtest] verdict %s%s%s: in-process pair %s, messages-leg transports through our own SteamID %s, Messages to our own SteamID %s",
        verdict, why ? " (" : "", why ? why : "", why && std::strcmp(e, "not_run") == 0 ? "failed or not run" : "ok (handshake, 500 frames, 64 reliable in order, all released)", e,
        std::strcmp(m, "delivered") == 0       ? "DELIVERED in one process"
        : std::strcmp(m, "not_delivered") == 0 ? "NOT delivered (steamclient has no route to its own identity)"
                                               : m);
    g_running.store(false);
    return 0;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_rate_min = static_cast<std::int32_t>(cfg.steam_send_rate_min_kbs) * 1024;
    g_rate_max = static_cast<std::int32_t>(cfg.steam_send_rate_max_kbs) * 1024;
    g_buffer = static_cast<std::int32_t>(cfg.steam_send_buffer_kb) * 1024;
}

bool Command(int op, char* msg, std::size_t cap) noexcept {
    if (op == 0) return std::snprintf(msg, cap, "steam selftest: %s%s", g_running.load() ? "running; last " : "", g_last), true;
    if (op != 1) return std::snprintf(msg, cap, "steam selftest: 0 status, 1 run"), false;
    const bool gate = automation::Enabled() || (dev::Enabled() && dev::RealSaveRefusal() == nullptr);
    if (!gate) return std::snprintf(msg, cap, "steam selftest: hidden runs, or dev tools on a sandboxed save only"), false;
    if (g_running.exchange(true)) return std::snprintf(msg, cap, "steam selftest: already running"), false;
    HANDLE t = CreateThread(nullptr, 0, &SelftestThread, nullptr, 0, nullptr);
    if (!t) {
        g_running.store(false);
        Log("[steamtest] the self-test thread did not start (error %lu)", GetLastError());
        return std::snprintf(msg, cap, "steam selftest: no thread"), false;
    }
    CloseHandle(t);
    return std::snprintf(msg, cap, "steam selftest: started ('[steamtest] ...' lines, the verdict last)"), true;
}

}  // namespace st::steamtest
