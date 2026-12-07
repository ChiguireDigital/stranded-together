// Round 34 F: boss sync. See boss_sync.hpp and docs/enemy-sync.md "Bosses (round 34)".
#include "boss_sync.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "automation.hpp"
#include "boss_buff.hpp"
#include "boss_puppet.hpp"
#include "boss_rules.hpp"
#include "boss_share.hpp"
#include "boss_share_rules.hpp"
#include "boss_watch.hpp"
#include "bt_catlink.hpp"
#include "bt_catlink_rules.hpp"
#include "bt_rules.hpp"
#include "coop_session.hpp"
#include "enemy_census.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "notice_rules.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"
#include "shot_sync.hpp"

namespace st::bosssync {
namespace {

namespace B = st::boss;

constexpr unsigned kMine = 8;            // our census's bosses kept (BST1's own limit)
constexpr double kCensusMs = 1000.0;     // the census and BST1's pace
constexpr double kFullFastMs = 5000.0;   // a full registry walk: in a linear section, a boss known, the partner reporting one
constexpr double kFullSlowMs = 30000.0;  // ... else
constexpr double kBossRecentMs = 60000.0;
constexpr double kEmptyMs = 5000.0;      // BST1 n 0 ("no boss here")
constexpr double kStatusLogMs = 10000.0;
constexpr double kBeaconFreshMs = 20000.0;  // the partner's SEH1 beacon (its readiness when no BST1 came yet, or boss sync is off)

const char* DisplayName(int cls) noexcept { return cls == 1 ? "Cliff" : cls == 2 ? "Higgs" : B::ClassName(static_cast<B::Class>(cls)); }
const char* ClsName(int cls) noexcept { return B::ClassName(static_cast<B::Class>(cls)); }
// Round 47 (M13 G106, design35b S3-0): the catcher classes the census lists from the catcher records (boss_link_census). They are
// the catcher link's (bt_catlink: paired by class and place, never by boss::PairOf / Decide: design35b X1): boss_sync's modes,
// banner, snapshot (the watchdog), buff and the hooks' published bosses leave them out; BST1 carries them to a partner that takes
// them (kCap2LinkCensus), and one "[boss] link mode" line per change names what the guest has of each of his.
bool LinkClass(B::Class c) noexcept { return c == B::Class::titan || c == B::Class::quad || c == B::Class::catcher_base; }

// ---------------------------------------------------------------- state (game thread)
struct Config0 {
    bool host_side = true;   // role host, solo or a hidden run's solo: this game's bosses are the host's
    bool guest = false;      // role guest
    bool linked = false;     // role host or guest: BST1 in and out
    bool banner = true;
    bool test_partner = false;
    bool link_census = false;  // round 47 (M13 G106): boss_link_census
    std::uint32_t shared_mask = 0;
    std::uint32_t puppet_mask = 0;  // round 35 puppet phase 2: boss_puppet_classes (0: BST1 byte 18 always 0, never puppet)
    B::BuffCfg buff;
    const char* role = "solo";
} g_c;
bool g_on = false;

struct Mine {
    B::Class cls = B::Class::none;
    std::uint32_t id = 0;
    double pos[3] = {};
    float m[3] = {};
    bool m_ok[3] = {};
    float health = -1, max = -1;
    int phase = -1;
    std::uintptr_t obj = 0, entity = 0;  // round 35 S1: his actor and entity (the census'; boss_share re-checks them each tick)
    bool link = false;                   // round 47 (M13 G106): a catcher record (class quad / titan / catcher), not an actor
    std::uint8_t class1 = 0;             // its record type + 1
    const char* src = "";                // where its life was read
};
Mine g_mine[kMine];
unsigned g_mine_n = 0;
// Round 35 puppet probe 1: g_mine as the hooks see it (BossOfEntity / BossOfActor / AnyBoss; key = cls << 32 | id, 0 empty)
std::atomic<std::uintptr_t> g_pub_entity[kMine] = {};
std::atomic<std::uint64_t> g_pub_key[kMine] = {};
std::map<std::uint32_t, float> g_max;  // the highest life seen per boss id (this area)

int g_area = -1;  // this game's area (-1 unknown)
double g_next_ms = 0, g_next_full_ms = 0, g_boss_seen_ms = -1e18, g_next_send_ms = 0;
std::string g_census_key;
bool g_census_logged = false, g_census_off_logged = false;

// The partner's newest BST1.
struct Peer {
    bool have = false;
    double recv_ms = -1e18;
    B::StatusMsg msg;
} g_peer;
std::uint32_t g_gen = 0;
std::uint32_t g_seq = 0;
std::uint64_t g_bad = 0, g_wrong_side = 0, g_unsent = 0;
double g_bad_log_ms = -1e18, g_unsent_log_ms = -1e18;
bool g_wrong_side_logged = false, g_beacon_wait_logged = false;
struct StatusLog {
    long long health = -2;
    int phase = -2;
    double at = -1e18;
};
std::map<std::uint32_t, StatusLog> g_status_log;  // per peer boss id
int g_peer_none_area = -2;                       // the n 0 line's area (-2: not logged since the last boss)

// Modes: per boss id (both worlds' ids; a pair shares its id or its mode).
std::map<std::uint32_t, B::Mode> g_mode;
std::map<std::uint32_t, std::string> g_mode_text;  // the last mode line per id
std::set<std::uint32_t> g_forced;

B::BannerGate g_banner;
bool g_banner_shown = false;
// Round 40 (native UI): the info log's health steps (75 / 50 / 25 % and defeated) of the boss the banner shows, per boss.
st::notice::rules::HealthSteps g_steps;
std::uint32_t g_steps_id = 0;

SRWLOCK g_snap_lock = SRWLOCK_INIT;
BossSeen g_snap[2 * kMine];
int g_snap_n = 0;

// ---------------------------------------------------------------- helpers
bool OurWorldReady() noexcept {
    if (coop::Active()) {
        std::uint32_t c = 0;
        return coop::WorldReady(&c);
    }
    game::Entity* e = nullptr;
    game::WorldTransform xf{};
    return game::TryGetLocalPlayer(&e) && e && game::TryGetTransform(e, &xf);
}

bool PeerFresh(double now) noexcept { return g_peer.have && now - g_peer.recv_ms < B::kPeerStatusMs; }

void AreaChanged(int area) {
    g_area = area;
    g_max.clear();
    g_forced.clear();
    g_banner.Reset();
    g_steps.Reset(), g_steps_id = 0;
    g_next_full_ms = 0;  // a full walk at once
    g_next_send_ms = 0;  // the new area in a BST1 at once (the partner's watchdog compares the areas)
}

// ---------------------------------------------------------------- the census
void Census(double now, bool ready) {
    if (!ready) {
        g_mine_n = 0;
        return;
    }
    const bool fast = scenerules::LinearArea(g_area) || now - g_boss_seen_ms < kBossRecentMs || (PeerFresh(now) && g_peer.msg.n > 0);
    const bool full = now >= g_next_full_ms;
    if (full) g_next_full_ms = now + (fast ? kFullFastMs : kFullSlowMs);
    enemy::BossActor a[kMine];
    const int n = enemy::BossActors(full, a, static_cast<int>(kMine));
    if (n < 0) {
        g_mine_n = 0;
        if (!g_census_off_logged) g_census_off_logged = true, Log("[boss] census off: the enemy census is off (its byte checks)");
        return;
    }
    g_mine_n = 0;
    for (int i = 0; i < n && g_mine_n < kMine; ++i) {
        const enemy::BossActor& b = a[i];
        if (b.cls != 1 && b.cls != 2) continue;
        Mine& m = g_mine[g_mine_n++];
        m = Mine{};
        m.cls = static_cast<B::Class>(b.cls);
        m.id = b.actor & 0x1FFFFFu;
        if (b.have_pos) m.pos[0] = b.pos[0], m.pos[1] = b.pos[1], m.pos[2] = b.pos[2];
        for (int k = 0; k < 3; ++k) m.m[k] = b.m[k], m.m_ok[k] = b.m_ok[k];
        m.phase = b.phase;
        m.obj = b.obj, m.entity = b.entity;
        // the life: Cliff's +0x160 (round 35; +0x168 is his endurance), max his config's MaxLife, else the highest seen; Higgs' +0x158
        const int hk = B::kLifeMeter;
        const B::Life life = B::LifeOf(b.m[hk], b.m_ok[hk], b.cls == 1 ? b.life_max : -1.0f, g_max[m.id]);
        if (life.health >= 0.0f) m.health = life.health, m.max = life.max;
    }
    if (g_mine_n) g_boss_seen_ms = now;  // Cliff / Higgs only: the catchers never quicken the registry walk
    // Round 47 (M13 G106, design35b S3-0): this world's catcher records (read only; bt_catlink's reads: the base component's life, the
    // Titan's own, else the record's percent)
    if (g_c.link_census) {
        bt::catlink::CensusRec r[kMine];
        const int nr = bt::catlink::CensusRecords(r, static_cast<int>(kMine));
        for (int i = 0; i < nr && g_mine_n < kMine; ++i) {
            const std::uint32_t id = r[i].key & 0x1FFFFFu;
            if (!id) continue;
            Mine& m = g_mine[g_mine_n++];
            m = Mine{};
            m.link = true, m.class1 = r[i].class1, m.src = r[i].src ? r[i].src : "";
            m.cls = btrules::catlink::BossClassOf(r[i].class1);
            m.id = id;
            if (r[i].pos_ok) m.pos[0] = r[i].pos[0], m.pos[1] = r[i].pos[1], m.pos[2] = r[i].pos[2];
            m.health = r[i].health, m.max = r[i].max;
            m.phase = -1;
        }
    }
    // the line, on a change of the bosses, their life (whole) or phase
    std::string key, text;
    char buf[200];
    for (unsigned i = 0; i < g_mine_n; ++i) {
        const Mine& m = g_mine[i];
        std::snprintf(buf, sizeof(buf), "%d:%X:%lld:%d;", static_cast<int>(m.cls), m.id, m.health >= 0 ? std::llround(m.health) : -1LL, m.phase);
        key += buf;
        if (m.link)  // round 47: a catcher record
            std::snprintf(buf, sizeof(buf), "%s%s:%05X:%.0f/%.0f (%s record, %s)", i ? "; " : "", ClsName(static_cast<int>(m.cls)), m.id,
                          static_cast<double>(m.health), static_cast<double>(m.max), btrules::CatcherTypeName(m.class1), m.src);
        else if (m.cls == B::Class::cliff)
            std::snprintf(buf, sizeof(buf), "%s%s:%05X:%.0f/%.0f (m160 %.0f m164 %.0f m168 %.0f s1F4 %d)", i ? "; " : "", ClsName(1), m.id,
                          static_cast<double>(m.health), static_cast<double>(m.max), static_cast<double>(m.m[0]), static_cast<double>(m.m[1]),
                          static_cast<double>(m.m[2]), m.phase);
        else
            std::snprintf(buf, sizeof(buf), "%s%s:%05X:%.0f/%.0f (m158 %.0f s154 %d)", i ? "; " : "", ClsName(2), m.id, static_cast<double>(m.health),
                          static_cast<double>(m.max), static_cast<double>(m.m[0]), m.phase);
        text += buf;
    }
    if (!g_census_logged || key != g_census_key) {
        g_census_logged = true;
        g_census_key = key;
        Log("[boss] census (%s): %s", g_c.role, g_mine_n ? text.c_str() : "none");
    }
}

// Round 35 puppet probe 1: the census for the hooks (lock free; an empty census clears every slot).
void PublishBosses() noexcept {
    for (unsigned i = 0; i < kMine; ++i) {
        const bool have = i < g_mine_n && g_mine[i].entity && g_mine[i].id && !g_mine[i].link;  // round 47: never a catcher record
        const std::uint64_t key = have ? (static_cast<std::uint64_t>(static_cast<std::uint32_t>(g_mine[i].cls)) << 32) | g_mine[i].id : 0;
        g_pub_key[i].store(key, std::memory_order_relaxed);
        g_pub_entity[i].store(have ? g_mine[i].entity : 0, std::memory_order_release);
    }
}

// ---------------------------------------------------------------- BST1 in
void NewSession(std::uint32_t gen) {
    g_gen = gen;
    g_peer = Peer{};
    g_status_log.clear();
    g_peer_none_area = -2;
    g_beacon_wait_logged = false;
}

void OnStatus(double now, const B::StatusMsg& m) {
    const bool from_guest = (m.flags & B::kBstFromGuest) != 0;
    if (from_guest != g_c.host_side) {  // both games claim the same side: nothing of it is used
        ++g_wrong_side;
        if (!g_wrong_side_logged) {
            g_wrong_side_logged = true;
            Log("[boss] status from %s dropped: both games are the %s (check the roles)", from_guest ? "guest" : "host", from_guest ? "guest" : "host");
        }
        return;
    }
    g_peer.have = true;
    g_peer.recv_ms = now;
    g_peer.msg = m;
    const char* side = from_guest ? "guest" : "host";
    if (m.n == 0) {
        if (g_peer_none_area != static_cast<int>(m.area)) {
            g_peer_none_area = m.area;
            Log("[boss] status from %s: no boss (area %u)", side, static_cast<unsigned>(m.area));
        }
        g_status_log.clear();
        return;
    }
    g_peer_none_area = -2;
    // the ids gone from this message are forgotten (a peer rotating ids never grows the map)
    for (auto it = g_status_log.begin(); it != g_status_log.end();) {
        bool in = false;
        for (unsigned i = 0; i < m.n && !in; ++i) in = m.s[i].actor_id == it->first;
        it = in ? std::next(it) : g_status_log.erase(it);
    }
    for (unsigned i = 0; i < m.n; ++i) {
        const B::Status& s = m.s[i];
        const long long h = s.health >= 0 ? std::llround(s.health) : -1LL;
        const int ph = s.phase == 0xFF ? -1 : s.phase;
        StatusLog& l = g_status_log[s.actor_id];
        if (l.health == h && l.phase == ph && now - l.at < kStatusLogMs) continue;
        l.health = h, l.phase = ph, l.at = now;
        Log("[boss] status from %s: %s id %05X health %.0f/%.0f phase %d", side, ClsName(static_cast<int>(s.cls)), s.actor_id,
            static_cast<double>(s.health), static_cast<double>(s.max), ph);
    }
}

void Drain(double now) {
    const std::uint32_t cur = link::Generation();
    if (cur != g_gen && static_cast<std::int32_t>(cur - g_gen) > 0) NewSession(cur);
    static std::uint8_t buf[B::kBstMaxSize + 16];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    for (int k = 0; k < 16 && link::PopBoss(buf, sizeof(buf), n, gen); ++k) {
        if (static_cast<std::int32_t>(gen - g_gen) < 0) continue;  // an older session's
        if (gen != g_gen) NewSession(gen);
        B::StatusMsg m;
        if (!B::DecodeStatus(buf, n, m)) {
            ++g_bad;
            if (now - g_bad_log_ms >= 10000.0) {
                g_bad_log_ms = now;
                Log("[boss] a bad BST1 message (%zu B, version %u) dropped (%llu so far)", n, n > 4 ? buf[4] : 0u, static_cast<unsigned long long>(g_bad));
            }
            continue;
        }
        OnStatus(now, m);
    }
}

// ---------------------------------------------------------------- BST1 out
// Round 35 puppet phase 2: this game's puppet capability (BST1 byte 18): the host can feed, the guest can show (B::PuppetCap: 0
// unless boss_puppet_classes is set; a class the watchdog forced local left out; the guest's only once the host's byte offers it).
std::uint32_t ForcedClasses(double now) {
    std::uint32_t m = 0;
    for (unsigned i = 0; i < g_mine_n; ++i)
        if (g_forced.count(g_mine[i].id)) m |= B::Bit(g_mine[i].cls);
    if (PeerFresh(now))
        for (unsigned i = 0; i < g_peer.msg.n; ++i)
            if (g_forced.count(g_peer.msg.s[i].actor_id & 0x1FFFFFu)) m |= B::Bit(g_peer.msg.s[i].cls);
    return m;
}
std::uint8_t OwnPuppetCap(double now) {
    if (!g_c.puppet_mask) return 0;
    const std::uint8_t cap = g_c.guest ? bpuppet::ShowMask() : bossshare::PuppetFeedMask();
    return B::PuppetCap(g_c.puppet_mask, g_c.guest, cap, g_peer.msg.puppet_mask, PeerFresh(now), ForcedClasses(now));
}
std::uint8_t g_puppet_sent = 0;  // the last byte 18 sent (a change goes out at once)
bool g_link_unsent_logged = false;  // round 47: the partner takes no catcher census entries (logged once)
unsigned g_sent_n = 0;           // the last BST1's census count (empty <-> not empty goes out at once)

void Send(double now, bool ready, bool connected) {
    if (!g_c.linked || !connected || !ready || g_area < 0) return;
    shotw::Beacon b;
    double age = -1;
    if (!shots::PeerBeacon(&b, &age)) {
        if (!g_beacon_wait_logged) {
            g_beacon_wait_logged = true;
            Log("[boss] status: waiting for the partner's SEH1 beacon (it proves channel 6) before BST1");
        }
        return;
    }
    const std::uint8_t puppet = OwnPuppetCap(now);
    if (puppet != g_puppet_sent) g_next_send_ms = 0;  // round 35 puppet phase 2: the capability's change at once (n 0 sends every 5 s)
    if ((g_mine_n != 0) != (g_sent_n != 0)) g_next_send_ms = 0;  // review fix: a census gaining or losing its bosses at once too
    if (now < g_next_send_ms) return;
    g_next_send_ms = now + (g_mine_n ? kCensusMs : kEmptyMs) - 50.0;
    g_sent_n = g_mine_n;
    std::uint64_t cur = 0, req = 0;
    game::ReadGameState(&cur, &req);
    const std::uint8_t gs = B::GsBitsOf(cur | req);  // the logs only: the partner never sets them in its world
    B::StatusMsg m;
    m.flags = static_cast<std::uint8_t>((g_c.guest ? B::kBstFromGuest : 0) | bossshare::AdvertiseFlag());  // round 35 S1: 0 unless capable
    m.share_mask = (m.flags & (B::kBstShareReady | B::kBstShareHost)) ? bossshare::AdvertiseMask() : std::uint8_t{0};  // round 35 S2: byte 7
    m.puppet_mask = puppet;  // round 35 puppet phase 2: byte 18
    if (puppet != g_puppet_sent) {
        char was[32], now_t[32];
        B::ClassesText(g_puppet_sent, was, sizeof(was));
        B::ClassesText(puppet, now_t, sizeof(now_t));
        Log("[boss] status: puppet mask %s -> %s (%s)", was, now_t, g_c.guest ? "can show" : "can feed");
    }
    g_puppet_sent = puppet;
    m.seq = ++g_seq;
    m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(now));
    m.area = static_cast<std::uint16_t>(g_area);
    m.n = 0;
    const bool link_ok = g_c.link_census && scene::PeerTakesLinkCensus();  // round 47 (M13 G106)
    for (unsigned i = 0; i < g_mine_n && m.n < B::kBstMax; ++i) {
        const Mine& x = g_mine[i];
        if (x.link && !link_ok) {
            if (!g_link_unsent_logged && scene::PeerCapsKnown()) {
                g_link_unsent_logged = true;
                Log("[boss] status: the catcher census entries are not sent: the partner's scene CAPS lack kCap2LinkCensus (an older build, or "
                    "boss_link_census=0 there)");
            }
            continue;
        }
        B::Status& s = m.s[m.n];
        s = B::Status{};
        s.cls = x.cls;
        s.phase = x.phase >= 0 && x.phase < 0xFF ? static_cast<std::uint8_t>(x.phase) : 0xFF;
        s.gs = gs;
        s.actor_id = x.id;
        for (int k = 0; k < 3; ++k) s.pos[k] = std::isfinite(x.pos[k]) && std::fabs(x.pos[k]) < B::kBstMaxCoordM ? x.pos[k] : 0.0;
        s.health = x.health >= 0.0f && x.health <= B::kBstHealthMax ? x.health : -1.0f;
        s.max = x.max > 0.0f && x.max <= B::kBstHealthMax ? x.max : -1.0f;
        if (B::detail::StatusOk(s)) ++m.n;  // an entry that would not encode (e.g. an id of 0) is left out, never the whole message
    }
    std::uint8_t out[B::kBstMaxSize];
    const std::size_t size = B::EncodeStatus(m, out, sizeof(out));
    if (!size || !link::SendCombat(out, size)) {
        ++g_unsent;
        if (now - g_unsent_log_ms >= 30000.0) {
            g_unsent_log_ms = now;
            Log("[boss] status: a BST1 not sent (%s; %llu so far)", size ? "channel 6 full or down" : "it does not encode",
                static_cast<unsigned long long>(g_unsent));
        }
    }
}

// ---------------------------------------------------------------- modes, banner, snapshot, buff
void IdText(char* out, std::size_t cap, bool have, std::uint32_t id) { std::snprintf(out, cap, have ? "%05X" : "none", id); }

void SetMode(std::map<std::uint32_t, B::Mode>& next, std::uint32_t id, int cls, B::Mode m, bool host_have, std::uint32_t host_id, bool guest_have,
             std::uint32_t guest_id) {
    next[id] = m;
    char h[16], g[16], line[160];
    IdText(h, sizeof(h), host_have, host_id);
    IdText(g, sizeof(g), guest_have, guest_id);
    std::snprintf(line, sizeof(line), "[boss] mode %s id %05X %s (host %s, guest %s)", B::ModeName(m), id, ClsName(cls), h, g);
    std::string& last = g_mode_text[id];
    if (last != line) {
        last = line;
        Log("%s", line);
    }
}

// ---------------------------------------------------------------- round 35 S1 / S2: the shared pairs' capability and views
// One view per shareable class (bshare::ProfileOf: cliff, higgs), indexed by boss::Class.
std::map<std::uint32_t, std::string> g_share_text;  // the last "[boss] share <class>" line per id
ShareView g_views[B::kClasses];
bshare::CapWhy g_view_why[B::kClasses] = {bshare::CapWhy::config, bshare::CapWhy::config, bshare::CapWhy::config, bshare::CapWhy::config,
                                          bshare::CapWhy::config, bshare::CapWhy::config, bshare::CapWhy::config};
static_assert(B::kClasses == 7, "g_view_why");

// Shared for a pair of a shareable class needs both games capable for that class (bshare::Capability: the partner's BST1 share
// flag and its byte-7 mask bit); without it the pair is local (each game its own boss).
B::Mode ShareGate(double now, B::Class cls, std::uint32_t id, B::Mode m) {
    bshare::CapIn c;
    c.share_on = bossshare::ShareOn();
    c.class_in = (g_c.shared_mask & B::Bit(cls)) != 0;
    c.checks_ok = bossshare::ChecksOk(static_cast<int>(cls));
    c.peer_flag = g_peer.have && bshare::PeerCapable(g_c.host_side, g_peer.msg.flags, g_peer.msg.share_mask, cls);
    c.peer_age_ms = g_peer.have ? now - g_peer.recv_ms : -1.0;
    const bshare::CapWhy w = bshare::Capability(c);
    g_view_why[static_cast<unsigned>(cls)] = w;
    char line[200];
    std::snprintf(line, sizeof(line), "[boss] share %s %05X: %s (%s)", B::ClassName(cls), id, w == bshare::CapWhy::on ? "on" : "off", bshare::CapWhyText(w));
    std::string& last = g_share_text[id];
    if (last != line) last = line, Log("%s", line);
    return w == bshare::CapWhy::on ? m : B::Mode::local;
}
// The view boss_share reads: the class's pair (ours and the partner's), its mode now.
void ShareViewOf(double now, B::Class cls, std::uint32_t our_id, std::uint32_t peer_id, B::Mode m, bool forced) {
    ShareView v;
    v.have = true;
    v.cls = static_cast<int>(cls);
    v.shared = m == B::Mode::shared && !forced;
    v.puppet = m == B::Mode::puppet && !forced;  // round 35 puppet phase 2
    v.host_side = g_c.host_side;
    v.our_id = our_id, v.peer_id = peer_id;
    for (unsigned i = 0; i < g_mine_n; ++i)
        if (g_mine[i].id == our_id && g_mine[i].cls == cls) v.actor = g_mine[i].obj, v.entity = g_mine[i].entity;
    if (PeerFresh(now))
        for (unsigned i = 0; i < g_peer.msg.n; ++i)
            if (g_peer.msg.s[i].actor_id == peer_id) {
                for (int k = 0; k < 3; ++k) v.peer_pos[k] = g_peer.msg.s[i].pos[k];
                v.peer_pos_ok = true;
                v.peer_gs = g_peer.msg.s[i].gs, v.peer_gs_ok = true;  // round 47 (M13 G109): the host's HiggsFight for her puppet
            }
    if (our_id == 0) v.actor = 0, v.entity = 0;  // a guest's puppet view: no boss of hers
    v.area = g_area;
    v.same_area = PeerFresh(now) && g_peer.msg.area != B::kBstAreaUnknown && static_cast<int>(g_peer.msg.area) == g_area;
    v.at_ms = now;
    g_views[static_cast<unsigned>(cls)] = v;
}

void Modes(double now) {
    B::Ref mine[kMine], peer[B::kBstMax];
    unsigned nm = 0, np = 0;
    for (unsigned i = 0; i < g_mine_n; ++i)
        if (!g_mine[i].link) mine[nm++] = B::Ref{g_mine[i].cls, g_mine[i].id};  // round 47: the catchers are the catcher link's (LinkModes)
    if (PeerFresh(now))
        for (unsigned i = 0; i < g_peer.msg.n && np < B::kBstMax; ++i)
            if (!LinkClass(g_peer.msg.s[i].cls)) peer[np++] = B::Ref{g_peer.msg.s[i].cls, g_peer.msg.s[i].actor_id};
    const B::Ref* H = g_c.host_side ? mine : peer;
    const unsigned nh = g_c.host_side ? nm : np;
    const B::Ref* G = g_c.host_side ? peer : mine;
    const unsigned ng = g_c.host_side ? np : nm;
    std::map<std::uint32_t, B::Mode> next;
    bool viewed[B::kClasses] = {};
    // round 35 puppet phase 2: the classes puppet_ok holds for (the same rule on both games: ours, our capability, the partner's
    // BST1 byte 18, fresh)
    const std::uint32_t puppet_mask = g_c.linked ? B::PuppetMask(g_c.puppet_mask, OwnPuppetCap(now), g_peer.msg.puppet_mask, PeerFresh(now)) : 0u;
    for (unsigned i = 0; i < nh; ++i) {
        const int j = B::PairOf(H, nh, i, G, ng);
        B::Mode m0 = B::HostMode(H, nh, i, G, ng, g_c.shared_mask, puppet_mask);
        // round 35 S1 / S2: a pair of a shareable class (cliff, higgs) is shared only while both games can share it (else local,
        // round 34's)
        const unsigned ci = static_cast<unsigned>(H[i].cls);
        const bool share_pair = bshare::Shareable(H[i].cls) && j >= 0 && ci < B::kClasses;
        if (share_pair && m0 == B::Mode::shared && g_c.linked) m0 = ShareGate(now, H[i].cls, H[i].id, m0);
        const bool forced = g_forced.count(H[i].id) != 0;
        const B::Mode m = B::Forced(m0, forced);
        SetMode(next, H[i].id, static_cast<int>(H[i].cls), m, true, H[i].id, j >= 0, j >= 0 ? G[j].id : 0);
        if (share_pair && !viewed[ci] && g_c.linked) {
            viewed[ci] = true;
            ShareViewOf(now, H[i].cls, g_c.host_side ? H[i].id : G[j].id, g_c.host_side ? G[j].id : H[i].id, m, forced);
        } else if (j < 0 && m0 == B::Mode::puppet && ci < B::kClasses && !viewed[ci] && g_c.linked) {
            // round 35 puppet phase 2: her world has none: the host's view names his boss (ours), the guest's names the host's
            // (our_id 0, no actor here)
            viewed[ci] = true;
            ShareViewOf(now, H[i].cls, g_c.host_side ? H[i].id : 0u, g_c.host_side ? 0u : H[i].id, m, forced);
        }
    }
    for (unsigned c = 0; c < B::kClasses; ++c)
        if (!viewed[c]) g_views[c] = ShareView{}, g_views[c].cls = static_cast<int>(c), g_views[c].host_side = g_c.host_side, g_views[c].area = g_area, g_views[c].at_ms = now;
    for (unsigned j = 0; j < ng; ++j) {
        bool paired = false;
        for (unsigned i = 0; i < nh && !paired; ++i) paired = B::PairOf(H, nh, i, G, ng) == static_cast<int>(j);
        if (paired) continue;
        const B::Mode m = B::Forced(B::GuestMode(G, ng, j, H, nh, g_c.shared_mask), g_forced.count(G[j].id) != 0);
        SetMode(next, G[j].id, static_cast<int>(G[j].cls), m, false, 0, true, G[j].id);
    }
    // a boss gone from both censuses: mode none, once
    for (const auto& kv : g_mode) {
        if (next.count(kv.first) || kv.second == B::Mode::none) continue;
        char line[160];
        std::snprintf(line, sizeof(line), "[boss] mode none id %05X (gone: host none, guest none)", kv.first);
        std::string& last = g_mode_text[kv.first];
        if (last != line) last = line, Log("%s", line);
    }
    g_mode.swap(next);
    // the ids gone from both censuses are forgotten once their "none" line is out (a peer rotating ids never grows the map)
    for (auto it = g_mode_text.begin(); it != g_mode_text.end();) it = g_mode.count(it->first) ? std::next(it) : g_mode_text.erase(it);
}

B::Mode ModeOf(std::uint32_t id) {
    const auto it = g_mode.find(id & 0x1FFFFFu);
    return it == g_mode.end() ? B::Mode::none : it->second;
}

}  // namespace

