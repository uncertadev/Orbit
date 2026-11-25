#pragma once

#include "Common.h"

namespace orbit {

struct HotkeyConfig {
    UINT modifiers = MOD_CONTROL;
    UINT vk = VK_SPACE;
};

struct UiConfig {
    int columns = 7;
    int rows = 4;
    bool showAllMonitors = false;
};

struct AppConfig {
    HotkeyConfig hotkey;
    UiConfig ui;
    std::wstring configPath;
};

class Config {
public:
    static AppConfig Load();
    static std::wstring DefaultConfigPath();
    static bool Save(const AppConfig& cfg);
    static std::wstring HotkeyLabel(const HotkeyConfig& hk);
};

}  // namespace orbit
