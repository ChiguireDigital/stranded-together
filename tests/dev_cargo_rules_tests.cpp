// Dev cargo's pure part (native/mod/dev_cargo_rules.hpp): the allow list, the refusals, the plan and budget, the ops, and
// the drop / pick-up choice over the pieces it gave. No game.
#include <cstdio>
#include <cstring>

#include "dev_cargo_rules.hpp"
#include "dev_rules.hpp"

using namespace st::devcargo;
namespace cargorules = st::cargorules;
namespace gr = st::giverules;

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

void TestList() {
    static_assert(kCount == 7, "the allow list");
    for (int i = 0; i < kCount; ++i) {
        const Entry& e = kAllowed[i];
        CHECK(e.code != 0);
        CHECK(e.name && e.name[0]);
        CHECK(e.kg > 0.0f && e.kg <= 30.0f);
        CHECK(st::cargorules::DeliveryCase(e.kase));  // cargo cases only
        CHECK(e.volume <= 3);
        // never gear, a special entry or the revolver
        CHECK(!gr::Find(e.code));
        CHECK(!gr::IsSpecial(e.code));
        CHECK(e.code != gr::kRevolver);
        CHECK(Find(e.code) == &e);
        CHECK(At(i + 1) == &e);
        for (int j = i + 1; j < kCount; ++j) CHECK(e.code != kAllowed[j].code);
    }
    CHECK(At(0) == nullptr);
    CHECK(At(kCount + 1) == nullptr);
    // entry 1 is the Normal M case the probe read (model 2 = Normal M)
    CHECK(kAllowed[0].code == 1214985639u && kAllowed[0].volume == 1);
    CHECK(st::cargorules::ModelFromCase(0, kAllowed[0].kase, kAllowed[0].volume) == 2);
    // the probe's bytes: +0x34 A7 35 6B 48 (0x486B35A7), 9E BC 49 2A, 6D 8D 6B 51
    CHECK(kAllowed[0].code == 0x486B35A7u);
    CHECK(kAllowed[1].code == 0x2A49BC9Eu);
    CHECK(kAllowed[2].code == 0x516B8D6Du);
    // round 40 (M6 G54): the ToxicGas example of the catalogue, its own model (PoisonGas) on the partner
    CHECK(kAllowed[6].code == 1634533454u && kAllowed[6].kase == 18 && kAllowed[6].volume == 3 && kAllowed[6].kg <= gr::kDefaultMaxKg);
    CHECK(st::cargorules::GameModel(kAllowed[6].kase, kAllowed[6].volume, 0, false, kAllowed[6].code) == 30);
    CHECK(st::cargorules::GameModel(kAllowed[0].kase, kAllowed[0].volume, 0, false, kAllowed[0].code) == 2);
    CHECK(RefuseListItem(0, kAllowed[6].kase) == nullptr);
    CHECK(!Find(1727491467u));  // the SmallDelicate example: never on Sam when given (round 40)
}

void TestRefusals() {
    CHECK(RefuseCode(0) != nullptr);
    CHECK(RefuseCode(1214985639u) == nullptr);
    CHECK(std::strcmp(RefuseCode(1458972140u), kGearReason) == 0);  // the ladder: dev_give's
    CHECK(std::strcmp(RefuseCode(336212924u), kGearReason) == 0);   // a blood bag
    CHECK(std::strcmp(RefuseCode(gr::kSpecial[0]), gr::kSpecialReason) == 0);
    CHECK(std::strcmp(RefuseCode(gr::kRevolver), gr::kStoryReason) == 0);
    CHECK(std::strcmp(RefuseCode(12345u), kNotListed) == 0);
    // the list item check: Personal or a non-delivery case is refused
    CHECK(RefuseListItem(0, 0) == nullptr);
    CHECK(RefuseListItem(0, 9) == nullptr);   // Material
    CHECK(RefuseListItem(1, 0) != nullptr);   // Personal
    CHECK(RefuseListItem(0, 12) != nullptr);  // the ladder's case
    CHECK(RefuseListItem(0, 2) != nullptr);   // a weapon case
}

