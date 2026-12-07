// Held items on the other screen, the pure part (native/mod/held_rules.hpp): which weapon resources are sent and drawn as a
// held clone in each held_items mode, which component resources a clone keeps, and the receiver's prop keys. No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "held_rules.hpp"

using namespace st::heldrules;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

void TestTools() {
    // the cores the user's logs and the round 6 census name
    CHECK(IsToolPath("ds/entities/weapons/ladder"));
    CHECK(IsToolPath("ds/entities/weapons/builder"));
    CHECK(IsToolPath("ds/entities/weapons/pile"));
    CHECK(IsToolPath("ds/entities/weapons/pile_lv2"));
    CHECK(!IsToolPath("ds/entities/weapons/assault_rifle"));
    CHECK(!IsToolPath("ds/entities/weapons/coating_spray"));
    CHECK(!IsToolPath("ds/entities/weapons/ladder_extra"));
    CHECK(!IsToolPath("ds/entities/item/ladder"));
    CHECK(!IsToolPath(nullptr));
    CHECK(!IsToolPath(""));
}

void TestWanted() {
    const char* ladder = "ds/entities/weapons/ladder";
    const char* spray = "ds/entities/weapons/coating_spray";
    const char* bola = "ds/entities/weapons/bola_gun";
    // off: never (v0.23)
    CHECK(!Wanted(Mode::off, ladder, false) && !Wanted(Mode::off, bola, false));
    // tools: the three construction tools only
    CHECK(Wanted(Mode::tools, ladder, false) && !Wanted(Mode::tools, spray, false) && !Wanted(Mode::tools, bola, false));
    // all: every weapon resource
    CHECK(Wanted(Mode::all, ladder, false) && Wanted(Mode::all, spray, false) && Wanted(Mode::all, bola, false));
    // a weapon with a cutscene prop keeps it, in every mode
    CHECK(!Wanted(Mode::all, "ds/entities/weapons/assault_rifle", true));
    // nothing outside ds/entities/weapons/, and not the folder itself
    CHECK(!Wanted(Mode::all, "ds/entities/item/backpack/backpack_temp", false));
    CHECK(!Wanted(Mode::all, "ds/entities/weapons/", false));
    CHECK(!Wanted(Mode::all, nullptr, false));
}

void TestComponents() {
    for (const char* k : {"SkinnedModelResource", "ArtPartsDataResource", "ArtPartsVariationResource", "ShaderVariableComponentResource",
                          "StencilBufferComponentResource", "ExternalAnimationComponentResource", "DSSimpleAnimationComponentResource",
                          "AttachToHelperMoverResource"})
        CHECK(KeepComponent(k) == 1);
    for (const char* k : {"SoundComponentResource", "DSBuildCheckEffectComponentResource", "DSWeaponComponentResource", "AIBodyResource",
                          "SkinnedModel", "", "PhysicsCollisionResource"})
        CHECK(KeepComponent(k) == 0);
    CHECK(KeepComponent(nullptr) == 0);
}

void TestKeys() {
    constexpr unsigned kMax = 64;
    constexpr int kBase = 17 + 64;  // the receiver's first held key (kPropCount + kMaxGearRes)
    // a mapped weapon: its cutscene prop, in every mode
    CHECK(WeaponKey(Mode::all, "ds/entities/weapons/assault_rifle", 9, 3, kMax, kBase) == 9);
    CHECK(WeaponKey(Mode::off, "ds/entities/weapons/assault_rifle", 9, 3, kMax, kBase) == 9);
    // the ladder: a held clone keyed by its resource id
    CHECK(WeaponKey(Mode::all, "ds/entities/weapons/ladder", -1, 5, kMax, kBase) == kBase + 5);
    CHECK(WeaponKey(Mode::tools, "ds/entities/weapons/ladder", -1, 63, kMax, kBase) == kBase + 63);
    // off, not wanted, or a resource id out of range: nothing
    CHECK(WeaponKey(Mode::off, "ds/entities/weapons/ladder", -1, 5, kMax, kBase) == -1);
    CHECK(WeaponKey(Mode::tools, "ds/entities/weapons/bola_gun", -1, 5, kMax, kBase) == -1);
    CHECK(WeaponKey(Mode::all, "ds/entities/weapons/ladder", -1, 64, kMax, kBase) == -1);
    CHECK(WeaponKey(Mode::all, "ds/entities/weapons/ladder", -1, 255, kMax, kBase) == -1);
}

