#include "Acrylic.h"

namespace orbit {
namespace {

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

    // GradientColor is ABGR
    DWORD color = (static_cast<DWORD>(alpha) << 24) |
                  (GetRValue(tintRgb) << 0) |
                  (GetGValue(tintRgb) << 8) |
                  (GetBValue(tintRgb) << 16);

    ACCENT_POLICY policy{};
    policy.AccentState = state;
    policy.AccentFlags = 2;  // draw all borders
    policy.GradientColor = color;

    WINDOWCOMPOSITIONATTRIBDATA data{};
    data.Attrib = WCA_ACCENT_POLICY;
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    return fn(hwnd, &data) == TRUE;
}

}  // namespace

bool EnableAcrylicBlur(HWND hwnd, BYTE alpha, COLORREF tintRgb) {
    // Prefer acrylic; fall back to classic blur.
    if (ApplyAccent(hwnd, ACCENT_ENABLE_ACRYLICBLURBEHIND, alpha, tintRgb)) return true;
    return ApplyAccent(hwnd, ACCENT_ENABLE_BLURBEHIND, alpha, tintRgb);
}

bool DisableAcrylicBlur(HWND hwnd) {
    return ApplyAccent(hwnd, ACCENT_DISABLED, 0, RGB(0, 0, 0));
}

}  // namespace orbit
