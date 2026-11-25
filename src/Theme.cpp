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
        // Düşük alfa → arkadaki acrylic blur görünsün
        t.clear = D2D1::ColorF(0.08f, 0.09f, 0.12f, 0.38f);
        t.text = D2D1::ColorF(1.f, 1.f, 1.f, 0.95f);
        t.textDim = D2D1::ColorF(1.f, 1.f, 1.f, 0.55f);
        t.searchBg = D2D1::ColorF(1.f, 1.f, 1.f, 0.16f);
        t.hover = D2D1::ColorF(1.f, 1.f, 1.f, 0.14f);
        t.accent = D2D1::ColorF(0.45f, 0.70f, 1.f, 1.f);
        t.panel = D2D1::ColorF(0.10f, 0.11f, 0.14f, 0.82f);
        t.acrylicTint = RGB(20, 22, 28);
        t.acrylicAlpha = 160;
        t.backdropAlpha = 110;
        t.border = RGB(255, 255, 255);
    } else {
        t.clear = D2D1::ColorF(0.98f, 0.98f, 1.f, 0.32f);
        t.text = D2D1::ColorF(0.08f, 0.09f, 0.12f, 0.95f);
        t.textDim = D2D1::ColorF(0.20f, 0.22f, 0.28f, 0.65f);
        t.searchBg = D2D1::ColorF(1.f, 1.f, 1.f, 0.35f);
        t.hover = D2D1::ColorF(1.f, 1.f, 1.f, 0.28f);
        t.accent = D2D1::ColorF(0.10f, 0.40f, 0.88f, 1.f);
        t.panel = D2D1::ColorF(1.f, 1.f, 1.f, 0.78f);
        t.acrylicTint = RGB(255, 255, 255);
        t.acrylicAlpha = 180;
        t.backdropAlpha = 80;
        t.border = RGB(255, 255, 255);
    }
    return t;
}

}  // namespace orbit
