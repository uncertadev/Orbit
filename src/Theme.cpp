#include "Theme.h"

#include "Acrylic.h"

#include <dwmapi.h>

namespace orbit {
namespace {

enum PreferredAppMode {
    AppModeDefault = 0,
    AppModeAllowDark = 1,
    AppModeForceDark = 2,
    AppModeForceLight = 3,
};

using SetPreferredAppModeFn = int(WINAPI*)(int);
using AllowDarkModeForAppFn = BOOL(WINAPI*)(BOOL);
using AllowDarkModeForWindowFn = BOOL(WINAPI*)(HWND, BOOL);
using FlushMenuThemesFn = void(WINAPI*)();
using RefreshImmersiveColorPolicyStateFn = void(WINAPI*)();
using RtlGetNtVersionNumbersFn = void(WINAPI*)(LPDWORD, LPDWORD, LPDWORD);

struct FluentApis {
    bool ready = false;
    DWORD build = 0;
    SetPreferredAppModeFn setPreferredAppMode = nullptr;
    AllowDarkModeForAppFn allowDarkModeForApp = nullptr;
    AllowDarkModeForWindowFn allowDarkModeForWindow = nullptr;
    FlushMenuThemesFn flushMenuThemes = nullptr;
    RefreshImmersiveColorPolicyStateFn refreshPolicy = nullptr;
};

FluentApis& Apis() {
    static FluentApis a;
    static bool tried = false;
    if (tried) return a;
    tried = true;

    auto rtl = reinterpret_cast<RtlGetNtVersionNumbersFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetNtVersionNumbers"));
    DWORD major = 0, minor = 0, build = 0;
    if (rtl) {
        rtl(&major, &minor, &build);
        build &= ~0xF0000000u;
    }
    a.build = build;
    if (major < 10 || build < 17763) return a;  // 1809 öncesi destek yok

    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return a;

    a.allowDarkModeForWindow =
        reinterpret_cast<AllowDarkModeForWindowFn>(GetProcAddress(ux, MAKEINTRESOURCEA(133)));
    a.flushMenuThemes = reinterpret_cast<FlushMenuThemesFn>(GetProcAddress(ux, MAKEINTRESOURCEA(136)));
    a.refreshPolicy =
        reinterpret_cast<RefreshImmersiveColorPolicyStateFn>(GetProcAddress(ux, MAKEINTRESOURCEA(104)));

    auto ord135 = GetProcAddress(ux, MAKEINTRESOURCEA(135));
    if (build < 18362) {
        a.allowDarkModeForApp = reinterpret_cast<AllowDarkModeForAppFn>(ord135);
    } else {
        a.setPreferredAppMode = reinterpret_cast<SetPreferredAppModeFn>(ord135);
    }
    a.ready = (a.setPreferredAppMode || a.allowDarkModeForApp);
    return a;
}

ThemeMode g_themeMode = ThemeMode::System;

}  // namespace

bool Theme::AppsUseDarkMode() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_READ,
                      &key) != ERROR_SUCCESS) {
        return true;
    }
    DWORD value = 1;
    DWORD size = sizeof(value);
    DWORD type = 0;
    if (RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size) !=
        ERROR_SUCCESS) {
        value = 1;
    }
    RegCloseKey(key);
    return value == 0;
}

ThemeMode Theme::Mode() { return g_themeMode; }

void Theme::SetMode(ThemeMode mode) {
    g_themeMode = mode;
    InitFluentApp();
}

bool Theme::EffectiveDark() {
    if (g_themeMode == ThemeMode::Dark) return true;
    if (g_themeMode == ThemeMode::Light) return false;
    return AppsUseDarkMode();
}

ThemeColors Theme::Current() {
    ThemeColors t;
    t.dark = EffectiveDark();
    if (t.dark) {
        // Daha koyu cam (neredeyse siyah tint)
        t.clear = D2D1::ColorF(0.f, 0.f, 0.f, 0.26f);
        t.text = D2D1::ColorF(1.f, 1.f, 1.f, 0.96f);
        t.textDim = D2D1::ColorF(1.f, 1.f, 1.f, 0.55f);
        t.searchBg = D2D1::ColorF(1.f, 1.f, 1.f, 0.08f);
        t.hover = D2D1::ColorF(1.f, 1.f, 1.f, 0.10f);
        t.accent = D2D1::ColorF(0.45f, 0.72f, 1.f, 1.f);
        t.panel = D2D1::ColorF(0.05f, 0.055f, 0.07f, 0.90f);
        t.frame = D2D1::ColorF(1.f, 1.f, 1.f, 0.28f);
        t.acrylicTint = RGB(0, 0, 0);
        t.acrylicAlpha = 52;
        t.backdropAlpha = 1;
        t.border = RGB(255, 255, 255);
        t.gdiBg = RGB(18, 18, 20);
        t.gdiText = RGB(240, 240, 245);
        t.gdiEditBg = RGB(28, 28, 32);
        t.gdiAccent = RGB(76, 194, 255);
    } else {
        // Sıcak krem cam — biraz daha şeffaf
        t.clear = D2D1::ColorF(0.96f, 0.94f, 0.90f, 0.05f);
        t.text = D2D1::ColorF(0.20f, 0.18f, 0.16f, 0.96f);
        t.textDim = D2D1::ColorF(0.42f, 0.38f, 0.34f, 0.78f);
        t.searchBg = D2D1::ColorF(1.f, 0.99f, 0.97f, 0.22f);
        t.hover = D2D1::ColorF(1.f, 0.98f, 0.95f, 0.18f);
        t.accent = D2D1::ColorF(0.42f, 0.58f, 0.82f, 1.f);
        t.panel = D2D1::ColorF(0.97f, 0.95f, 0.91f, 0.65f);
        t.frame = D2D1::ColorF(0.22f, 0.20f, 0.18f, 0.28f);
        t.acrylicTint = RGB(245, 240, 232);
        t.acrylicAlpha = 28;
        t.backdropAlpha = 1;
        t.border = RGB(255, 252, 246);
        t.gdiBg = RGB(245, 240, 232);
        t.gdiText = RGB(51, 46, 42);
        t.gdiEditBg = RGB(255, 252, 248);
        t.gdiAccent = RGB(90, 130, 190);
    }
    return t;
}

void Theme::InitFluentApp() {
    auto& a = Apis();
    if (!a.ready) return;
    const bool dark = EffectiveDark();
    if (a.setPreferredAppMode) {
        if (g_themeMode == ThemeMode::System)
            a.setPreferredAppMode(AppModeAllowDark);
        else
            a.setPreferredAppMode(dark ? AppModeForceDark : AppModeForceLight);
    } else if (a.allowDarkModeForApp) {
        a.allowDarkModeForApp(TRUE);
    }
    if (a.refreshPolicy) a.refreshPolicy();
    if (a.flushMenuThemes) a.flushMenuThemes();
}

void Theme::SyncPopupMenus() {
    InitFluentApp();  // tema değişmiş olabilir
}

void Theme::ApplyToWindow(HWND hwnd) {
    if (!hwnd) return;
    EnableRoundedCorners(hwnd);
    const bool dark = EffectiveDark();
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
    BOOL d = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &d, sizeof(d));

    auto& a = Apis();
    if (a.allowDarkModeForWindow) a.allowDarkModeForWindow(hwnd, dark ? TRUE : FALSE);
}

}  // namespace orbit
