// What a player holds in a hand, on the other screen (docs/real-partner-body.md section 31), the pure part: which weapon
// resources the sender sends and the receiver draws as a "held clone", and which of the weapon resource's component
// resources the clone keeps. No game memory, no Windows: unit-tested in tests/held_rules_tests.cpp.
//
// Background. Every item in a hand is a DSWeaponEntity (ladder, PCC, climbing anchor, container repair spray, rifles,
// bola gun, grenades ...). v0.9-v0.23 drew only the eight weapons that have a cutscene prop of the same model (kWeaponMap in
// partner_gear.cpp); everything else was dropped at the sender ("no prop for it on the other screen (not sent)"). A copy of
// the game's DSWeaponEntity crashes (its update reads a weapon instance a copy does not have), so the receiver builds a plain
// Entity from the weapon's own resource, re-typed as an EntityResource (held_items.cpp): the real model, real colours.
//
// Modes (session.ini held_items / `gear 26 <mode>`):
//   0 off: v0.23 (only the cutscene-prop weapons);
//   1 tools: the ladder, the PCC and the climbing anchor as held clones;
//   2 all (default): every weapon resource under ds/entities/weapons/ that has no cutscene prop.
#pragma once
#include <cstdint>
#include <cstring>

namespace st::heldrules {

enum class Mode : std::uint8_t { off = 0, tools = 1, all = 2 };

inline bool StartsWith(const char* s, const char* p) { return s && p && std::strncmp(s, p, std::strlen(p)) == 0; }

// The construction tools the user named (ladder, PCC = "builder", climbing anchor = "pile"; every level of the anchor).
inline bool IsToolPath(const char* path) {
    if (!StartsWith(path, "ds/entities/weapons/")) return false;
    const char* n = path + 20;
    return std::strcmp(n, "ladder") == 0 || std::strcmp(n, "builder") == 0 || StartsWith(n, "pile");
}

// Whether a weapon resource without a cutscene prop (`mapped` false) is sent / drawn as a held clone in this mode. A weapon
// that has a cutscene prop (`mapped` true) keeps it (proven since v0.9; the clone is the fallback only when asked for).
inline bool Wanted(Mode m, const char* path, bool mapped) {
    if (mapped || m == Mode::off || !StartsWith(path, "ds/entities/weapons/") || std::strlen(path) <= 20) return false;
    return m == Mode::all || IsToolPath(path);
}

// A component resource of the weapon resource (its Decima type name): kept on the clone (1), dropped (0). Kept: the model,
// its parts and colours, the tool's own animation and the mover (all proven on mirrored gear entities at mirror level 1).
// Dropped: sound (no sounds from a copy), the anchor's build-check effect, and anything not known.
inline int KeepComponent(const char* type) {
    if (!type) return 0;
    static const char* const kKeep[] = {"SkinnedModelResource",
                                        "StaticModelResource",
                                        "ArtPartsDataResource",
                                        "ArtPartsVariationResource",
                                        "ArtPartsShaderVariableComponentResource",
                                        "ShaderVariableComponentResource",
                                        "StencilBufferComponentResource",
                                        "ExternalAnimationComponentResource",
                                        "DSSimpleAnimationComponentResource",
                                        "AttachToHelperMoverResource",
                                        "LodDistanceOverrideComponentResource",
                                        "BoostMeshStreamingForArtPartsDataResource",
                                        "MeshPaintTextureComponentResource"};
    for (const char* k : kKeep)
        if (std::strcmp(type, k) == 0) return 1;
    return 0;
}

// The prop key a weapon item gets on the receiver (partner_gear.cpp): its cutscene prop when one is mapped, else the held
// clone of its resource id when the mode wants it, else none (-1). `held_base` is the first held key.
inline int WeaponKey(Mode m, const char* path, int mapped_prop, unsigned res_id, unsigned max_res, int held_base) {
    if (mapped_prop >= 0) return mapped_prop;
    if (res_id >= max_res || !Wanted(m, path, false)) return -1;
    return held_base + static_cast<int>(res_id);
}

// A short name for the log and the dashboard ("ladder", "builder", "pile_lv2" ...).
inline const char* ShortName(const char* path) {
    if (!path) return "?";
    const char* s = std::strrchr(path, '/');
    return s ? s + 1 : path;
}

// ---------------------------------------------------------------- round 46 (M12 G102): an item the receiver does not own
// Her inventory drifts from the host's (G62 keeps her own kit), so the partner's hands looked empty whenever the receiver's
// own game had no weapon entity of the item (held_items.cpp FindResource: "not in our own inventory"). Now the receiver loads
// the item's own DSWeaponEntityResource by its path + GUID (the STR1 entry) through the game's streaming manager, as the Hey
// relay loads Fragile's line (a StreamingRef copied into the local player's manager; no DSWeaponEntity is ever made), and
// makes the held clone from it. Where that cannot work (streaming off, its checks failed, the load timed out, the clone was
// refused) the item is drawn as a cutscene prop of its class (a gun for a gun), or not at all for a tool (a gun in place of a
// ladder would mislead). session.ini held_stream / `gear 26 5 <mode>`.
enum class StreamMode : std::uint8_t { off = 0, stream = 1, fallback_only = 2 };
inline StreamMode StreamModeOf(int v) { return v <= 0 ? StreamMode::off : v == 2 ? StreamMode::fallback_only : StreamMode::stream; }
inline const char* StreamModeText(StreamMode m) {
    return m == StreamMode::off ? "off: an item the receiver does not own is not drawn (before round 46)"
           : m == StreamMode::fallback_only ? "the class fallback prop only (no stream)"
                                            : "streamed by GUID, else the class fallback prop";
}

// Where a held clone's resource comes from. Our own weapon entity of the exact resource first (proven since round 6), then our
// own of the same path at another level (approximate), then the streamed one. `force_stream` (hidden runs, `gear 26 4 1`):
// as if we owned nothing, so a run proves the stream with any item.
enum class Source : std::uint8_t { own = 0, own_level = 1, streamed = 2, none = 3 };
inline Source PickSource(bool own_exact, bool own_level, bool stream_on, bool force_stream) {
    if (!force_stream && own_exact) return Source::own;
    if (!force_stream && own_level) return Source::own_level;
    return stream_on ? Source::streamed : Source::none;
}
inline const char* SourceText(Source s) {
    return s == Source::own ? "our own" : s == Source::own_level ? "our own at another level" : s == Source::streamed ? "streamed by GUID" : "none";
}

// A streamed resource: one slot per (path, GUID), kept registered for the game run once loaded (the clones' resource; a held
// clone's resource reference resolves through it). A load that does not finish in kStreamTimeoutMs is released and the slot
// fails; a failed slot is asked again after kStreamRetryMs.
constexpr unsigned kMaxStreams = 8;
constexpr double kStreamTimeoutMs = 20000.0, kStreamRetryMs = 60000.0;
enum class SlotState : std::uint8_t { empty = 0, loading = 1, ready = 2, failed = 3 };
inline SlotState StreamStep(SlotState s, bool loaded, double now, double asked_ms) {
    if (s != SlotState::loading) return s;
    if (loaded) return SlotState::ready;
    return now - asked_ms >= kStreamTimeoutMs ? SlotState::failed : SlotState::loading;
}
inline bool StreamRetryDue(SlotState s, double now, double failed_ms) { return s == SlotState::failed && now - failed_ms >= kStreamRetryMs; }
// Only a weapon resource the held clones take (held_items=2's rule) is ever streamed: never a projectile, a parameter
// collection or anything outside ds/entities/weapons/.
inline bool Streamable(const char* path) {
    if (!Wanted(Mode::all, path, false)) return false;
    const char* n = path + 20;
    return !StartsWith(n, "projectile_") && std::strstr(n, "parameter") == nullptr && std::strstr(n, "config") == nullptr;
}

// The class of a weapon core (its short name), for the fallback prop and the shots' classification.
enum class WClass : std::uint8_t { unknown = 0, handgun, long_gun, launcher, grenade, maser, tool };
inline WClass ClassOf(const char* path) {
    if (!StartsWith(path, "ds/entities/weapons/")) return WClass::unknown;
    const char* n = path + 20;
    if (std::strcmp(n, "maser_gun") == 0) return WClass::maser;
    static const char* const kHand[] = {"hand_gun", "sticky_gun", "amelie_hand_gun", "cliff_handgun"};
    static const char* const kLong[] = {"assault_rifle", "shot_gun", "bola_gun", "cliff_rifle", "demens_shotgun", "vietnam_assault", "vietnam_machinegun"};
    static const char* const kLaunch[] = {"grenader", "four_consecutive_missile", "spread_missile"};
    for (const char* k : kHand)
        if (std::strcmp(n, k) == 0) return WClass::handgun;
    for (const char* k : kLong)
        if (std::strcmp(n, k) == 0) return WClass::long_gun;
    for (const char* k : kLaunch)
        if (std::strcmp(n, k) == 0) return WClass::launcher;
    if (!StartsWith(n, "projectile_") && std::strstr(n, "grenade") != nullptr) return WClass::grenade;
    if (IsToolPath(path) || std::strcmp(n, "coating_spray") == 0 || std::strcmp(n, "strand") == 0 || std::strcmp(n, "hologram_device") == 0 ||
        std::strcmp(n, "trekking_pole") == 0)
        return WClass::tool;
    return WClass::unknown;
}
inline const char* ClassText(WClass c) {
    switch (c) {
        case WClass::handgun: return "handgun";
        case WClass::long_gun: return "long gun";
        case WClass::launcher: return "launcher";
        case WClass::grenade: return "grenade";
        case WClass::maser: return "maser gun";
        case WClass::tool: return "tool";
        default: return "unknown";
    }
}
// The cutscene prop a class falls back to (partner_gear.cpp's kProps keys): a handgun-sized gun (the maser and sticky guns
// too) the handgun prop, a long gun or a launcher the rifle prop, a grenade the frag grenade; a tool or an unknown item none.
inline const char* FallbackPropKey(WClass c) {
    switch (c) {
        case WClass::handgun:
        case WClass::maser: return "w_hand_gun";
        case WClass::long_gun:
        case WClass::launcher: return "w_assault_rifle";
        case WClass::grenade: return "w_grenade";
        default: return nullptr;
    }
}
// Whether a held key that could not be made here falls back to its class prop now: the mode allows it, and the stream is
// over for it (off, failed, or the clone refused) rather than still loading.
inline bool UseFallback(StreamMode m, bool loading, bool stream_failed_or_off) {
    if (m == StreamMode::off) return false;
    if (m == StreamMode::fallback_only) return true;
    return !loading && stream_failed_or_off;
}

// The shots' classification of the item in our hand (shot_sync.cpp, round 46 G102): after it was put away, whether its
// rounds went through the bullet system's Enqueue and were sent (captured > 0, sent > 0), went through it but none was sent
// (shot sync's own filter: the coating spray's mist, attack 0), none did while the trigger may have been pulled (captured 0
// after at least min_ms in hand), or too short to say.
enum class ShotVerdict : std::uint8_t { bullets = 0, none_seen = 1, too_short = 2, not_sent = 3 };
inline ShotVerdict ClassifyShots(unsigned captured, unsigned sent, double held_ms, double min_ms = 1500.0) {
    if (captured > 0) return sent > 0 ? ShotVerdict::bullets : ShotVerdict::not_sent;
    return held_ms >= min_ms ? ShotVerdict::none_seen : ShotVerdict::too_short;
}
inline const char* ShotVerdictText(ShotVerdict v) {
    return v == ShotVerdict::bullets    ? "its rounds go through the bullet Enqueue (shot sync draws them)"
           : v == ShotVerdict::not_sent ? "its records go through the bullet Enqueue, none sent (shot sync's filter)"
           : v == ShotVerdict::none_seen ? "no round through the bullet Enqueue while held"
                                         : "held too briefly to say";
}

}  // namespace st::heldrules
