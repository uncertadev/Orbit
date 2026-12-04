#include "Acrylic.h"

#include <dwmapi.h>

namespace orbit {
namespace {

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_DONOTROUND
#define DWMWCP_DONOTROUND 1
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
#ifndef DWMWA_COLOR_NONE
#define DWMWA_COLOR_NONE 0xFFFFFFFE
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
    ACCENT_ENABLE_GRADIENT = 1,
    ACCENT_ENABLE_TRANSPARENTGRADIENT = 2,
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

bool ApplyAccent(HWND hwnd, ACCENT_STATE state, BYTE alpha, COLORREF tintRgb, DWORD accentFlags = 0) {
    static auto fn = reinterpret_cast<SetWindowCompositionAttributeFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!fn) return false;

    DWORD color = (static_cast<DWORD>(alpha) << 24) | (GetRValue(tintRgb)) | (GetGValue(tintRgb) << 8) |
                  (GetBValue(tintRgb) << 16);

    ACCENT_POLICY policy{};
    policy.AccentState = state;
    policy.AccentFlags = accentFlags;
    policy.GradientColor = color;

    WINDOWCOMPOSITIONATTRIBDATA data{};
    data.Attrib = 19;
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    return fn(hwnd, &data) == TRUE;
}

}  // namespace

bool EnableRoundedCorners(HWND hwnd) {
    // Cam blur yalnızca DWM ROUND ile temiz kırpılır (özel 20px region → kare sızıntı)
    int pref = DWMWCP_ROUND;
    return SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref)));
}

bool ApplyOuterCornerRadius(HWND hwnd, int /*radiusPx*/) {
    if (!hwnd) return false;
    SetWindowRgn(hwnd, nullptr, TRUE);
    DWM_BLURBEHIND bb{};
    bb.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
    bb.fEnable = FALSE;
    bb.hRgnBlur = nullptr;
    DwmEnableBlurBehindWindow(hwnd, &bb);
    return EnableRoundedCorners(hwnd);
}

bool EnableGlassEffect(HWND hwnd, const ThemeColors& theme) {
    ApplyOuterCornerRadius(hwnd);
    Theme::ApplyToWindow(hwnd);

    BOOL dark = theme.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    COLORREF borderNone = static_cast<COLORREF>(DWMWA_COLOR_NONE);
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &borderNone, sizeof(borderNone));

    int backdropNone = DWMSBT_NONE;
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdropNone, sizeof(backdropNone));

    // Blurbehind hafif; acrylic (4) daha agresif — tercih etme. Tint alpha blur’u maskeler.
    if (ApplyAccent(hwnd, ACCENT_ENABLE_BLURBEHIND, theme.acrylicAlpha, theme.acrylicTint, 0)) return true;
    if (ApplyAccent(hwnd, ACCENT_ENABLE_TRANSPARENTGRADIENT, theme.acrylicAlpha, theme.acrylicTint, 0)) return true;
    return ApplyAccent(hwnd, ACCENT_ENABLE_GRADIENT, theme.acrylicAlpha, theme.acrylicTint, 0);
}

bool DisableGlassEffect(HWND hwnd) {
    int backdrop = DWMSBT_NONE;
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    DWM_BLURBEHIND bb{};
    bb.dwFlags = DWM_BB_ENABLE;
    bb.fEnable = FALSE;
    DwmEnableBlurBehindWindow(hwnd, &bb);
    SetWindowRgn(hwnd, nullptr, TRUE);
    return ApplyAccent(hwnd, ACCENT_DISABLED, 0, RGB(0, 0, 0));
}

#ifndef DWMWA_CLOAK
#define DWMWA_CLOAK 13
#endif
#ifndef DWMWA_TRANSITIONS_FORCEDISABLED
#define DWMWA_TRANSITIONS_FORCEDISABLED 3
#endif

void ForceVanishWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    BOOL noTransition = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &noTransition, sizeof(noTransition));
    DisableGlassEffect(hwnd);
    BOOL cloak = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_LAYERED) SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
    if (HRGN rgn = CreateRectRgn(0, 0, 0, 0)) SetWindowRgn(hwnd, rgn, TRUE);
    SetWindowPos(hwnd, HWND_BOTTOM, -32000, -32000, 1, 1,
                 SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    ShowWindow(hwnd, SW_HIDE);
}

void PrepareWindowForShow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    BOOL cloak = FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
    BOOL noTransition = FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &noTransition, sizeof(noTransition));
    SetWindowRgn(hwnd, nullptr, TRUE);
}

}  // namespace orbit
