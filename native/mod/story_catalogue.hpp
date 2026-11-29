// The story catalogue (docs/dev-tools.md "Story jump tools"): the game's cutscenes (SequenceResource GUIDs), the demo
// scenes a world can hold (Scene GUIDs) and the movies of ds/movies/movie_list (MovieResource GUIDs), with their Order No.
// and episode. Generated into story_catalogue.inc by tools/re/gen_story_catalogue.py from tools/testenv/cutscenes.txt,
// demo-scenes.txt and movies.txt (names and ids only). Rows are 0-based: story_cut / story_movie pick by row.
// GUIDs are the raw 16 bytes as the game holds them (scene_rules GuidText prints them as the lists' text).
#pragma once
#include <cstdint>
#include <cstring>

namespace st::storycat {

struct CutRow {
    const char* name;  // cs02_s00100 (or cs65_s00100/c100 for a sub-cut)
    std::uint8_t guid[16];
    const char* orders;   // "4" / "4,5" / "" unknown
    const char* episode;  // "2" / "11-12" / ""
};
struct DemoRow {
    const char* name;  // the demo sequence (cs01_s00300)
    int order;
    const char* episode;
    int area;  // the world it lives in (-1 unknown)
    const char* play_name;  // the network's play fact (ldfn_00060_Cs02S00850_play; "" none)
    int play_persistent;    // 1: the play fact is saved (ldfp_): story_cut puts its value back
    std::uint8_t guid[16];  // the Scene ObjectUUID (all zero: not in the data)
    std::uint8_t net[16];   // the root SequenceNetworkResource ObjectUUID (all zero: the scene has none; runtime: resource +8)
    // The Global BooleanFact the root's wait loop reads (all zero: none): the AutoStart network waits in its Wait_Sequence
    // loop until the mission sets it true (BooleanFact ObjectUUID, fact +8).
    std::uint8_t play[16];
};
struct MovieRow {
    const char* name;  // the MovieFile (sq_cs02_s00400)
    std::uint8_t guid[16];
    const char* orders;
    const char* episode;
};

#define ST_CUT(n, o, e, ...) {n, {__VA_ARGS__}, o, e},
inline constexpr CutRow kCuts[] = {
#include "story_catalogue.inc"
};
#undef ST_CUT
#define ST_DEMO(n, o, e, a, pn, pp, ...) {n, o, e, a, pn, pp, __VA_ARGS__},
inline constexpr DemoRow kDemos[] = {
#include "story_catalogue.inc"
};
#undef ST_DEMO
#define ST_MOVIE(n, o, e, ...) {n, {__VA_ARGS__}, o, e},
inline constexpr MovieRow kMovies[] = {
#include "story_catalogue.inc"
};
#undef ST_MOVIE

inline constexpr int kCutCount = static_cast<int>(sizeof(kCuts) / sizeof(kCuts[0]));
inline constexpr int kDemoCount = static_cast<int>(sizeof(kDemos) / sizeof(kDemos[0]));
inline constexpr int kMovieCount = static_cast<int>(sizeof(kMovies) / sizeof(kMovies[0]));

inline bool GuidZero(const std::uint8_t* g) noexcept {
    for (int i = 0; i < 16; ++i)
        if (g[i]) return false;
    return true;
}
template <class Row, int N>
inline int FindRow(const Row (&rows)[N], const std::uint8_t* guid) noexcept {
    if (!guid || GuidZero(guid)) return -1;
    for (int i = 0; i < N; ++i)
        if (std::memcmp(rows[i].guid, guid, 16) == 0) return i;
    return -1;
}
// The row of a GUID, -1 when it is not in the list.
inline int FindCut(const std::uint8_t* guid) noexcept { return FindRow(kCuts, guid); }
inline int FindDemo(const std::uint8_t* guid) noexcept { return FindRow(kDemos, guid); }
inline int FindMovie(const std::uint8_t* guid) noexcept { return FindRow(kMovies, guid); }
// Round 33 S3 (the cut follow's binding): the demo-scene row whose root SequenceNetwork is `net`, -1 none. `play` non-zero
// (a play fact start): only a row whose play fact it is.
inline int FindDemoNet(const std::uint8_t* net, const std::uint8_t* play) noexcept {
    if (!net || GuidZero(net)) return -1;
    const bool fact = play && !GuidZero(play);
    for (int i = 0; i < kDemoCount; ++i)
        if (std::memcmp(kDemos[i].net, net, 16) == 0 && (!fact || std::memcmp(kDemos[i].play, play, 16) == 0)) return i;
    return -1;
}
// A cutscene's name from its root SequenceResource GUID (scene_sync's probe and CUT lines), nullptr when unknown.
inline const char* CutName(const std::uint8_t* guid) noexcept {
    const int i = FindCut(guid);
    return i >= 0 ? kCuts[i].name : nullptr;
}
inline const CutRow* Cut(int row) noexcept { return row >= 0 && row < kCutCount ? &kCuts[row] : nullptr; }
inline const DemoRow* Demo(int row) noexcept { return row >= 0 && row < kDemoCount ? &kDemos[row] : nullptr; }
inline const MovieRow* Movie(int row) noexcept { return row >= 0 && row < kMovieCount ? &kMovies[row] : nullptr; }
// The row of a name (the page's filter, scenarios by name), -1 when unknown.
template <class Row, int N>
inline int FindName(const Row (&rows)[N], const char* name) noexcept {
    if (!name) return -1;
    for (int i = 0; i < N; ++i)
        if (std::strcmp(rows[i].name, name) == 0) return i;
    return -1;
}

}  // namespace st::storycat
