#pragma once

#include "Common.h"

namespace orbit {

enum class HotCornerPosition {
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    Disabled
};

struct HotkeyConfig {
    UINT modifiers = MOD_CONTROL;
    UINT vk = VK_SPACE;
};

struct HotCornerConfig {
    HotCornerPosition corner = HotCornerPosition::TopLeft;
    int thresholdPx = 8;
    int delayMs = 0;       // anında aç
    int cooldownMs = 400;
};

struct UiConfig {
    int columns = 5;
    int rows = 3;
    int iconSize = 72;  // 48–128
};

struct AppConfig {
    HotkeyConfig spotlightHotkey;  // Spotlight (Ctrl+Space)
    HotCornerConfig hotCorner;     // LaunchPad
    UiConfig ui;
    std::wstring configPath;
};

class Config {
public:
    static AppConfig Load();
    static std::wstring DefaultConfigPath();
    static bool Save(const AppConfig& cfg);
    static std::wstring HotkeyLabel(const HotkeyConfig& hk);
    static std::wstring CornerLabel(HotCornerPosition c);
    static HotCornerPosition ParseCorner(const std::wstring& s);
    static std::wstring CornerToString(HotCornerPosition c);
};

}  // namespace orbit