void TestNames() {
    CHECK(std::strcmp(ShortName("ds/entities/weapons/ladder"), "ladder") == 0);
    CHECK(std::strcmp(ShortName("ladder"), "ladder") == 0);
    CHECK(std::strcmp(ShortName(nullptr), "?") == 0);
}

// Round 46 (M12 G102): an item the receiver does not own.
void TestStream() {
    CHECK(StreamModeOf(0) == StreamMode::off);
    CHECK(StreamModeOf(-3) == StreamMode::off);
    CHECK(StreamModeOf(1) == StreamMode::stream);
    CHECK(StreamModeOf(2) == StreamMode::fallback_only);
    CHECK(StreamModeOf(7) == StreamMode::stream);
    // own first, then own at another level, then streamed (only while streaming is on)
    CHECK(PickSource(true, true, true, false) == Source::own);
    CHECK(PickSource(false, true, true, false) == Source::own_level);
    CHECK(PickSource(false, false, true, false) == Source::streamed);
    CHECK(PickSource(false, false, false, false) == Source::none);
    // the hidden-run switch: as if we owned nothing
    CHECK(PickSource(true, true, true, true) == Source::streamed);
    CHECK(PickSource(true, false, false, true) == Source::none);
    // a slot: loading -> ready when loaded, failed after the timeout, never back by itself
    CHECK(StreamStep(SlotState::loading, true, 100, 0) == SlotState::ready);
    CHECK(StreamStep(SlotState::loading, false, kStreamTimeoutMs - 1, 0) == SlotState::loading);
    CHECK(StreamStep(SlotState::loading, false, kStreamTimeoutMs, 0) == SlotState::failed);
    CHECK(StreamStep(SlotState::loading, true, kStreamTimeoutMs * 2, 0) == SlotState::ready);
    CHECK(StreamStep(SlotState::ready, false, 1e9, 0) == SlotState::ready);
    CHECK(StreamStep(SlotState::failed, true, 1e9, 0) == SlotState::failed);
    CHECK(StreamStep(SlotState::empty, true, 1, 0) == SlotState::empty);
    CHECK(!StreamRetryDue(SlotState::failed, kStreamRetryMs - 1, 0));
    CHECK(StreamRetryDue(SlotState::failed, kStreamRetryMs, 0));
    CHECK(!StreamRetryDue(SlotState::ready, 1e9, 0));
    // what may be streamed: the weapons the clones take, never a projectile or a parameter table
    CHECK(Streamable("ds/entities/weapons/sticky_gun"));
    CHECK(Streamable("ds/entities/weapons/maser_gun"));
    CHECK(Streamable("ds/entities/weapons/ladder"));
    CHECK(!Streamable("ds/entities/weapons/projectile_sticky_bullet"));
    CHECK(!Streamable("ds/entities/weapons/attack_parameter_collection"));
    CHECK(!Streamable("ds/entities/weapons/ammo_config"));
    CHECK(!Streamable("ds/entities/weapons/"));
    CHECK(!Streamable("ds/entities/cinematics/demo_grfl_main_def"));
    CHECK(!Streamable(nullptr));
}

