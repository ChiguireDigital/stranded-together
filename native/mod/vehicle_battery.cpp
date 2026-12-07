// Round 44 (M10 G83): a shared vehicle's battery follows its owner (vehicle_battery.hpp; the pure part in vehicle_battery_rules.hpp;
// docs/coop-session.md "Vehicle battery").
#include "vehicle_battery.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

#include "automation.hpp"
#include "dev_tools.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "vehicle_battery_rules.hpp"
#include "vehicle_drive.hpp"
#include "vehicle_share.hpp"
#include "vehicle_wire.hpp"

namespace st::vbattery {
namespace {
namespace R = vbat;
namespace mem = partner::mem;
using game::WorldTransform;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the game's sites (verified in Ghidra, round 44)
// The race reset 0x142D6ED80 (its full-charge step at 0x142D6EE21): Repair vt+0x118, then the battery object [entity +0x898]:
// +0x08 = +0x0C, the notify 0x142F5A260, +0x34 = 0. The same step is in the garage 0x142D5CA10 and the repair callback 0x142D26230.
// The notify: when +0x48 bit 0 is set it posts the battery event (0x70B73CDE) and clears the bit.
constexpr std::uintptr_t kResetSite = 0x142D6EE21, kNotify = 0x142F5A260;
constexpr std::uintptr_t kEBattery = 0x898, kBatCur = 0x08, kBatMax = 0x0C, kBatFlags = 0x48;
constexpr std::uintptr_t kUBattery = 0x154;  // the unit's stored battery (a 0..1 fraction; read for the log only)
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kResetSite, "48 8B 06 48 8B CE FF 90 18 01 00 00 48 8B 8E 98 08 00 00 8B 41 0C 89 41 08 E8 21 B4 1E 00 48 8B 86 98 08 00 00 44 89 70 34",
     "the race reset's full charge (entity +0x898: +0x08 = +0x0C, notify, +0x34 = 0)"},
    {kNotify, "40 53 48 83 EC 30 F6 41 48 01 48 8B D9 74 1E 45 33 C9 C7 44 24 20 00 00", "the battery notify (+0x48 bit 0)"},
};
// clang-format on

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
bool g_on = false, g_gate = false, g_guest_charge = false, g_fault = false;
unsigned g_checks_ok = 0, g_checks_n = 0;
double g_now = 0, g_last_send = -1e18, g_last_own_poll = -1e18, g_last_status = -1e18;
std::uint32_t g_load = 0xFFFFFFFFu;
struct OwnSeen {
    std::uint8_t owner = R::kOwnerHost;
    std::uint32_t epoch = 0;
};
std::map<std::uint32_t, OwnSeen> g_seen;  // host id -> our last VOWN view
struct ApplyLog {
    std::uint32_t epoch = 0xFFFFFFFFu;
    double last_ms = -1e18;
};
std::map<std::uint32_t, ApplyLog> g_apply_log;
std::map<std::uint32_t, R::GuestMemo> g_guest_memo;  // the host: the guest's last value applied per vehicle (her rise once per change)
unsigned g_rises = 0, g_rise_done = 0;
unsigned g_tx = 0, g_tx_fail = 0, g_handoffs = 0, g_rx = 0, g_rx_bad = 0, g_rx_world = 0, g_applied = 0, g_same = 0, g_skipped = 0, g_refused = 0, g_write_fail = 0;
unsigned g_dev = 0;
bool g_peer_logged = false;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
std::uint8_t WeAre() { return g_role == 1 ? R::kOwnerHost : R::kOwnerGuest; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}

