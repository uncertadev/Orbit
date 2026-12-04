#pragma once

#include "Common.h"

namespace orbit {

namespace SessionAware {
bool ShouldBlock();

bool StartDesktopSwitchWatch(HWND notifyHwnd, UINT msg);
void StopDesktopSwitchWatch();

// UI açılınca: mevcut masaüstü GUID’ini sabitle + pencereleri o VD’ye bağla
void PinDesktopSentinel();
void BindWindowToCurrentDesktop(HWND hwnd);
// Bilinçli gizlemeden önce: cloak olayını VD geçişi sanmasın
void ClearBoundWindows();

// true → sanal masaüstü değişti (veya bağlı pencere cloaked)
bool IsDesktopSentinelCloaked();
}

}  // namespace orbit