void TestClass() {
    CHECK(ClassOf("ds/entities/weapons/sticky_gun") == WClass::handgun);
    CHECK(ClassOf("ds/entities/weapons/hand_gun") == WClass::handgun);
    CHECK(ClassOf("ds/entities/weapons/maser_gun") == WClass::maser);
    CHECK(ClassOf("ds/entities/weapons/bola_gun") == WClass::long_gun);
    CHECK(ClassOf("ds/entities/weapons/assault_rifle") == WClass::long_gun);
    CHECK(ClassOf("ds/entities/weapons/grenader") == WClass::launcher);
    CHECK(ClassOf("ds/entities/weapons/four_consecutive_missile") == WClass::launcher);
    CHECK(ClassOf("ds/entities/weapons/ex_grenade") == WClass::grenade);
    CHECK(ClassOf("ds/entities/weapons/blood_grenade") == WClass::grenade);
    CHECK(ClassOf("ds/entities/weapons/projectile_grenade") == WClass::unknown);
    CHECK(ClassOf("ds/entities/weapons/ladder") == WClass::tool);
    CHECK(ClassOf("ds/entities/weapons/pile_lv2") == WClass::tool);
    CHECK(ClassOf("ds/entities/weapons/coating_spray") == WClass::tool);
    CHECK(ClassOf("ds/entities/weapons/strand") == WClass::tool);
    CHECK(ClassOf("ds/entities/weapons/something_new") == WClass::unknown);
    CHECK(ClassOf("ds/entities/item/hand_gun") == WClass::unknown);
    CHECK(ClassOf(nullptr) == WClass::unknown);
    // the fallback props: a gun for a gun, nothing for a tool
    CHECK(std::strcmp(FallbackPropKey(WClass::handgun), "w_hand_gun") == 0);
    CHECK(std::strcmp(FallbackPropKey(WClass::maser), "w_hand_gun") == 0);
    CHECK(std::strcmp(FallbackPropKey(WClass::long_gun), "w_assault_rifle") == 0);
    CHECK(std::strcmp(FallbackPropKey(WClass::launcher), "w_assault_rifle") == 0);
    CHECK(std::strcmp(FallbackPropKey(WClass::grenade), "w_grenade") == 0);
    CHECK(FallbackPropKey(WClass::tool) == nullptr);
    CHECK(FallbackPropKey(WClass::unknown) == nullptr);
    CHECK(std::strcmp(ClassText(WClass::maser), "maser gun") == 0);
    // when the fallback is used
    CHECK(!UseFallback(StreamMode::off, false, true));
    CHECK(UseFallback(StreamMode::fallback_only, true, false));
    CHECK(!UseFallback(StreamMode::stream, true, true));
    CHECK(!UseFallback(StreamMode::stream, false, false));
    CHECK(UseFallback(StreamMode::stream, false, true));
}

void TestShots() {
    CHECK(ClassifyShots(1, 1, 10) == ShotVerdict::bullets);
    CHECK(ClassifyShots(6, 6, 9600) == ShotVerdict::bullets);         // the assault rifle (run 20261206-044552)
    CHECK(ClassifyShots(10, 0, 9100) == ShotVerdict::not_sent);       // the coating spray's records (attack 0, filtered)
    CHECK(ClassifyShots(0, 0, 9200) == ShotVerdict::none_seen);       // the maser gun, fired
    CHECK(ClassifyShots(0, 0, 1500) == ShotVerdict::none_seen);
    CHECK(ClassifyShots(0, 0, 1499) == ShotVerdict::too_short);
    CHECK(ClassifyShots(0, 0, 400, 300) == ShotVerdict::none_seen);
    CHECK(std::strstr(ShotVerdictText(ShotVerdict::not_sent), "none sent") != nullptr);
    CHECK(std::strstr(ShotVerdictText(ShotVerdict::bullets), "bullet Enqueue") != nullptr);
}
}  // namespace

int main() {
    TestTools();
    TestWanted();
    TestComponents();
    TestKeys();
    TestNames();
    TestStream();
    TestClass();
    TestShots();
    std::printf("held_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
