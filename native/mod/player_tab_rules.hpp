// The F9 Player tab's Heal and time rows in a co-op session, the pure part (round 42 M8 G66; docs/debug-actions.md "The Player
// tab in a co-op session"). No game memory, no Windows: unit-tested in tests/player_tab_rules_tests.cpp. The game side is
// debug_actions.cpp (the handlers refuse, the snapshot carries the reason) and overlay/overlay_menu.cpp (the row is drawn
// disabled with the reason as its text).
//
// The debug menu is on by default in real sessions (launcher Debug page), so its Player rows reach the host's real save:
//   * Heal: Sam's health is what a save keeps. In a host-held save session (host_save=1) it runs only on a sandboxed save (the
//     guest's sandbox copy, the Local test, a hidden run); on the host's real save the row is off. Outside a host_save session
//     (solo, echo, the old own-save co-op) it stays as it was.
//   * Time of day and Freeze time: the world time is world state a save keeps: never on a real save (the rule these rows had
//     since round 30, any session). On the guest also off while weather sync applies the host's sky here (bt_weather=2 with
//     bt_sync 2: WX's level 2): her own clock change would fight the host's forecast rows. Round 48 (M14 G115): also off on the guest
//     while time sync follows the host's clock (time_sync=1 with bt_sync: bt_clock.cpp steps her clock to his; her own change would
//     be undone within seconds). Like the weather rule it is read from session.ini at boot (the reason shows even before the link).
//   * Teleport to partner: both games, any session (only the partner's position is needed).
#pragma once
#include <cstdint>

#include "dev_rules.hpp"

namespace st::ptabrules {

struct Session {
    int role = 0;                   // 0 solo / echo / none, 1 host, 2 guest
    bool host_save = false;         // the host-held save session (role 1 or 2 with host_save=1)
    bool saves_redirected = false;  // this game's saves are sandboxed (the hidden-run real-save override counts as real)
    int wx_level = 0;               // weather sync here (WeatherLevel): 2 = a sandboxed guest applies the host's forecast
    int time_level = 0;             // round 48 (M14 G115): time sync here (TimeLevel): 1 = a guest follows the host's clock
};

enum class Row : std::uint8_t { heal, time, teleport_to_partner };

inline constexpr const char* kHealRealReason =
    "off on the host's real save (a host_save session): heal only on a sandboxed save (the guest's copy, the Local test)";
inline constexpr const char* kTimeRealReason = devrules::kRealSaveReason;
inline constexpr const char* kTimeWeatherReason =
    "off on the guest while weather sync applies the host's sky (bt_weather=2): her time change would fight it";
inline constexpr const char* kTimeSyncReason =
    "off on the guest while time sync follows the host's clock (time_sync=1): her time change would be undone";

// The weather sync level from session.ini (bt_wx_rules.hpp WxLevel over the keys as bt_sync / bt_wx clamp them): 0 off, 1 sent
// and compared only, 2 the host's forecast applied on a sandboxed guest. A negative or NaN-like key is 0, a larger one 2.
inline int WeatherLevel(int bt_weather, int bt_sync) noexcept {
    if (bt_weather <= 0 || bt_sync <= 0) return 0;
    return bt_weather >= 2 && bt_sync >= 2 ? 2 : 1;
}

// Round 48 (M14 G115): the time sync level from session.ini (time_sync over bt_sync, which carries WXCLK): 1 on, else 0.
inline int TimeLevel(int time_sync, int bt_sync) noexcept { return time_sync >= 1 && bt_sync >= 1 ? 1 : 0; }

// Why the row is off in this session, or nullptr when it is available.
inline const char* Off(Row r, const Session& s) noexcept {
    switch (r) {
        case Row::heal:
            if (s.host_save && (s.role == 1 || s.role == 2) && !s.saves_redirected) return kHealRealReason;
            return nullptr;
        case Row::time:
            if (!s.saves_redirected) return kTimeRealReason;
            if (s.role == 2 && s.wx_level >= 2) return kTimeWeatherReason;
            if (s.role == 2 && s.time_level >= 1) return kTimeSyncReason;  // round 48 (M14 G115)
            return nullptr;
        case Row::teleport_to_partner: return nullptr;
    }
    return nullptr;
}

// The status line's word for a row: "allowed" or its reason.
inline const char* Text(Row r, const Session& s) noexcept {
    const char* why = Off(r, s);
    return why ? why : "allowed";
}

}  // namespace st::ptabrules