void TestOps() {
    CHECK(ParseOp(1) == Op::give);
    CHECK(ParseOp(2) == Op::drop);
    CHECK(ParseOp(3) == Op::pickup);
    CHECK(ParseOp(4) == Op::status);
    CHECK(ParseOp(5) == Op::catalogue);
    CHECK(ParseOp(6) == Op::give_code);
    CHECK(ParseOp(0) == Op::none);
    CHECK(ParseOp(7) == Op::wear);  // round 40 (M6 G55)
    CHECK(ParseOp(8) == Op::story && ParseOp(9) == Op::dispose);  // round 40 (M6 G51-G53)
    CHECK(ParseOp(10) == Op::adopt);  // round 43 (M9 G69): a seed's piece remembered
    CHECK(ParseOp(11) == Op::material);  // round 45 (M10 G80 phase B): a raw material piece
    CHECK(ParseOp(12) == Op::none);
    CHECK(MaterialOf(2) == 2 && MaterialOf(5) == 5 && MaterialOf(0) == 0 && MaterialOf(6) == 0 && MaterialOf(2.5) == 0);
    CHECK(ParseOp(1.5) == Op::none);
    CHECK(ParseOp(-1) == Op::none);
}

void TestPlan() {
    gr::Plan p;
    // entry 1 once / count 0 = 1
    CHECK(BuildPlan(Op::give, 1, 0, 30, &p) == nullptr);
    CHECK(p.n == 1 && p.codes[0] == 1214985639u && p.kg > 14.9 && p.skipped == 0);
    CHECK(std::strcmp(p.name, kAllowed[0].name) == 0);
    // 2 x 15 kg fits 30 kg; 3 x does not: one skipped and named
    CHECK(BuildPlan(Op::give, 1, 2, 30, &p) == nullptr && p.n == 2 && p.skipped == 0);
    CHECK(BuildPlan(Op::give, 1, 3, 30, &p) == nullptr && p.n == 2 && p.skipped == 1 && std::strstr(p.skipped_names, "15.0 kg"));
    // a budget below one piece: an empty plan, not a refusal
    CHECK(BuildPlan(Op::give, 1, 1, 10, &p) == nullptr && p.n == 0 && p.skipped == 1);
    // max_kg 0 = the default 30
    CHECK(BuildPlan(Op::give, 1, 2, 0, &p) == nullptr && p.n == 2);
    // 4 small pieces
    CHECK(BuildPlan(Op::give, 2, 4, 30, &p) == nullptr && p.n == 4 && p.codes[3] == 709475486u);
    // bad entries / counts
    CHECK(BuildPlan(Op::give, 0, 1, 30, &p) != nullptr);
    CHECK(BuildPlan(Op::give, 8, 1, 30, &p) != nullptr);
    CHECK(BuildPlan(Op::give, 7, 1, 30, &p) == nullptr && p.n == 1 && p.codes[0] == 1634533454u);  // 30 kg: exactly the budget
    CHECK(BuildPlan(Op::give, 7, 2, 30, &p) == nullptr && p.n == 1 && p.skipped == 1);
    CHECK(BuildPlan(Op::give, 1.5, 1, 30, &p) != nullptr);
    CHECK(BuildPlan(Op::give, 1e12, 1, 30, &p) != nullptr);
    CHECK(BuildPlan(Op::give, 1, 5, 30, &p) != nullptr);
    CHECK(BuildPlan(Op::give, 1, -1, 30, &p) != nullptr);
    CHECK(BuildPlan(Op::give, 1, 1.5, 30, &p) != nullptr);
    // by code: listed ok, gear / special / unlisted refused with the reason
    CHECK(BuildPlan(Op::give_code, 709475486.0, 2, 30, &p) == nullptr && p.n == 2);
    CHECK(BuildPlan(Op::give_code, 1214985639.0, 1, 30, &p) == nullptr && p.n == 1);
    CHECK(BuildPlan(Op::give_code, 1458972140.0, 1, 30, &p) == kGearReason);
    CHECK(BuildPlan(Op::give_code, 12345, 1, 30, &p) == kNotListed);
    CHECK(BuildPlan(Op::give_code, 0, 1, 30, &p) != nullptr);
    CHECK(BuildPlan(Op::give_code, 5e9, 1, 30, &p) != nullptr);
    // the other ops are not plans
    CHECK(BuildPlan(Op::drop, 1, 1, 30, &p) == kUsage);
    CHECK(BuildPlan(Op::give, 1, 1, 30, nullptr) != nullptr);
}

