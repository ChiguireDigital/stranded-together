// Round 44 (M10 G76): floating carriers as the fourth shared vehicle kind (carrier_share.hpp; the pure part in carrier_rules.hpp;
// docs/coop-session.md "Floating carriers").
#include "carrier_share.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

#include "automation.hpp"
#include "carrier_rules.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "enemy_census.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "vehicle_drive.hpp"
#include "vehicle_share.hpp"
#include "vehicle_wire.hpp"

namespace st::carshare {
namespace {
namespace R = carrules;
namespace mem = partner::mem;
using game::WorldTransform;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the game's sites (RE'd, round 44)
// DSCartGameActor (the registry's actor of a floating carrier): vtable 0x143D5F5F8, its GetRTTI getter 0x14264F320 -> 0x144BAB890.
// vt+0x10 0x1422F8AA0 the GameActor transform setter (+0x28), vt+0x18 the transform getter, vt+0x50 0x1422F7FE0 the actors'
// SetSleeping (+0x88 bit 1). DSHoveringCartEntity (the cart's entity, [actor +0x68] - 0x20): vtable 0x143D5FED0, its getter
// 0x14264F420 -> 0x144BAC0B0.
constexpr std::uintptr_t kCartVt = 0x143D5F5F8, kCartGetter = 0x14264F320, kCartRtti = 0x144BAB890;
constexpr std::uintptr_t kEntVt = 0x143D5FED0, kEntGetter = 0x14264F420, kEntRtti = 0x144BAC0B0;
constexpr std::uintptr_t kVtSet = 0x1422F8AA0, kVtXf = 0x141A87230, kVtSleep = 0x1422F7FE0;
constexpr std::uintptr_t kTeleport = 0x1422F8D90;  // the actor teleport (actor, xf): vt+0x10, then the entity's when realized
// The root walk 0x14264EAD0 (reads +0x77C; a cart id 0x12000 follows the chain), the puller setter's +0x314 -> +0x77C store
// (0x14265A3C9, inside 0x14265A370), the cart attach 0x14265A260 (cart, puller entity, flag): the puller's id into +0x77C, the
// chain's +0x774 when the puller is a cart; the player code calls it with a null puller to detach (0x1427D63C0).
constexpr std::uintptr_t kRootWalk = 0x14264EAD0, kSetPuller = 0x14265A3C9, kAttach = 0x14265A260;
// The registry (enemy::CensusRegistry): +0x440 group count, +0x448 groups; a group +0x40 count, +0x48 actors.
constexpr std::uintptr_t kRegGroupCount = 0x440, kRegGroups = 0x448, kGrpCount = 0x40, kGrpActors = 0x48;
// An actor: +0x08 id, +0x20 in use, +0x24 state (2 realized), +0x28 the transform, +0x68 the entity (+0x20), +0x88 flags.
constexpr std::uintptr_t kActId = 0x08, kActInUse = 0x20, kActState = 0x24, kActXf = 0x28, kActEnt = 0x68, kActFlags = 0x88;
constexpr std::size_t kHead = 0x90;
// The cart entity: +0x77C the puller's id, +0x774 the cart behind it. Every entity: +0x314 its actor id, +0x70 its parent.
constexpr std::uintptr_t kEPuller = 0x77C, kEChild = 0x774, kEId = 0x314, kEParent = 0x70;
constexpr std::uint32_t kBitAsleep = 2u;

enum Group : unsigned {
    kRead = 1u,    // the classes and the fields: the census, the holds, the owner's frames
    kPose = 2u,    // the teleport and the sleep: the mirrors
    kAttachG = 4u, // the game's cart attach: the dev pull
};
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
    unsigned group;
};
// clang-format off
constexpr Site kSites[] = {
    {kRootWalk,  "40 56 48 83 EC 20 8B 91 7C 07 00 00 48 8B F1 81 FA FF FF 1F 00 75 08", "the cart root walk (+0x77C)", kRead},
    {kSetPuller, "8B AD 14 03 00 00 48 85 F6 74 09 48 8B CE FF 15 ?? ?? ?? ?? 89 AF 7C 07 00 00", "the puller setter (+0x314 -> +0x77C)", kRead},
    {kVtXf,      "48 8D 41 28 C3", "GameActor transform getter (+0x28)", kRead},
    {kVtSet,     "C5 F8 10 02 C5 F8 11 41 28 C5 FB 10 4A 10 C5 FB 11 49 38 48 83 C1 40 48 83 C2 18 48 3B CA 74 0E", "GameActor transform setter (vt+0x10)", kPose},
    {kTeleport,  "40 53 48 83 EC 20 48 8B 01 48 8B D9 FF 50 10 83 7B 24 02 75 3A 48 8B 43 68", "the actor teleport", kPose},
    {kVtSleep,   "44 8B 81 88 00 00 00 41 8B C0 D1 E8 24 01 3A C2 74 45", "the actors' SetSleeping (vt+0x50)", kPose},
    {kAttach,    "40 55 56 57 48 83 EC 20 48 8B FA 48 8B F1 8B 91 7C 07 00 00 41 0F B6 E8 48 8B 0D ?? ?? ?? ?? E8", "the cart attach", kAttachG},
};
struct VtEntry {
    unsigned off;
    std::uintptr_t fn;
    unsigned group;
};
constexpr VtEntry kVtEntries[] = {{0x10, kVtSet, kPose}, {0x18, kVtXf, kRead}, {0x50, kVtSleep, kPose}};
// clang-format on

using FnBool = void (*)(std::uintptr_t actor, std::uint8_t on);
using FnXf = void (*)(std::uintptr_t actor, const WorldTransform* xf);
using FnAttach = void (*)(std::uintptr_t cart, std::uintptr_t puller, std::uint8_t flag);

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false;
unsigned g_groups = 0, g_checks_ok = 0, g_checks_n = 0;
std::uint32_t g_load = 0xFFFFFFFFu;
double g_now = 0, g_last_full = -1e18, g_last_walk = -1e18, g_last_frame = -1e18, g_last_status = -1e18;
std::vector<std::uintptr_t> g_cart_groups;

