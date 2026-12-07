// Round 47 (M13 G112 + G113): the story content beyond the follow and the DC rematches. See section_content.hpp; the pure part is
// content_rules.hpp, unit-tested in tests/content_rules_tests.cpp.
#include "section_content.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "boss_sync.hpp"
#include "content_rules.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "order_relay.hpp"
#include "order_rules.hpp"
#include "story_rules.hpp"
#include "story_state.hpp"

namespace st::content {
namespace {
namespace R = contentrules;

int g_role = 0;              // 1 host, 2 guest, 0 none
bool g_on = false;           // section_content=1 in a co-op role
bool g_postgame = false;     // the host: postgame_follow=1 (and a host_save=1 session)
bool g_host_save = false;
bool g_dev = false;
R::ProfileIn g_prof;

R::Watch g_watch;
double g_next_read = 0;
std::uint32_t g_world = 0;   // the world (coop::WorldReady's load counter) the watch's baseline belongs to
bool g_have_world = false;
int g_notices = 0, g_notices_queued = 0;
char g_pending[200] = {};     // the guest's line waiting kNoticeDelayMs (empty: none)
double g_pending_due = 0;
double g_now = 0;

R::PostGame g_pg;
std::uint32_t g_pg_world = 0;   // the world the post-game watch belongs to
bool g_pg_have_world = false;
const char* g_pg_told = nullptr;   // the last logged wait reason (each distinct one once)
std::atomic<bool> g_fake_roll{false};

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
bool ToolsNow() { return automation::Enabled() || (g_dev && dev::RealSaveRefusal() == nullptr); }

void HostName(char* out, std::size_t cap) {
    if (!link::PeerName(out, cap, nullptr, nullptr) || !out[0]) std::snprintf(out, cap, "The host");
}

// One edge of the watch: the log line (both games) and, on a host_save=1 guest, her one native info-log line for his start.
void OnEdge(const R::Edge& e) {
    if (!e.item) return;
    char row[200];
    R::FormatItem(*e.item, row, sizeof(row));
    const R::Profile p = R::ProfileOf(e.item->boss, g_prof);
    char how[256] = {};
    if (e.item->kind == R::Kind::rematch)
        std::snprintf(how, sizeof(how), "; co-op path here: %s (%s)", R::PathName(p.path), p.why);
    else if (e.item->host_only)
        std::snprintf(how, sizeof(how), "; in the host's world only: %s", e.item->host_only);
    const char* who = g_role == 1 ? "host: your" : "guest: the host's";
    const char* what = !e.started ? "ended" : e.baseline ? "in progress (at the first read)" : "started";
    Log("[content] %s %s %s: %s%s", who, e.item->kind == R::Kind::rematch ? "rematch" : "story content", what, row, how);
    if (g_role != 2 || !e.started || e.baseline) return;
    char host[64] = {};
    HostName(host, sizeof(host));
    char text[200];
    if (!R::NoticeText(e, p, host, text, sizeof(text))) return;
    // The newest start wins (one line at a time; the watch reads once a second).
    std::snprintf(g_pending, sizeof(g_pending), "%s", text);
    g_pending_due = g_now + R::kNoticeDelayMs;
}

// The guest's pending line, kNoticeDelayMs after his start: posted, kept out while she is in his synced fight, or log only.
void NoticeTick(double now) {
    if (!g_pending[0] || now < g_pending_due) return;
    ++g_notices;
    const R::NoticeRoute r = R::NoticeRouteOf(g_host_save, bosssync::GuestInSyncedFight(now));
    const bool queued = r == R::NoticeRoute::post && nativeui::Post(g_pending);
    if (queued) ++g_notices_queued;
    Log("[content] guest: notice #%d: \"%s\"%s", g_notices, g_pending,
        queued                               ? " (queued for the info log)"
        : r == R::NoticeRoute::in_fight      ? " (not posted: you are in his synced fight, the boss is in front of you and the game's HUD hides its info log in a boss battle)"
        : r == R::NoticeRoute::log_only      ? " (log only: a host_save=0 guest)"
                                             : " (log only: the native notices are off)");
    g_pending[0] = 0;
}

void WatchTick(double now) {
    if (now < g_next_read) return;
    g_next_read = now + 1000;
    std::uint32_t world = 0;
    if (!coop::WorldReady(&world)) return;
    if (!g_have_world || world != g_world) {   // a new world: its missions are its baseline
        g_have_world = true;
        g_world = world;
        R::WatchReset(g_watch);
    }
    std::uint64_t ids[orderrules::kMaxOrders > storyrules::Summary::kMaxProgress ? orderrules::kMaxOrders : storyrules::Summary::kMaxProgress] = {};
    int n = 0;
    if (g_role == 1) {
        storyrules::Summary s;
        if (!story::ReadNow(&s) || !s.valid) return;
        for (int i = 0; i < s.progress_count && i < storyrules::Summary::kMaxProgress; ++i) ids[n++] = s.progress_id[i];
    } else {
        orderrules::Msg m;
        double age = 0;
        if (!orders::HostOrders(now, &m, &age)) return;   // no fresh ORD1: nothing known (the watch keeps its state)
        for (int i = 0; i < m.n_orders && i < orderrules::kMaxOrders; ++i) ids[n++] = m.orders[i].id;
    }
    R::Edge e[R::kWatchMax * 2];
    const int k = R::WatchStep(g_watch, ids, n, e, R::kWatchMax * 2);
    for (int i = 0; i < k; ++i) OnEdge(e[i]);
}

void PostGameTickHost(double now) {
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    const std::uint64_t gs = (gs_ok ? (cur | req) : 0) | TestGs();
    std::uint64_t ls = 0;
    std::uint32_t mask = 0;
    const char* lo = game::LoadOrSetup(&ls, &mask);
    const char* block = nullptr;
    const R::PostGameStep step = R::PostGameTick(g_pg, now, gs, gs_ok, lo != nullptr, &block);
    const char* src = g_fake_roll.load() ? " (the test stand-in)" : "";
    switch (step) {
        case R::PostGameStep::none: return;
        case R::PostGameStep::roll_start:
            g_pg_told = nullptr;
            Log("[content] host: the staff roll started (roll #%d)%s: the post-game return waits for its end", g_pg.rolls, src);
            return;
        case R::PostGameStep::roll_end:
            Log("[content] host: the staff roll ended (roll #%d): the post-game return comes at the first %.0f s out of the private room, "
                "cutscenes and loads (at most %.0f min)",
                g_pg.rolls, R::kPostGameCleanMs / 1000.0, R::kPostGameWindowMs / 60000.0);
            return;
        case R::PostGameStep::wait:
            if (block && block != g_pg_told) {
                g_pg_told = block;
                Log("[content] host: the post-game return waits: %s", block);
            }
            return;
        case R::PostGameStep::expire:
            Log("[content] host: the post-game return given up %.0f min after the staff roll: your next own save carries the story follow",
                R::kPostGameWindowMs / 60000.0);
            return;
        case R::PostGameStep::fire: {
            const double after = (now - g_pg.end_ms) / 1000.0;
            Log("[content] host: post-game return #%d (%.1f s after the staff roll ended): your story follow is armed and your game asked "
                "for its own save (coop_session)",
                g_pg.returns, after);
            coop::HostPostGameReturn(after);
            return;
        }
    }
}

}  // namespace

std::uint64_t TestGs() noexcept { return g_fake_roll.load(std::memory_order_relaxed) ? R::kGsStaffRoll : 0; }

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_host_save = cfg.host_save;
    g_dev = cfg.dev_tools;
    g_on = cfg.section_content && g_role != 0;
    g_postgame = g_role == 1 && cfg.host_save && cfg.postgame_follow;
    g_prof.boss_sync = cfg.boss_sync;
    g_prof.boss_share = cfg.boss_share;
    g_prof.boss_puppet = cfg.boss_puppet_classes != 0;
    g_prof.cliff_shared = (cfg.boss_shared_classes & (1u << 1)) != 0;   // boss::Bit(boss::Class::cliff)
    g_prof.higgs_shared = (cfg.boss_shared_classes & (1u << 2)) != 0;   // boss::Bit(boss::Class::higgs)
    g_prof.higgs_puppet = (cfg.boss_puppet_classes & (1u << 2)) != 0;
    g_prof.catcher_link = cfg.catcher_link >= 1;
    g_prof.catcher_types = cfg.catcher_link_types;
    g_prof.catcher_puppet = cfg.catcher_puppet >= 1;
    if (g_role == 0) return;
    Log("[content] %s: story content and rematch watch %s (%d story items, %d rematches catalogued; %s); post-game return %s", RoleName(),
        g_on ? "on" : "off (section_content=0)", R::CountKind(R::Kind::story), R::CountKind(R::Kind::rematch),
        g_role == 2 ? (g_host_save ? "the host's starts are one line in your info log" : "log only: a host_save=0 guest") : "log only",
        g_role != 1                ? "n/a (the host's)"
        : !cfg.host_save           ? "off (host_save=0)"
        : !cfg.postgame_follow     ? "off (postgame_follow=0)"
        : cfg.story_follow_quicksave ? "on (postgame_follow=1: after the staff roll your story follow is armed and your game asked for its own save)"
                                     : "on (postgame_follow=1: after the staff roll your story follow is armed; story_follow_quicksave=0: no save asked for)");
}