Piece Make(std::uint32_t idx, std::uint8_t use, bool held, double dist, std::uint8_t kind = 1) {
    Piece p;
    p.index = idx, p.use = use, p.held = held, p.dist = dist, p.holder_kind = kind;
    return p;
}

void TestHolderAndState() {
    CHECK(PlaceTakesHolder(1));     // Sam's back (the give's slot)
    CHECK(PlaceTakesHolder(6));     // the hands
    CHECK(PlaceTakesHolder(7));
    CHECK(!PlaceTakesHolder(10));   // mask bit 0
    CHECK(!PlaceTakesHolder(18));   // bit 8
    CHECK(PlaceTakesHolder(19));    // bit 9 clear
    CHECK(!PlaceTakesHolder(0x4D));
    CHECK(!PlaceTakesHolder(0x25));
    CHECK(!PlaceTakesHolder(0x44));
    CHECK(PlaceTakesHolder(0x45) == !((0xF000000007FE21FFull >> (0x45 - 10)) & 1u));
    CHECK(PickupTakesState(1) && PickupTakesState(2) && PickupTakesState(8));
    CHECK(!PickupTakesState(0) && !PickupTakesState(3) && !PickupTakesState(9));
}

// Round 40 (M6 G55): dev_cargo 7 <percent> wears the newest given piece on Sam.
void TestWear() {
    CHECK(WearPercent(60) == 60 && WearPercent(1) == 1 && WearPercent(100) == 100);
    CHECK(WearPercent(0) == -1 && WearPercent(101) == -1 && WearPercent(50.5) == -1 && WearPercent(-5) == -1);
    CHECK(WearValue(60, 30000) == 18000.0 && WearValue(100, 500) == 500.0 && WearValue(1, 300) == 3.0);
    CHECK(WearValue(60, 0) < 0 && WearValue(0, 100) < 0 && WearValue(101, 100) < 0);
    const char* why = nullptr;
    CHECK(PickWear(nullptr, 0, &why) == -1 && why);
    Piece a[3] = {Make(10, 2, true, 1.5), Make(11, 2, true, 2.0), Make(12, 0, false, 1e9)};
    CHECK(PickWear(a, 3, &why) == 1);  // the newest on Sam
    Piece b[2] = {Make(10, 2, true, 1.0, 10), Make(11, 1, false, 2.0)};
    CHECK(PickWear(b, 2, &why) == 0);  // any holder kind, but held and near
    Piece c[1] = {Make(10, 1, false, 2.0)};
    why = nullptr;
    CHECK(PickWear(c, 1, &why) == -1 && why && std::strstr(why, "on Sam"));
    Piece d[1] = {Make(10, 2, true, 30.0)};
    CHECK(PickWear(d, 1, &why) == -1);
}

