#pragma once

#include "Config.h"

namespace orbit {

class HotCornerMonitor {
public:
    using TriggerFn = void (*)(void* ctx);

    void Configure(const HotCornerConfig& cfg);
    void SetCallback(TriggerFn fn, void* ctx);
    void Start(HWND messageHwnd, UINT timerId);
    void Stop(HWND messageHwnd, UINT timerId);
    // launcherVisible=true iken SS/kilit bloğu uygulanmaz — köşeyle kapatılabilsin
    void OnTimer(bool launcherVisible = false);
    void NotifyClosed();  // cooldown after LaunchPad closes

private:
    bool IsInCorner(POINT pt, const RECT& mon) const;

    HotCornerConfig cfg_{};
    TriggerFn callback_ = nullptr;
    void* ctx_ = nullptr;
    DWORD cornerEnterTick_ = 0;
    bool wasInCorner_ = false;
    DWORD cooldownUntil_ = 0;
};

}  // namespace orbit
