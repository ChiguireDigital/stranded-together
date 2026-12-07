// The mod's words by the game's language, the subtitle prefix and the tag's fonts (native/mod/loc_rules.hpp; round 48 M14 G124).
#include <cstdio>
#include <cstring>

#include "loc_rules.hpp"

using namespace st;
using namespace st::loc;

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

void TestTable() {
    // every translation keeps the English line's conversions, in order
    for (int i = 0; i < kMsgCount; ++i) {
        const Msg m = static_cast<Msg>(i);
        const char* en = Text(m, kEnglish);
        const char* ja = Text(m, kJapanese);
        CHECK(en && en[0]);
        CHECK(ja && ja[0]);
        char a[16], b[16];
        Conversions(en, a, sizeof(a));
        Conversions(ja, b, sizeof(b));
        if (std::strcmp(a, b) != 0) std::printf("  message %d: '%s' vs '%s'\n", i, a, b);
        CHECK(std::strcmp(a, b) == 0);
        // other languages read English
        CHECK(Text(m, kFrench) == en);
        CHECK(Text(m, kChineseSimplified) == en);
        CHECK(Text(m, 99) == en);
        CHECK(Text(m, -1) == en);
    }
    char c[8];
    Conversions("%s waits %d s (100%%) %.1f", c, sizeof(c));
    CHECK(std::strcmp(c, "sdf") == 0);
    CHECK(std::strcmp(LangName(kJapanese), "Japanese") == 0);
    CHECK(std::strcmp(LangName(77), "?") == 0);
    CHECK(ParseNoticeLanguage("auto", 5) == -1);
    CHECK(ParseNoticeLanguage("", 5) == -1);
    CHECK(ParseNoticeLanguage("ja", 5) == kJapanese);
    CHECK(ParseNoticeLanguage("japanese", 5) == kJapanese);
    CHECK(ParseNoticeLanguage("en", 5) == kEnglish);
    CHECK(ParseNoticeLanguage("klingon", 5) == 5);
    CHECK(ParseNoticeLanguage(nullptr, 5) == 5);
    // the current language: English until set; nonsense reads English
    CHECK(CurrentLang() == kEnglish);
    SetLang(kJapanese);
    CHECK(CurrentLang() == kJapanese);
    CHECK(std::strcmp(Text(Msg::room), Text(Msg::room, kJapanese)) == 0);
    SetLang(0);
    CHECK(CurrentLang() == kEnglish);
    SetLang(400);
    CHECK(CurrentLang() == kEnglish);
}

void TestNoticesStayEnglish() {
    // the notices' English output is what it was before the table (the rules' own tests check the rest)
    SetLang(kEnglish);
    char out[160];
    std::snprintf(out, sizeof(out), Text(Msg::room), "Bob");
    CHECK(std::strcmp(out, "Bob is in the private room") == 0);
    SetLang(kJapanese);
    std::snprintf(out, sizeof(out), Text(Msg::room), "Bob");
    CHECK(std::strstr(out, "Bob") == out && std::strcmp(out, "Bob is in the private room") != 0);
    SetLang(kEnglish);
}

