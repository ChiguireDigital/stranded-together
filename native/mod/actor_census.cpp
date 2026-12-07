// Actor census (G28): see actor_census.hpp and actor_census_rules.hpp.
#include "actor_census.hpp"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "actor_census_rules.hpp"
#include "enemy_census.hpp"
#include "game_api.hpp"
#include "log.hpp"
#include "partner_source.hpp"

namespace st::actorcensus {
namespace {

namespace mem = partner::mem;
using mem::Q;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe Director's Cut)
// The actor registry (enemy_census.cpp, its byte checks): +0x440 group count, +0x448 groups; a group (a GameActorUnit): +0x40
// count, +0x48 actors; an actor: +0x08 id, +0x18 its locator, +0x20 in use, +0x24 state, +0x28 transform (3 doubles + a 3x3 of
// floats), vfunc +0x18 the transform getter.
constexpr std::uintptr_t kRegGroupCount = 0x440, kRegGroups = 0x448, kGrpCount = 0x40, kGrpActors = 0x48;
constexpr std::uintptr_t kActId = 0x08, kActLocator = 0x18, kActInUse = 0x20, kActState = 0x24, kActXf = 0x28;
constexpr std::uintptr_t kActorXf = 0x141A87230;  // GameActor vfunc +0x18: lea rax, [rcx + 0x28]; ret
// The GameActor's spawn (0x1422F7BA0, every DSGameActor's spawn handler calls it first through 0x142DC9210): actor +0xC =
// request +0, the transform from request +8 (vfunc +0x10), actor +0x18 = request +0x48 (the locator: a GameActorLocator, an
// RTTIRefObject whose ObjectUUID is at +8), then the registry's map +0x4C0 keyed by crc32 of the locator's +8 / +0x10 (0x1422FB3E0).
constexpr std::uintptr_t kSpawnBase = 0x1422F7BBF, kRegLocatorMap = 0x1422FB41F;
constexpr std::uintptr_t kLocGuid = 0x08;
// The baggage manager [0x147BF4968] (dev_tools.cpp, shot_sync.cpp): DSBaggage2 pieces at +0x20 + i * 0x240 (7832 slots: the array ends at
// +0x44D620, the range query's first list count); a piece: +0x20 / +0x21 state bytes (+0x21 non-zero: in use; the range query 0x142CA8850 takes
// 1..8 and > 10), +0x28 the DSGameBaggageListItem (its NameCode at +0x34), +0x38 the place (3 doubles), +0x80 == 1 held,
// +0x90 the holder (its kind byte +1), +0xB0 the order (DSBaggage2_GetMissionId).
constexpr std::uintptr_t kBagMgrGlobal = 0x147BF4968, kBagAddTemp = 0x142CD1380, kBagCaseType = 0x142CD1F60, kBagRangePos = 0x142CA8F10;
constexpr std::uintptr_t kBagEnd = 0x142CA898B, kBagPlaceHeld = 0x142CD9107, kBagMission = 0x141FFF050;
constexpr std::uintptr_t kBagArray = 0x20, kBagStride = 0x240, kBagState0 = 0x20, kBagUse = 0x21, kBagItem = 0x28, kBagPos = 0x38, kBagHeld = 0x80,
                         kBagHolder = 0x90, kBagMissionOff = 0xB0;
constexpr unsigned kBagMax = 7832;  // 0x20 + 7832 * 0x240 = 0x44D620, the list count after the array (kBagEnd)
constexpr std::uintptr_t kListCode = 0x34;

enum Group : unsigned {
    kActors = 1u,  // bots and carts: the registry (enemy census), the spawn's locator, the transform getter, the classes
    kCargo = 2u,   // the baggage manager's array and the piece fields
};
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
    unsigned group;
};
// clang-format off
constexpr Site kSites[] = {
    {kSpawnBase,     "48 8B 53 48 48 89 57 18 C6 87 8E 00 00 00 00 48 85 D2 74 10 44 8B 47 08 48 8B 0D", "GameActor spawn: actor +0x18 = the request's locator", kActors},
    {kRegLocatorMap, "49 81 C6 C0 04 00 00 45 33 ED 45 8B FD F2 4C 0F 38 F1 7D 08 45 8B FF 4D 8B 1E F2 4C 0F 38 F1 7D 10", "registry locator map: crc32 of locator +8 / +0x10", kActors},
    {kActorXf,       "48 8D 41 28 C3", "GameActor transform getter (+0x28)", kActors},
    {kBagAddTemp,    "40 53 48 83 EC 20 48 8B 1D DB 35 F2 04 81 E1 FF FF 1F 00 8B C1 81 F9 FF FF 1F 00 74 30 25 FF 1F 00 00 48 8D 04 C0 48 C1 E0 06 "
                     "80 7C 18 41 00 74 1C 48 8D 53 20 48 03 D0", "baggage array (+0x20, 0x240 each, +0x21 in use)", kCargo},
    {kBagCaseType,   "48 8B 41 28 0F B6 40 3B C3", "DSBaggage2_GetBaggageCaseType (list item +0x28)", kCargo},
    {kBagRangePos,   "49 8B 37 C5 F8 10 56 38 C5 FB 10 4E 48", "baggage range query: the place +0x38 / +0x48", kCargo},
    {kBagPlaceHeld,  "80 BB 80 00 00 00 01 75 2D 40 84 ED 74 76 48 8B 83 90 00 00 00 0F B6 48 01", "place step: +0x80 held, +0x90 holder, kind +1", kCargo},
    {kBagMission,    "48 8B 81 B0 00 00 00 C3", "DSBaggage2_GetMissionId (+0xB0)", kCargo},
    {kBagEnd,        "49 63 88 20 D6 44 00 49 8D 98 30 D6 44 00", "baggage array end: the range query's list count +0x44D620", kCargo},
};
// clang-format on

// The classes, by their exact vtable (no class derives from them: tools/re/rtti.py --derives), each checked once: vt[0] is the
// GetRTTI getter (lea rax, rtti; ret) returning that RTTI, whose name is the class's.
struct Cls {
    const char* name;
    std::uintptr_t vt, getter, rtti;
    int kind;  // Kind, or -1: counted only
};
constexpr Cls kClasses[] = {
    {"DSDeliveryBotGameActor", 0x143DC2790, 0x142B6ABE0, 0x144C1ACC0, static_cast<int>(Kind::bot)},
    {"DSCartGameActor", 0x143D5F5F8, 0x14264F320, 0x144BAB890, static_cast<int>(Kind::cart)},
    {"DSBaggageGameActor", 0x143DD97D8, 0x142C5D3C0, 0x144C39AA0, -1},
};
constexpr int kNCls = static_cast<int>(sizeof(kClasses) / sizeof(kClasses[0]));

bool g_checked = false;
unsigned g_groups = 0;
bool g_cls_ok[kNCls] = {};

void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}

