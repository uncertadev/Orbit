#pragma once

#include "Theme.h"

namespace orbit {

// DWM accent altındaki sistem/layered menü yerine: accent + TOPMOST özel menü.
// hostTopmost: Orbit paneli (cam açık kalır, yalnızca topmost geçici düşer).
// backdropTopmost: dim penceresi (varsa).
int RunOrbitPopup(HINSTANCE instance, HWND hostTopmost, HMENU menu, POINT screenPt, const ThemeColors& theme,
                  HWND backdropTopmost = nullptr);

}  // namespace orbit