bool CallNotify(std::uintptr_t b) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t)>(A(kNotify))(b);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// The write: the charge, the notify-pending bit, the game's own notify. SEH-guarded.
bool WriteCharge(std::uintptr_t b, float cur) noexcept {
    __try {
        *reinterpret_cast<volatile float*>(b + kBatCur) = cur;
        *reinterpret_cast<volatile std::uint32_t*>(b + kBatFlags) |= 1u;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return CallNotify(b);
}

// A shared vehicle's battery object and its charge / maximum. False: no entity, or not plausible.
bool ReadBattery(std::uintptr_t entity, std::uintptr_t* bat, float* cur, float* max) {
    if (!entity) return false;
    const std::uintptr_t b = mem::Q(entity + kEBattery);
    float c = 0, m = 0;
    if (!b || !mem::Rd(b + kBatCur, c) || !mem::Rd(b + kBatMax, m) || !R::Plausible(c, m)) return false;
    if (bat) *bat = b;
    if (cur) *cur = c;
    if (max) *max = m;
    return true;
}
float UnitFraction(std::uintptr_t unit) {
    float f = -1;
    if (!unit || !mem::Rd(unit + kUBattery, f) || !std::isfinite(f)) return -1;
    return f;
}
void OwnView(std::uint32_t host_id, std::uint8_t* owner, std::uint32_t* epoch) {
    *owner = R::kOwnerHost, *epoch = 0;
    vdrive::OwnerOf(host_id, owner, epoch);
}
bool SamPos(double (&p)[3]) {
    game::Entity* e = nullptr;
    WorldTransform wt{};
    if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &wt)) return false;
    p[0] = wt.pos.x, p[1] = wt.pos.y, p[2] = wt.pos.z;
    return true;
}
double DistXf(const vshare::Unit& u, const double (&p)[3]) {
    if (!u.has_xf) return 1e18;
    const double dx = u.xf.pos.x - p[0], dy = u.xf.pos.y - p[1], dz = u.xf.pos.z - p[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
std::uint32_t OurWorld() {
    std::uint32_t c = 0;
    vshare::WorldReadyNow(&c);
    return c;
}

bool SendMsg(R::Msg& m) {
    m.from = WeAre();
    m.world = OurWorld();
    m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(g_now) & 0xFFFFFFFFu);
    std::uint8_t buf[R::kMaxSize];
    const std::size_t n = R::Encode(m, buf, sizeof(buf));
    if (!n || !vshare::SendEvent(buf, n)) {
        if (++g_tx_fail <= 4) Log("[vbat] %s: VBT1 not sent (%s)", RoleName(), n ? "the vehicle outbox refused it" : "a field out of range");
        return false;
    }
    ++g_tx;
    return true;
}

// ---------------------------------------------------------------- the owner's side
// The periodic VBT1: the shared vehicles we own within kSendRadiusM of our Sam (nearest first, at most 16).
void SendPeriodic() {
    static vshare::Unit units[128];
    const std::size_t n = vshare::SharedUnits(units, 128);
    double sam[3] = {};
    const bool have_sam = SamPos(sam);
    struct Pick {
        std::size_t i;
        double d;
    };
    std::vector<Pick> picks;
    for (std::size_t i = 0; i < n; ++i) {
        const vshare::Unit& u = units[i];
        if (!u.entity) continue;
        std::uint8_t owner = 0;
        std::uint32_t epoch = 0;
        OwnView(u.key.id, &owner, &epoch);
        if (owner != WeAre()) continue;
        const double d = have_sam ? DistXf(u, sam) : 0;
        if (d > R::kSendRadiusM) continue;
        picks.push_back({i, d});
    }
    std::sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) { return a.d < b.d; });
    if (picks.size() > R::kMaxEntries) picks.resize(R::kMaxEntries);
    R::Msg m;
    m.reason = R::Reason::periodic;
    for (const Pick& p : picks) {
        const vshare::Unit& u = units[p.i];
        float cur = 0, max = 0;
        if (!ReadBattery(u.entity, nullptr, &cur, &max)) continue;
        R::Entry& e = m.e[m.n++];
        e.host_id = u.key.id, e.kind = u.key.kind, e.owner = WeAre(), e.cur = cur, e.max = max;
        std::uint8_t owner = 0;
        OwnView(u.key.id, &owner, &e.epoch);
    }
    if (!m.n) return;
    SendMsg(m);
}

