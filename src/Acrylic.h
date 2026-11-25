#pragma once

#include "Common.h"

namespace orbit {

bool EnableAcrylicBlur(HWND hwnd, BYTE alpha, COLORREF tintRgb);
bool DisableAcrylicBlur(HWND hwnd);

}  // namespace orbit
