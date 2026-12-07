// Round 44 (M10 G82): the garages in co-op (garage_share.hpp; the pure part in garage_rules.hpp; docs/coop-session.md "Garages and
// online vehicles").
#include "garage_share.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "dev_tools.hpp"
#include "game_api.hpp"
#include "garage_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "vehicle_share.hpp"
#include "vehicle_wire.hpp"

namespace st::garage {
namespace {
namespace R = garagerules;
namespace mem = partner::mem;
using game::WorldTransform;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the game's sites (verified in Ghidra, round 44)
constexpr std::uintptr_t kStore = 0x142D6EEA0;      // StoreVehicleToParking (the script export, through the thunk 0x142D6DC80)
constexpr std::uintptr_t kPmGlobal = 0x147BF5798;   // DSParkingMenuInfo*
constexpr std::uintptr_t kPmFacility = 0x38, kPmMode = 0xC8, kPmSlots = 0xD0, kPmMenuSlots = 0x478, kPmLift = 0x460;
constexpr std::uintptr_t kSlotSize = 0x58, kSlotRec = 0x08, kSlotFlag = 0x4C, kSlotOut = 0x50;
constexpr std::uintptr_t kUId = 0x08;
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kStore, "48 83 EC 28 48 83 3D ?? ?? ?? ?? 00 0F 84 ?? ?? ?? ?? 48 85 C9 0F 84",
     "StoreVehicleToParking's entry (the manager global, the param)"},
    {0x142D6EEF7, "48 8B 0D ?? ?? ?? ?? 80 B9 C8 00 00 00 00 75 40", "StoreVehicleToParking: the commit mode +0xC8"},
    {0x142D6EF1A, "48 8B 0D ?? ?? ?? ?? 48 8B 81 60 04 00 00 48 85 C0 74 0E 80 88 9C 01 00 00 10",
     "StoreVehicleToParking: the lift unit +0x460, its in-garage bit +0x19C |= 0x10"},
    {0x142D6DBB0, "45 33 C0 48 8B D1 4C 89 01 48 8B 05 ?? ?? ?? ?? 48 85 C0 74 1E 48 8B 80 60 04 00 00",
     "GetVehicleOnParkingLift (+0x460)"},
    {0x142D332A8, "83 7E 38 FF 89 96 C0 00 00 00 0F 84", "the slot commit: the facility +0x38"},
    {0x142D33380, "41 80 B8 A8 03 00 00 02 8B CF 0F 94 C2 41 38 78 4C 0F 94 C0 22 D0 41 80 38 02",
     "the slot commit's store test (the menu's copy +0x3A8, the flag +0x4C, state 2)"},
};
// clang-format on

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
bool g_census_on = false, g_sites_ok = false;
std::atomic<bool> g_guard_on{false}, g_sharing{false};
unsigned g_checks_ok = 0, g_checks_n = 0;
double g_now = 0, g_last_poll = -1e18, g_last_send = -1e18, g_last_status = -1e18;
R::Census g_ours;
bool g_ours_ok = false;
std::uint32_t g_ours_crc = 0, g_sent_crc = 0;
R::Census g_host;
bool g_have_host = false;
double g_host_ms = -1e18;
std::uint32_t g_host_crc = 0;
int g_last_equal = -1;                 // the last logged compare (0 differ, 1 equal)
std::uint32_t g_cmp_host_crc = 0, g_cmp_ours_crc = 0;
R::Compare g_last_cmp;
unsigned g_tx = 0, g_tx_fail = 0, g_rx = 0, g_rx_bad = 0, g_rx_world = 0, g_equal = 0, g_differ = 0, g_read_fail = 0;
std::atomic<unsigned> g_store_calls{0}, g_store_refused{0}, g_store_faults{0}, g_lines{0};
std::atomic<double> g_last_line_ms{-1e18};
bool g_peer_logged = false;
using StoreFn = std::uint64_t (*)(void*);
StoreFn o_store = nullptr;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}
std::uint32_t OurWorld() {
    std::uint32_t c = 0;
    vshare::WorldReadyNow(&c);
    return c;
}