// The handoff: our VOWN view of a vehicle went from us to the partner (a grant on the host, a release handed back on the guest):
// our charge goes to the new owner at once, at the new epoch.
void PollOwnership() {
    static vshare::Unit units[128];
    const std::size_t n = vshare::SharedUnits(units, 128);
    for (std::size_t i = 0; i < n; ++i) {
        const vshare::Unit& u = units[i];
        std::uint8_t owner = 0;
        std::uint32_t epoch = 0;
        OwnView(u.key.id, &owner, &epoch);
        auto it = g_seen.find(u.key.id);
        if (it == g_seen.end()) {
            g_seen[u.key.id] = OwnSeen{owner, epoch};
            continue;
        }
        const OwnSeen was = it->second;
        it->second = OwnSeen{owner, epoch};
        if (was.owner == owner && was.epoch == epoch) continue;
        if (!R::HandoffDue(WeAre(), was.owner, was.epoch, owner, epoch)) continue;
        float cur = 0, max = 0;
        if (!ReadBattery(u.entity, nullptr, &cur, &max)) {
            Log("[vbat] %s: %s 0x%06X handed to the %s (epoch %u): no battery to send (no entity)", RoleName(), vwire::KindName(u.key.kind), u.key.id,
                owner == R::kOwnerGuest ? "guest" : "host", epoch);
            continue;
        }
        R::Msg m;
        m.reason = R::Reason::handoff;
        m.n = 1;
        m.e[0].host_id = u.key.id, m.e[0].kind = u.key.kind, m.e[0].owner = owner, m.e[0].epoch = epoch, m.e[0].cur = cur, m.e[0].max = max;
        const bool ok = scene::PeerTakesVehicleBattery() && SendMsg(m);
        ++g_handoffs;
        Log("[vbat] %s: %s 0x%06X handed to the %s (VOWN epoch %u): our battery %.1f %% (%.1f / %.1f) %s", RoleName(), vwire::KindName(u.key.kind), u.key.id,
            owner == R::kOwnerGuest ? "guest" : "host", epoch, R::Fraction(cur, max) * 100.0, cur, max,
            ok ? "sent (handoff)" : scene::PeerTakesVehicleBattery() ? "NOT sent" : "not sent (the partner does not take VBT1)");
    }
}

// ---------------------------------------------------------------- the receiver
void OnMsg(std::uint8_t, const std::uint8_t* msg, std::size_t size, std::uint32_t, double now_ms) {
    if (!g_on || g_fault) return;
    g_now = now_ms;
    R::Msg m;
    if (!R::Decode(msg, size, m)) {
        if (++g_rx_bad <= 4) Log("[vbat] %s: a VBT1 of %zu bytes did not decode: dropped", RoleName(), size);
        return;
    }
    ++g_rx;
    if (!vshare::PeerInOurWorld()) {
        if (++g_rx_world <= 4) Log("[vbat] %s: a VBT1 (%s) while the partner is not in our world: dropped", RoleName(), R::ReasonText(m.reason));
        return;
    }
    for (unsigned i = 0; i < m.n; ++i) {
        const R::Entry& e = m.e[i];
        vshare::Unit u;
        if (!vshare::FindByHostId(e.host_id, &u) || !u.entity) {
            ++g_skipped;
            continue;
        }
        std::uintptr_t b = 0;
        float cur = 0, max = 0;
        if (!ReadBattery(u.entity, &b, &cur, &max)) {
            ++g_skipped;
            continue;
        }
        std::uint8_t owner = 0;
        std::uint32_t epoch = 0;
        OwnView(e.host_id, &owner, &epoch);
        const bool from_guest = g_role == 1 && m.from == R::kFromGuest;
        R::GuestMemo& memo = g_guest_memo[e.host_id];
        const R::Decision d = R::Decide(m, e, WeAre(), owner, epoch, cur, max, g_guest_charge, from_guest ? &memo : nullptr);
        const char* kind = vwire::KindName(e.kind);
        if (d.v == R::Verdict::same) {
            ++g_same;
            if (m.reason == R::Reason::handoff)
                Log("[vbat] %s: %s 0x%06X handoff from the %s (VOWN epoch %u): battery %.1f %% here already (%.1f / %.1f): nothing written", RoleName(), kind, e.host_id,
                    m.from == R::kFromHost ? "host" : "guest", e.epoch, R::Fraction(cur, max) * 100.0, cur, max);
            continue;
        }
        if (d.v == R::Verdict::charge_refused) {
            if (++g_refused <= 8)
                Log("[vbat] host: %s 0x%06X: the guest's battery %.1f %% is above ours (%.1f %%): her charge is not applied in his world "
                    "(vehicle_battery_guest_charge=0, opt-out)",
                    kind, e.host_id, R::Fraction(e.cur, e.max) * 100.0, R::Fraction(cur, max) * 100.0);
            continue;
        }
        if (d.v == R::Verdict::charge_done) {
            if (++g_rise_done <= 4)
                Log("[vbat] host: %s 0x%06X: the guest's battery %.1f %% (VOWN epoch %u) was applied already; ours reads %.1f %%: not written again", kind, e.host_id,
                    R::Fraction(e.cur, e.max) * 100.0, e.epoch, R::Fraction(cur, max) * 100.0);
            continue;
        }
        if (d.v != R::Verdict::apply) {
            ++g_skipped;
            if (m.reason == R::Reason::handoff)
                Log("[vbat] %s: %s 0x%06X handoff (epoch %u, owner %s) not applied: %s (our view: owner %s, epoch %u)", RoleName(), kind, e.host_id, e.epoch,
                    e.owner == R::kOwnerGuest ? "guest" : "host", R::VerdictText(d.v), owner == R::kOwnerGuest ? "guest" : "host", epoch);
            continue;
        }
        if (!WriteCharge(b, d.target)) {
            g_fault = true;
            ++g_write_fail;
            Log("[vbat] %s: the battery write / notify on %s 0x%06X FAULTED: the battery copy is OFF for the run", RoleName(), kind, e.host_id);
            return;
        }
        ++g_applied;
        const bool rise = from_guest && d.target > cur;
        if (from_guest) R::GuestNote(memo, e.epoch, R::Fraction(e.cur, e.max));
        if (rise) ++g_rises;
        float after = 0;
        mem::Rd(b + kBatCur, after);
        ApplyLog& al = g_apply_log[e.host_id];
        if (m.reason != R::Reason::periodic || al.epoch != e.epoch || g_now - al.last_ms >= 10000) {
            al.epoch = e.epoch, al.last_ms = g_now;
            Log("[vbat] %s: %s 0x%06X battery from the %s (%s, VOWN epoch %u): %.1f %% -> %.1f %% (%.1f -> %.1f / %.1f; the unit's stored %.3f) applied%s", RoleName(),
                kind, e.host_id, m.from == R::kFromHost ? "host" : "guest", R::ReasonText(m.reason), e.epoch, R::Fraction(cur, max) * 100.0,
                R::Fraction(after, max) * 100.0, cur, after, max, UnitFraction(u.unit), rise ? " (her charge, once)" : "");
        }
    }
}

