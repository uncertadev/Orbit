#include "Acrylic.h"

#include <dwmapi.h>

namespace orbit {
namespace {

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_DONOTROUND 1
#define DWMWCP_ROUND 2
#define DWMWCP_ROUNDSMALL 3
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef DWMSBT_TRANSIENTWINDOW
#define DWMSBT_AUTO 0
#define DWMSBT_NONE 1
#define DWMSBT_MAINWINDOW 2
#define DWMSBT_TRANSIENTWINDOW 3
#define DWMSBT_TABBEDWINDOW 4
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_COLOR_NONE
#define DWMWA_COLOR_NONE 0xFFFFFFFE
#endif

enum ACCENT_STATE {
    ACCENT_DISABLED = 0,
    ACCENT_ENABLE_GRADIENT = 1,
    ACCENT_ENABLE_TRANSPARENTGRADIENT = 2,
    ACCENT_ENABLE_BLURBEHIND = 3,
    ACCENT_ENABLE_ACRYLICBLURBEHIND = 4,
    ACCENT_ENABLE_HOSTBACKDROP = 5,
};

struct ACCENT_POLICY {
    ACCENT_STATE AccentState;
    DWORD AccentFlags;
    DWORD GradientColor;
    DWORD AnimationId;
};

enum WINDOWCOMPOSITIONATTRIB {
    WCA_ACCENT_POLICY = 19
};

struct WINDOWCOMPOSITIONATTRIBDATA {
    WINDOWCOMPOSITIONATTRIB Attrib;
    PVOID pvData;
    SIZE_T cbData;
};

using SetWindowCompositionAttributeFn = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

SetWindowCompositionAttributeFn GetSetWindowCompositionAttribute() {
    static auto fn = reinterpret_cast<SetWindowCompositionAttributeFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    return fn;
}

bool ApplyAccent(HWND hwnd, ACCENT_STATE state, BYTE alpha, COLORREF tintRgb) {
    auto fn = GetSetWindowCompositionAttribute();
    if (!fn) return false;

    DWORD color = (static_cast<DWORD>(alpha) << 24) |
                  (GetRValue(tintRgb) << 0) |
                  (GetGValue(tintRgb) << 8) |
                  (GetBValue(tintRgb) << 16);

    ACCENT_POLICY policy{};
    policy.AccentState = state;
    policy.AccentFlags = 2;
    policy.GradientColor = color;

    WINDOWCOMPOSITIONATTRIBDATA data{};
    data.Attrib = WCA_ACCENT_POLICY;
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    return fn(hwnd, &data) == TRUE;
}

}  // namespace

bool EnableRoundedCorners(HWND hwnd) {
    int pref = DWMWCP_ROUND;
    return SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref)));
}

bool EnableGlassEffect(HWND hwnd) {
    EnableRoundedCorners(hwnd);

    COLORREF border = RGB(220, 230, 240);
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));

    // Acrylic blur behind — HWND/D2D ile güvenilir cam hissi
    // (SYSTEMBACKDROP + D2D bazen boş panel gibi görünür)
    if (ApplyAccent(hwnd, ACCENT_ENABLE_ACRYLICBLURBEHIND, 140, RGB(28, 32, 40))) return true;
    if (ApplyAccent(hwnd, ACCENT_ENABLE_BLURBEHIND, 160, RGB(24, 28, 36))) return true;

    int backdrop = DWMSBT_TRANSIENTWINDOW;
    return SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop)));
}

bool DisableGlassEffect(HWND hwnd) {
    int backdrop = DWMSBT_NONE;
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    return ApplyAccent(hwnd, ACCENT_DISABLED, 0, RGB(0, 0, 0));
}

}  // namespace orbit