void TestPick() {
    const char* why = nullptr;
    // nothing
    CHECK(PickDrop(nullptr, 0, &why) == -1 && why);
    CHECK(PickPickup(nullptr, 0, &why) == -1 && why);
    // two on Sam: the drop takes the newest (last)
    Piece a[3] = {Make(10, 2, true, 1.5), Make(11, 2, true, 2.0), Make(12, 0, false, 1e9)};
    CHECK(PickDrop(a, 3, &why) == 1);
    // all on the ground: no drop; the pick-up takes the nearest within 10 m
    Piece b[3] = {Make(10, 1, false, 6.0), Make(11, 1, false, 2.0), Make(12, 1, false, 12.0)};
    why = nullptr;
    CHECK(PickDrop(b, 3, &why) == -1 && why && std::strstr(why, "on Sam"));
    CHECK(PickPickup(b, 3, &why) == 1);
    // too far: refused with the distance reason
    Piece c[1] = {Make(10, 1, false, 12.0)};
    why = nullptr;
    CHECK(PickPickup(c, 1, &why) == -1 && why && std::strstr(why, "10 m"));
    CHECK(PickPickup(c, 1, &why, true) == 0);  // round 40 (G51): dev_cargo 3 1, any distance
    // held far away (another holder, e.g. a vehicle): neither
    Piece d[1] = {Make(10, 2, true, 30.0)};
    why = nullptr;
    CHECK(PickDrop(d, 1, &why) == -1);
    why = nullptr;
    CHECK(PickPickup(d, 1, &why) == -1 && why && std::strstr(why, "holder"));
    // an excluded holder kind is not dropped
    Piece e[1] = {Make(10, 2, true, 1.0, 10)};
    why = nullptr;
    CHECK(PickDrop(e, 1, &why) == -1 && why && std::strstr(why, "kind"));
    // a state the request does not take
    Piece f[1] = {Make(10, 3, false, 1.0)};
    why = nullptr;
    CHECK(PickPickup(f, 1, &why) == -1 && why && std::strstr(why, "+0x21"));
    // a reused slot (another list item now) is never touched
    Piece g[1] = {Make(10, 2, true, 1.0)};
    g[0].same_item = false;
    CHECK(PickDrop(g, 1, &why) == -1);
    g[0].held = false;
    CHECK(PickPickup(g, 1, &why) == -1);
}

void TestGate() {
    // dev_cargo is a world tool: sandboxed saves only, as dev_give
    using st::devrules::Decide;
    using st::devrules::Route;
    using st::devrules::Session;
    using st::devrules::Tool;
    Session s;
    s.enabled = true;
    s.saves_redirected = false;
    CHECK(!Decide(Tool::world, s).ok());
    s.saves_redirected = true;
    CHECK(Decide(Tool::world, s).ok());
    s.enabled = false;
    CHECK(!Decide(Tool::world, s).ok());
}
}  // namespace

// Round 40 (M6 G51-G53): dev_cargo 8 <kind> [n]: the n-th story cargo list item of a kind.
void TestStory() {
    CHECK(StoryKindOf(1) == cargorules::Story::body_bag && StoryKindOf(2) == cargorules::Story::bomb && StoryKindOf(3) == cargorules::Story::living);
    CHECK(StoryKindOf(0) == cargorules::Story::none && StoryKindOf(4) == cargorules::Story::none && StoryKindOf(1.5) == cargorules::Story::none);
    CHECK(StoryNth(0) == 1 && StoryNth(1) == 1 && StoryNth(64) == 64 && StoryNth(65) == -1 && StoryNth(-1) == -1 && StoryNth(2.5) == -1);
    CHECK(StoryMatch(cargorules::Story::body_bag, 0, 6, 0));
    CHECK(!StoryMatch(cargorules::Story::body_bag, 1, 6, 0));  // Personal: never
    CHECK(StoryMatch(cargorules::Story::living, 0, 16, 6) && StoryMatch(cargorules::Story::living, 0, 16, 0) && !StoryMatch(cargorules::Story::living, 0, 0, 6));
    CHECK(StoryMatch(cargorules::Story::bomb, 0, 0, 3) && !StoryMatch(cargorules::Story::bomb, 0, 6, 3));  // a body bag is a body bag
    CHECK(!StoryMatch(cargorules::Story::none, 0, 0, 0));
    std::uint32_t c[5] = {506360244u, 12u, 900u, 3u, 506360244u};
    CHECK(PickStory(c, 5, 1) == 0 && c[0] == 3u && c[1] == 12u && c[2] == 900u && c[3] == 506360244u && c[4] == 506360244u);
    CHECK(PickStory(c, 5, 5) == 4 && PickStory(c, 5, 6) == -1 && PickStory(c, 0, 1) == -1 && PickStory(c, 5, 0) == -1);
    CHECK(std::strstr(kUsage, "8 <1 body bag") != nullptr && std::strstr(kUsage, "9 delete") != nullptr);
}

int main() {
    TestStory();
    TestList();
    TestRefusals();
    TestOps();
    TestPlan();
    TestHolderAndState();
    TestPick();
    TestWear();
    TestGate();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