struct Car {
    std::uintptr_t actor = 0, entity = 0;
    std::uint32_t id = 0, a88 = 0, puller = R::kNoId, child = R::kNoId;
    int state = 0;
    double pos[3] = {};
    float rot[9] = {};
    bool seen = false, home_ok = false;
    double home[3] = {};
    R::HoldOut hold;
    R::Hold logged_hold = R::Hold::none;
    double held_ms = -1e18;
    R::Own own;
    // owner side
    double prev[3] = {}, prev_ms = -1e18;
    float vel[3] = {};
    bool moving = false;
    double last_send = -1e18;
    int rest_sent = R::kRestFrames;
    double claim_ms = -1e18, release_ms = -1e18, deny_until = -1e18;
    bool host_conflict_logged = false;
    // round 45 (review fix): the host's take-back she did not hear (BACK once the partner is back), his BACK-again rate, her RELEASE
    // count (capped: R::kMaxReleases)
    bool back_due = false;
    double answer_ms = -1e18;
    int releases = 0;
    // mirror
    bool have_frame = false, mirrored = false, unmatched_logged = false;
    R::Entry frame;
    double frame_rx = -1e18;
    R::MatchHow how = R::MatchHow::none;
    std::uint32_t ours = 0;
    unsigned poses = 0;
    double mirror_from[3] = {};  // the first frame's place of this mirror (its move while mirrored)
    double mirror_moved = 0;     // the last mirror's move (m)
};
std::map<std::uint32_t, Car> g_cars;
std::map<std::uint32_t, bool> g_unknown_logged;  // partner ids with no carrier here (this world load)
std::uint16_t g_seq = 0;
unsigned g_tx = 0, g_tx_fail = 0, g_rx = 0, g_rx_bad = 0, g_rx_world = 0, g_claims = 0, g_grants = 0, g_denies = 0, g_releases = 0, g_backs = 0;
unsigned g_mirrors = 0, g_poses = 0, g_pose_fail = 0, g_sleep_fail = 0, g_frames_rx = 0, g_frames_dropped = 0;
unsigned g_backs_again = 0, g_release_giveups = 0;  // round 45: the host's BACK to a stale view; her RELEASE retries given up
bool g_peer_logged = false, g_linked = false;
R::ErrStats g_err;
// the dev ops
std::uint32_t g_deploy_id = 0, g_tow_id = 0;
double g_tow_start[3] = {}, g_tow_max = 0, g_tow_game_m = 0, g_tow_last[3] = {};
unsigned g_tow_assists = 0, g_tow_ticks = 0;
bool g_tow_last_ok = false;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
std::uint8_t WeAre() { return g_role == 1 ? R::kOwnerHost : R::kOwnerGuest; }
bool WeOwn(const Car& c) { return c.own.owner == WeAre(); }
const char* OwnerName(std::uint8_t o) { return o == R::kOwnerGuest ? "guest" : "host"; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}

