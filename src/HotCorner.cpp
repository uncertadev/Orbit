#include "HotCorner.h"

#include "SessionAware.h"

namespace orbit {

void HotCornerMonitor::Configure(const HotCornerConfig& cfg) {
    cfg_ = cfg;
}

void HotCornerMonitor::SetCallback(TriggerFn fn, void* ctx) {
    callback_ = fn;
    ctx_ = ctx;
}

void HotCornerMonitor::Start(HWND hwnd, UINT timerId) {
    if (!cfg_.AnyCorner()) return;
    SetTimer(hwnd, timerId, 16, nullptr);
}

void HotCornerMonitor::Stop(HWND hwnd, UINT timerId) {
    KillTimer(hwnd, timerId);
}

void HotCornerMonitor::NotifyClosed() {
    cooldownUntil_ = GetTickCount() + static_cast<DWORD>(cfg_.cooldownMs);
    wasInCorner_ = true;
    cornerEnterTick_ = 0;
}

bool HotCornerMonitor::IsInCorner(POINT pt, const RECT& mon) const {
    if (!cfg_.AnyCorner()) return false;
    const int t = cfg_.thresholdPx;
    const bool left = pt.x <= mon.left + t;
    const bool right = pt.x >= mon.right - 1 - t;
    const bool top = pt.y <= mon.top + t;
    const bool bottom = pt.y >= mon.bottom - 1 - t;

    if (cfg_.Has(HotCornerBit::TopLeft) && left && top) return true;
    if (cfg_.Has(HotCornerBit::TopRight) && right && top) return true;
    if (cfg_.Has(HotCornerBit::BottomLeft) && left && bottom) return true;
    if (cfg_.Has(HotCornerBit::BottomRight) && right && bottom) return true;
    return false;
}

void HotCornerMonitor::OnTimer(bool launcherVisible) {
    if (!cfg_.AnyCorner() || !callback_) return;

    // Kapalıyken SS/kilit/tam ekran: imleç (0,0) sol üstü tetiklemesin.
    // Açıkken bloklama — köşeye tekrar gelince kapanabilsin.
    if (!launcherVisible && SessionAware::ShouldBlock()) {
        wasInCorner_ = true;
        cornerEnterTick_ = 0;
        return;
    }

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
    if (wasInCorner_ && cornerEnterTick_ == 0) return;

    if (cornerEnterTick_ == 0) cornerEnterTick_ = now;

    if (now - cornerEnterTick_ >= static_cast<DWORD>(cfg_.delayMs)) {
        wasInCorner_ = true;
        cornerEnterTick_ = 0;
        cooldownUntil_ = now + static_cast<DWORD>(cfg_.cooldownMs);
        callback_(ctx_);
    }
}

}  // namespace orbit