bool GuestInSyncedFight(double now_ms) noexcept {
    if (!g_c.guest || !PeerFresh(now_ms)) return false;
    const bool same_area = g_peer.msg.area != B::kBstAreaUnknown && static_cast<int>(g_peer.msg.area) == g_area;  // as ShareViewOf
    const bool fed = bpuppet::FeedLive(now_ms);
    for (unsigned i = 0; i < g_peer.msg.n; ++i)
        if (B::SyncedFight(ModeOf(g_peer.msg.s[i].actor_id), same_area, fed)) return true;
    return false;
}

namespace {

void Banner(double now) {
    if (!g_c.guest || !g_c.banner) return;
    if (!PeerFresh(now)) {
        if (g_banner_shown) g_banner.Reset(), g_banner_shown = false;
        return;
    }
    const B::Status* pick = nullptr;
    for (unsigned i = 0; i < g_peer.msg.n && !pick; ++i) {
        if (LinkClass(g_peer.msg.s[i].cls)) continue;  // round 47: his catchers are bt_catcher's view and the catcher link's
        const B::Mode m = ModeOf(g_peer.msg.s[i].actor_id);
        // review fix: puppet mode with no live SBS1 feed (not in his area yet, a boss lever, his actor not realized) keeps the banner
        if (m == B::Mode::local || m == B::Mode::host_only || (m == B::Mode::puppet && !bpuppet::FeedLive(now))) pick = &g_peer.msg.s[i];
    }
    if (!pick) {
        if (g_banner_shown) g_banner.Reset(), g_banner_shown = false;
        g_steps.Reset(), g_steps_id = 0;
        return;
    }
    const int pct = B::HealthPct(pick->health, pick->max);
    char name[64] = {};
    std::uint32_t gen = 0;
    bool from_host = false;
    if (!link::PeerName(name, sizeof(name), &gen, &from_host) || !name[0]) std::snprintf(name, sizeof(name), "Host");
    // Round 40 (native UI): the player's line in the game's info log at the health steps only (the first value the baseline)
    if (pick->actor_id != g_steps_id) g_steps.Reset(), g_steps_id = pick->actor_id;
    if (const int step = g_steps.Step(pct); step >= 0) {
        char line[160];
        st::notice::rules::HealthStepText(name, DisplayName(static_cast<int>(pick->cls)), step, line, sizeof(line));
        const bool queued = nativeui::Post(line);
        Log("[boss] health step %d%%: \"%s\"%s", step, line, queued ? " (to the info log)" : " (log only: the native notices are off)");
    }
    if (now < bosswatch::BannerUntil()) return;  // the watchdog's F3 banner is up: never written over (one notice slot)
    if (!g_banner.Step(now, pct)) return;
    char text[160];
    std::snprintf(text, sizeof(text), "%s's %s: %d%%", name, DisplayName(static_cast<int>(pick->cls)), pct);
    coop::SetVehicleNotice(text, false, now + 6000.0);
    g_banner_shown = true;
    Log("[boss] banner shown: %s", text);
}

void PublishSnapshot(double now) {
    BossSeen s[2 * kMine];
    int n = 0;
    for (unsigned i = 0; i < g_mine_n && n < static_cast<int>(2 * kMine); ++i) {
        const Mine& m = g_mine[i];
        if (m.link) continue;  // round 47: the watchdog's bosses are Cliff and Higgs
        s[n++] = BossSeen{static_cast<int>(m.cls), m.id, {static_cast<float>(m.pos[0]), static_cast<float>(m.pos[1]), static_cast<float>(m.pos[2])},
                          m.health, m.max, m.phase, g_c.host_side};
    }
    if (PeerFresh(now))
        for (unsigned i = 0; i < g_peer.msg.n && n < static_cast<int>(2 * kMine); ++i) {
            const B::Status& p = g_peer.msg.s[i];
            if (LinkClass(p.cls)) continue;
            s[n++] = BossSeen{static_cast<int>(p.cls), p.actor_id, {static_cast<float>(p.pos[0]), static_cast<float>(p.pos[1]), static_cast<float>(p.pos[2])},
                              p.health, p.max, p.phase == 0xFF ? -1 : static_cast<int>(p.phase), !g_c.host_side};
        }
    AcquireSRWLockExclusive(&g_snap_lock);
    std::memcpy(g_snap, s, sizeof(BossSeen) * static_cast<std::size_t>(n));
    g_snap_n = n;
    ReleaseSRWLockExclusive(&g_snap_lock);
}

void Buff(double now, bool connected) {
    shotw::Beacon b;
    double age = -1;
    if (!shots::PeerBeacon(&b, &age)) age = -1;
    const int peer_area = PeerFresh(now) ? static_cast<int>(g_peer.msg.area) : -1;
    const bool present = B::PartnerPresent(g_c.linked && connected, PeerFresh(now), g_area, peer_area, age);
    const bool partner = B::PartnerForBuff(present, g_c.buff.when, g_c.test_partner);
    bossbuff::Target t[kMine];
    unsigned n = 0;
    for (unsigned i = 0; i < g_mine_n && n < kMine; ++i) {
        const Mine& m = g_mine[i];
        if (m.link) continue;  // round 47: no buff for a catcher
        const B::Mode mode = ModeOf(m.id);
        const bool auth = B::Authoritative(mode, g_c.host_side);
        bossbuff::Target& x = t[n++];
        x.id = m.id;
        x.cls = static_cast<int>(m.cls);
        x.scale = B::Scale(g_c.buff, m.cls, auth, partner, mode);
        x.mode = B::ModeName(mode);
        x.authoritative = auth;
        x.partner = partner;
        x.test_partner = partner && !present;
    }
    bossbuff::Update(t, n);
}

// Round 47 (M13 G106): what the guest has of each of the host's catchers (the census' link mode; logs only): pair (the catcher link
// pairs it with hers), puppet (her screen shows its cutscene body), local (one of hers of its class within 60 m: each world fights
// its own), host_only. The host knows only local / host_only (from her BST1); the guest also pair / puppet (bt_catlink).
std::map<std::uint32_t, std::string> g_link_text;
void LinkModes(double now) {
    if (!g_c.link_census || !g_c.linked) return;
    struct E {
        B::Class cls = B::Class::none;
        std::uint32_t id = 0;
        double pos[3] = {};
        bool pos_ok = false;
    };
    E mine[kMine], peer[B::kBstMax];
    unsigned nm = 0, np = 0;
    auto placed = [](const double* p) { return std::fabs(p[0]) > 0.001 || std::fabs(p[1]) > 0.001 || std::fabs(p[2]) > 0.001; };
    for (unsigned i = 0; i < g_mine_n && nm < kMine; ++i)
        if (g_mine[i].link) {
            E& e = mine[nm++];
            e.cls = g_mine[i].cls, e.id = g_mine[i].id;
            for (int k = 0; k < 3; ++k) e.pos[k] = g_mine[i].pos[k];
            e.pos_ok = placed(e.pos);
        }
    if (PeerFresh(now))
        for (unsigned i = 0; i < g_peer.msg.n && np < B::kBstMax; ++i)
            if (LinkClass(g_peer.msg.s[i].cls)) {
                E& e = peer[np++];
                e.cls = g_peer.msg.s[i].cls, e.id = g_peer.msg.s[i].actor_id;
                for (int k = 0; k < 3; ++k) e.pos[k] = g_peer.msg.s[i].pos[k];
                e.pos_ok = placed(e.pos);
            }
    const E* H = g_c.host_side ? mine : peer;
    const unsigned nh = g_c.host_side ? nm : np;
    const E* G = g_c.host_side ? peer : mine;
    const unsigned ng = g_c.host_side ? np : nm;
    // round 47 F0 (review lesson 10): the two censuses' places are compared only in the same area (its newest BST1's area vs ours)
    const int peer_area = PeerFresh(now) && g_peer.msg.area != B::kBstAreaUnknown ? static_cast<int>(g_peer.msg.area) : -1;
    const btrules::catlink::AreaMatch am = btrules::catlink::AreaMatchOf(g_area, -1, peer_area);
    const bool comparable = btrules::catlink::PlacesComparable(am);
    std::set<std::uint32_t> now_ids;
    for (unsigned i = 0; i < nh; ++i) {
        bool close_by = false;
        std::uint32_t gid = 0;
        double best = 1e18;
        for (unsigned j = 0; comparable && j < ng; ++j) {
            if (G[j].cls != H[i].cls || !G[j].pos_ok || !H[i].pos_ok) continue;
            const double d = btrules::catlink::Dist(G[j].pos, H[i].pos);
            if (d <= btrules::catlink::kPairMaxM && d < best) close_by = true, gid = G[j].id, best = d;
        }
        bool paired = false, puppet = false;
        if (g_c.guest) bt::catlink::HostKeyState(H[i].id, &paired, &puppet);
        const btrules::catlink::LinkMode lm = btrules::catlink::LinkModeOf(paired, puppet, close_by);
        char g[48], line[200];
        if (close_by) std::snprintf(g, sizeof(g), "%05X, %.0f m", gid, best);
        else if (!comparable) std::snprintf(g, sizeof(g), "%s", am == btrules::catlink::AreaMatch::differ ? "in another area" : "area unknown");
        else std::snprintf(g, sizeof(g), "none of its class within 60 m");
        std::snprintf(line, sizeof(line), "[boss] link mode %s id %05X %s (host %05X, guest %s)", btrules::catlink::LinkModeName(lm), H[i].id,
                      ClsName(static_cast<int>(H[i].cls)), H[i].id, g);
        now_ids.insert(H[i].id);
        std::string& last = g_link_text[H[i].id];
        if (last != line) last = line, Log("%s", line);
    }
    for (auto it = g_link_text.begin(); it != g_link_text.end();) {
        if (now_ids.count(it->first)) {
            ++it;
            continue;
        }
        Log("[boss] link mode none id %05X (gone from the host's census)", it->first);
        it = g_link_text.erase(it);
    }
}

void TickBody(double now) {
    bossbuff::Tick(now);
    if (now < g_next_ms) return;
    g_next_ms = now + kCensusMs;
    std::uint16_t a = 0;
    if (game::ReadArea(&a) && static_cast<int>(a) != g_area) AreaChanged(a);
    const bool ready = OurWorldReady();
    const bool connected = g_c.linked && link::GetInfo().connected;
    if (g_c.linked) Drain(now);
    Census(now, ready);
    PublishBosses();
    Send(now, ready, connected);
    Modes(now);
    LinkModes(now);  // round 47 (M13 G106)
    Banner(now);
    PublishSnapshot(now);
    Buff(now, connected);
}

}  // namespace