bool CallBool(std::uintptr_t actor, std::uintptr_t fn, std::uint8_t on) noexcept {
    __try {
        reinterpret_cast<FnBool>(A(fn))(actor, on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallXf(std::uintptr_t actor, const WorldTransform& xf) noexcept {
    __try {
        reinterpret_cast<FnXf>(A(kTeleport))(actor, &xf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallAttach(std::uintptr_t cart, std::uintptr_t puller) noexcept {
    __try {
        reinterpret_cast<FnAttach>(A(kAttach))(cart, puller, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SamEntity(std::uintptr_t* e_out, WorldTransform* wt) {
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return false;
    if (wt && !game::TryGetTransform(e, wt)) return false;
    *e_out = reinterpret_cast<std::uintptr_t>(e);
    return true;
}
std::uint32_t OurWorld() {
    std::uint32_t c = 0;
    vshare::WorldReadyNow(&c);
    return c;
}

// ---------------------------------------------------------------- the census
bool ReadCar(std::uintptr_t o, Car& c) {
    std::uint8_t head[kHead];
    if (!o || !mem::Read(o, head, sizeof(head))) return false;
    std::uintptr_t vt = 0;
    std::memcpy(&vt, head, 8);
    if (vt != A(kCartVt)) return false;
    std::uint32_t id = 0;
    std::memcpy(&id, head + kActId, 4);
    if (!R::IsCartId(id) || !head[kActInUse]) return false;
    c.actor = o, c.id = id;
    std::memcpy(&c.state, head + kActState, 4);
    std::memcpy(c.pos, head + kActXf, 24);
    std::memcpy(c.rot, head + kActXf + 0x18, 36);
    std::memcpy(&c.a88, head + kActFlags, 4);
    std::uintptr_t ep = 0;
    std::memcpy(&ep, head + kActEnt, 8);
    c.entity = 0, c.puller = R::kNoId, c.child = R::kNoId;
    if (ep) {
        const std::uintptr_t e = ep - 0x20;
        if (mem::Q(e) == A(kEntVt)) {
            c.entity = e;
            mem::Rd(e + kEPuller, c.puller);
            mem::Rd(e + kEChild, c.child);
        }
    }
    return true;
}

void Walk() {
    for (auto& kv : g_cars) kv.second.seen = false;
    const std::uintptr_t reg = enemy::CensusRegistry();
    std::int32_t ng = 0;
    if (!reg || !mem::Rd(reg + kRegGroupCount, ng) || ng <= 0 || ng > 512) {
        g_cart_groups.clear();
        return;
    }
    const std::uintptr_t garr = mem::Q(reg + kRegGroups);
    if (!garr) return;
    const bool full = g_now - g_last_full >= 10000 || (g_cart_groups.empty() && g_now - g_last_full >= 2000);
    std::vector<std::uintptr_t> groups;
    if (full) {
        g_last_full = g_now;
        groups.resize(static_cast<std::size_t>(ng));
        if (!mem::Read(garr, groups.data(), groups.size() * 8)) return;
    } else groups = g_cart_groups;
    std::vector<std::uintptr_t> found, objs;
    const std::uintptr_t cvt = A(kCartVt);
    for (const std::uintptr_t g : groups) {
        std::int32_t cnt = 0;
        if (!g || !mem::Rd(g + kGrpCount, cnt) || cnt <= 0 || cnt > 8192) continue;
        const std::uintptr_t arr = mem::Q(g + kGrpActors);
        if (!arr) continue;
        objs.resize(static_cast<std::size_t>(cnt));
        if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        bool any = false;
        for (const std::uintptr_t o : objs) {
            if (!o || mem::Q(o) != cvt) continue;
            any = true;
            Car tmp;
            if (!ReadCar(o, tmp)) continue;
            Car& c = g_cars[tmp.id];
            if (c.actor && c.actor != o) {
                // a new actor under the same id: our sleep bit belongs to the old one
                c.ours = 0, c.mirrored = false;
            }
            c.actor = tmp.actor, c.id = tmp.id, c.state = tmp.state, c.a88 = tmp.a88, c.entity = tmp.entity, c.puller = tmp.puller, c.child = tmp.child;
            std::memcpy(c.pos, tmp.pos, sizeof(c.pos));
            std::memcpy(c.rot, tmp.rot, sizeof(c.rot));
            c.seen = true;
            if (!c.home_ok && R::PosOk(c.pos)) {
                std::memcpy(c.home, c.pos, sizeof(c.home));
                c.home_ok = true;
            }
        }
        if (any) found.push_back(g);
    }
    if (full) g_cart_groups = found;
}

// The holds of this world (our Sam pulls / rides it, a vehicle tows it, the dev tow), and the owner side's velocity.
void Classify() {
    std::uintptr_t sam = 0;
    std::uint32_t sam_id = R::kNoId;
    std::uintptr_t sam_parent = 0;
    if (SamEntity(&sam, nullptr)) {
        mem::Rd(sam + kEId, sam_id);
        sam_parent = mem::Q(sam + kEParent);
    }
    // the shared vehicles' entity ids (a tow's root)
    static vshare::Unit units[128];
    const std::size_t nu = vshare::SharedUnits(units, 128);
    struct Veh {
        std::uint32_t eid, host_id;
        bool ours;
    };
    std::vector<Veh> vehs;
    for (std::size_t i = 0; i < nu; ++i) {
        if (!units[i].entity) continue;
        std::uint32_t eid = R::kNoId;
        if (!mem::Rd(units[i].entity + kEId, eid) || eid == R::kNoId) continue;
        std::uint8_t owner = 0;
        std::uint32_t epoch = 0;
        if (!vdrive::OwnerOf(units[i].key.id, &owner, &epoch)) owner = 0;
        vehs.push_back({eid, units[i].key.id, owner == WeAre()});
    }
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (!c.seen) continue;
        R::HoldIn in;
        in.root = R::RootOf(c.puller, [](std::uint32_t id) {
            const auto it = g_cars.find(id);
            return it == g_cars.end() ? R::kNoId : it->second.puller;
        });
        in.sam_id = sam_id;
        in.sam_rides = c.entity && sam_parent == c.entity;
        in.dev_tow = g_tow_id == c.id;
        for (const Veh& v : vehs)
            if (v.eid == in.root) in.vehicle_host_id = v.host_id, in.vehicle_ours = v.ours;
        c.hold = R::Classify(in);
        if (c.hold.ours) c.held_ms = g_now;
        if (c.hold.hold != c.logged_hold) {
            c.logged_hold = c.hold.hold;
            if (c.hold.hold != R::Hold::none)
                Log("[carriers] %s: carrier 0x%06X: %s%s (root id 0x%06X)", RoleName(), c.id, R::HoldText(c.hold.hold), c.hold.ours ? " (this world holds it)" : "", in.root);
            if (c.hold.hold == R::Hold::vehicle) Log("[carriers] %s: carrier 0x%06X: hitched to the shared vehicle 0x%06X (the host's id)", RoleName(), c.id, c.hold.tow_host_id);
        }
        // velocity of our own carriers (the owner's frames)
        if (c.prev_ms > -1e17) R::Velocity(c.prev, c.prev_ms, c.pos, g_now, c.vel);
        std::memcpy(c.prev, c.pos, sizeof(c.prev));
        c.prev_ms = g_now;
        const double sp = std::sqrt(c.vel[0] * c.vel[0] + c.vel[1] * c.vel[1] + c.vel[2] * c.vel[2]);
        c.moving = !c.mirrored && sp > R::kMovingMps;
        if (c.moving || c.hold.ours) c.rest_sent = 0;
    }
}

// ---------------------------------------------------------------- messages
R::Entry EntryOf(const Car& c) {
    R::Entry e;
    e.id = c.id, e.hold = c.hold.hold, e.tow_host_id = c.hold.tow_host_id, e.epoch = c.own.epoch;
    e.flags = static_cast<std::uint8_t>((c.moving ? R::kFlagMoving : 0) | (c.hold.hold == R::Hold::ride ? R::kFlagRider : 0));
    for (int a = 0; a < 3; ++a) e.home[a] = static_cast<float>(c.home_ok ? c.home[a] : c.pos[a]), e.pos[a] = c.pos[a], e.vel[a] = c.vel[a];
    std::memcpy(e.rot, c.rot, sizeof(e.rot));
    return e;
}
bool Send(R::Msg& m) {
    m.from = WeAre();
    m.world = OurWorld();
    m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(g_now) & 0xFFFFFFFFu);
    m.seq = ++g_seq;
    std::uint8_t buf[R::kMaxSize];
    const std::size_t n = R::Encode(m, buf, sizeof(buf));
    if (!n || !vshare::SendEvent(buf, n)) {
        if (++g_tx_fail <= 4) Log("[carriers] %s: CAR1 %s not sent (%s)", RoleName(), R::KindText(m.kind), n ? "the vehicle outbox refused it" : "a field out of range");
        return false;
    }
    ++g_tx;
    return true;
}
bool SendOne(R::Kind k, const Car& c, std::uint8_t reason = 0) {
    R::Msg m;
    m.kind = k, m.reason = reason, m.n = 1;
    m.e[0] = EntryOf(c);
    return Send(m);
}

void OwnSteps(bool peer) {
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (!c.seen) continue;
        if (g_role == 2) {
            if (c.hold.ours && c.own.owner != R::kOwnerGuest && peer && g_now - c.claim_ms >= R::kClaimGapMs && g_now >= c.deny_until) {
                c.claim_ms = g_now;
                ++g_claims;
                const bool ok = SendOne(R::Kind::claim, c);
                Log("[carriers] guest: CLAIM carrier 0x%06X (%s; home (%.1f, %.1f, %.1f), epoch %u) %s", c.id, R::HoldText(c.hold.hold), c.home[0], c.home[1], c.home[2],
                    c.own.epoch, ok ? "sent" : "NOT sent");
            }
            if (c.own.owner == R::kOwnerGuest && !c.hold.ours && !c.moving && g_now - c.held_ms >= R::kReleaseAfterMs && g_now - c.release_ms >= 1000 && peer) {
                c.release_ms = g_now;
                if (R::GuestReleaseGiveUp(c.own, c.releases)) {
                    ++g_release_giveups;
                    c.releases = 0;
                    Log("[carriers] guest: RELEASE of carrier 0x%06X unanswered %d times (an older host, or none of his carriers matches): the host's again here "
                        "(epoch %u)",
                        c.id, R::kMaxReleases, c.own.epoch);
                } else {
                    ++g_releases, ++c.releases;
                    const bool ok = SendOne(R::Kind::release, c);
                    Log("[carriers] guest: RELEASE carrier 0x%06X (her hold ended, at rest at (%.1f, %.1f, %.1f), epoch %u; try %d) %s", c.id, c.pos[0], c.pos[1], c.pos[2],
                        c.own.epoch, c.releases, ok ? "sent" : "NOT sent");
                }
            }
        } else {
            if (c.own.owner == R::kOwnerGuest && c.hold.ours && !c.host_conflict_logged) {
                c.host_conflict_logged = true;
                Log("[carriers] host: his Sam holds his copy of carrier 0x%06X while the guest owns it (epoch %u): her frames keep posing it", c.id, c.own.epoch);
            }
            if (!peer && c.own.owner == R::kOwnerGuest) {
                R::HostOnRelease(c.own);
                c.back_due = true;
                Log("[carriers] host: carrier 0x%06X back to the host (the link / her CAR1 is gone; epoch %u): BACK once she is back", c.id, c.own.epoch);
            }
            if (peer && c.back_due) {
                c.back_due = false;
                if (c.own.owner == R::kOwnerHost) {
                    ++g_backs;
                    c.answer_ms = g_now;
                    const bool ok = SendOne(R::Kind::back, c);
                    Log("[carriers] host: carrier 0x%06X: BACK to the guest after the take-back she did not hear (epoch %u) %s", c.id, c.own.epoch, ok ? "sent" : "NOT sent");
                }
            }
        }
    }
}

// The owner's frames: the carriers we own that this world holds or that move (15 a second), then 3 at rest (once a second).
void SendFrames() {
    R::Msg m;
    m.kind = R::Kind::frame;
    const bool move_due = g_now - g_last_frame >= R::kMoveGapMs;
    bool any_moving = false;
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (!c.seen || !WeOwn(c) || c.mirrored || m.n >= R::kMaxEntries) continue;
        const bool active = c.moving || c.hold.ours;
        if (active && move_due) {
            m.e[m.n++] = EntryOf(c);
            c.last_send = g_now;
            any_moving = true;
        } else if (!active && R::SendDue(false, g_now - c.last_send, c.rest_sent)) {
            m.e[m.n++] = EntryOf(c);
            c.last_send = g_now;
            ++c.rest_sent;
        }
    }
    if (!m.n) return;
    if (any_moving) g_last_frame = g_now;
    Send(m);
}

Car* Find(std::uint32_t id) {
    const auto it = g_cars.find(id);
    return it == g_cars.end() ? nullptr : &it->second;
}
R::MatchHow MatchOf(const Car& c, const R::Entry& e) {
    double ph[3] = {e.home[0], e.home[1], e.home[2]};
    double home[3] = {c.home[0], c.home[1], c.home[2]};
    if (!c.home_ok) home[0] = home[1] = home[2] = 0;
    return R::Match(c.id, home, c.pos, e.id, ph);
}

void OnFrameEntry(const R::Msg& m, const R::Entry& e) {
    Car* c = Find(e.id);
    R::MatchHow how = c ? MatchOf(*c, e) : R::MatchHow::none;
    if (how == R::MatchHow::none) {
        if (!g_unknown_logged[e.id]) {
            g_unknown_logged[e.id] = true;
            Log("[carriers] %s: the %s's carrier 0x%06X (%s, home (%.1f, %.1f, %.1f)) has no matching copy here (%s): not drawn", RoleName(), OwnerName(m.from), e.id,
                R::HoldText(e.hold), e.home[0], e.home[1], e.home[2], c ? "same id, another home" : "no such id");
        }
        ++g_frames_dropped;
        return;
    }
    // the partner must own it in our view (the guest takes the host's newer epoch as his)
    if (g_role == 1) {
        const R::Answer a = R::HostOnGuestFrame(c->own, e.epoch);
        if (a != R::Answer::take) {
            ++g_frames_dropped;
            // his already (a take-back she did not hear, or his world reload): BACK with his epoch, at most once a second
            if (a == R::Answer::back_again && g_now - c->answer_ms >= R::kAnswerGapMs) {
                c->answer_ms = g_now;
                ++g_backs, ++g_backs_again;
                const bool ok = SendOne(R::Kind::back, *c);
                Log("[carriers] host: the guest's frame of carrier 0x%06X (her epoch %u) while it is his (epoch %u): BACK again %s", e.id, e.epoch, c->own.epoch,
                    ok ? "sent" : "NOT sent");
            }
            return;
        }
    } else {
        const R::Own was = c->own;
        if (!R::GuestOnHost(c->own, R::Kind::frame, e.epoch)) {
            ++g_frames_dropped;
            return;
        }
        if (was.owner == R::kOwnerGuest) {
            c->releases = 0;
            Log("[carriers] guest: the host's frame of carrier 0x%06X (epoch %u; hers was %u): the host's again", e.id, e.epoch, was.epoch);
        }
    }
    ++g_frames_rx;
    if (c->mirrored && R::PosOk(e.pos)) {
        Car now;
        if (ReadCar(c->actor, now) && now.id == c->id) g_err.Add(R::Dist(now.pos, e.pos));
    }
    if (c->how != how) {
        c->how = how;
        Log("[carriers] %s: the %s's carrier 0x%06X matches ours (%s; home %.2f m apart)", RoleName(), OwnerName(m.from), e.id, R::MatchText(how),
            c->home_ok ? std::sqrt((c->home[0] - e.home[0]) * (c->home[0] - e.home[0]) + (c->home[1] - e.home[1]) * (c->home[1] - e.home[1]) +
                                   (c->home[2] - e.home[2]) * (c->home[2] - e.home[2]))
                       : -1.0);
    }
    if (e.hold == R::Hold::vehicle && (!c->have_frame || c->frame.tow_host_id != e.tow_host_id))
        Log("[carriers] %s: the %s's carrier 0x%06X is hitched to the shared vehicle 0x%06X", RoleName(), OwnerName(m.from), e.id, e.tow_host_id);
    c->frame = e;
    c->have_frame = true;
    c->frame_rx = g_now;
}

void OnMsg(std::uint8_t, const std::uint8_t* msg, std::size_t size, std::uint32_t, double now_ms) {
    if (!g_on) return;
    g_now = now_ms;
    R::Msg m;
    if (!R::Decode(msg, size, m)) {
        if (++g_rx_bad <= 4) Log("[carriers] %s: a CAR1 of %zu bytes did not decode: dropped", RoleName(), size);
        return;
    }
    ++g_rx;
    if (m.from == WeAre()) return;
    if (!coop::WorldReady(nullptr)) return;
    const bool same_world = vshare::PeerInOurWorld();
    if (m.kind == R::Kind::frame) {
        if (!same_world) {
            if (++g_rx_world <= 4) Log("[carriers] %s: CAR1 frames while the partner is not in our world: dropped", RoleName());
            return;
        }
        for (unsigned i = 0; i < m.n; ++i) OnFrameEntry(m, m.e[i]);
        return;
    }
    const R::Entry& e = m.e[0];
    Car* c = Find(e.id);
    if (g_role == 1) {
        if (m.kind == R::Kind::claim) {
            const bool known = c && MatchOf(*c, e) != R::MatchHow::none;
            Car dummy;
            Car& t = c ? *c : dummy;
            const R::OwnStep st = R::HostOnClaim(t.own, known, same_world, known && t.hold.ours);
            if (st.grant) {
                t.own = st.next;
                ++g_grants;
                t.held_ms = g_now;
                const bool ok = SendOne(R::Kind::grant, t);
                Log("[carriers] host: the guest claims carrier 0x%06X (%s; %s): granted (epoch %u)%s", e.id, R::HoldText(e.hold), R::MatchText(MatchOf(t, e)), t.own.epoch,
                    ok ? "" : " (the GRANT was NOT sent)");
            } else {
                ++g_denies;
                R::Msg d;
                d.kind = R::Kind::deny, d.reason = static_cast<std::uint8_t>(st.deny), d.n = 1;
                d.e[0] = e;
                d.e[0].epoch = t.own.epoch;
                Send(d);
                Log("[carriers] host: the guest claims carrier 0x%06X (%s): DENIED (%s)", e.id, R::HoldText(e.hold), R::DenyText(st.deny));
            }
        } else if (m.kind == R::Kind::release && c) {
            // hers (any epoch: she let go of it): his again at a new epoch; his already (a take-back she did not hear, or his world
            // reload): BACK with his epoch again, at most once a second
            const std::uint32_t was = c->own.epoch;
            const R::Answer a = R::HostOnReleaseMsg(c->own);
            if (a == R::Answer::back_new || g_now - c->answer_ms >= R::kAnswerGapMs) {
                c->answer_ms = g_now;
                c->back_due = false;
                ++g_backs;
                if (a == R::Answer::back_again) ++g_backs_again;
                const bool ok = SendOne(R::Kind::back, *c);
                if (a == R::Answer::back_new)
                    Log("[carriers] host: the guest released carrier 0x%06X at (%.1f, %.1f, %.1f): the host's again (epoch %u)%s%s", e.id, e.pos[0], e.pos[1], e.pos[2],
                        c->own.epoch, e.epoch == was ? "" : " (her epoch differed)", ok ? "" : " (the BACK was NOT sent)");
                else
                    Log("[carriers] host: the guest releases carrier 0x%06X (her epoch %u) while it is his (epoch %u): BACK again %s", e.id, e.epoch, c->own.epoch,
                        ok ? "sent" : "NOT sent");
            }
        }
        return;
    }
    // the guest
    if (!c) return;
    // the host's word wins (round 45): a GRANT / BACK at any epoch (a lower one is his world reload)
    const R::Own was = c->own;
    if (m.kind == R::Kind::grant) {
        R::GuestOnHost(c->own, R::Kind::grant, e.epoch);
        c->releases = 0;
        if (was.owner != R::kOwnerGuest || was.epoch != e.epoch) {
            c->rest_sent = 0;
            Log("[carriers] guest: carrier 0x%06X granted: hers (epoch %u); her frames go to the host", e.id, e.epoch);
        }
    } else if (m.kind == R::Kind::deny) {
        c->deny_until = g_now + 3000;
        Log("[carriers] guest: the host DENIED carrier 0x%06X (%s): not claimed again for 3 s", e.id, R::DenyText(static_cast<R::Deny>(m.reason)));
    } else if (m.kind == R::Kind::back) {
        R::GuestOnHost(c->own, R::Kind::back, e.epoch);
        c->releases = 0;
        if (was.owner != R::kOwnerHost || was.epoch != e.epoch)
            Log("[carriers] guest: carrier 0x%06X is the host's again (epoch %u%s)", e.id, e.epoch, was.owner == R::kOwnerGuest && e.epoch <= was.epoch ? "; her view was stale" : "");
    }
}

// ---------------------------------------------------------------- the mirrors (every tick)
void SetAsleep(Car& c, bool on) {
    if (on) {
        if ((c.a88 & kBitAsleep) || (c.ours & kBitAsleep)) return;  // asleep already (the game's, or ours)
        if (!CallBool(c.actor, kVtSleep, 1)) {
            if (++g_sleep_fail <= 4) Log("[carriers] %s: SetSleeping on carrier 0x%06X FAULTED", RoleName(), c.id);
            return;
        }
        c.ours |= kBitAsleep;
    } else if (c.ours & kBitAsleep) {
        Car now;
        if (ReadCar(c.actor, now) && now.id == c.id && (now.a88 & kBitAsleep)) CallBool(c.actor, kVtSleep, 0);
        c.ours &= ~kBitAsleep;
    }
}
void PoseMirrors() {
    if (!(g_groups & kPose)) return;
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        const bool want = c.seen && c.have_frame && !WeOwn(c) && g_now - c.frame_rx <= R::kMirrorHoldMs && c.actor;
        if (!want) {
            if (c.mirrored) {
                c.mirrored = false;
                SetAsleep(c, false);
                double d = c.home_ok ? R::Dist(c.pos, c.home) : -1;
                c.mirror_moved = R::Dist(c.pos, c.mirror_from);
                Log("[carriers] %s: mirror of carrier 0x%06X ended (no frame for %.0f s): at (%.1f, %.1f, %.1f), moved %.1f m while mirrored, %.1f m from its home, %u pose(s); "
                    "place error p50 %.2f p95 %.2f max %.2f m (%llu)",
                    RoleName(), c.id, R::kMirrorHoldMs / 1000.0, c.pos[0], c.pos[1], c.pos[2], c.mirror_moved, d, c.poses, R::Percentile(g_err.v, 0.5), R::Percentile(g_err.v, 0.95),
                    static_cast<double>(g_err.max), static_cast<unsigned long long>(g_err.n));
            }
            continue;
        }
        if (!c.mirrored) {
            c.mirrored = true;
            c.poses = 0;
            std::memcpy(c.mirror_from, c.frame.pos, sizeof(c.mirror_from));
            ++g_mirrors;
            Log("[carriers] %s: mirror of carrier 0x%06X started (the %s's frames: %s; %s): posed every tick, held asleep", RoleName(), c.id, OwnerName(c.own.owner),
                R::HoldText(c.frame.hold), R::MatchText(c.how));
        }
        SetAsleep(c, true);
        double p[3];
        R::Extrapolate(c.frame, g_now - c.frame_rx, p);
        WorldTransform xf{};
        xf.pos.x = p[0], xf.pos.y = p[1], xf.pos.z = p[2];
        std::memcpy(&xf.rot, c.frame.rot, sizeof(c.frame.rot));
        if (!CallXf(c.actor, xf)) {
            c.have_frame = false;
            if (++g_pose_fail <= 4) Log("[carriers] %s: the teleport of carrier 0x%06X FAULTED: left where it is", RoleName(), c.id);
            continue;
        }
        ++g_poses, ++c.poses;
    }
}

// The dev tow (hidden runs): the carrier kept 2.5 m behind our Sam once it is over 4 m from him; the ticks the game's own pull kept
// it within reach are counted apart (its move on those ticks is the game's pull).
void TowTick() {
    if (!g_tow_id) return;
    Car* c = Find(g_tow_id);
    std::uintptr_t sam = 0;
    WorldTransform wt{};
    if (!c || !c->actor || !SamEntity(&sam, &wt)) return;
    Car now;
    if (!ReadCar(c->actor, now) || now.id != c->id) return;
    const double sp[3] = {wt.pos.x, wt.pos.y, wt.pos.z};
    ++g_tow_ticks;
    const double d = R::Dist(now.pos, sp);
    if (g_tow_last_ok) {
        const double step = R::Dist(now.pos, g_tow_last);
        if (step < 2.0) g_tow_game_m += step;  // its own move since our last look (no teleport of ours in between)
    }
    if (d > R::kTowSlackM && (g_groups & kPose)) {
        double t[3];
        R::TowPlace(sp, wt.rot.m[1][0], wt.rot.m[1][1], t);
        WorldTransform x = wt;
        x.pos.x = t[0], x.pos.y = t[1], x.pos.z = t[2];
        if (CallXf(c->actor, x)) ++g_tow_assists;
        for (int a = 0; a < 3; ++a) g_tow_last[a] = t[a];
    } else {
        std::memcpy(g_tow_last, now.pos, sizeof(g_tow_last));
    }
    g_tow_last_ok = true;
    g_tow_max = (std::max)(g_tow_max, R::Dist(g_tow_last, g_tow_start));
}

void StatusLine(char* msg, std::size_t cap) {
    unsigned n = 0, held = 0, mirrored = 0, theirs = 0;
    for (const auto& kv : g_cars) {
        if (!kv.second.seen) continue;
        ++n;
        held += kv.second.hold.ours ? 1u : 0u, mirrored += kv.second.mirrored ? 1u : 0u, theirs += WeOwn(kv.second) ? 0u : 1u;
    }
    char line[640];
    std::snprintf(line, sizeof(line),
                  "[carriers] %s: status: %s; the partner takes CAR1 %d; carriers %u (held here %u, owned by the partner %u, mirrored %u); CAR1 sent %u (failed %u), received %u "
                  "(bad %u, other world %u; frames %u, dropped %u); claims %u, grants %u, denies %u, releases %u (given up %u), backs %u (again %u); mirrors %u, poses %u "
                  "(faults %u, %u); place error p50 %.2f p95 %.2f max %.2f m (%llu)",
                  RoleName(), g_on ? "on" : R::GateText(g_gate), scene::PeerTakesCarriers() ? 1 : 0, n, held, theirs, mirrored, g_tx, g_tx_fail, g_rx, g_rx_bad, g_rx_world,
                  g_frames_rx, g_frames_dropped, g_claims, g_grants, g_denies, g_releases, g_release_giveups, g_backs, g_backs_again, g_mirrors, g_poses, g_pose_fail, g_sleep_fail, R::Percentile(g_err.v, 0.5),
                  R::Percentile(g_err.v, 0.95), static_cast<double>(g_err.max), static_cast<unsigned long long>(g_err.n));
    Log("%s", line);
    Put(msg, cap, "%s", line + 11);
}

bool DevOk() { return dev::Enabled() && !dev::RealSaveRefusal() && automation::SavesRedirected(); }

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.carrier_sync);
    if (g_gate != R::Gate::on) {
        if (g_role) Log("[carriers] %s: carrier sync %s", RoleName(), R::GateText(g_gate));
        return;
    }
    unsigned groups = kRead | kPose | kAttachG;
    struct Cls {
        std::uintptr_t vt, getter, rtti;
        const char* name;
    };
    const Cls classes[] = {{kCartVt, kCartGetter, kCartRtti, "DSCartGameActor"}, {kEntVt, kEntGetter, kEntRtti, "DSHoveringCartEntity"}};
    for (const Cls& k : classes) {
        ++g_checks_n;
        const std::uintptr_t getter = A(k.getter);
        const char* nm = mem::RttiName(A(k.rtti));
        if (mem::Q(A(k.vt)) == getter && mem::CodeMatches(getter, "48 8D 05 ?? ?? ?? ?? C3") && mem::RipTarget(getter, 3, 7) == A(k.rtti) && nm && std::strcmp(nm, k.name) == 0) {
            ++g_checks_ok;
            continue;
        }
        groups = 0;
        Log("[carriers] %s: the class %s (vtable 0x%llX) byte check FAILED: carrier sync OFF", RoleName(), k.name, static_cast<unsigned long long>(k.vt));
    }
    for (const Site& s : kSites) {
        ++g_checks_n;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++g_checks_ok;
            continue;
        }
        groups &= ~s.group;
        Log("[carriers] %s: %s (0x%llX) byte check FAILED", RoleName(), s.name, static_cast<unsigned long long>(s.va));
    }
    for (const VtEntry& v : kVtEntries) {
        ++g_checks_n;
        if (mem::Q(A(kCartVt) + v.off) == A(v.fn)) {
            ++g_checks_ok;
            continue;
        }
        groups &= ~v.group;
        Log("[carriers] %s: the cart vtable +0x%X is not 0x%llX: byte check FAILED", RoleName(), v.off, static_cast<unsigned long long>(v.fn));
    }
    if (!(groups & kRead)) groups = 0;
    if (groups && !vshare::RegisterHandler(R::kSvmType, &OnMsg)) {
        groups = 0;
        Log("[carriers] %s: SVM1 type %u is taken: carrier sync OFF", RoleName(), R::kSvmType);
    }
    g_groups = groups;
    g_on = groups != 0;
    Log("[carriers] %s: carrier sync %s (%u/%u byte checks ok): the world whose Sam pulls / rides a carrier (or tows it) owns it (the host grants her CLAIM); the "
        "owner's CAR1 frames pose the other world's copy (actor id + home); mirrors %s; dev pull %s",
        RoleName(), g_on ? "on" : "OFF", g_checks_ok, g_checks_n, (groups & kPose) ? "on" : "OFF", (groups & kAttachG) ? "ok" : "OFF");
}

bool Takes() noexcept { return g_on; }

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    std::uint32_t lc = 0;
    const bool ready = coop::WorldReady(&lc);
    if (lc != g_load) {
        if (g_load != 0xFFFFFFFFu && !g_cars.empty()) Log("[carriers] %s: a world load: %zu carrier record(s) forgotten (no call on the old actors)", RoleName(), g_cars.size());
        g_load = lc;
        g_cars.clear(), g_cart_groups.clear(), g_unknown_logged.clear();
        g_last_full = -1e18, g_deploy_id = 0, g_tow_id = 0;
    }
    if (!ready) return;
    const bool peer = scene::PeerTakesCarriers() && vshare::PeerInOurWorld();
    if (scene::PeerHelloKnown() && !scene::PeerTakesCarriers() && !g_peer_logged) {
        g_peer_logged = true;
        Log("[carriers] %s: the partner does not take CAR1 (no kCap2Carriers in its scene CAPS: an older build, or carrier_sync=0 / host_save=0 there): nothing sent",
            RoleName());
    }
    if (peer != g_linked) {
        g_linked = peer;
        Log("[carriers] %s: %s", RoleName(), peer ? "the partner takes CAR1 in our world: carriers shared" : "carriers not shared now (no partner in our world)");
    }
    TowTick();
    if (g_now - g_last_walk >= 50) {
        g_last_walk = g_now;
        Walk();
        Classify();
        OwnSteps(peer);
        if (peer) SendFrames();
    }
    PoseMirrors();
    if (g_now - g_last_status >= 10000 && (peer || g_tx || g_rx)) {
        g_last_status = g_now;
        StatusLine(nullptr, 0);
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (!g_on) return Put(msg, cap, "carriers: %s", g_role ? (g_gate == R::Gate::on ? "OFF (a byte check failed)" : R::GateText(g_gate)) : "solo: off"), false;
    g_now = link::NowMsPrecise();
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "carriers: no world"), false;
    Walk();
    Classify();
    std::uintptr_t sam = 0;
    WorldTransform wt{};
    const bool have_sam = SamEntity(&sam, &wt);
    const double sp[3] = {wt.pos.x, wt.pos.y, wt.pos.z};
    if (op == 0) {
        StatusLine(msg, cap);
        return true;
    }
    if (op == 1) {
        const double radius = v[1] > 0 ? v[1] : 0;
        unsigned n = 0;
        Log("[carriers] %s: census: %zu carrier(s) known in this world", RoleName(), g_cars.size());
        for (const auto& kv : g_cars) {
            const Car& c = kv.second;
            if (!c.seen) continue;
            ++n;
            const double d = have_sam ? R::Dist(c.pos, sp) : -1;
            if (radius > 0 && d > radius) continue;
            Log("[carriers] %s:   carrier 0x%06X state %d entity %s at (%.2f, %.2f, %.2f) home (%.2f, %.2f, %.2f) %.1f m from Sam; puller 0x%06X behind 0x%06X; %s; owner %s "
                "(epoch %u)%s",
                RoleName(), c.id, c.state, c.entity ? "yes" : "no", c.pos[0], c.pos[1], c.pos[2], c.home[0], c.home[1], c.home[2], d, c.puller, c.child,
                R::HoldText(c.hold.hold), OwnerName(c.own.owner), c.own.epoch, c.mirrored ? " MIRROR" : "");
        }
        Put(msg, cap, "carriers: %u in this world", n);
        return true;
    }
    if (op == 2) {
        if (!DevOk()) return Put(msg, cap, "carriers 2: dev tools and redirected saves only"), false;
        if (!(g_groups & kPose)) return Put(msg, cap, "carriers 2: the teleport's byte check failed"), false;
        if (!have_sam) return Put(msg, cap, "carriers 2: no Sam"), false;
        const double radius = v[1] > 0 ? v[1] : 3000.0;
        const Car* best = nullptr;
        double bd = radius;
        // any carrier of this world the partner is not moving (no mirror of his / her frames here), realized ones first; the
        // guest's hold of a host-owned one is what her CLAIM is for
        for (int pass = 0; pass < 2 && !best; ++pass)
            for (const auto& kv : g_cars) {
                const Car& c = kv.second;
                if (!c.seen || c.mirrored || (pass == 0 && (!c.entity || c.state != 2)) || !R::PosOk(c.pos)) continue;
                const double d = R::Dist(c.pos, sp);
                if (d <= bd) bd = d, best = &c;
            }
        if (!best) return Put(msg, cap, "carriers 2: no carrier within %.0f m", radius), false;
        WorldTransform x = wt;
        x.pos.x += wt.rot.m[0][0] * 3.0, x.pos.y += wt.rot.m[0][1] * 3.0, x.pos.z += 0.5;
        const bool ok = CallXf(best->actor, x);
        g_deploy_id = best->id;
        Log("[carriers] %s: dev deploy: carrier 0x%06X (state %d, home (%.1f, %.1f, %.1f), %.1f m away) placed 3 m beside our Sam %s (a stand-in for a fresh deploy: "
            "a new carrier would have no copy in the partner's world)",
            RoleName(), best->id, best->state, best->home[0], best->home[1], best->home[2], bd, ok ? "ok" : "FAULTED");
        Put(msg, cap, "carriers 2: carrier 0x%06X deployed %s", best->id, ok ? "ok" : "FAULTED");
        return ok;
    }
    if (op == 3) {
        if (!DevOk()) return Put(msg, cap, "carriers 3: dev tools and redirected saves only"), false;
        Car* c = Find(g_deploy_id);
        if (!c) return Put(msg, cap, "carriers 3: nothing deployed (carriers 2 first)"), false;
        if (v[1] != 0) {
            if (!have_sam) return Put(msg, cap, "carriers 3: no Sam"), false;
            bool attached = false;
            std::uint32_t sam_id = R::kNoId, puller = R::kNoId;
            mem::Rd(sam + kEId, sam_id);
            if ((g_groups & kAttachG) && c->entity && c->state == 2) {
                const bool ok = CallAttach(c->entity, sam);
                mem::Rd(c->entity + kEPuller, puller);
                attached = ok && puller == sam_id && sam_id != R::kNoId;
                Log("[carriers] %s: dev pull: the game's cart attach on carrier 0x%06X with our Sam (id 0x%06X) as the puller %s: its puller now 0x%06X%s", RoleName(), c->id,
                    sam_id, ok ? "returned" : "FAULTED", puller, attached ? " (our Sam pulls it)" : " (not ours)");
            } else {
                Log("[carriers] %s: dev pull: no cart attach (%s)", RoleName(), !(g_groups & kAttachG) ? "its byte check failed" : "the carrier is not realized");
            }
            g_tow_id = c->id;
            std::memcpy(g_tow_start, c->pos, sizeof(g_tow_start));
            std::memcpy(g_tow_last, c->pos, sizeof(g_tow_last));
            g_tow_last_ok = true, g_tow_max = 0, g_tow_game_m = 0, g_tow_assists = 0, g_tow_ticks = 0;
            Log("[carriers] %s: dev pull on: carrier 0x%06X from (%.1f, %.1f, %.1f); the dev tow keeps it within %.0f m of our Sam (counted apart from the game's pull)",
                RoleName(), c->id, c->pos[0], c->pos[1], c->pos[2], R::kTowSlackM);
            Put(msg, cap, "carriers 3: pull on (game attach %s)", attached ? "ok" : "no");
            return true;
        }
        if (c->entity && (g_groups & kAttachG) && c->puller != R::kNoId) CallAttach(c->entity, 0);  // the player code's own detach
        Car now;
        const bool rd = ReadCar(c->actor, now) && now.id == c->id;
        const double moved = rd ? R::Dist(now.pos, g_tow_start) : -1;
        Log("[carriers] %s: dev pull off: carrier 0x%06X moved %.1f m from the pull start (max %.1f m); %.1f m of it by the game's own pull, %u dev tow assist(s) over %u "
            "tick(s)",
            RoleName(), c->id, moved, g_tow_max, g_tow_game_m, g_tow_assists, g_tow_ticks);
        g_tow_id = 0;
        Put(msg, cap, "carriers 3: pull off: moved %.1f m", moved);
        return true;
    }
    if (op == 4) {
        const double p50 = R::Percentile(g_err.v, 0.5), p95 = R::Percentile(g_err.v, 0.95);
        Log("[carriers] %s: place error: p50 %.2f p95 %.2f max %.2f m over %llu sample(s)%s", RoleName(), p50, p95, static_cast<double>(g_err.max),
            static_cast<unsigned long long>(g_err.n), v[1] == 1 ? " (reset)" : "");
        Put(msg, cap, "carriers 4: place error p50 %.2f p95 %.2f max %.2f m (%llu)", p50, p95, static_cast<double>(g_err.max), static_cast<unsigned long long>(g_err.n));
        if (v[1] == 1) g_err.Clear();
        return true;
    }
    if (op == 5) {
        // the deployed carrier (else the carrier v[1] names, else the one farthest from its home)
        const Car* c = Find(v[1] > 0 ? static_cast<std::uint32_t>(v[1]) : g_deploy_id);
        if (!c)  // the one that moved most while mirrored, else the one farthest from its home
            for (const auto& kv : g_cars) {
                const Car& k = kv.second;
                if (!k.seen || !k.home_ok) continue;
                const double km = k.mirrored ? R::Dist(k.pos, k.mirror_from) : k.mirror_moved;
                const double cm = !c ? -1 : c->mirrored ? R::Dist(c->pos, c->mirror_from) : c->mirror_moved;
                if (!c || km > cm || (km == cm && R::Dist(k.pos, k.home) > R::Dist(c->pos, c->home))) c = &k;
            }
        if (!c) return Put(msg, cap, "carriers 5: no carrier"), false;
        const double dh = c->home_ok ? R::Dist(c->pos, c->home) : -1, ds = have_sam ? R::Dist(c->pos, sp) : -1;
        const double mm = c->mirrored ? R::Dist(c->pos, c->mirror_from) : c->mirror_moved;
        Log("[carriers] %s: carrier 0x%06X at (%.1f, %.1f, %.1f): %.1f m from its home, %.1f m from our Sam; moved %.1f m while mirrored; %s; owner %s (epoch %u)%s", RoleName(),
            c->id, c->pos[0], c->pos[1], c->pos[2], dh, ds, mm, R::HoldText(c->hold.hold), OwnerName(c->own.owner), c->own.epoch, c->mirrored ? "; MIRROR" : "");
        Put(msg, cap, "carriers 5: 0x%06X %.1f m from its home", c->id, dh);
        return true;
    }
    if (op == 6) {
        // round 45 (review fix), hidden runs: the host's stale-view cases without a real reload / reconnect (a short link outage keeps
        // the link session, so the partner's world is not forgotten). v[1] 0: his records' ownership starts over (host, epoch 0) as his
        // world reload does (no message: her frames / RELEASE get BACK again); 1: he takes back every carrier she owns as a link drop
        // does (BACK once the partner is back: the next tick).
        if (g_role != 1) return Put(msg, cap, "carriers 6: the host only"), false;
        if (!DevOk()) return Put(msg, cap, "carriers 6: dev tools and redirected saves only"), false;
        const bool drop = v[1] == 1;
        unsigned n = 0;
        for (auto& kv : g_cars) {
            Car& c = kv.second;
            if (drop) {
                if (c.own.owner != R::kOwnerGuest) continue;
                R::HostOnRelease(c.own);
                c.back_due = true;
                ++n;
                Log("[carriers] host: dev: carrier 0x%06X back to the host as a link drop does (epoch %u): BACK once she is back", c.id, c.own.epoch);
            } else {
                if (c.own.owner == R::kOwnerGuest) ++n;
                c.own = R::Own{}, c.back_due = false, c.answer_ms = -1e18;
            }
        }
        if (!drop) Log("[carriers] host: dev: every carrier record's ownership starts over (host, epoch 0) as his world reload does; %u was the guest's", n);
        Put(msg, cap, "carriers 6: %s (%u of hers)", drop ? "link-drop take-back" : "reload reset", n);
        return true;
    }
    return Put(msg, cap, "carriers: unknown op %d (0 status, 1 census, 2 deploy, 3 pull, 4 place error, 5 moved, 6 stale-view test)", op), false;
}

}  // namespace st::carshare
