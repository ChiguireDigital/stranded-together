// The actor census's pure part (native/mod/actor_census_rules.hpp, milestone M3 gap G28): the kinds argument, the keys (a
// locator GUID, a class and place, a NameCode with a place or Sam's slot), the per-kind summary (counts, duplicates, the CRC:
// order independence, sensitivity) and its log line. No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "actor_census_rules.hpp"

namespace ac = st::actorcensus;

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

ac::Item Actor(ac::Kind k, const char* cls, std::uint8_t g0, double x, double y, double z, bool pos = true) {
    ac::Item it;
    it.kind = k;
    it.cls = cls;
    if (g0) {
        it.has_guid = true;
        for (int i = 0; i < 16; ++i) it.guid[i] = static_cast<std::uint8_t>(g0 + i);
    }
    it.has_pos = pos;
    it.pos[0] = x, it.pos[1] = y, it.pos[2] = z;
    return it;
}
ac::Item Cargo(std::uint32_t code, double x, double y, double z, bool held = false, std::uint8_t hk = 0) {
    ac::Item it;
    it.kind = ac::Kind::cargo;
    it.code = code;
    it.held = held;
    it.holder_slot = hk;
    it.has_pos = true;
    it.pos[0] = x, it.pos[1] = y, it.pos[2] = z;
    return it;
}

void TestKinds() {
    CHECK(ac::KindsFromArg(0) == 7u);
    CHECK(ac::KindsFromArg(-1) == 7u);
    CHECK(ac::KindsFromArg(1) == 1u);
    CHECK(ac::KindsFromArg(2) == 2u);
    CHECK(ac::KindsFromArg(4) == 4u);
    CHECK(ac::KindsFromArg(6) == 6u);
    CHECK(ac::KindsFromArg(7) == 7u);
    CHECK(ac::KindsFromArg(8) == 7u);    // no known bit: all
    CHECK(ac::KindsFromArg(9) == 1u);
    CHECK(ac::KindsFromArg(1e9) == 7u);
    CHECK(ac::KindsFromArg(std::nan("")) == 7u);
    CHECK(ac::KindBit(ac::Kind::bot) == 1u && ac::KindBit(ac::Kind::cart) == 2u && ac::KindBit(ac::Kind::cargo) == 4u);
    CHECK(std::strcmp(ac::KindName(ac::Kind::bot), "bot") == 0);
    CHECK(std::strcmp(ac::KindName(ac::Kind::cart), "cart") == 0);
    CHECK(std::strcmp(ac::KindName(ac::Kind::cargo), "cargo") == 0);
    CHECK(std::strcmp(ac::KindPlural(ac::Kind::bot), "bots") == 0);
    CHECK(std::strcmp(ac::KindPlural(ac::Kind::cart), "carts") == 0);
    CHECK(std::strcmp(ac::KindPlural(ac::Kind::cargo), "cargo") == 0);
}

void TestKeys() {
    // a placed bot: its locator's GUID, whatever its place or id
    const ac::Item b = Actor(ac::Kind::bot, "DSDeliveryBotGameActor", 0x10, 1, 2, 3);
    CHECK(ac::Key(b) == "g:101112131415161718191A1B1C1D1E1F");
    ac::Item b2 = b;
    b2.pos[0] = 900;
    CHECK(ac::Key(b2) == ac::Key(b));
    // an all-zero GUID is none: the class and the place
    ac::Item z = Actor(ac::Kind::cart, "DSCartGameActor", 0, 10.4, -3.6, 200.5);
    z.has_guid = true;
    CHECK(ac::Key(z) == "p:DSCartGameActor@10,-4,201");
    const ac::Item c = Actor(ac::Kind::cart, "DSCartGameActor", 0, 10.4, -3.6, 200.49);
    CHECK(ac::Key(c) == "p:DSCartGameActor@10,-4,200");
    const ac::Item np = Actor(ac::Kind::cart, "DSCartGameActor", 0, 0, 0, 0, false);
    CHECK(ac::Key(np) == "p:DSCartGameActor@?");
    ac::Item nf = Actor(ac::Kind::cart, "DSCartGameActor", 0, 1e9, 0, 0);
    CHECK(ac::Key(nf) == "p:DSCartGameActor@?");
    nf.pos[0] = std::nan("");
    CHECK(ac::Key(nf) == "p:DSCartGameActor@?");
    const ac::Item noc = Actor(ac::Kind::bot, "", 0, 1, 1, 1);
    CHECK(ac::Key(noc) == "p:?@1,1,1");
    const ac::Item sp = Actor(ac::Kind::bot, "a b@c", 0, 1, 1, 1);
    CHECK(ac::Key(sp) == "p:a_b_c@1,1,1");
    // cargo: the NameCode and the place, or the slot while Sam holds it (a held piece's place is Sam's)
    CHECK(ac::Key(Cargo(1234, 5.5, 6.49, -7.5)) == "c:1234@6,6,-8");
    CHECK(ac::Key(Cargo(1234, 5.5, 6.49, -7.5, true, 3)) == "c:1234:h3");
    CHECK(ac::Key(Cargo(1234, 99, 99, 99, true, 3)) == "c:1234:h3");
    ac::Item cn = Cargo(7, 0, 0, 0);
    cn.has_pos = false;
    CHECK(ac::Key(cn) == "c:7@?");
    // keys never carry a space (the log lines split on spaces)
    for (const ac::Item& it : {b, z, c, np, noc, sp, Cargo(1, 1, 1, 1), Cargo(1, 1, 1, 1, true, 255)}) CHECK(ac::Key(it).find(' ') == std::string::npos);
    // the GUID text
    std::uint8_t g[16] = {0x00, 0x01, 0xAB, 0xFF};
    char h[33];
    ac::GuidHex(g, h);
    CHECK(std::strcmp(h, "0001ABFF000000000000000000000000") == 0);
    CHECK(!ac::GuidZero(g));
    std::uint8_t g0[16] = {};
    CHECK(ac::GuidZero(g0));
}

