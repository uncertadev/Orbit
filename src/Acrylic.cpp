#include "Acrylic.h"

#include <dwmapi.h>

namespace orbit {
namespace {

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef DWMSBT_TRANSIENTWINDOW
#define DWMSBT_NONE 1
#define DWMSBT_TRANSIENTWINDOW 3
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

enum ACCENT_STATE {
    ACCENT_DISABLED = 0,
    ACCENT_ENABLE_BLURBEHIND = 3,
    ACCENT_ENABLE_ACRYLICBLURBEHIND = 4,
};

struct ACCENT_POLICY {
    ACCENT_STATE AccentState;
    DWORD AccentFlags;
    DWORD GradientColor;
    DWORD AnimationId;
};

struct WINDOWCOMPOSITIONATTRIBDATA {
    DWORD Attrib;
    PVOID pvData;
    SIZE_T cbData;
};

using SetWindowCompositionAttributeFn = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

bool ApplyAccent(HWND hwnd, ACCENT_STATE state, BYTE alpha, COLORREF tintRgb) {
    static auto fn = reinterpret_cast<SetWindowCompositionAttributeFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!fn) return false;

    DWORD color = (static_cast<DWORD>(alpha) << 24) | (GetRValue(tintRgb)) | (GetGValue(tintRgb) << 8) |
                  (GetBValue(tintRgb) << 16);

    ACCENT_POLICY policy{};
    policy.AccentState = state;
    policy.AccentFlags = 2;
    policy.GradientColor = color;

    WINDOWCOMPOSITIONATTRIBDATA data{};
    data.Attrib = 19;  // WCA_ACCENT_POLICY
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    return fn(hwnd, &data) == TRUE;
}

}  // namespace

bool EnableRoundedCorners(HWND hwnd) {
    int pref = DWMWCP_ROUND;
    return SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref)));
}

bool EnableGlassEffect(HWND hwnd, const ThemeColors& theme) {
    EnableRoundedCorners(hwnd);

    BOOL dark = theme.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    // Tek ince kenar — D2D ile ikinci çizgi çizmiyoruz
#ifndef DWMWA_COLOR_NONE
#define DWMWA_COLOR_NONE 0xFFFFFFFE
#endif
    COLORREF border = theme.dark ? RGB(255, 255, 255) : RGB(255, 255, 255);
    // Çok hafif; çift çizgi olmasın diye AccentFlags=0
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));

    // AccentFlags=0 → acrylic border çizmesin; düşük alpha = daha şeffaf cam
    auto applyNoBorder = [&](ACCENT_STATE state, BYTE alpha, COLORREF tint) {
        static auto fn = reinterpret_cast<SetWindowCompositionAttributeFn>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
        if (!fn) return false;
        DWORD color = (static_cast<DWORD>(alpha) << 24) | (GetRValue(tint)) | (GetGValue(tint) << 8) |
                      (GetBValue(tint) << 16);
        ACCENT_POLICY policy{};
        policy.AccentState = state;
        policy.AccentFlags = 0;
        policy.GradientColor = color;
        WINDOWCOMPOSITIONATTRIBDATA data{19, &policy, sizeof(policy)};
        return fn(hwnd, &data) == TRUE;
    };

    // Önce blur (daha şeffaf), sonra acrylic
    if (applyNoBorder(ACCENT_ENABLE_ACRYLICBLURBEHIND, theme.acrylicAlpha, theme.acrylicTint)) return true;
    if (applyNoBorder(ACCENT_ENABLE_BLURBEHIND, static_cast<BYTE>((std::min)(255, theme.acrylicAlpha + 20)),
                      theme.acrylicTint))
        return true;

    int backdrop = DWMSBT_TRANSIENTWINDOW;
    return SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop)));
}

bool DisableGlassEffect(HWND hwnd) {
    int backdrop = DWMSBT_NONE;
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    return ApplyAccent(hwnd, ACCENT_DISABLED, 0, RGB(0, 0, 0));
}

}  // namespace orbit
