#include "partner_look.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "dev_tools.hpp"
#include "exo_parts.hpp"
#include "gear_look.hpp"
#include "link.hpp"
#include "log.hpp"
#include "look_rules.hpp"
#include "partner_gear.hpp"
#include "partner_source.hpp"
#include "pose_wire.hpp"
#include "real_body.hpp"
#include "scene_sync.hpp"

namespace st::plook {
namespace {
namespace mem = partner::mem;
namespace R = lookrules;
namespace S = scenerules;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---- ds.exe (verified in Ghidra; byte-checked at Install)
constexpr std::uintptr_t kSamPaint = 0x54F0;  // DSPlayerEntity -> the paint object the paint getters read
constexpr std::uintptr_t kSamEquip = 0x54C8;  // DSPlayerEntity -> the inventory (suit battery)
constexpr std::uintptr_t kPaintBlood = 0xA920, kPaintTarA = 0xA924, kPaintMudA = 0xA928, kPaintTarB = 0xA92C, kPaintMudB = 0xA930,
                         kPaintMudC = 0xA934;
constexpr std::uintptr_t kBattery = 0x4810, kBatteryMax = 0x4814;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
constexpr Site kReadSites[] = {
    {0x1426E68E0, "48 83 EC 28 E8 ?? ?? ?? ?? 48 85 C0 75 09 C5 F8 57 C0 48 83 C4 28 C3 48 8B 88 F0 54 00 00 48 83 C4 28 E9",
     "GetBloodAllPaintValue 0x1426E68E0 ([Sam + 0x54F0])"},
    {0x1426E69D0, "48 83 EC 28 E8 ?? ?? ?? ?? 48 85 C0 75 09 C5 F8 57 C0 48 83 C4 28 C3 48 8B 88 F0 54 00 00 48 83 C4 28 E9",
     "GetMudsAllPaintValue 0x1426E69D0 ([Sam + 0x54F0])"},
    {0x1426E6C60, "48 83 EC 28 E8 ?? ?? ?? ?? 48 85 C0 75 09 C5 F8 57 C0 48 83 C4 28 C3 48 8B 88 F0 54 00 00 48 83 C4 28 E9",
     "GetTarAllPaintValue 0x1426E6C60 ([Sam + 0x54F0])"},
    {0x14270E650, "C5 FA 10 81 20 A9 00 00 C3", "the blood amount 0x14270E650 (+0xA920)"},
    {0x142711290, "C5 FA 10 81 30 A9 00 00 C5 FA 58 89 28 A9 00 00 C5 F2 58 81 34 A9 00 00 C3", "the mud amount 0x142711290 (+0xA928 / A930 / A934)"},
    {0x142712840, "C5 FA 10 81 2C A9 00 00 C5 FA 58 81 24 A9 00 00 C3", "the tar amount 0x142712840 (+0xA924 / A92C)"},
    {0x1427E1010, "8B 81 14 48 00 00 89 81 10 48 00 00", "the battery refill 0x1427E1010 (+0x4810 = +0x4814)"},
};

int g_role = 0;  // 0 solo / echo, 1 host, 2 guest
bool g_key = true;
bool g_read_ok = false;
char g_read_off[160] = "";

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }

const char* TestRefusal() {
    if (automation::Enabled()) return nullptr;
    if (!dev::Enabled()) return "dev tools are off (dev_tools=1 or a hidden run)";
    if (dev::RealSaveRefusal()) return "this game's saves are not redirected (never on a real save)";
    return nullptr;
}

bool CheckSites(const char** why) {
    for (const Site& s : kReadSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) return *why = s.name, false;
    return true;
}

float F(std::uintptr_t a) {
    float v = std::nanf("");
    if (!mem::Rd(a, v)) return std::nanf("");
    return v;
}

struct Paint {
    float blood = 0, mud = 0, tar = 0;
    bool ok = false;
};
Paint ReadPaint(std::uintptr_t sam) {
    Paint p;
    const std::uintptr_t o = sam ? mem::Q(sam + kSamPaint) : 0;
    if (!o) return p;
    p.blood = F(o + kPaintBlood);
    p.tar = F(o + kPaintTarA) + F(o + kPaintTarB);
    p.mud = F(o + kPaintMudA) + F(o + kPaintMudB) + F(o + kPaintMudC);
    p.ok = std::isfinite(p.blood) && std::isfinite(p.tar) && std::isfinite(p.mud);
    return p;
}

void DumpVars(const char* tag, std::uintptr_t e) {
    static wire::GearShaderVar v[256];
    const unsigned n = look::ReadAllVars(e, v, 256);
    Log("[plook] probe: %s %p: %u shader variable(s)", tag, reinterpret_cast<void*>(e), n);
    for (unsigned i = 0; i < n; ++i)
        Log("[plook] probe: %s   var %08X part %u count %u: %.4f %.4f %.4f %.4f", tag, v[i].hash, v[i].part, v[i].count, v[i].v[0], v[i].v[1],
            v[i].v[2], v[i].v[3]);
}

void Probe(std::uintptr_t sam) {
    const std::uintptr_t o = mem::Q(sam + kSamPaint);
    const std::uintptr_t eq = mem::Q(sam + kSamEquip);
    const char* ot = o ? mem::RttiName(mem::RttiOf(o)) : nullptr;
    const Paint p = ReadPaint(sam);
    Log("[plook] probe: Sam %p, paint object %p (%s): blood %.4f, mud %.4f, tar %.4f; battery %.1f / %.1f", reinterpret_cast<void*>(sam),
        reinterpret_cast<void*>(o), ot ? ot : "?", p.blood, p.mud, p.tar, eq ? F(eq + kBattery) : -1.0f, eq ? F(eq + kBatteryMax) : -1.0f);
    if (o) {
        char line[512];
        int at = 0;
        for (std::uintptr_t off = 0xA900; off < 0xA960 && at < static_cast<int>(sizeof(line)) - 24; off += 4)
            at += std::snprintf(line + at, sizeof(line) - at, " %.3f", F(o + off));
        Log("[plook] probe: paint +0xA900..+0xA95C:%s", line);
    }
    DumpVars("Sam", sam);
    if (game::Entity* b = realbody::LiveEntity()) DumpVars("partner body", reinterpret_cast<std::uintptr_t>(b));
    if (game::Entity* s = realbody::SelfEntity()) DumpVars("self body", reinterpret_cast<std::uintptr_t>(s));
}


// ---------------------------------------------------------------- state
std::atomic<bool> g_on{false};  // a host or guest with look_sync=1 and the reads checked: CAPS say kCap2Look
bool g_apply_on = true;         // look_sync 3 <0|1>
float g_force = -1.0f;          // look_sync 4 <intensity> (test; < 0 off): our lights sent at that intensity, flagged test
// sender
S::LookMsg g_last;              // the last LOOK sent
bool g_sent_before = false;
double g_last_send_ms = 0, g_next_read_ms = 0;
std::uint32_t g_send_gen = 0;
unsigned g_sent = 0, g_unsent = 0, g_sent_test = 0;
bool g_told_not_taken = false;
int g_porter_logged = -1;
// receiver
S::LookMsg g_rx;
bool g_have_rx = false;
std::uint32_t g_rx_gen = 0;
unsigned g_rx_n = 0, g_rx_test = 0;
S::LookMsg g_rx_logged;
bool g_rx_logged_any = false;
struct Target {
    std::uintptr_t e = 0;
    S::LookMsg applied;
    bool have = false;
    double check_ms = 0;
    unsigned applies = 0, fails = 0, readback_ok = 0, readback_bad = 0;
};
Target g_body, g_carrier;
double g_next_apply_ms = 0;

std::uint32_t Gen() { return link::Generation(); }

void LookText(const S::LookMsg& m, char* out, std::size_t cap) {
    int at = std::snprintf(out, cap, "battery %s", (m.flags & S::kLookBattery) ? "" : "unknown");
    if (m.flags & S::kLookBattery) at += std::snprintf(out + at, cap - at, "%.1f %% (gauge %.1f)", m.battery / 10.0, R::Dequant(m.gauge, R::kGaugeScale));
    if (at < static_cast<int>(cap) && (m.flags & S::kLookLight)) {
        at += std::snprintf(out + at, cap - at, ", skeleton light %s:", m.lights == 0 ? "none (no skeleton light part)" : R::LightsDark(m) ? "DARK" : "lit");
        for (unsigned i = 0; i < m.lights && at < static_cast<int>(cap); ++i)
            at += std::snprintf(out + at, cap - at, " part %u (%.3f %.3f %.3f) x %.1f", m.light[i].part, R::Dequant(m.light[i].rgb[0], R::kRgbScale),
                                R::Dequant(m.light[i].rgb[1], R::kRgbScale), R::Dequant(m.light[i].rgb[2], R::kRgbScale),
                                R::Dequant(m.light[i].intensity, R::kIntensityScale));
    } else if (at < static_cast<int>(cap)) {
        at += std::snprintf(out + at, cap - at, ", skeleton light not read (not the porter suit)");
    }
    if (at < static_cast<int>(cap) && (m.flags & S::kLookWear)) at += std::snprintf(out + at, cap - at, ", timefall wear %.4f", m.wear / 65535.0);
    if (at < static_cast<int>(cap) && (m.flags & S::kLookPaint))
        at += std::snprintf(out + at, cap - at, ", paint blood %.3f mud %.3f tar %.3f", R::Dequant(m.blood, R::kPaintScale), R::Dequant(m.mud, R::kPaintScale),
                            R::Dequant(m.tar, R::kPaintScale));
    if (at < static_cast<int>(cap) && (m.flags & S::kLookTest)) std::snprintf(out + at, cap - at, " (test)");
}

// Our own look (fault-free reads).
S::LookMsg ReadOwn(game::Entity* local) {
    R::Reading r;
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    const std::uintptr_t eq = mem::Q(sam + kSamEquip);
    if (eq) {
        r.battery = F(eq + kBattery);
        r.battery_max = F(eq + kBatteryMax);
        r.battery_ok = std::isfinite(r.battery) && std::isfinite(r.battery_max) && r.battery_max > 0.0f;
    }
    const Paint p = ReadPaint(sam);
    r.paint_ok = p.ok, r.blood = p.blood, r.mud = p.mud, r.tar = p.tar;
    wire::Outfit o;
    r.porter = realbody::ReadOutfit(local, &o) && o.variant == wire::kPorterVariant && look::PartCount(sam) == exo::kSuitParts;
    if (g_porter_logged != (r.porter ? 1 : 0)) {
        g_porter_logged = r.porter ? 1 : 0;
        Log("[plook] %s: our Sam %s the porter suit (%d parts): the skeleton light %s", RoleName(), r.porter ? "wears" : "does not wear",
            look::PartCount(sam), r.porter ? "is read" : "is not sent");
    }
    static wire::GearShaderVar v[32];
    unsigned n = 0;
    n += look::ReadVars(sam, R::kVarLightColour, v + n, 32 - n);
    n += look::ReadVars(sam, R::kVarLightIntensity, v + n, 32 - n);
    wire::GearShaderVar one[4];
    const unsigned ng = look::ReadVars(sam, R::kVarGauge, one, 4);
    for (unsigned i = 0; i < ng; ++i)
        if (one[i].part == R::kGaugePart) r.gauge_ok = true, r.gauge = one[i].v[0];
    const unsigned nw = look::ReadVars(sam, R::kVarWear, one, 4);
    for (unsigned i = 0; i < nw; ++i)
        if (one[i].part == wire::kLookAllParts) r.wear_ok = true, r.wear = one[i].v[0];
    r.vars = v, r.nvars = n;
    S::LookMsg m = R::BuildLook(r);
    if (g_force >= 0.0f) R::ForceLights(m, g_force);
    return m;
}

void SendTick(game::Entity* local, bool local_ok, double now) {
    if (now < g_next_read_ms || !local_ok || !local) return;
    g_next_read_ms = now + 250.0;
    if (g_send_gen != Gen()) {  // a new link: the first LOOK again at once
        g_send_gen = Gen();
        g_sent_before = false;
        g_told_not_taken = false;
    }
    if (!scene::PeerTakesLook()) {
        if (scene::PeerCapsKnown() && !g_told_not_taken) {
            g_told_not_taken = true;
            Log("[plook] %s: the partner does not take LOOK (no kCap2Look: an older build or look_sync=0 there): our look is not sent", RoleName());
        }
        return;
    }
    const S::LookMsg m = ReadOwn(local);
    if (!R::SendDue(g_sent_before, g_last, m, now, g_last_send_ms)) return;
    const bool significant = !g_sent_before || R::Significant(g_last, m);
    if (!scene::SendLook(m)) {
        ++g_unsent;
        return;
    }
    ++g_sent;
    if (m.flags & S::kLookTest) ++g_sent_test;
    if (significant) {
        char t[400];
        LookText(m, t, sizeof(t));
        Log("[plook] %s: our look sent #%u: %s", RoleName(), g_sent, t);
    }
    g_last = m;
    g_sent_before = true;
    g_last_send_ms = now;
}

void ApplyTo(Target& t, std::uintptr_t e, const char* what, double now) {
    if (!e) {
        t.e = 0, t.have = false;
        return;
    }
    static wire::GearShaderVar want[16];
    const unsigned nw = R::ToVars(g_rx, want, 16);
    if (!nw) return;
    const bool fresh = e != t.e || !t.have || R::Significant(t.applied, g_rx) || !R::SameLights(t.applied, g_rx);
    if (!fresh && now < t.check_ms) return;
    static wire::GearShaderVar have[64];
    unsigned nh = 0;
    for (std::uint32_t h : {R::kVarLightColour, R::kVarLightIntensity, R::kVarGauge, R::kVarWear}) nh += look::ReadVars(e, h, have + nh, 64 - nh);
    t.check_ms = now + 2000.0;
    if (!fresh && R::VarsMatch(want, nw, have, nh)) return;  // still shown
    const int parts = look::PartCount(e);
    if (parts != exo::kSuitParts) {
        if (e != t.e) Log("[plook] %s: the partner's %s %p has %d ArtParts (not the porter suit's %d): no look put on it", RoleName(), what,
                          reinterpret_cast<void*>(e), parts, exo::kSuitParts);
        t.e = e, t.have = true, t.applied = g_rx;
        return;
    }
    char why[200] = "";
    const look::ApplyResult r = look::SetVehicleVars(e, want, nw, why, sizeof(why));
    nh = 0;
    for (std::uint32_t h : {R::kVarLightColour, R::kVarLightIntensity, R::kVarGauge, R::kVarWear}) nh += look::ReadVars(e, h, have + nh, 64 - nh);
    const bool back = R::VarsMatch(want, nw, have, nh);
    const bool ok = r == look::ApplyResult::done || r == look::ApplyResult::partial;
    ok ? ++t.applies : ++t.fails;
    back ? ++t.readback_ok : ++t.readback_bad;
    char txt[400];
    LookText(g_rx, txt, sizeof(txt));
    Log("[plook] %s: the partner's look on the %s %p (%s apply #%u): %u variable(s) %s%s%s; read back %s; %s", RoleName(), what,
        reinterpret_cast<void*>(e), fresh ? "a new" : "a repeated", t.applies + t.fails, nw,
        r == look::ApplyResult::done ? "set" : r == look::ApplyResult::partial ? "set in part" : r == look::ApplyResult::off ? "NOT set (gear looks off)" : "NOT set",
        why[0] ? ": " : "", why, back ? "yes" : "NO", txt);
    t.e = e, t.have = true, t.applied = g_rx;
}

void ApplyTick(double now) {
    if (!g_have_rx || !g_apply_on || now < g_next_apply_ms || !look::ApplyAvailable()) return;
    g_next_apply_ms = now + 250.0;
    if (static_cast<std::int32_t>(g_rx_gen - Gen()) < 0) {  // a newer link: that look belonged to the old session
        g_have_rx = false;
        return;
    }
    game::Entity* b = realbody::LiveEntity();
    ApplyTo(g_body, reinterpret_cast<std::uintptr_t>(b), "body", now);
    ApplyTo(g_carrier, gear::PartnerExoCarrier(), "exo carrier", now);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_key = cfg.look_sync;
    const char* why = nullptr;
    g_read_ok = CheckSites(&why);
    if (!g_read_ok) std::snprintf(g_read_off, sizeof(g_read_off), "byte check FAILED: %s", why ? why : "?");
    Log("[plook] %s: look_sync=%d; byte checks: the look reads %s%s", RoleName(), g_key ? 1 : 0, g_read_ok ? "ok" : "OFF - ",
        g_read_ok ? "" : g_read_off);
    g_on.store(g_role != 0 && g_key && g_read_ok);
    if (g_role != 0 && g_key && g_read_ok) Log("[plook] %s: look sync on (LOOK to a partner that says kCap2Look; its look put on the partner body)", RoleName());
}

bool Takes() noexcept { return g_on.load(); }

void OnPartnerLook(const scenerules::LookMsg& m, std::uint32_t gen, double now_ms) noexcept {
    (void)now_ms;
    if (!g_on.load()) return;
    ++g_rx_n;
    if (m.flags & S::kLookTest) ++g_rx_test;
    if (!g_rx_logged_any || R::Significant(g_rx_logged, m) || gen != g_rx_gen) {
        char t[400];
        LookText(m, t, sizeof(t));
        Log("[plook] %s: the partner's look rx #%u: %s", RoleName(), g_rx_n, t);
        g_rx_logged = m;
        g_rx_logged_any = true;
    }
    g_rx = m;
    g_rx_gen = gen;
    g_have_rx = true;
}

void Tick(game::Entity* local, bool local_ok, double now_ms) noexcept {
    if (!g_on.load()) return;
    SendTick(local, local_ok, now_ms);
    ApplyTick(now_ms);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    game::Entity* local = nullptr;
    const bool have = game::TryGetLocalPlayer(&local) && local;
    const std::uintptr_t sam = have ? reinterpret_cast<std::uintptr_t>(local) : 0;
    if (op == 1) {
        if (!g_read_ok) return std::snprintf(msg, cap, "look_sync 1: the look reads are off (%s)", g_read_off), false;
        if (!sam) return std::snprintf(msg, cap, "look_sync 1: no local player"), false;
        Probe(sam);
        return std::snprintf(msg, cap, "look_sync 1: probe logged"), true;
    }
    if (op == 2) {
        if (const char* no = TestRefusal()) return std::snprintf(msg, cap, "look_sync 2: %s", no), false;
        if (!g_read_ok) return std::snprintf(msg, cap, "look_sync 2: the look reads are off (%s)", g_read_off), false;
        const std::uintptr_t eq = sam ? mem::Q(sam + kSamEquip) : 0;
        const float mx = eq ? F(eq + kBatteryMax) : std::nanf("");
        if (!eq || !std::isfinite(mx) || mx <= 0.0f || mx > 100000.0f) return std::snprintf(msg, cap, "look_sync 2: no battery read"), false;
        double f = v[1];
        if (!(f >= 0.0)) f = 0.0;
        if (f > 1.0) f = 1.0;
        const float before = F(eq + kBattery), want = static_cast<float>(f * mx);
        SIZE_T done = 0;
        const bool w = WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(eq + kBattery), &want, sizeof(want), &done) && done == sizeof(want);
        Log("[plook] %s: test: our suit battery %.1f -> %.1f / %.1f (look_sync 2 %.2f)%s", RoleName(), before, F(eq + kBattery), mx, f,
            w ? "" : ": the write FAILED");
        return std::snprintf(msg, cap, "look_sync 2: battery %.1f -> %.1f / %.1f", before, want, mx), w;
    }
    if (op == 3) {
        g_apply_on = v[1] != 0.0;
        g_body.have = g_carrier.have = false;
        Log("[plook] %s: the partner's look put on its body %s (look_sync 3)", RoleName(), g_apply_on ? "on" : "OFF (what is shown stays until the body is spawned again)");
        return std::snprintf(msg, cap, "look_sync 3: %s", g_apply_on ? "on" : "off"), true;
    }
    if (op == 4) {
        if (const char* no = TestRefusal()) return std::snprintf(msg, cap, "look_sync 4: %s", no), false;
        g_force = v[1] < 0.0 ? -1.0f : static_cast<float>(v[1]);
        Log("[plook] %s: test: our skeleton light %s (look_sync 4)", RoleName(), g_force < 0.0f ? "as the game shows it again" : "sent forced");
        if (g_force >= 0.0f) Log("[plook] %s: test: forced intensity %.1f", RoleName(), g_force);
        return std::snprintf(msg, cap, "look_sync 4: %s", g_force < 0.0f ? "off" : "forced"), true;
    }
    if (op != 0) return std::snprintf(msg, cap, "look_sync: 0 status, 1 probe, 2 <f> battery (test), 3 <0|1> apply, 4 <i|-1> forced light (test)"), false;
    char ours[400] = "not read", theirs[400] = "none";
    if (have && g_read_ok) {
        const S::LookMsg m = ReadOwn(local);
        LookText(m, ours, sizeof(ours));
    }
    if (g_have_rx) LookText(g_rx, theirs, sizeof(theirs));
    Log("[plook] %s status: look_sync %d, reads %s, on %d, partner takes LOOK %s; sent %u (%u test, %u not sent), rx %u (%u test); body: %u "
        "applies (%u failed), read back ok %u / bad %u; carrier: %u applies (%u failed), read back ok %u / bad %u; apply %s; ours: %s; the "
        "partner's: %s",
        RoleName(), g_key ? 1 : 0, g_read_ok ? "ok" : "OFF", g_on.load() ? 1 : 0, scene::PeerTakesLook() ? "yes" : "no", g_sent, g_sent_test, g_unsent,
        g_rx_n, g_rx_test, g_body.applies, g_body.fails, g_body.readback_ok, g_body.readback_bad, g_carrier.applies, g_carrier.fails,
        g_carrier.readback_ok, g_carrier.readback_bad, g_apply_on ? "on" : "off", ours, theirs);
    return std::snprintf(msg, cap, "look_sync: sent %u, rx %u, body applies %u", g_sent, g_rx_n, g_body.applies), true;
}

}  // namespace st::plook