void Tick(double now_ms) noexcept {
    if (g_role == 0) return;
    g_now = now_ms;
    if (g_on && coop::Active()) WatchTick(now_ms);
    if (g_role == 2) NoticeTick(now_ms);
    if (g_postgame && coop::Active()) {
        std::uint32_t world = 0;
        if (coop::WorldReady(&world)) {
            if (g_pg_have_world && world != g_pg_world && (g_pg.roll || g_pg.waiting)) {
                Log("[content] host: a new world (#%u): the staff roll's post-game return is dropped (that load carries your story)", world);
                R::PostGameReset(g_pg);
            }
            g_pg_have_world = true;
            g_pg_world = world;
        }
        PostGameTickHost(now_ms);
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        char ids[160] = {};
        std::size_t at = 0;
        for (int i = 0; i < g_watch.n && at < sizeof(ids); ++i)
            at += static_cast<std::size_t>(std::snprintf(ids + at, sizeof(ids) - at, "%s%u", i ? " " : "", g_watch.ids[i]));
        char line[400];
        std::snprintf(line, sizeof(line),
                      "section_content: %s %s; in progress: %s (%u starts, %u ends); notices %d (%d queued); post-game %s: roll %s, "
                      "%d roll(s), %d return(s), %d given up; stand-in %s",
                      RoleName(), g_on ? "on" : "off", g_watch.n ? ids : "none", g_watch.starts, g_watch.ends, g_notices, g_notices_queued,
                      g_postgame ? "on" : "off", g_pg.roll ? "on" : g_pg.waiting ? "ended (waits)" : "off", g_pg.rolls, g_pg.returns,
                      g_pg.expired, g_fake_roll.load() ? "ON" : "off");
        Log("[content] %s", line);   // the whole line (the action's reply is short: 160)
        std::snprintf(msg, cap, "%s", line);
        return true;
    }
    if (op == 1) {
        const std::uint64_t id = static_cast<std::uint64_t>(v[1] > 0 ? v[1] : 0);
        const R::Item* it = R::Find(id);
        if (!it) {
            std::snprintf(msg, cap, "section_content 1: mission id %llu is not catalogued (%d items)", static_cast<unsigned long long>(id), R::kItemCount);
            Log("[content] %s", msg);
            return true;
        }
        char row[200];
        R::FormatItem(*it, row, sizeof(row));
        const R::Profile p = R::ProfileOf(it->boss, g_prof);
        char line[512];
        if (it->kind == R::Kind::rematch)
            std::snprintf(line, sizeof(line), "section_content 1: %s; co-op path here: %s (%s)", row, R::PathName(p.path), p.why);
        else
            std::snprintf(line, sizeof(line), "section_content 1: %s; in the host's world only: %s", row, it->host_only ? it->host_only : "-");
        Log("[content] %s", line);   // the whole line (the action's reply is short)
        std::snprintf(msg, cap, "%s", line);
        return true;
    }
    if (op == 2) {
        if (g_role != 1) return std::snprintf(msg, cap, "section_content 2: the host only"), false;
        if (!ToolsNow()) return std::snprintf(msg, cap, "section_content 2: hidden runs, or dev tools on redirected saves only"), false;
        const bool on = v[1] >= 0.5;
        g_fake_roll.store(on);
        std::snprintf(msg, cap, "section_content 2: the stand-in staff roll %s (EndingStaffRoll for the post-game watch and the follow save's "
                                "safe point only; nothing in the game changes)%s",
                      on ? "ON" : "off", g_postgame ? "" : " - the post-game return is off here");
        Log("[content] host: %s", msg);
        return true;
    }
    std::snprintf(msg, cap, "section_content: op %d unknown (0 status, 1 <id> a catalogue row, 2 <0|1> the host's stand-in staff roll)", op);
    return false;
}

}  // namespace st::content
