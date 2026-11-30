#pragma once

#include "Common.h"
#include "Theme.h"

namespace orbit {

namespace HotCornerBit {
inline constexpr unsigned None = 0;
inline constexpr unsigned TopLeft = 1u << 0;
inline constexpr unsigned TopRight = 1u << 1;
inline constexpr unsigned BottomLeft = 1u << 2;
inline constexpr unsigned BottomRight = 1u << 3;
inline constexpr unsigned All = TopLeft | TopRight | BottomLeft | BottomRight;
}  // namespace HotCornerBit

// Eski tek-değer API (ini uyumu / etiket)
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
    unsigned corners = HotCornerBit::TopLeft;  // birden fazla köşe
    bool hotkeyEnabled = false;                // isteğe bağlı tuş
    HotkeyConfig hotkey{MOD_CONTROL | MOD_SHIFT, VK_SPACE};
    int thresholdPx = 8;
    int delayMs = 0;
    int cooldownMs = 400;

    bool AnyCorner() const { return corners != 0; }
    bool Has(unsigned bit) const { return (corners & bit) != 0; }
    void Toggle(unsigned bit) { corners ^= bit; }
};

struct UiConfig {
    int columns = 5;     // görünür sütun (yerleşim a×b, max 10)
    int rows = 3;        // görünür satır (max 6)
    int windowSize = 2;  // 0=Küçük … 3=Geniş (asla tam ekran); simge bundan türetilir
    ThemeMode theme = ThemeMode::System;
    std::wstring fontFamily;  // boş = masaüstü simge fontu (Sistem); dolu = Özel
    bool startWithWindows = false;
    bool showTrayIcon = true;
};

struct AppConfig {
    HotkeyConfig spotlightHotkey;  // Spotlight
    HotCornerConfig hotCorner;     // LaunchPad köşe + opsiyonel tuş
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
    static std::wstring CornersLabel(unsigned bits);
    static HotCornerPosition ParseCorner(const std::wstring& s);
    static unsigned ParseCorners(const std::wstring& s);
    static std::wstring CornerToString(HotCornerPosition c);
    static std::wstring CornersToString(unsigned bits);
    static unsigned PositionToBit(HotCornerPosition c);
    static std::wstring FontLabel(const std::wstring& family);  // Sistem | yüz adı
    // boş family → masaüstü simge fontu
    static const wchar_t* ResolveUiFont(const std::wstring& family, IDWriteFactory* factory = nullptr);
    static const wchar_t* ResolveDisplayFont(const std::wstring& family, IDWriteFactory* factory = nullptr);
    static const wchar_t* ResolveGdiFont(const std::wstring& family);
    static bool IsStartWithWindows();
    static bool SetStartWithWindows(bool enable);
};

}  // namespace orbit