unsigned Check() {
    if (g_checked) return g_groups;
    g_checked = true;
    if (!mem::Base()) return g_groups = 0;
    unsigned groups = kActors | kCargo;
    int ok = 0, total = 0;
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++ok;
            continue;
        }
        Log("[census] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
        groups &= ~s.group;
    }
    ++total;
    if (mem::RipTarget(A(kBagAddTemp + 6), 3, 7) == A(kBagMgrGlobal)) ++ok;
    else {
        Log("[census] byte check FAILED: the baggage manager global (AddBaggageToTemporaryList)");
        groups &= ~kCargo;
    }
    int cls_ok = 0;
    for (int i = 0; i < kNCls; ++i) {
        ++total;
        const Cls& c = kClasses[i];
        const std::uintptr_t getter = A(c.getter);
        const bool good = Q(A(c.vt)) == getter && mem::CodeMatches(getter, "48 8D 05 ?? ?? ?? ?? C3") && mem::RipTarget(getter, 3, 7) == A(c.rtti) &&
                          mem::RttiName(A(c.rtti)) && std::strcmp(mem::RttiName(A(c.rtti)), c.name) == 0;
        g_cls_ok[i] = good;
        if (good) ++ok, ++cls_ok;
        else Log("[census] byte check FAILED: the class %s (vtable 0x%llX): left out", c.name, static_cast<unsigned long long>(c.vt));
    }
    if (!g_cls_ok[0] && !g_cls_ok[1]) groups &= ~kActors;
    g_groups = groups;
    Log("[census] actor census byte checks: %d/%d ok; bots and carts %s, cargo %s (classes %d/%d)", ok, total, (groups & kActors) ? "ok" : "OFF",
        (groups & kCargo) ? "ok" : "OFF", cls_ok, kNCls);
    return g_groups;
}

