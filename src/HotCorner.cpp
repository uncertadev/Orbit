#include "HotCorner.h"

namespace orbit {

void HotCornerMonitor::Configure(const HotCornerConfig& cfg) {
    cfg_ = cfg;
}

void HotCornerMonitor::SetCallback(TriggerFn fn, void* ctx) {
    callback_ = fn;
    ctx_ = ctx;
}

void HotCornerMonitor::Start(HWND hwnd, UINT timerId) {
    if (cfg_.corner == HotCornerPosition::Disabled) return;
    SetTimer(hwnd, timerId, 16, nullptr);  // ~60 Hz
}

void HotCornerMonitor::Stop(HWND hwnd, UINT timerId) {
    KillTimer(hwnd, timerId);
}

void HotCornerMonitor::NotifyClosed() {
    cooldownUntil_ = GetTickCount() + static_cast<DWORD>(cfg_.cooldownMs);
    wasInCorner_ = true;  // require leaving corner before retrigger
    cornerEnterTick_ = 0;
}

bool HotCornerMonitor::IsInCorner(POINT pt, const RECT& mon) const {
    const int t = cfg_.thresholdPx;
    const bool left = pt.x <= mon.left + t;
    const bool right = pt.x >= mon.right - 1 - t;
    const bool top = pt.y <= mon.top + t;
    const bool bottom = pt.y >= mon.bottom - 1 - t;

    switch (cfg_.corner) {
    case HotCornerPosition::TopLeft: return left && top;
    case HotCornerPosition::TopRight: return right && top;
    case HotCornerPosition::BottomLeft: return left && bottom;
    case HotCornerPosition::BottomRight: return right && bottom;
    default: return false;
    }
}

void HotCornerMonitor::OnTimer() {
    if (cfg_.corner == HotCornerPosition::Disabled || !callback_) return;

    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);

    const bool inCorner = IsInCorner(pt, mi.rcMonitor);
    const DWORD now = GetTickCount();

    if (!inCorner) {
        wasInCorner_ = false;
        cornerEnterTick_ = 0;
        return;
    }

    if (now < cooldownUntil_) return;
    if (wasInCorner_ && cornerEnterTick_ == 0) {
        // Still in corner from previous trigger — wait until leave
        return;
    }

    if (cornerEnterTick_ == 0) cornerEnterTick_ = now;

    if (now - cornerEnterTick_ >= static_cast<DWORD>(cfg_.delayMs)) {
        wasInCorner_ = true;
        cornerEnterTick_ = 0;
        cooldownUntil_ = now + static_cast<DWORD>(cfg_.cooldownMs);
        callback_(ctx_);
    }
}

}  // namespace orbit
