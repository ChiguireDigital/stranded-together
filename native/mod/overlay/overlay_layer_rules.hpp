// GitHub issue #4 (Intel Arc B580, v1.0.1): the game's GPU device was removed the moment the overlay drew its first frame
// (4 of 4 runs: "[overlay] first frame drawn" then "device lost (hr=0x887A0005)", then the game's crash report at
// ds.exe+0x18F7D85). That PC ran OptiScaler (a dxgi.dll proxy in the game folder, OptiPatcher.asi) with its XeSS / FSR
// frame-generation libraries loaded: a layer that wraps the game's swapchain and presents frames of its own. Drawing into
// such a swapchain's back buffer on a queue the layer does not expect is not safe, so the overlay does not draw while one
// is loaded (session.ini overlay_layers=1 draws anyway). Pure rules, unit-tested (tests/overlay_tests.cpp).
#pragma once
#include <cwchar>

namespace st::overlay::layers {

// Module names (case-insensitive) that ship only with a swapchain-wrapping upscaler / frame-generation layer. The game's own
// XeSS (libxess.dll, igxess.dll, XeFX*.dll) and DLSS (nvngx_dlss.dll) upscalers are NOT here: they render inside the game's
// frame and do not touch its swapchain.
inline const wchar_t* const kFrameGenModules[] = {
    L"libxess_fg.dll",                          // XeSS frame generation (OptiScaler)
    L"libxell.dll",                             // XeLL, shipped with XeSS FG
    L"amd_fidelityfx_framegeneration_dx12.dll", // FSR 3.1 / 4 frame generation (OptiScaler)
    L"ffx_frameinterpolation_x64.dll",          // FSR 3.0 frame interpolation
    L"dlssg_to_fsr3_amd_is_better.dll",         // the DLSS-G to FSR 3 bridge (Nukem's mod)
    L"nvngx_dlssg.dll",                         // DLSS frame generation (DS DC has none of its own)
    L"optiscaler.dll",
    L"optiscaler.asi",
    L"optipatcher.asi",
};

// Names a swapchain proxy takes in the game folder (OptiScaler, ReShade, Special K, ...). One of these loaded from outside
// the Windows folder is a proxy; it is treated as a swapchain-wrapping layer only with OptiScaler's ini beside it (ReShade
// and friends draw their own overlays and coexist with ours).
inline const wchar_t* const kProxyNames[] = {
    L"dxgi.dll", L"d3d12.dll", L"d3d11.dll", L"winmm.dll", L"version.dll", L"dbghelp.dll", L"wininet.dll", L"winhttp.dll",
};

inline bool NameIs(const wchar_t* name, const wchar_t* want) noexcept { return name && _wcsicmp(name, want) == 0; }

inline bool IsFrameGenModule(const wchar_t* name) noexcept {
    for (const wchar_t* m : kFrameGenModules)
        if (NameIs(name, m)) return true;
    return false;
}

inline bool IsProxyName(const wchar_t* name) noexcept {
    for (const wchar_t* m : kProxyNames)
        if (NameIs(name, m)) return true;
    return false;
}

enum class Kind { none, frame_gen, optiscaler_proxy, other_proxy };

// One module of the process: its file name, whether it is under the Windows folder, whether OptiScaler.ini sits beside it,
// and whether it is this mod (our own winhttp.dll proxy).
inline Kind Classify(const wchar_t* name, bool system, bool optiscaler_ini_beside, bool ours) noexcept {
    if (ours || system || !name) return Kind::none;
    if (IsFrameGenModule(name)) return Kind::frame_gen;
    if (IsProxyName(name)) return optiscaler_ini_beside ? Kind::optiscaler_proxy : Kind::other_proxy;
    return Kind::none;
}

// Whether the overlay must not draw: a frame-generation module or OptiScaler's proxy, unless overlay_layers=1.
inline bool BlocksDrawing(Kind k, bool force_draw) noexcept {
    return !force_draw && (k == Kind::frame_gen || k == Kind::optiscaler_proxy);
}

}  // namespace st::overlay::layers