void StatusLine(char* msg, std::size_t cap) {
    char line[400];
    std::snprintf(line, sizeof(line),
                  "[vbat] %s: status: %s; the partner takes VBT1 %d; sent %u (failed %u, handoffs %u); received %u (bad %u, other world %u): applied %u, same %u, skipped %u, "
                  "her charge applied %u (again skipped %u, refused %u); dev %u",
                  RoleName(), g_fault ? "OFF (a write faulted)" : g_on ? "on" : "off", scene::PeerTakesVehicleBattery() ? 1 : 0, g_tx, g_tx_fail, g_handoffs, g_rx, g_rx_bad,
                  g_rx_world, g_applied, g_same, g_skipped, g_rises, g_rise_done, g_refused, g_dev);
    Log("%s", line);
    Put(msg, cap, "%s", line + 7);
}

// The nearest shared vehicle with an entity within `radius` of our Sam.
bool Nearest(double radius, vshare::Unit* out, double* d_out) {
    static vshare::Unit units[128];
    const std::size_t n = vshare::SharedUnits(units, 128);
    double sam[3] = {};
    if (!SamPos(sam)) return false;
    double bd = radius;
    bool any = false;
    for (std::size_t i = 0; i < n; ++i) {
        if (!units[i].entity) continue;
        const double d = DistXf(units[i], sam);
        if (d <= bd) bd = d, *out = units[i], any = true;
    }
    if (d_out) *d_out = bd;
    return any;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_guest_charge = cfg.vehicle_battery_guest_charge;
    if (!g_role) return;
    if (!cfg.vehicle_battery_sync) {
        Log("[vbat] %s: vehicle battery copy off (session.ini vehicle_battery_sync=0)", RoleName());
        return;
    }
    if (!cfg.host_save) {
        Log("[vbat] %s: vehicle battery copy off (host_save=0: each world's vehicles are its own)", RoleName());
        return;
    }
    g_gate = true;
    bool ok = true;
    for (const Site& s : kSites) {
        ++g_checks_n;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++g_checks_ok;
            continue;
        }
        ok = false;
        Log("[vbat] %s: %s (0x%llX) byte check FAILED", RoleName(), s.name, static_cast<unsigned long long>(s.va));
    }
    if (ok && !vshare::RegisterHandler(R::kSvmType, &OnMsg)) {
        ok = false;
        Log("[vbat] %s: SVM1 type %u is taken: the battery copy OFF", RoleName(), R::kSvmType);
    }
    g_on = ok;
    Log("[vbat] %s: vehicle battery copy %s (%u/%u byte checks ok): the owner's battery (VOWN) goes to the partner once a second and at each handoff; "
        "the host takes her charge %s",
        RoleName(), g_on ? "on" : "OFF", g_checks_ok, g_checks_n,
        g_guest_charge ? "both ways (charging is free; once per change)" : "downwards only (vehicle_battery_guest_charge=0, opt-out)");
}