void TestSummary() {
    std::vector<ac::Item> v = {
        Actor(ac::Kind::bot, "DSDeliveryBotGameActor", 0x10, 1, 2, 3),
        Actor(ac::Kind::cart, "DSCartGameActor", 0x40, 5, 5, 5),
        Actor(ac::Kind::cart, "DSCartGameActor", 0, 7, 7, 7),
        Actor(ac::Kind::cart, "DSCartGameActor", 0, 0, 0, 0, false),
        Cargo(100, 1, 1, 1),
        Cargo(100, 1, 1, 1),  // two pieces of one code on one spot: a duplicate key
        Cargo(200, 2, 2, 2, true, 3),
        Cargo(200, 2, 2, 2, true, 3),
        Cargo(300, 3, 3, 3),
    };
    const ac::Summary bots = ac::Summarize(v, ac::Kind::bot);
    CHECK(bots.kind == ac::Kind::bot);
    CHECK(bots.n == 1 && bots.with_guid == 1 && bots.no_pos == 0 && bots.held == 0 && bots.duplicate_keys == 0);
    CHECK(bots.keys.size() == 1);
    const ac::Summary carts = ac::Summarize(v, ac::Kind::cart);
    CHECK(carts.n == 3 && carts.with_guid == 1 && carts.no_pos == 1 && carts.duplicate_keys == 0);
    const ac::Summary cg = ac::Summarize(v, ac::Kind::cargo);
    CHECK(cg.n == 5 && cg.held == 2 && cg.no_pos == 0 && cg.duplicate_keys == 2);
    CHECK(cg.with_guid == 0);
    for (std::size_t i = 1; i < cg.keys.size(); ++i) CHECK(cg.keys[i - 1] <= cg.keys[i]);
    // the CRC: order-independent, sensitive to one key, 0 when empty, the known CRC-32 of the bytes
    std::vector<ac::Item> r(v.rbegin(), v.rend());
    CHECK(ac::Summarize(r, ac::Kind::cargo).crc == cg.crc);
    CHECK(ac::Summarize(r, ac::Kind::cart).crc == carts.crc);
    std::vector<ac::Item> w = v;
    w[8].pos[0] = 4;  // c:300@3,3,3 -> c:300@4,3,3
    CHECK(ac::Summarize(w, ac::Kind::cargo).crc != cg.crc);
    CHECK(ac::Summarize(w, ac::Kind::cart).crc == carts.crc);
    CHECK(ac::Summarize({}, ac::Kind::bot).crc == 0u);
    CHECK(ac::Summarize({}, ac::Kind::bot).n == 0u);
    CHECK(ac::KeysCrc({}) == 0u);
    // "123456789" + a 0 byte (the key list {"123456789"}) vs the plain CRC of "123456789" (0xCBF43926): different, deterministic
    CHECK(st::netcensus::Crc32Update(0, "123456789", 9) == 0xCBF43926u);
    const std::uint32_t one = ac::KeysCrc({"123456789"});
    CHECK(one != 0xCBF43926u);
    CHECK(one == st::netcensus::Crc32Update(0, "123456789\0", 10));
    // a split key list is not the joined one
    CHECK(ac::KeysCrc({"ab", "c"}) != ac::KeysCrc({"a", "bc"}));
    // the line
    char line[256];
    ac::FormatSummary(cg, line, sizeof(line));
    char want[256];
    std::snprintf(want, sizeof(want), "cargo 5 (held 2, no place 0), crc 0x%08X, duplicate keys 2", static_cast<unsigned>(cg.crc));
    CHECK(std::strcmp(line, want) == 0);
    ac::FormatSummary(carts, line, sizeof(line));
    std::snprintf(want, sizeof(want), "carts 3 (GUID 1, no place 1), crc 0x%08X, duplicate keys 0", static_cast<unsigned>(carts.crc));
    CHECK(std::strcmp(line, want) == 0);
    ac::FormatSummary(ac::Summarize({}, ac::Kind::bot), line, sizeof(line));
    CHECK(std::strcmp(line, "bots 0 (GUID 0, no place 0), crc 0x00000000, duplicate keys 0") == 0);
    CHECK(ac::FormatSummary(cg, nullptr, 0) == 0);
    char tiny[8];
    ac::FormatSummary(cg, tiny, sizeof(tiny));
    CHECK(std::strlen(tiny) == 7);
}

void TestHeading() {
    CHECK(ac::HeadingDeg(0.0f, 1.0f) == 0.0f);
    CHECK(std::fabs(ac::HeadingDeg(1.0f, 0.0f) - 90.0f) < 1e-3f);
    CHECK(std::fabs(ac::HeadingDeg(0.0f, -1.0f) - 180.0f) < 1e-3f);
    CHECK(ac::HeadingDeg(std::nanf(""), 1.0f) == 0.0f);
}

}  // namespace

int main() {
    TestKinds();
    TestKeys();
    TestSummary();
    TestHeading();
    std::printf("actor_census_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