// The manager's part of a census. SEH-guarded raw reads (any thread). False on a fault.
bool ReadPm(R::Census* c, std::uint8_t (*menu)[R::kSlots], std::uint8_t (*flag)[R::kSlots], std::uintptr_t* lift) noexcept {
    __try {
        const std::uintptr_t pm = *reinterpret_cast<const std::uintptr_t*>(A(kPmGlobal));
        c->has_pm = pm != 0;
        if (lift) *lift = 0;
        if (!pm) return true;
        c->facility = *reinterpret_cast<const std::int32_t*>(pm + kPmFacility);
        c->mode = *reinterpret_cast<const std::uint8_t*>(pm + kPmMode);
        if (lift) *lift = *reinterpret_cast<const std::uintptr_t*>(pm + kPmLift);
        for (int i = 0; i < R::kSlots; ++i) {
            const std::uintptr_t s = pm + kPmSlots + static_cast<std::uintptr_t>(i) * kSlotSize;
            R::Slot& sl = c->slots[i];
            sl.state = *reinterpret_cast<const std::uint8_t*>(s);
            sl.kind = *reinterpret_cast<const std::uint8_t*>(s + kSlotRec) & 0xF;
            if (sl.kind >= R::kKinds) sl.kind = 0;
            sl.out_id = *reinterpret_cast<const std::uint32_t*>(s + kSlotOut);
            if (sl.out_id > R::kNoUnit) sl.out_id = R::kNoUnit;
            if (menu) (*menu)[i] = *reinterpret_cast<const std::uint8_t*>(pm + kPmMenuSlots + static_cast<std::uintptr_t>(i) * kSlotSize);
            if (flag) (*flag)[i] = *reinterpret_cast<const std::uint8_t*>(s + kSlotFlag);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool ReadU32(std::uintptr_t a, std::uint32_t* v) noexcept {
    __try {
        *v = *reinterpret_cast<const std::uint32_t*>(a);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadCensus(R::Census* c) {
    *c = R::Census{};
    c->world = OurWorld();
    if (!ReadPm(c, nullptr, nullptr, nullptr)) {
        if (++g_read_fail <= 4) Log("[garage] %s: FAULT reading the parking manager: this census skipped", RoleName());
        return false;
    }
    vshare::UnitCounts(c->alive, c->garaged);
    return true;
}

void FormatCensus(const R::Census& c, char* out, std::size_t cap) {
    char slots[R::kSlots * 4 + 1] = {};
    for (int i = 0; i < R::kSlots; ++i) {
        const R::Slot& s = c.slots[i];
        slots[i * 4] = s.state == R::kStateParked ? 'P' : static_cast<char>('0' + (s.state % 10));
        slots[i * 4 + 1] = static_cast<char>('0' + s.kind);
        slots[i * 4 + 2] = s.Out() ? 'o' : '-';
        slots[i * 4 + 3] = i + 1 < R::kSlots ? ' ' : '\0';
    }
    std::snprintf(out, cap, "units roadster %u/%u truck %u/%u trike %u/%u (alive/in a garage); manager %s facility %d mode %u; slots [%s]; crc %08X",
                  c.alive[1], c.garaged[1], c.alive[2], c.garaged[2], c.alive[3], c.garaged[3], c.has_pm ? "yes" : "no", c.facility, c.mode,
                  c.has_pm && c.facility >= 0 ? slots : "-", R::CensusCrc(c));
}

// ---------------------------------------------------------------- the host's PARK
void SendCensus(const char* why) {
    std::uint8_t buf[R::kMsgSize];
    const std::size_t n = R::Encode(g_ours, buf, sizeof(buf));
    if (!n || !vshare::SendEvent(buf, n)) {
        if (++g_tx_fail <= 4) Log("[garage] host: PARK not sent (%s)", n ? "the vehicle outbox refused it" : "a field out of range");
        return;
    }
    ++g_tx;
    g_sent_crc = g_ours_crc;
    g_last_send = g_now;
    if (g_tx <= 3 || std::strcmp(why, "changed") == 0) {
        char line[320];
        FormatCensus(g_ours, line, sizeof(line));
        Log("[garage] host: PARK sent (%s, #%u): %s", why, g_tx, line);
    }
}

// ---------------------------------------------------------------- the guest's compare
void CompareNow(bool force_log) {
    if (!g_have_host || !g_ours_ok) return;
    const R::Compare r = R::CompareCensus(g_host, g_ours);
    g_last_cmp = r;
    const int eq = r.Equal() ? 1 : 0;
    const bool changed = eq != g_last_equal;
    if (eq) ++g_equal;
    else ++g_differ;
    if (!changed && !force_log) return;
    g_last_equal = eq;
    char h[320], o[320];
    FormatCensus(g_host, h, sizeof(h));
    FormatCensus(g_ours, o, sizeof(o));
    Log("[garage] guest: census vs the host: %s (units %s%s; slots %s, diff mask 0x%03X)", eq ? "EQUAL" : "DIFFER", r.units_equal ? "equal" : "differ",
        r.units_equal ? "" : r.first_kind_diff == 1 ? " at roadster" : r.first_kind_diff == 2 ? " at truck" : " at trike",
        !r.slots_compared ? "not compared (not the same facility)" : r.slots_equal ? "equal" : "differ", r.slot_diff);
    Log("[garage] guest:   host: %s", h);
    Log("[garage] guest:   ours: %s", o);
}

void OnMsg(std::uint8_t, const std::uint8_t* msg, std::size_t size, std::uint32_t, double now_ms) {
    if (!g_census_on || g_role != 2) return;
    g_now = now_ms;
    R::Census c;
    if (!R::Decode(msg, size, c)) {
        if (++g_rx_bad <= 4) Log("[garage] guest: a PARK of %zu bytes did not decode: dropped", size);
        return;
    }
    ++g_rx;
    if (!vshare::PeerInOurWorld()) {
        if (++g_rx_world <= 4) Log("[garage] guest: a PARK while the host is not in our world: dropped");
        return;
    }
    const std::uint32_t crc = R::CensusCrc(c);
    const bool fresh = !g_have_host || crc != g_host_crc;
    g_host = c, g_have_host = true, g_host_ms = now_ms, g_host_crc = crc;
    if (fresh) CompareNow(true);
}

// ---------------------------------------------------------------- the guest's store guard
void PostLine(const char* line) {
    const bool q = nativeui::Post(line);
    g_lines.fetch_add(1);
    Log("[garage] %s: native info log: \"%s\"%s", RoleName(), line, q ? " (queued)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}
void RefusalLine(double now_ms) {
    if (now_ms - g_last_line_ms.load() < 5000) return;
    g_last_line_ms.store(now_ms);
    char name[64] = {};
    bool from_host = false;
    if (!link::PeerName(name, sizeof(name), nullptr, &from_host) || !name[0]) std::snprintf(name, sizeof(name), "the host");
    char line[200];
    std::snprintf(line, sizeof(line), "Garage storing is on hold in co-op: this vehicle belongs to %s's world.", name);
    PostLine(line);
}

R::StoreVerdict Decide(bool on, std::uintptr_t lift, bool commit_mode, bool commit_stores, std::uint32_t* local_id, std::uint32_t* host_id) {
    R::StoreIn in;
    in.on = on;
    in.guest = g_role == 2;
    in.sharing = g_sharing.load();
    in.lift_unit = lift != 0;
    std::uint32_t id = 0;
    if (lift && ReadU32(lift + kUId, &id)) {
        if (local_id) *local_id = id;
        in.lift_bound = vshare::BoundHostIdOfLocal(id, host_id);
    }
    in.commit_mode = commit_mode;
    in.commit_stores = commit_stores;
    return R::DecideStore(in);
}

std::uint64_t H_store(void* param) {
    if (g_guard_on.load() && param) {
        g_store_calls.fetch_add(1);
        R::Census c;
        std::uint8_t menu[R::kSlots] = {}, flag[R::kSlots] = {};
        std::uintptr_t lift = 0;
        if (!ReadPm(&c, &menu, &flag, &lift)) {
            if (g_store_faults.fetch_add(1) == 0) Log("[garage] guest: FAULT reading the parking manager in a store: left to the game (logged once)");
            return o_store(param);
        }
        std::uint8_t cur[R::kSlots];
        for (int i = 0; i < R::kSlots; ++i) cur[i] = c.slots[i].state;
        std::uint32_t local = 0, host = 0;
        const R::StoreVerdict v = Decide(true, lift, c.mode != 0, c.mode != 0 && R::CommitStores(cur, menu, flag), &local, &host);
        if (v.act == R::StoreAct::refuse) {
            const unsigned n = g_store_refused.fetch_add(1) + 1;
            Log("[garage] guest: StoreVehicleToParking refused in her sandbox (mode %u, facility %d, lift unit 0x%06X = the host's 0x%06X): %s (%u refused)", c.mode,
                c.facility, local, host, R::StoreWhyText(v.why), n);
            RefusalLine(static_cast<double>(GetTickCount64()));
            return 0;
        }
        if (g_store_calls.load() <= 20)
            Log("[garage] guest: StoreVehicleToParking passed (mode %u, facility %d, lift unit 0x%06X): %s", c.mode, c.facility, local, R::StoreWhyText(v.why));
    }
    return o_store(param);
}

// ---------------------------------------------------------------- status and the nearest shared vehicle
void StatusLine(char* msg, std::size_t cap) {
    char line[480];
    const vshare::OnlineStats os = vshare::OnlineVehicleStats();
    std::snprintf(line, sizeof(line),
                  "[garage] %s: status: census %s, guard %s (%u/%u byte checks ok); the partner takes PARK %d; sent %u (failed %u); received %u (bad %u, other "
                  "world %u); compares equal %u differ %u (last %s); stores %u refused %u faults %u, lines %u; online vehicles: %s, dropped %u admitted %u announced %u "
                  "mirrored %u",
                  RoleName(), g_census_on ? "on" : "off", g_guard_on.load() ? "on" : "off", g_checks_ok, g_checks_n, scene::PeerTakesGarage() ? 1 : 0, g_tx, g_tx_fail,
                  g_rx, g_rx_bad, g_rx_world, g_equal, g_differ, g_last_equal < 0 ? "none" : g_last_equal ? "EQUAL" : "DIFFER", g_store_calls.load(),
                  g_store_refused.load(), g_store_faults.load(), g_lines.load(), os.admitting ? "admitting" : "dropping", os.dropped, os.admitted, os.announced,
                  os.mirrored);
    Log("%s", line);
    Put(msg, cap, "%s", line + 9);
}

bool SamPos(double (&p)[3]) {
    game::Entity* e = nullptr;
    WorldTransform wt{};
    if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &wt)) return false;
    p[0] = wt.pos.x, p[1] = wt.pos.y, p[2] = wt.pos.z;
    return true;
}
bool Nearest(double radius, vshare::Unit* out, double* d_out) {
    static vshare::Unit units[128];
    const std::size_t n = vshare::SharedUnits(units, 128);
    double sam[3] = {};
    if (!SamPos(sam)) return false;
    double bd = radius;
    bool any = false;
    for (std::size_t i = 0; i < n; ++i) {
        if (!units[i].has_xf) continue;
        const double dx = units[i].xf.pos.x - sam[0], dy = units[i].xf.pos.y - sam[1], dz = units[i].xf.pos.z - sam[2];
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d <= bd) bd = d, *out = units[i], any = true;
    }
    if (d_out) *d_out = bd;
    return any;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    if (!g_role) return;
    if (!cfg.host_save) {
        Log("[garage] %s: garages in co-op off (host_save=0: each world's garages are its own)", RoleName());
        return;
    }
    if (!cfg.garage_sync && !cfg.garage_guard) {
        Log("[garage] %s: garages in co-op off (session.ini garage_sync=0, garage_guard=0)", RoleName());
        return;
    }
    bool ok = true;
    for (const Site& s : kSites) {
        ++g_checks_n;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++g_checks_ok;
            continue;
        }
        ok = false;
        Log("[garage] %s: %s (0x%llX) byte check FAILED", RoleName(), s.name, static_cast<unsigned long long>(s.va));
    }
    if (ok && mem::RipTarget(A(kStore + 4), 3, 8) != A(kPmGlobal)) {
        ok = false;
        Log("[garage] %s: StoreVehicleToParking's manager global is not 0x%llX: garages in co-op OFF", RoleName(), static_cast<unsigned long long>(kPmGlobal));
    }
    g_sites_ok = ok;
    if (ok && cfg.garage_sync) {
        if (vshare::RegisterHandler(R::kSvmType, &OnMsg)) g_census_on = true;
        else Log("[garage] %s: SVM1 type %u is taken: the census OFF", RoleName(), R::kSvmType);
    }
    if (ok && cfg.garage_guard && g_role == 2) {
        void* target = reinterpret_cast<void*>(A(kStore));
        MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&H_store), reinterpret_cast<void**>(&o_store));
        if (st == MH_OK) st = MH_EnableHook(target);
        if (st != MH_OK) {
            if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
            Log("[garage] guest: the detour on StoreVehicleToParking 0x142D6EEA0 failed (%s): store guard OFF", MH_StatusToString(st));
        } else {
            g_guard_on = true;
        }
    }
    Log("[garage] %s: garages in co-op: census %s (PARK, SVM1 type %u), store guard %s (%u/%u byte checks ok)", RoleName(),
        g_census_on ? "on" : !cfg.garage_sync ? "off (garage_sync=0)" : "OFF", R::kSvmType,
        g_guard_on.load() ? "on (a store of the host's vehicle is refused in her sandbox, one native line)"
        : g_role == 1  ? "not needed (the host's garage is his own)"
        : !cfg.garage_guard ? "off (garage_guard=0)"
                            : "OFF",
        g_checks_ok, g_checks_n);
}

bool Takes() noexcept { return g_census_on; }

void Tick(double now_ms) noexcept {
    if (!g_census_on && !g_guard_on.load()) return;
    g_now = now_ms;
    g_sharing.store(vshare::Active() && vshare::RealInEffect());
    if (!g_census_on) return;
    if (g_now - g_last_poll < R::kPollMs) return;
    g_last_poll = g_now;
    std::uint32_t lc = 0;
    if (!vshare::WorldReadyNow(&lc) || !vshare::Active()) {
        g_ours_ok = false;
        return;
    }
    R::Census c;
    if (!ReadCensus(&c)) return;
    g_ours = c, g_ours_ok = true, g_ours_crc = R::CensusCrc(c);
    if (!scene::PeerTakesGarage()) {
        if (scene::PeerHelloKnown() && !g_peer_logged) {
            g_peer_logged = true;
            Log("[garage] %s: the partner does not take PARK (no kCap2Garage in its scene CAPS: an older build, or garage_sync=0 / host_save=0 there): nothing sent",
                RoleName());
        }
        return;
    }
    g_peer_logged = false;
    if (g_role == 1) {
        if (vshare::PeerInOurWorld() && (g_ours_crc != g_sent_crc || g_now - g_last_send >= R::kPeriodMs))
            SendCensus(g_ours_crc != g_sent_crc && g_tx ? "changed" : g_tx ? "periodic" : "first");
    } else if (g_have_host && g_now - g_host_ms <= 2 * R::kPeriodMs + 5000) {
        const bool moved = g_ours_crc != g_cmp_ours_crc || g_host_crc != g_cmp_host_crc;
        g_cmp_ours_crc = g_ours_crc, g_cmp_host_crc = g_host_crc;
        if (moved) CompareNow(false);
    }
    if (g_now - g_last_status >= 60000) {
        g_last_status = g_now;
        StatusLine(nullptr, 0);
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    switch (op) {
        case 0:
            StatusLine(msg, cap);
            return true;
        case 1: {
            if (!g_sites_ok) return Put(msg, cap, "the garage byte checks did not pass"), false;
            R::Census c;
            if (!ReadCensus(&c)) return Put(msg, cap, "the parking manager read faulted"), false;
            char line[320];
            FormatCensus(c, line, sizeof(line));
            Log("[garage] %s: census: %s", RoleName(), line);
            Put(msg, cap, "%s", line);
            return true;
        }
        case 2: {
            if (g_role != 2) return Put(msg, cap, "the compare runs on the guest"), false;
            if (!g_have_host) return Put(msg, cap, "no PARK from the host yet"), false;
            CompareNow(true);
            Put(msg, cap, "census vs the host: %s (units %s, slots %s)", g_last_cmp.Equal() ? "EQUAL" : "DIFFER", g_last_cmp.units_equal ? "equal" : "differ",
                !g_last_cmp.slots_compared ? "not compared" : g_last_cmp.slots_equal ? "equal" : "differ");
            return true;
        }
        case 3: {
            const double radius = v[1] > 0 ? v[1] : 30.0;
            vshare::Unit u;
            double d = 0;
            if (!Nearest(radius, &u, &d)) return Put(msg, cap, "no shared vehicle within %.0f m", radius), false;
            std::uint32_t local = 0, host = 0;
            // as if it stood on the lift (mode 0): the guard's own decision (on wherever the byte checks passed: the host's reads
            // "the host's own garage")
            const R::StoreVerdict vd = Decide(g_sites_ok, u.unit, false, false, &local, &host);
            Log("[garage] %s: store test: %s 0x%06X (ours 0x%06X, %.1f m) on the lift: %s (%s)", RoleName(), vwire::KindName(u.key.kind), u.key.id, local, d,
                vd.act == R::StoreAct::refuse ? "REFUSED" : "passes", R::StoreWhyText(vd.why));
            if (vd.act == R::StoreAct::refuse) {
                g_last_line_ms.store(-1e18);
                RefusalLine(static_cast<double>(GetTickCount64()));
            }
            Put(msg, cap, "store test: %s 0x%06X: %s (%s)", vwire::KindName(u.key.kind), u.key.id, vd.act == R::StoreAct::refuse ? "refused" : "passes",
                R::StoreWhyText(vd.why));
            return true;
        }
        case 4: {
            // round 45 (G85 proof): another player's online vehicle as the game's online producers ask for one (request flag
            // 0x800, category 2), through the game's own spawn and enqueue: the host's admission, his ADD (ONLINE), her LOCAL mirror
            if (g_role != 1) return Put(msg, cap, "garage 4: the host's (the guest never admits online vehicles)"), false;
            if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected())
                return Put(msg, cap, "garage 4: dev tools and redirected saves only"), false;
            const int kind = v[1] >= 1 && v[1] <= 3 ? static_cast<int>(v[1]) : 2;
            Log("[garage] host: online test: a %s shaped like another player's online vehicle (dev request)", vwire::KindName(static_cast<std::uint8_t>(kind)));
            return vshare::DevSpawn(kind, 0, v[2], msg, cap, true);
        }
    }
    Put(msg, cap, "garage: 0 status, 1 census, 2 compare (guest), 3 [m] store test (nearest shared vehicle as if on the lift), 4 [kind] [m] online test (host, dev)");
    return false;
}

}  // namespace st::garage
