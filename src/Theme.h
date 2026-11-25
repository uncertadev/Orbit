#pragma once

#include "Common.h"

namespace orbit {

struct ThemeColors {
    bool dark = true;
    D2D1_COLOR_F clear{};
    D2D1_COLOR_F text{};
    D2D1_COLOR_F textDim{};
    D2D1_COLOR_F searchBg{};
    D2D1_COLOR_F hover{};
    D2D1_COLOR_F accent{};
    D2D1_COLOR_F panel{};
    COLORREF acrylicTint = RGB(28, 32, 40);
    BYTE acrylicAlpha = 140;
    BYTE backdropAlpha = 90;
    COLORREF border = RGB(220, 230, 240);
};

class Theme {
public:
    static bool AppsUseDarkMode();
    static ThemeColors Current();
};

}  // namespace orbit