bool Takes() noexcept { return g_on && !g_fault; }

void Tick(double now_ms) noexcept {
    if (!g_on || g_fault) return;
    g_now = now_ms;
    std::uint32_t lc = 0;
    const bool ready = vshare::WorldReadyNow(&lc);
    if (lc != g_load) g_load = lc, g_seen.clear(), g_apply_log.clear(), g_guest_memo.clear();
    if (!ready || !vshare::Active()) return;
    if (g_now - g_last_own_poll >= 100) {
        g_last_own_poll = g_now;
        PollOwnership();
    }
    if (!scene::PeerTakesVehicleBattery()) {
        if (scene::PeerHelloKnown() && !g_peer_logged) {
            g_peer_logged = true;
            Log("[vbat] %s: the partner does not take VBT1 (no kCap2VehicleBattery in its scene CAPS: an older build, or vehicle_battery_sync=0 / host_save=0 there): "
                "nothing sent",
                RoleName());
        }
        return;
    }
    g_peer_logged = false;
    if (g_now - g_last_send >= R::kPeriodMs && vshare::PeerInOurWorld()) {
        g_last_send = g_now;
        SendPeriodic();
    }
    if (g_now - g_last_status >= 30000) {
        g_last_status = g_now;
        StatusLine(nullptr, 0);
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (!g_on) return Put(msg, cap, "vehicle battery: %s", g_role ? (g_gate ? "OFF (a byte check failed)" : "off") : "solo: off"), false;
    g_now = link::NowMsPrecise();
    if (op == 0) {
        StatusLine(msg, cap);
        return true;
    }
    if (op == 1 || op == 2) {
        const double radius = (op == 1 ? v[1] : v[2]) > 0 ? (op == 1 ? v[1] : v[2]) : 15.0;
        vshare::Unit u;
        double d = 0;
        if (!Nearest(radius, &u, &d)) return Put(msg, cap, "vehicle battery %d: no shared vehicle within %.0f m", op, radius), false;
        std::uintptr_t b = 0;
        float cur = 0, max = 0;
        if (!ReadBattery(u.entity, &b, &cur, &max)) return Put(msg, cap, "vehicle battery %d: the battery is unreadable", op), false;
        std::uint8_t owner = 0;
        std::uint32_t epoch = 0;
        OwnView(u.key.id, &owner, &epoch);
        if (op == 1) {
            Log("[vbat] %s: read: %s 0x%06X (%.1f m) battery %.1f %% (%.1f / %.1f; the unit's stored %.3f); VOWN owner %s, epoch %u", RoleName(), vwire::KindName(u.key.kind),
                u.key.id, d, R::Fraction(cur, max) * 100.0, cur, max, UnitFraction(u.unit), owner == R::kOwnerGuest ? "guest" : "host", epoch);
            Put(msg, cap, "%s 0x%06X battery %.1f %%", vwire::KindName(u.key.kind), u.key.id, R::Fraction(cur, max) * 100.0);
            return true;
        }
        if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "vehicle battery 2: dev tools and redirected saves only"), false;
        const double f = v[1];
        if (!(f >= 0 && f <= 1)) return Put(msg, cap, "vehicle battery 2: the fraction must be 0..1"), false;
        if (!WriteCharge(b, static_cast<float>(f * max))) {
            g_fault = true;
            Log("[vbat] %s: dev set: the battery write / notify FAULTED: the battery copy is OFF for the run", RoleName());
            return Put(msg, cap, "vehicle battery 2: FAULT"), false;
        }
        ++g_dev;
        float after = 0;
        mem::Rd(b + kBatCur, after);
        Log("[vbat] %s: dev set: %s 0x%06X (%.1f m) battery %.1f %% -> %.1f %% (%.1f -> %.1f / %.1f; the game's notify); VOWN owner %s, epoch %u", RoleName(),
            vwire::KindName(u.key.kind), u.key.id, d, R::Fraction(cur, max) * 100.0, R::Fraction(after, max) * 100.0, cur, after, max,
            owner == R::kOwnerGuest ? "guest" : "host", epoch);
        Put(msg, cap, "%s 0x%06X battery -> %.1f %%", vwire::KindName(u.key.kind), u.key.id, R::Fraction(after, max) * 100.0);
        return std::fabs(after - f * max) <= R::Tolerance(max);
    }
    return Put(msg, cap, "vehicle battery: unknown op %d (0 status, 1 read, 2 dev set)", op), false;
}

}  // namespace st::vbattery