bool ReadPos(std::uintptr_t at, double (&p)[3]) {
    if (!mem::Read(at, p, sizeof(p))) return false;
    return PosOk(p);
}

double Dist(const double (&a)[3], const double (&b)[3]) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

struct ActorRow {
    Item item;
    std::uint32_t id = 0;
    std::int32_t state = -1;
    float heading = 0;
    bool locator = false, locator_cls = false;
    double dist = -1;
};
struct CargoRow {
    Item item;
    unsigned idx = 0;
    std::uint8_t st0 = 0, st1 = 0, held_raw = 0, hk0 = 0, hk1 = 0;
    bool mission = false, item_ok = true;
    double dist = -1;
};

// The list item's class, cached per vtable: a DSGameBaggageListItem (by its Decima RTTI name).
bool ListItemOk(std::uintptr_t li, std::map<std::uintptr_t, bool>& cache) {
    const std::uintptr_t vt = li ? Q(li) : 0;
    if (!vt) return false;
    const auto f = cache.find(vt);
    if (f != cache.end()) return f->second;
    const char* n = partner::TypeName(reinterpret_cast<const void*>(li));
    const bool ok = n && std::strcmp(n, "DSGameBaggageListItem") == 0;
    cache.emplace(vt, ok);
    return ok;
}

bool CensusImpl(int tag, double kinds_arg, double radius_m, char* msg, std::size_t cap) {
    const unsigned kinds = KindsFromArg(kinds_arg);
    const unsigned groups = Check();
    const double t0 = static_cast<double>(GetTickCount64());
    double sam[3] = {};
    bool have_sam = false;
    {
        game::Entity* e = nullptr;
        game::WorldTransform wt{};
        if (game::TryGetLocalPlayer(&e) && e && game::TryGetTransform(e, &wt)) {
            sam[0] = wt.pos.x, sam[1] = wt.pos.y, sam[2] = wt.pos.z;
            have_sam = true;
        }
    }
    std::vector<Item> items;
    std::vector<ActorRow> actors;
    std::vector<CargoRow> cargo;
    int walked = 0, baggage_actors = 0, no_locator = 0, odd_locator = 0;
    bool actors_read = false, cargo_read = false;
    char why_actors[96] = "", why_cargo[96] = "";

    // ---- bots and carts: the registry
    if ((kinds & (KindBit(Kind::bot) | KindBit(Kind::cart))) && (groups & kActors)) {
        const std::uintptr_t reg = enemy::CensusRegistry();
        std::int32_t ngroups = 0;
        if (!reg) std::snprintf(why_actors, sizeof(why_actors), "no actor registry (the enemy census's checks, or no world)");
        else if (!mem::Rd(reg + kRegGroupCount, ngroups) || ngroups <= 0 || ngroups > 512)
            std::snprintf(why_actors, sizeof(why_actors), "the registry reads %d groups: refused", ngroups);
        else {
            actors_read = true;
            std::uintptr_t vts[kNCls] = {};
            for (int i = 0; i < kNCls; ++i) vts[i] = g_cls_ok[i] ? A(kClasses[i].vt) : 1;  // 1: never a vtable
            const std::uintptr_t garr = Q(reg + kRegGroups);
            std::vector<std::uintptr_t> objs;
            for (std::int32_t gi = 0; gi < ngroups; ++gi) {
                const std::uintptr_t g = Q(garr + 8u * static_cast<std::uintptr_t>(gi));
                std::int32_t cnt = 0;
                if (!g || !mem::Rd(g + kGrpCount, cnt) || cnt <= 0 || cnt > 8192) continue;
                const std::uintptr_t arr = Q(g + kGrpActors);
                if (!arr) continue;
                objs.resize(static_cast<std::size_t>(cnt));
                if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
                for (const std::uintptr_t o : objs) {
                    if (!o) continue;
                    ++walked;
                    const std::uintptr_t vt = Q(o);
                    int ci = -1;
                    for (int i = 0; i < kNCls; ++i)
                        if (vt == vts[i]) ci = i;
                    if (ci < 0) continue;
                    std::uint8_t head[0x70] = {};
                    if (!mem::Read(o, head, sizeof(head)) || !head[kActInUse]) continue;
                    if (kClasses[ci].kind < 0) {
                        ++baggage_actors;
                        continue;
                    }
                    const Kind k = static_cast<Kind>(kClasses[ci].kind);
                    if (!(kinds & KindBit(k))) continue;
                    ActorRow r;
                    r.item.kind = k;
                    r.item.cls = kClasses[ci].name;
                    std::memcpy(&r.id, head + kActId, 4);
                    std::memcpy(&r.state, head + kActState, 4);
                    std::uintptr_t loc = 0;
                    std::memcpy(&loc, head + kActLocator, 8);
                    if (loc) {
                        r.locator = true;
                        r.locator_cls = mem::DerivesFrom(mem::RttiOf(loc), "GameActorLocator");
                        if (r.locator_cls && mem::Read(loc + kLocGuid, r.item.guid, 16) && !GuidZero(r.item.guid)) r.item.has_guid = true;
                        if (!r.locator_cls) ++odd_locator;
                    } else ++no_locator;
                    if (Q(vt + 0x18) == A(kActorXf) && ReadPos(o + kActXf, r.item.pos)) {
                        r.item.has_pos = true;
                        float rot[9] = {};
                        if (mem::Read(o + kActXf + 0x18, rot, sizeof(rot))) r.heading = HeadingDeg(rot[3], rot[4]);
                    }
                    if (have_sam && r.item.has_pos) r.dist = Dist(r.item.pos, sam);
                    actors.push_back(r);
                }
            }
        }
    } else if (kinds & (KindBit(Kind::bot) | KindBit(Kind::cart)))
        std::snprintf(why_actors, sizeof(why_actors), "off (a byte check failed)");

    // ---- cargo: the baggage manager's array
    int in_use = 0, list_odd = 0;
    if ((kinds & KindBit(Kind::cargo)) && (groups & kCargo)) {
        const std::uintptr_t mgr = Q(A(kBagMgrGlobal));
        if (!mgr) std::snprintf(why_cargo, sizeof(why_cargo), "no baggage manager (no world?)");
        else {
            cargo_read = true;
            std::map<std::uintptr_t, bool> li_cache;
            constexpr unsigned kChunk = 256;
            static std::uint8_t buf[kChunk * kBagStride];
            for (unsigned base = 0; base < kBagMax; base += kChunk) {
                const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
                if (!mem::Read(mgr + kBagArray + kBagStride * base, buf, kBagStride * cnt)) continue;
                for (unsigned j = 0; j < cnt; ++j) {
                    const std::uint8_t* b = buf + kBagStride * j;
                    if (!b[kBagUse]) continue;
                    ++in_use;
                    CargoRow r;
                    r.item.kind = Kind::cargo;
                    r.idx = base + j;
                    r.st0 = b[kBagState0], r.st1 = b[kBagUse], r.held_raw = b[kBagHeld];
                    r.item.held = r.held_raw == 1;
                    std::uintptr_t li = 0, holder = 0, mission = 0;
                    std::memcpy(&li, b + kBagItem, 8);
                    std::memcpy(&holder, b + kBagHolder, 8);
                    std::memcpy(&mission, b + kBagMissionOff, 8);
                    r.mission = mission != 0;
                    r.item_ok = ListItemOk(li, li_cache);
                    if (r.item_ok) mem::Rd(li + kListCode, r.item.code);
                    else ++list_odd;
                    if (holder) {
                        mem::Rd(holder, r.hk0);
                        mem::Rd(holder + 1, r.hk1);
                    }
                    r.item.holder_slot = r.hk1;
                    std::memcpy(r.item.pos, b + kBagPos, sizeof(r.item.pos));
                    r.item.has_pos = PosOk(r.item.pos);
                    if (have_sam && r.item.has_pos) r.dist = Dist(r.item.pos, sam);
                    cargo.push_back(r);
                }
            }
        }
    } else if (kinds & KindBit(Kind::cargo))
        std::snprintf(why_cargo, sizeof(why_cargo), "off (a byte check failed)");

    if (!actors_read && !cargo_read) {
        Put(msg, cap, "actor census: nothing read (%s%s%s)", why_actors, why_actors[0] && why_cargo[0] ? "; " : "", why_cargo);
        return false;
    }

    // ---- the item lines (within the radius), then one summary per kind
    const auto in_radius = [&](double d) { return radius_m <= 0 || (d >= 0 && d <= radius_m); };
    int listed = 0;
    int n_kind[kKinds] = {};
    for (const ActorRow& r : actors) {
        items.push_back(r.item);
        const int no = n_kind[static_cast<int>(r.item.kind)]++;
        if (!in_radius(r.dist)) continue;
        char gt[33] = "-";
        if (r.item.has_guid) GuidHex(r.item.guid, gt);
        Log("[census] tag=%d %s %03d id 0x%06X %s state %d key %s at (%.2f, %.2f, %.2f) hdg %.0f, %.1f m; locator %s guid %s", tag, KindName(r.item.kind), no,
            r.id, r.item.cls.c_str(), r.state, Key(r.item).c_str(), r.item.pos[0], r.item.pos[1], r.item.pos[2], r.heading, r.dist,
            !r.locator ? "none" : r.locator_cls ? "yes" : "NOT a GameActorLocator", gt);
        ++listed;
    }
    std::map<int, int> holders;  // +0x80 (the holder's kind byte) -> pieces
    std::map<int, int> slots;    // on Sam (+0x80 == 1): the holder's byte +1 (the slot) -> pieces
    int with_mission = 0, on_ground = 0;
    for (const CargoRow& r : cargo) {
        items.push_back(r.item);
        const int no = n_kind[static_cast<int>(Kind::cargo)]++;
        ++holders[r.held_raw];
        if (r.item.held) ++slots[r.hk1];
        else ++on_ground;
        if (r.mission) ++with_mission;
        if (!in_radius(r.dist)) continue;
        Log("[census] tag=%d cargo %04d idx %u code %u key %s at (%.2f, %.2f, %.2f) %.1f m; state %u/%u held %u holder %u/%u%s%s", tag, no, r.idx, r.item.code,
            Key(r.item).c_str(), r.item.pos[0], r.item.pos[1], r.item.pos[2], r.dist, r.st0, r.st1, r.held_raw, r.hk0, r.hk1, r.mission ? " order" : "",
            r.item_ok ? "" : " (list item not a DSGameBaggageListItem)");
        ++listed;
    }
    char line[256];
    std::string done;
    for (int k = 0; k < kKinds; ++k) {
        const Kind kk = static_cast<Kind>(k);
        if (!(kinds & KindBit(kk))) continue;
        const bool read = kk == Kind::cargo ? cargo_read : actors_read;
        if (!read) {
            Log("[census] tag=%d %s: not read (%s)", tag, KindPlural(kk), kk == Kind::cargo ? why_cargo : why_actors);
            continue;
        }
        const Summary s = Summarize(items, kk);
        FormatSummary(s, line, sizeof(line));
        Log("[census] tag=%d %s", tag, line);
        char b[48];
        std::snprintf(b, sizeof(b), "%s%s %zu", done.empty() ? "" : ", ", KindPlural(kk), s.n);
        done += b;
    }
    if (actors_read)
        Log("[census] tag=%d registry: %d actors walked, %d DSBaggageGameActor in use; bots and carts without a locator %d, with a locator of another "
            "class %d",
            tag, walked, baggage_actors, no_locator, odd_locator);
    if (cargo_read) {
        const auto join = [](const std::map<int, int>& m) {
            std::string s;
            for (const auto& kv : m) {
                char b[32];
                std::snprintf(b, sizeof(b), "%s%d:%d", s.empty() ? "" : " ", kv.first, kv.second);
                s += b;
            }
            return s.empty() ? std::string("-") : s;
        };
        Log("[census] tag=%d baggage manager: %d pieces in use (%d not held, %d held by Sam: by slot %s; by +0x80 holder kind %s), %d with an order, "
            "%d with an odd list item",
            tag, in_use, on_ground, in_use - on_ground, join(slots).c_str(), join(holders).c_str(), with_mission, list_odd);
    }
    const double ms = static_cast<double>(GetTickCount64()) - t0;
    Log("[census] actor census done tag=%d (%s; %d lines; Sam %s(%.1f, %.1f, %.1f); %.0f ms)", tag, done.c_str(), listed, have_sam ? "" : "? ", sam[0],
        sam[1], sam[2], ms);
    Put(msg, cap, "actor census tag %d: %s", tag, done.c_str());
    return true;
}

}  // namespace

bool Census(int tag, double kinds_arg, double radius_m, char* msg, std::size_t cap) noexcept {
    try {
        return CensusImpl(tag, kinds_arg, radius_m, msg, cap);
    } catch (...) {
        Put(msg, cap, "actor census failed (out of memory?)");
        return false;
    }
}

}  // namespace st::actorcensus
