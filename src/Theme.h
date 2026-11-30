#pragma once

#include "Common.h"

namespace orbit {

enum class ThemeMode {
    System = 0,
    Light = 1,
    Dark = 2,
};

struct ThemeColors {
    bool dark = true;
    D2D1_COLOR_F clear{};
    D2D1_COLOR_F text{};
    D2D1_COLOR_F textDim{};
    D2D1_COLOR_F searchBg{};
    D2D1_COLOR_F hover{};
    D2D1_COLOR_F accent{};
    D2D1_COLOR_F panel{};
    D2D1_COLOR_F frame{};  // dış pencere stroke
    COLORREF acrylicTint = RGB(28, 32, 40);
    BYTE acrylicAlpha = 140;
    BYTE backdropAlpha = 90;
    COLORREF border = RGB(220, 230, 240);
    // Win32 diyalog / menü için GDI renkleri
    COLORREF gdiBg = RGB(252, 252, 255);
    COLORREF gdiText = RGB(20, 20, 25);
    COLORREF gdiEditBg = RGB(255, 255, 255);
    COLORREF gdiAccent = RGB(20, 97, 230);
};

class Theme {
public:
    static bool AppsUseDarkMode();
    static bool EffectiveDark();  // tercih + sistem
    static ThemeMode Mode();
    static void SetMode(ThemeMode mode);
    static ThemeColors Current();

    // Win10 1809+ / Win11: sistem menüleri Fluent + dark/light (eski OS'ta no-op)
    static void InitFluentApp();
    static void SyncPopupMenus();  // TrackPopupMenu öncesi
    static void ApplyToWindow(HWND hwnd);  // DWM dark + köşe
};

}  // namespace orbit
