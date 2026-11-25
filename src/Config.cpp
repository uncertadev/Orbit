#include "Config.h"

#include <fstream>
#include <sstream>

namespace orbit {
namespace {

std::wstring Trim(std::wstring s) {
    auto notSpace = [](wchar_t c) { return !iswspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

UINT ParseModifiers(const std::wstring& s) {
    UINT m = 0;
    auto lower = ToLower(s);
    if (lower.find(L"ctrl") != std::wstring::npos || lower.find(L"control") != std::wstring::npos) m |= MOD_CONTROL;
    if (lower.find(L"alt") != std::wstring::npos) m |= MOD_ALT;
    if (lower.find(L"shift") != std::wstring::npos) m |= MOD_SHIFT;
    if (lower.find(L"win") != std::wstring::npos) m |= MOD_WIN;
    if (m == 0) m = MOD_CONTROL;
    return m;
}

UINT ParseKey(const std::wstring& s) {
    auto t = Trim(s);
    auto upper = t;
    std::transform(upper.begin(), upper.end(), upper.begin(), ::towupper);

    if (upper == L"SPACE" || upper == L"SPC") return VK_SPACE;
    if (upper.size() == 1 && upper[0] >= L'A' && upper[0] <= L'Z') return static_cast<UINT>(upper[0]);
    if (upper.size() >= 2 && upper[0] == L'F') {
        int n = _wtoi(upper.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + (n - 1);
    }
    if (upper.rfind(L"0X", 0) == 0 || (!upper.empty() && iswdigit(upper[0]))) {
        return static_cast<UINT>(wcstoul(upper.c_str(), nullptr, 0));
    }
    return VK_SPACE;
}

std::wstring ModifiersToString(UINT m) {
    std::wstring out;
    auto add = [&](const wchar_t* part) {
        if (!out.empty()) out += L"+";
        out += part;
    };
    if (m & MOD_CONTROL) add(L"CTRL");
    if (m & MOD_ALT) add(L"ALT");
    if (m & MOD_SHIFT) add(L"SHIFT");
    if (m & MOD_WIN) add(L"WIN");
    if (out.empty()) out = L"CTRL";
    return out;
}

std::wstring KeyToString(UINT vk) {
    if (vk == VK_SPACE) return L"SPACE";
    if (vk >= L'A' && vk <= L'Z') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    wchar_t buf[16];
    swprintf_s(buf, L"0x%02X", vk);
    return buf;
}

void EnsureParentDir(const std::wstring& path) {
    auto pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return;
    CreateDirectoryW(path.substr(0, pos).c_str(), nullptr);
}

void WriteDefaultConfig(const std::wstring& dest) {
    EnsureParentDir(dest);
    std::wofstream out(dest);
    out << L"; Orbit yapılandırması\n"
        << L"[spotlight]\n"
        << L"modifiers=CTRL\n"
        << L"key=SPACE\n\n"
        << L"[hotcorner]\n"
        << L"; top-left | top-right | bottom-left | bottom-right | off\n"
        << L"corner=top-left\n"
        << L"threshold_px=8\n"
        << L"delay_ms=0\n"
        << L"cooldown_ms=400\n\n"
        << L"[ui]\n"
        << L"columns=5\n"
        << L"rows=3\n"
        << L"icon_size=72\n";
}

}  // namespace

HotCornerPosition Config::ParseCorner(const std::wstring& s) {
    auto lower = ToLower(Trim(s));
    if (lower == L"top-left" || lower == L"topleft" || lower == L"tl" || lower == L"sol-ust" || lower == L"solüst")
        return HotCornerPosition::TopLeft;
    if (lower == L"top-right" || lower == L"topright" || lower == L"tr" || lower == L"sag-ust" || lower == L"sağ-üst")
        return HotCornerPosition::TopRight;
    if (lower == L"bottom-left" || lower == L"bottomleft" || lower == L"bl" || lower == L"sol-alt")
        return HotCornerPosition::BottomLeft;
    if (lower == L"bottom-right" || lower == L"bottomright" || lower == L"br" || lower == L"sag-alt" || lower == L"sağ-alt")
        return HotCornerPosition::BottomRight;
    if (lower == L"off" || lower == L"disabled" || lower == L"none" || lower == L"kapali" || lower == L"kapalı")
        return HotCornerPosition::Disabled;
    return HotCornerPosition::TopLeft;
}

std::wstring Config::CornerToString(HotCornerPosition c) {
    switch (c) {
    case HotCornerPosition::TopLeft: return L"top-left";
    case HotCornerPosition::TopRight: return L"top-right";
    case HotCornerPosition::BottomLeft: return L"bottom-left";
    case HotCornerPosition::BottomRight: return L"bottom-right";
    default: return L"off";
    }
}

std::wstring Config::CornerLabel(HotCornerPosition c) {
    switch (c) {
    case HotCornerPosition::TopLeft: return L"Sol üst";
    case HotCornerPosition::TopRight: return L"Sağ üst";
    case HotCornerPosition::BottomLeft: return L"Sol alt";
    case HotCornerPosition::BottomRight: return L"Sağ alt";
    default: return L"Kapalı";
    }
}

std::wstring Config::DefaultConfigPath() {
    wchar_t appdata[MAX_PATH]{};
    ExpandEnvironmentStringsW(L"%APPDATA%\\Orbit\\config.ini", appdata, MAX_PATH);
    return appdata;
}

AppConfig Config::Load() {
    AppConfig cfg;
    cfg.configPath = DefaultConfigPath();
    if (GetFileAttributesW(cfg.configPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        WriteDefaultConfig(cfg.configPath);
        // Also copy beside exe if present
        wchar_t module[MAX_PATH]{};
        GetModuleFileNameW(nullptr, module, MAX_PATH);
        std::wstring dir(module);
        auto slash = dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            CopyFileW((dir.substr(0, slash + 1) + L"config.default.ini").c_str(), cfg.configPath.c_str(), TRUE);
        }
    }

    std::wifstream in(cfg.configPath);
    if (!in) return cfg;

    std::wstring section;
    std::wstring line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        if (line.front() == L'[' && line.back() == L']') {
            section = ToLower(line.substr(1, line.size() - 2));
            continue;
        }
        auto eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        auto key = ToLower(Trim(line.substr(0, eq)));
        auto val = Trim(line.substr(eq + 1));

        if (section == L"spotlight" || section == L"hotkey") {
            if (key == L"modifiers") cfg.spotlightHotkey.modifiers = ParseModifiers(val);
            else if (key == L"key") cfg.spotlightHotkey.vk = ParseKey(val);
        } else if (section == L"hotcorner") {
            if (key == L"corner") cfg.hotCorner.corner = ParseCorner(val);
            else if (key == L"threshold_px" || key == L"threshold") cfg.hotCorner.thresholdPx = (std::max)(1, _wtoi(val.c_str()));
            else if (key == L"delay_ms") cfg.hotCorner.delayMs = (std::max)(0, _wtoi(val.c_str()));
            else if (key == L"cooldown_ms") cfg.hotCorner.cooldownMs = (std::max)(0, _wtoi(val.c_str()));
        } else if (section == L"ui") {
            if (key == L"columns") cfg.ui.columns = (std::max)(3, _wtoi(val.c_str()));
            else if (key == L"rows") cfg.ui.rows = (std::max)(2, _wtoi(val.c_str()));
            else if (key == L"icon_size" || key == L"iconsize") {
                int s = _wtoi(val.c_str());
                if (s < 48) s = 48;
                if (s > 128) s = 128;
                cfg.ui.iconSize = s;
            }
        }
    }
    return cfg;
}

bool Config::Save(const AppConfig& cfg) {
    EnsureParentDir(cfg.configPath);
    std::wofstream out(cfg.configPath);
    if (!out) return false;
    out << L"; Orbit yapılandırması\n"
        << L"[spotlight]\n"
        << L"modifiers=" << ModifiersToString(cfg.spotlightHotkey.modifiers) << L"\n"
        << L"key=" << KeyToString(cfg.spotlightHotkey.vk) << L"\n\n"
        << L"[hotcorner]\n"
        << L"corner=" << CornerToString(cfg.hotCorner.corner) << L"\n"
        << L"threshold_px=" << cfg.hotCorner.thresholdPx << L"\n"
        << L"delay_ms=" << cfg.hotCorner.delayMs << L"\n"
        << L"cooldown_ms=" << cfg.hotCorner.cooldownMs << L"\n\n"
        << L"[ui]\n"
        << L"columns=" << cfg.ui.columns << L"\n"
        << L"rows=" << cfg.ui.rows << L"\n"
        << L"icon_size=" << cfg.ui.iconSize << L"\n";
    return true;
}

std::wstring Config::HotkeyLabel(const HotkeyConfig& hk) {
    return ModifiersToString(hk.modifiers) + L"+" + KeyToString(hk.vk);
}

}  // namespace orbit
