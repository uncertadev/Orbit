#pragma once

#include "Common.h"
#include "Theme.h"

namespace orbit {

bool EnableGlassEffect(HWND hwnd, const ThemeColors& theme);
bool DisableGlassEffect(HWND hwnd);
bool EnableRoundedCorners(HWND hwnd);
// DWM ROUND uygular; özel region varsa temizler (blur ile uyum)
bool ApplyOuterCornerRadius(HWND hwnd, int radiusPx = static_cast<int>(kCornerWindow));
// Cam / DWM silüetini anında düşür (sanal masaüstü geçişi)
void ForceVanishWindow(HWND hwnd);
void PrepareWindowForShow(HWND hwnd);

}  // namespace orbit
