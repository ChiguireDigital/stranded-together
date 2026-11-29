// Round 34 H: the boss watchdog. See boss_watch.hpp and docs/enemy-sync.md "Sections (round 34)".
#include "boss_watch.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>

#include "boss_rules.hpp"
#include "boss_share.hpp"
#include "boss_sync.hpp"
#include "coop_session.hpp"
#include "enemy_combat.hpp"
#include "enemy_rules.hpp"
#include "enemy_sync.hpp"
#include "log.hpp"
#include "scene_sync.hpp"

namespace st::bosswatch {
namespace {

constexpr double kStepMs = 1000.0;     // 1 Hz
constexpr double kForgetMs = 30000.0;  // a watch not seen for 30 s is dropped
constexpr double kBannerMs = 8000.0;   // F3's banner
constexpr const char* kBanner = "Enemy sync off for this fight: each game runs its own enemies";

struct Entry {
    boss::Watch w;
    double seen_ms = 0;
    bool boss = false;       // from the census (else a mirrored soldier)
    bool announced = false;  // "boss watch on" logged
    int cls = 0;
};

bool g_installed = false, g_watch = false, g_fallback = false;
bool g_stopped = false;    // a fault stopped the watch (the section edge still ends its F3: EdgeGuarded)
bool g_edge_dead = false;  // the edge check faulted too: nothing runs any more
double g_next = 0;
bool g_active = false;
std::map<std::uint32_t, Entry> g_w;
boss::Escalation g_esc;
std::uint32_t g_edges_seen = 0;
bool g_edges_init = false;
std::uint16_t g_area_at_edge = 0xFFFF;
double g_banner_until = 0;  // F3's banner is up until then (0: none); cleared at an edge only while it is still up

boss::Mode ModeOf(std::uint32_t id) noexcept {
    const char* m = bosssync::ModeName(id);
    if (!m) return boss::Mode::none;
    if (std::strcmp(m, "shared") == 0) return boss::Mode::shared;
    if (std::strcmp(m, "host_only") == 0) return boss::Mode::host_only;
    if (std::strcmp(m, "local") == 0) return boss::Mode::local;
    return boss::Mode::none;
}
double Dist(const double (&a)[3], const double (&b)[3]) noexcept {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
const char* Label(std::uint16_t area) noexcept { return area == 0xFFFF ? "?" : scene::SectionLabel(area); }
const char* ClassText(int c) noexcept { return boss::ClassName(static_cast<boss::Class>(c)); }

// The evidence text for one fired verdict (for_ms: how long First()'s condition held; -1 not known for this one).
void Evidence(boss::Verdict v, const boss::WatchOut& o, const Entry& e, boss::Mode mode, double for_ms, char* out, std::size_t cap) {
    char f[48] = "";
    if (for_ms >= 0) std::snprintf(f, sizeof(f), " for %.1f s", for_ms / 1000.0);
    switch (v) {
        case boss::Verdict::b1:
            std::snprintf(out, cap, "frame age %.1f s%s; %s", o.ev.frame_age_ms / 1000.0, f, e.boss ? "a mirrored boss" : "a mirror");
            break;
        case boss::Verdict::b2:
            std::snprintf(out, cap, "a %s in both worlds, not mirrored, mode %s%s", ClassText(e.cls), boss::ModeName(mode), f);
            break;
        case boss::Verdict::b3:
            std::snprintf(out, cap, "%u HITs sent in 10 s, %s applied%s", o.ev.hits_sent, o.ev.applied_in_window ? "some" : "none",
                          o.ev.bad_refusal ? ", a refusal of lethal / values / world" : "");
            break;
        case boss::Verdict::b4:
            std::snprintf(out, cap, "moved %.2f m, no damage, no phase change%s, a player within 40 m", o.ev.moved_m, f);
            break;
        case boss::Verdict::b5:
            std::snprintf(out, cap, "her %s %.1f m from the host's%s", ClassText(e.cls), o.ev.her_dist_m, f);
            break;
        default:
            std::snprintf(out, cap, "?");
    }
}

void SyncOff(double now, const char* why) {
    const char* sec = Label(esync::AreaNow());
    esync::SectionSyncOff(why);
    coop::SetVehicleNotice(kBanner, true, now + kBannerMs);
    g_banner_until = now + kBannerMs;
    Log("[enemy] sync off in section %s: %s (banner shown)", sec, why);
}

void Act(double now, std::uint32_t id, const Entry& e, boss::Verdict v, boss::Fallback f) {
    char what[64];
    if (e.boss) std::snprintf(what, sizeof(what), "%s id %05X", ClassText(e.cls), id);
    else std::snprintf(what, sizeof(what), "id %05X", id);
    char why[96];
    switch (f) {
        case boss::Fallback::f1: {
            std::snprintf(why, sizeof(why), "boss watch F1: %s", boss::VerdictText(v));
            Log("[enemy] boss fallback: %s for %s (%s)", boss::FallbackText(f), what, boss::VerdictText(v));
            const bool mule = esync::ReleaseMirrorId(id, why);
            const bool cliff = bossshare::ReleaseId(id, why);  // round 35 S1: the shared Cliff's copy
            if (!mule && !cliff) Log("[enemy] boss fallback: id %05X had no frozen mirror here (nothing released)", id);
            break;
        }
        case boss::Fallback::f2: {
            std::snprintf(why, sizeof(why), "boss watch F2: %s", boss::VerdictText(v));
            Log("[enemy] boss fallback: %s for %s (%s; until the next section edge)", boss::FallbackText(f), what, boss::VerdictText(v));
            if (e.boss) bosssync::ForceLocal(id);
            esync::SectionLocal(id, why);
            break;
        }
        case boss::Fallback::f3: {
            Log("[enemy] boss fallback: %s for %s (%s; F2 twice in this section)", boss::FallbackText(f), what, boss::VerdictText(v));
            if (e.boss) bosssync::ForceLocal(id);
            SyncOff(now, "F2 twice");
            break;
        }
        default:
            break;
    }
}

// The section edge: GetSectionEvents' edges (they move on the host only: scene_sync's HostSectionTick) plus this game's own area
// changes; on the guest that is her own area changes alone.
void EdgeTick(double now) {
    const std::uint32_t edges = scene::GetSectionEvents().edges + esync::AreaChanges();
    const std::uint16_t area = esync::AreaNow();
    if (!g_edges_init) {
        g_edges_init = true;
        g_edges_seen = edges, g_area_at_edge = area;
        g_esc.Edge(edges);
        return;
    }
    if (edges == g_edges_seen) {
        if (g_area_at_edge == 0xFFFF) g_area_at_edge = area;
        return;
    }
    const std::uint16_t from = g_area_at_edge;
    g_edges_seen = edges, g_area_at_edge = area;
    if (g_esc.Edge(edges) || esync::SectionSyncIsOff()) {
        char why[64];
        std::snprintf(why, sizeof(why), "a section edge, %s -> %s", Label(from), Label(area));
        Log("[enemy] boss fallback ended: %s (area %u -> %u)", why, static_cast<unsigned>(from), static_cast<unsigned>(area));
        esync::SectionRestore(why);
        if (now < g_banner_until) coop::SetVehicleNotice("", false, 0);  // only while F3's own banner still holds the one notice slot
        g_banner_until = 0;
    }
    g_w.clear();  // every window starts again in the new section
}

void Step(double now) {
    // the HIT events always drained (the guest's; none on the host), so none are stale when the watch starts
    ecombat::HitEv ev[64];
    const unsigned nev = ecombat::DrainHitEvents(ev, 64);
    const esync::GateView gate = esync::Gate();
    if (gate.role != 1 && gate.role != 2) {
        if (g_active) g_w.clear(), g_active = false;
        return;
    }
    EdgeTick(now);
    bosssync::BossSeen bs[16];
    int nb = bosssync::Snapshot(bs, 16);
    if (nb < 0) nb = 0;
    if (nb > 16) nb = 16;
    const bool active = esync::InSectionNow() || nb > 0;
    if (!active) {
        if (g_active) g_w.clear(), g_active = false;
        return;
    }
    g_active = true;

    const scene::CutSync cs = scene::GetCutSync();
    boss::WatchIn base;
    base.now_ms = now;
    base.cutscene = esync::CutsceneNow() || cs.kind != 0 || cs.partner_cut;
    base.both_ready = bosssync::BothWorldsReady(now);  // this game's world and the partner's (its fresh BST1, else its beacon)
    double sam[3] = {}, partner[3] = {};
    const bool have_sam = esync::SamPlace(sam), have_partner = esync::PartnerPlace(partner);

    // the HIT events (B3): kind 0 sent (the link took it), 1 applied, 2 refused. Bad: values; lethal only while the partner's
    // BST1 says it is in our area (a host that left the section first is no B3); world only twice in 10 s (boss::Watch). Any
    // HITRES answers a HIT. An id F2 made local already is skipped: its HITs still in flight are no second F2.
    std::uint16_t partner_area = 0xFFFF;
    const bool same_area = bosssync::PartnerArea(now, &partner_area) && partner_area == esync::AreaNow();
    for (unsigned i = 0; i < nev; ++i) {
        if (esync::IsSectionLocal(ev[i].id)) continue;
        Entry& e = g_w[ev[i].id];
        e.seen_ms = now;
        if (ev[i].kind == 0) {
            e.w.OnHitSent(ev[i].ms);
        } else {
            const auto r = static_cast<erules::HitResult>(ev[i].result);
            const bool refused = ev[i].kind == 2;
            const bool bad = refused && (r == erules::HitResult::values || (r == erules::HitResult::lethal && same_area));
            e.w.OnHitResult(ev[i].ms, ev[i].kind == 1, bad, refused && r == erules::HitResult::world);
        }
    }

    // the bosses: per class, the host's copy and the guest's (host_side tells which world)
    struct Pair {
        int host = -1, guest = -1;
    };
    Pair pc[boss::kClasses];
    for (int i = 0; i < nb; ++i) {
        const int c = bs[i].cls;
        if (c <= 0 || c >= static_cast<int>(boss::kClasses)) continue;
        if (bs[i].host_side) {
            if (pc[c].host < 0) pc[c].host = i;
        } else if (pc[c].guest < 0) {
            pc[c].guest = i;
        }
    }
    std::map<std::uint32_t, boss::WatchIn> in;
    for (unsigned c = 1; c < boss::kClasses; ++c) {
        if (pc[c].host < 0 && pc[c].guest < 0) continue;
        const bosssync::BossSeen& k = bs[pc[c].host >= 0 ? pc[c].host : pc[c].guest];
        boss::WatchIn w = base;
        w.mode = ModeOf(k.id);
        w.host_has = pc[c].host >= 0, w.guest_has = pc[c].guest >= 0;
        if (w.host_has) {
            const bosssync::BossSeen& h = bs[pc[c].host];
            w.have_host = true;
            for (int j = 0; j < 3; ++j) w.host_pos[j] = h.pos[j];
            w.host_health = h.health, w.host_phase = h.phase;
            double best = -1;
            if (have_sam) best = Dist(w.host_pos, sam);
            if (have_partner) {
                const double d = Dist(w.host_pos, partner);
                if (best < 0 || d < best) best = d;
            }
            w.player_dist_m = best;
            if (w.guest_has) {
                const bosssync::BossSeen& g = bs[pc[c].guest];
                const double gp[3] = {g.pos[0], g.pos[1], g.pos[2]};
                w.her_dist_m = Dist(w.host_pos, gp);
            }
        }
        in[k.id] = w;
        Entry& e = g_w[k.id];
        e.seen_ms = now, e.boss = true, e.cls = static_cast<int>(c);
        if (!e.announced) {
            e.announced = true;
            const double kp[3] = {k.pos[0], k.pos[1], k.pos[2]};
            const double pd = have_partner ? Dist(kp, partner) : -1.0;
            Log("[enemy] boss watch on: id %05X %s at (%.1f, %.1f, %.1f), authority %s, partner %.1f m", k.id, ClassText(static_cast<int>(c)), kp[0], kp[1], kp[2],
                boss::ModeName(w.mode), pd);
        }
    }
    // the mirrors (B1): their newest frame's age
    std::uint32_t mids[160];
    double mage[160];
    const unsigned nm = esync::MirrorAges(mids, mage, 160);
    for (unsigned i = 0; i < nm; ++i) {
        auto it = in.find(mids[i]);
        if (it == in.end()) it = in.emplace(mids[i], base).first;
        it->second.mirrored = true;
        it->second.frame_age_ms = mage[i];
        g_w[mids[i]].seen_ms = now;
    }
    // round 35 S1: the shared Cliff (the guest's frozen copy, its newest SBS1's age; the host: its sender, the last send's age)
    {
        std::uint32_t bid = 0;
        double bage = -1;
        if (bossshare::MirrorWatch(&bid, &bage)) {
            auto it = in.find(bid);
            if (it == in.end()) it = in.emplace(bid, base).first;
            it->second.mirrored = true;
            it->second.frame_age_ms = bage;
            g_w[bid].seen_ms = now;
        }
    }

    // step every watch (one without inputs this second steps with the base: no B1 / B2 / B4 / B5, B3 from its events)
    for (auto it = g_w.begin(); it != g_w.end();) {
        if (now - it->second.seen_ms > kForgetMs) {
            it = g_w.erase(it);
            continue;
        }
        const std::uint32_t id = it->first;
        Entry& e = it->second;
        const auto f = in.find(id);
        const boss::WatchIn w = f != in.end() ? f->second : base;
        const boss::WatchOut o = e.w.Step(w);
        if (o.fired) {
            const boss::Verdict first = o.First();
            for (unsigned v = 1; v < boss::kVerdicts; ++v) {
                const boss::Verdict vv = static_cast<boss::Verdict>(v);
                if (!o.Fired(vv)) continue;
                char evd[160];
                Evidence(vv, o, e, w.mode, vv == first ? o.ev.for_ms : -1.0, evd, sizeof(evd));
                Log("[enemy] boss watch: %s %s id %05X (%s)", boss::SeverityText(o.sev[v]), boss::VerdictText(vv), id, evd);
            }
            // First()'s fallback; when that is B1's F1, a BROKEN B3 / B2 rising in the same step takes its F2 too (it would not
            // rise again while it holds)
            boss::Verdict take[2] = {first, boss::Verdict::none};
            if (first == boss::Verdict::b1)
                for (boss::Verdict vv : {boss::Verdict::b3, boss::Verdict::b2})
                    if (take[1] == boss::Verdict::none && o.Fired(vv) && o.sev[static_cast<unsigned>(vv)] == boss::Severity::broken) take[1] = vv;
            for (boss::Verdict tv : take) {
                if (tv == boss::Verdict::none) continue;
                const boss::Severity sv = o.sev[static_cast<unsigned>(tv)];
                boss::Fallback fb = boss::FallbackFor(tv, sv);
                if (fb == boss::Fallback::f1 || g_fallback) fb = g_esc.OnVerdict(id, tv, sv);
                else if (fb != boss::Fallback::none) {
                    Log("[enemy] boss fallback: %s for id %05X not taken (boss_fallback=0)", boss::FallbackText(fb), id);
                    fb = boss::Fallback::none;
                }
                if (fb != boss::Fallback::none) Act(now, id, e, tv, fb);
            }
        }
        ++it;
    }
}

int StepGuarded(double now) noexcept {
    __try {
        Step(now);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
// After a FAULT only the section edge runs, so the F3 the fault took ends at the next one like any other (else enemy sync
// stayed off for the rest of the session).
int EdgeGuarded(double now) noexcept {
    __try {
        EdgeTick(now);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
int RestoreGuarded() noexcept {
    __try {
        esync::SectionRestore("the boss watch's edge check FAULTED");
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
int SyncOffGuarded(double now) noexcept {
    __try {
        SyncOff(now, "a boss watch FAULT");
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

}  // namespace

double BannerUntil() noexcept { return g_banner_until; }

void Install(const Config& cfg) noexcept {
    g_watch = cfg.boss_watch;
    g_fallback = cfg.boss_watch && cfg.boss_fallback;
    g_installed = g_watch;
    if (!g_watch) {
        Log("[enemy] boss watch: off (boss_watch=0)");
        return;
    }
    Log("[enemy] boss watch: installed (boss_watch=%d boss_fallback=%d; 1 Hz in a section or with a boss known, role host or guest)", cfg.boss_watch ? 1 : 0,
        cfg.boss_fallback ? 1 : 0);
}

void Tick(double now_ms) noexcept {
    if (!g_installed || g_edge_dead || now_ms < g_next) return;
    g_next = now_ms + kStepMs;
    if (g_stopped) {
        if (EdgeGuarded(now_ms) == 0) return;
        g_edge_dead = true;  // never leave an F3 in force for good: sync goes back on the gate now
        Log("[enemy] boss watch FAULT: the section edge check stopped too (any F3 ended now)");
        RestoreGuarded();
        return;
    }
    if (StepGuarded(now_ms) == 0) return;
    g_stopped = true;
    Log("[enemy] boss watch FAULT: the watch stopped (%s)", g_fallback ? "F3: enemy sync off for this section" : "boss_fallback=0: nothing else changed");
    if (g_fallback && g_esc.OnFault() == boss::Fallback::f3) SyncOffGuarded(now_ms);
}

}  // namespace st::bosswatch
