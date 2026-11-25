#pragma once

#include "Common.h"

namespace orbit {

// Cam / frosted glass: Win11 system backdrop + acrylic blur
bool EnableGlassEffect(HWND hwnd);
bool DisableGlassEffect(HWND hwnd);
bool EnableRoundedCorners(HWND hwnd);

}  // namespace orbit
