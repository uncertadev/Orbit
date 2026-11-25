#include "Theme.h"

namespace orbit {

bool Theme::AppsUseDarkMode() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &key) != ERROR_SUCCESS) {
        return true;
    }
    DWORD value = 1;
    DWORD size = sizeof(value);
    DWORD type = 0;
    // 1 = light, 0 = dark
    if (RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size) != ERROR_SUCCESS) {
        value = 1;
    }
    RegCloseKey(key);
    return value == 0;
}

ThemeColors Theme::Current() {
    ThemeColors t;
    t.dark = AppsUseDarkMode();
    if (t.dark) {
        t.clear = D2D1::ColorF(0.10f, 0.12f, 0.16f, 0.70f);
        t.text = D2D1::ColorF(1.f, 1.f, 1.f, 0.95f);
        t.textDim = D2D1::ColorF(1.f, 1.f, 1.f, 0.48f);
        t.searchBg = D2D1::ColorF(1.f, 1.f, 1.f, 0.14f);
        t.hover = D2D1::ColorF(1.f, 1.f, 1.f, 0.16f);
        t.accent = D2D1::ColorF(0.35f, 0.62f, 1.f, 1.f);
        t.panel = D2D1::ColorF(0.12f, 0.13f, 0.16f, 0.92f);
        t.acrylicTint = RGB(28, 32, 40);
        t.acrylicAlpha = 140;
        t.backdropAlpha = 100;
        t.border = RGB(200, 210, 220);
    } else {
        t.clear = D2D1::ColorF(0.96f, 0.97f, 0.99f, 0.78f);
        t.text = D2D1::ColorF(0.08f, 0.09f, 0.12f, 0.95f);
        t.textDim = D2D1::ColorF(0.15f, 0.16f, 0.2f, 0.55f);
        t.searchBg = D2D1::ColorF(0.f, 0.f, 0.f, 0.08f);
        t.hover = D2D1::ColorF(0.f, 0.f, 0.f, 0.08f);
        t.accent = D2D1::ColorF(0.12f, 0.42f, 0.9f, 1.f);
        t.panel = D2D1::ColorF(1.f, 1.f, 1.f, 0.94f);
        t.acrylicTint = RGB(245, 247, 252);
        t.acrylicAlpha = 150;
        t.backdropAlpha = 70;
        t.border = RGB(160, 170, 185);
    }
    return t;
}

}  // namespace orbit