bool BothWorldsReady(double now_ms) noexcept {
    try {
        if (!OurWorldReady()) return false;
        if (g_on && g_c.linked && g_peer.have) return PeerFresh(now_ms);  // its BST1 comes only from a ready world
        shotw::Beacon b;
        double age = -1;
        return shots::PeerBeacon(&b, &age) && age >= 0 && age < kBeaconFreshMs;
    } catch (...) {
        return false;
    }
}

bool ClassShare(int cls, ShareView* out, const char** why) noexcept {
    const unsigned c = cls > 0 && static_cast<unsigned>(cls) < B::kClasses ? static_cast<unsigned>(cls) : 0u;
    // No boss class in view (mode none): say so, not a config reason.
    if (why) *why = c ? bshare::CapWhyText(g_view_why[c]) : "no boss in view";
    if (!out || !g_on || !c) return false;
    *out = g_views[c];
    return g_views[c].have;
}
bool CliffShare(ShareView* out, const char** why) noexcept { return ClassShare(static_cast<int>(B::Class::cliff), out, why); }

bool BossOfEntity(std::uintptr_t entity, std::uint32_t* id, int* cls) noexcept {
    if (!entity) return false;
    for (unsigned i = 0; i < kMine; ++i) {
        if (g_pub_entity[i].load(std::memory_order_acquire) != entity) continue;
        const std::uint64_t key = g_pub_key[i].load(std::memory_order_relaxed);
        if (!key) continue;
        if (id) *id = static_cast<std::uint32_t>(key & 0x1FFFFFu);
        if (cls) *cls = static_cast<int>(key >> 32);
        return true;
    }
    return false;
}