void TestEncode() {
    std::uint8_t b[64];
    std::size_t n = EncodeLocText("Bob", b, sizeof(b));
    CHECK(n == 3 && std::memcmp(b, "Bob", 3) == 0);
    // a kana name: UTF-8 as it is (the game's text bytes are UTF-8)
    n = EncodeLocText("\xE3\x83\x86\xE3\x82\xB9", b, sizeof(b));  // テス
    CHECK(n == 6 && std::memcmp(b, "\xE3\x83\x86\xE3\x82\xB9", 6) == 0);
    n = EncodeLocText("Ren\xC3\xA9", b, sizeof(b));
    CHECK(n == 5 && b[3] == 0xC3 && b[4] == 0xA9);
    // controls and invalid bytes dropped, outside the BMP kept
    n = EncodeLocText("a\x01\tb\xFF" "c\xF0\x9F\x98\x80", b, sizeof(b));
    CHECK(n == 7 && std::memcmp(b, "abc\xF0\x9F\x98\x80", 7) == 0);
    n = EncodeLocText("a\xC2\x85" "b", b, sizeof(b));  // a C1 control
    CHECK(n == 2 && std::memcmp(b, "ab", 2) == 0);
    // never cuts a character
    n = EncodeLocText("a\xE3\x83\x86", b, 3);
    CHECK(n == 1);
    CHECK(EncodeLocText(nullptr, b, sizeof(b)) == 0);
    // cut at a boundary
    const std::uint8_t t[] = {'a', 0xE3, 0x83, 0x86, 'b'};
    CHECK(CutLocText(t, 5, 5) == 5);
    CHECK(CutLocText(t, 5, 3) == 1);
    CHECK(CutLocText(t, 5, 4) == 4);
    CHECK(CutLocText(t, 3, 10) == 1);  // a sequence cut short by the input
    const std::uint8_t z[] = {'a', 0, 'b'};
    CHECK(CutLocText(z, 3, 3) == 1);  // stops at a 0 byte
}

void TestPrefix() {
    const std::uint8_t line[] = {'H', 'e', 'y', ' ', 0xE3, 0x83, 0x86};
    std::uint8_t out[64];
    std::size_t n = PrefixLocText("Bob", line, sizeof(line), out, sizeof(out));
    const std::uint8_t want[] = {'B', 'o', 'b', ':', ' ', 'H', 'e', 'y', ' ', 0xE3, 0x83, 0x86};
    CHECK(n == sizeof(want) && std::memcmp(out, want, n) == 0);
    // no name: the line alone
    n = PrefixLocText("", line, sizeof(line), out, sizeof(out));
    CHECK(n == sizeof(line) && std::memcmp(out, line, n) == 0);
    n = PrefixLocText(nullptr, line, sizeof(line), out, sizeof(out));
    CHECK(n == sizeof(line));
    // cut: never past cap, never inside a character
    for (std::size_t cap = 0; cap <= sizeof(want) + 2; ++cap) {
        n = PrefixLocText("Bob", line, sizeof(line), out, cap);
        CHECK(n <= cap);
        CHECK(CutLocText(out, n, n) == n);
    }
    n = PrefixLocText("Bob", line, sizeof(line), out, 10);
    CHECK(n == 9);  // "Bob: Hey " (the kana does not fit)
    // a CJK name before the line
    n = PrefixLocText("\xE3\x83\x86", line, sizeof(line), out, sizeof(out));
    CHECK(n == 3 + 2 + sizeof(line) && out[0] == 0xE3 && out[3] == ':');
}

void TestFonts() {
    CHECK(FontsFor("Bob") == 0);
    CHECK(FontsFor("Ren\xC3\xA9") == 0);
    CHECK(FontsFor("\xE3\x83\x86\xE3\x82\xB9\xE3\x83\x88") == kFontJp);                      // テスト
    CHECK(FontsFor("\xE5\xB0\x8F") == (kFontJp | kFontSc | kFontTc));                         // 小
    CHECK(FontsFor("\xEA\xB9\x80") == kFontKr);                                               // 김
    CHECK(FontsFor("\xD8\xB9") == kFontAr);                                                   // ع
    CHECK(FontsFor("a\xE3\x83\x86\xEA\xB9\x80") == (kFontJp | kFontKr));
    CHECK(FontsFor(nullptr) == 0);
    for (unsigned bit = 1; bit <= kFontAr; bit <<= 1) {
        CHECK(FontPath(bit) && std::strstr(FontPath(bit), "interface/fonts/ds/") == FontPath(bit));
        CHECK(std::strcmp(FontLabel(bit), "?") != 0);
    }
    CHECK(FontPath(3) == nullptr && FontPath(0) == nullptr);
}
}  // namespace

int main() {
    TestTable();
    TestNoticesStayEnglish();
    TestEncode();
    TestPrefix();
    TestFonts();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
