#pragma once

#include "Common.h"
#include "Theme.h"

namespace orbit {

bool EnableGlassEffect(HWND hwnd, const ThemeColors& theme);
bool DisableGlassEffect(HWND hwnd);
bool EnableRoundedCorners(HWND hwnd);

}  // namespace orbit