bool BossOfActor(std::uint32_t id, int cls) noexcept {
    id &= 0x1FFFFFu;
    if (!id) return false;
    for (unsigned i = 0; i < kMine; ++i) {
        const std::uint64_t key = g_pub_key[i].load(std::memory_order_relaxed);
        if (key && (key & 0x1FFFFFu) == id && (cls == 0 || static_cast<int>(key >> 32) == cls)) return true;
    }
    return false;
}

bool AnyBoss(int cls, std::uint32_t* id, std::uintptr_t* entity) noexcept {
    for (unsigned i = 0; i < kMine; ++i) {
        const std::uint64_t key = g_pub_key[i].load(std::memory_order_relaxed);
        if (!key || (cls != 0 && static_cast<int>(key >> 32) != cls)) continue;
        const std::uintptr_t e = g_pub_entity[i].load(std::memory_order_acquire);
        if (!e) continue;
        if (id) *id = static_cast<std::uint32_t>(key & 0x1FFFFFu);
        if (entity) *entity = e;
        return true;
    }
    return false;
}

bool PartnerArea(double now_ms, std::uint16_t* area) noexcept {
    if (!area || !g_on || !PeerFresh(now_ms) || g_peer.msg.area == B::kBstAreaUnknown) return false;
    *area = g_peer.msg.area;
    return true;
}

