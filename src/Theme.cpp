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
        t.clear = D2D1::ColorF(0.06f, 0.07f, 0.09f, 0.14f);
        t.text = D2D1::ColorF(1.f, 1.f, 1.f, 0.96f);
        t.textDim = D2D1::ColorF(1.f, 1.f, 1.f, 0.58f);
        t.searchBg = D2D1::ColorF(1.f, 1.f, 1.f, 0.12f);
        t.hover = D2D1::ColorF(1.f, 1.f, 1.f, 0.12f);
        t.accent = D2D1::ColorF(0.45f, 0.72f, 1.f, 1.f);
        t.panel = D2D1::ColorF(0.08f, 0.09f, 0.11f, 0.55f);
        t.acrylicTint = RGB(16, 18, 22);
        t.acrylicAlpha = 90;   // düşük = daha şeffaf cam
        t.backdropAlpha = 1;   // dim yok — sadece tık yakalayıcı
        t.border = RGB(255, 255, 255);
    } else {
        t.clear = D2D1::ColorF(1.f, 1.f, 1.f, 0.12f);
        t.text = D2D1::ColorF(0.08f, 0.09f, 0.12f, 0.96f);
        t.textDim = D2D1::ColorF(0.18f, 0.20f, 0.26f, 0.70f);
        t.searchBg = D2D1::ColorF(1.f, 1.f, 1.f, 0.28f);
        t.hover = D2D1::ColorF(1.f, 1.f, 1.f, 0.22f);
        t.accent = D2D1::ColorF(0.08f, 0.38f, 0.90f, 1.f);
        t.panel = D2D1::ColorF(1.f, 1.f, 1.f, 0.48f);
        t.acrylicTint = RGB(255, 255, 255);
        t.acrylicAlpha = 100;
        t.backdropAlpha = 1;
        t.border = RGB(255, 255, 255);
    }
    return t;
}

}  // namespace orbit