int Snapshot(BossSeen* out, int cap) noexcept {
    if (!out || cap <= 0) return 0;
    AcquireSRWLockShared(&g_snap_lock);
    const int n = g_snap_n < cap ? g_snap_n : cap;
    std::memcpy(out, g_snap, sizeof(BossSeen) * static_cast<std::size_t>(n));
    ReleaseSRWLockShared(&g_snap_lock);
    return n;
}

const char* ModeName(std::uint32_t id) noexcept {
    try {
        return B::ModeName(ModeOf(id));
    } catch (...) {
        return "none";
    }
}

void ForceLocal(std::uint32_t id) noexcept {
    try {
        id &= 0x1FFFFFu;
        if (g_forced.insert(id).second) Log("[boss] mode forced local: id %05X until the next section edge", id);
    } catch (...) {
    }
}

void Install(const Config& cfg) noexcept {
    if (!cfg.boss_sync) {
        Log("[boss] sync off (boss_sync=0): no census, BST1, modes, banner or buff");
        return;
    }
    const bool hidden = automation::Enabled();
    const bool linked = cfg.role == Role::host || cfg.role == Role::guest;
    if (!linked && !(hidden && cfg.role == Role::solo)) return;  // role none / echo, or solo outside a hidden run
    g_c.linked = linked;
    g_c.guest = cfg.role == Role::guest;
    g_c.host_side = !g_c.guest;
    g_c.role = cfg.role == Role::host ? "host" : cfg.role == Role::guest ? "guest" : "solo";
    g_c.banner = cfg.boss_status_banner;
    g_c.link_census = cfg.boss_link_census;  // round 47 (M13 G106)
    g_c.shared_mask = cfg.boss_shared_classes;
    g_c.puppet_mask = linked ? (cfg.boss_puppet_classes & B::kBstPuppetMaskKnown) : 0u;  // round 35 puppet phase 2
    g_c.buff.on = cfg.boss_buff;
    g_c.buff.health_mult = B::ClampMult(cfg.boss_health_mult);
    g_c.buff.classes = cfg.boss_buff_classes;
    g_c.buff.when = cfg.boss_buff_when == 2 ? 2 : 1;
    g_c.test_partner = cfg.boss_buff_when == 2 && cfg.boss_buff_test_partner && (cfg.dev_tools || hidden);
    if (cfg.boss_buff_test_partner && !g_c.test_partner)
        Log("[boss] boss_buff_test_partner=1 ignored: it needs boss_buff_when=2 and dev_tools=1 (or a hidden run)");
    bossbuff::Install(cfg);
    g_on = true;
    char shared[96] = {};
    B::ClassesText(cfg.boss_shared_classes, shared, sizeof(shared));
    Log("[boss] sync on (%s): census at 1 Hz, BST1 %s, shared classes %s, banner %d, buff %d%s (read only: no boss state is written to "
        "either world)",
        g_c.role, linked ? "on channel 6" : "off (no partner)", shared, g_c.banner ? 1 : 0, cfg.boss_buff ? 1 : 0,
        g_c.test_partner ? ", the test partner counts as present" : "");
    Log("[boss] link census %s", g_c.link_census ? "on (boss_link_census=1): the catcher records in the census (class quad / titan / catcher, read only), "
                                                   "in BST1 only to a partner whose scene CAPS say kCap2LinkCensus"
                                                 : "off (boss_link_census=0): Cliff and Higgs only");
}

bool TakesLinkCensus() noexcept { return g_on && g_c.link_census; }

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    try {
        TickBody(now_ms);
    } catch (...) {
        // out of memory mid-census: publish an empty census, so the hooks never match a stale entity (the next tick re-counts)
        g_mine_n = 0;
        PublishBosses();
    }
}

}  // namespace st::bosssync
