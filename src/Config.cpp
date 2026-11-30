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
    return out;
}

std::wstring KeyToString(UINT vk) {
    if (vk == VK_SPACE) return L"SPACE";
    if (vk == VK_TAB) return L"TAB";
    if (vk == VK_RETURN) return L"ENTER";
    if (vk == VK_ESCAPE) return L"ESC";
    if (vk == VK_BACK) return L"BACK";
    if (vk == VK_DELETE) return L"DEL";
    if (vk == VK_INSERT) return L"INS";
    if (vk == VK_HOME) return L"HOME";
    if (vk == VK_END) return L"END";
    if (vk == VK_PRIOR) return L"PGUP";
    if (vk == VK_NEXT) return L"PGDN";
    if (vk == VK_LEFT) return L"LEFT";
    if (vk == VK_RIGHT) return L"RIGHT";
    if (vk == VK_UP) return L"UP";
    if (vk == VK_DOWN) return L"DOWN";
    if (vk >= L'A' && vk <= L'Z') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= L'0' && vk <= L'9') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return L"NUM" + std::to_wstring(vk - VK_NUMPAD0);

    const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (scan) {
        wchar_t name[64]{};
        if (GetKeyNameTextW(static_cast<LONG>(scan << 16), name, 64) > 0) return name;
    }
    wchar_t buf[16];
    swprintf_s(buf, L"0x%02X", vk);
    return buf;
}

void EnsureParentDir(const std::wstring& path) {
    auto pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return;
    CreateDirectoryW(path.substr(0, pos).c_str(), nullptr);
}

std::wstring DefaultConfigText() {
    return L"; Orbit yapılandırması\n"
           L"[spotlight]\n"
           L"modifiers=CTRL\n"
           L"key=SPACE\n\n"
           L"[hotcorner]\n"
           L"; corners=top-left,top-right,bottom-left,bottom-right (virgülle birden fazla)\n"
           L"corners=top-left\n"
           L"hotkey_enabled=0\n"
           L"hotkey_modifiers=CTRL+SHIFT\n"
           L"hotkey_key=SPACE\n"
           L"threshold_px=8\n"
           L"delay_ms=0\n"
           L"cooldown_ms=400\n\n"
           L"[ui]\n"
           L"; Yerleşim a×b (görünür hücreler); simge pencere boyutundan türetilir\n"
           L"columns=5\n"
           L"rows=3\n"
           L"; window_size=0..3 (küçük|orta|büyük|geniş) — tam ekran yok\n"
           L"window_size=2\n"
           L"; theme=system|light|dark\n"
           L"theme=system\n"
           L"; font= (boş = masaüstü simge fontu) | Segoe UI | Calibri | ...\n"
           L"font=\n"
           L"start_with_windows=0\n"
           L"show_tray_icon=1\n";
}

void WriteDefaultConfig(const std::wstring& dest) {
    WriteTextFileAtomic(dest, DefaultConfigText());
}

}  // namespace

unsigned Config::PositionToBit(HotCornerPosition c) {
    switch (c) {
    case HotCornerPosition::TopLeft: return HotCornerBit::TopLeft;
    case HotCornerPosition::TopRight: return HotCornerBit::TopRight;
    case HotCornerPosition::BottomLeft: return HotCornerBit::BottomLeft;
    case HotCornerPosition::BottomRight: return HotCornerBit::BottomRight;
    default: return HotCornerBit::None;
    }
}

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

unsigned Config::ParseCorners(const std::wstring& s) {
    auto lower = ToLower(Trim(s));
    if (lower.empty() || lower == L"off" || lower == L"none" || lower == L"kapali" || lower == L"kapalı")
        return HotCornerBit::None;
    unsigned bits = 0;
    std::wstring token;
    for (size_t i = 0; i <= lower.size(); ++i) {
        const wchar_t ch = (i < lower.size()) ? lower[i] : L',';
        if (ch == L',' || ch == L';' || ch == L'|' || ch == L'+') {
            token = Trim(token);
            if (!token.empty()) bits |= PositionToBit(ParseCorner(token));
            token.clear();
        } else {
            token.push_back(ch);
        }
    }
    return bits;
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

std::wstring Config::CornersToString(unsigned bits) {
    if (bits == 0) return L"off";
    std::wstring out;
    auto add = [&](unsigned bit, HotCornerPosition pos) {
        if (!(bits & bit)) return;
        if (!out.empty()) out += L",";
        out += CornerToString(pos);
    };
    add(HotCornerBit::TopLeft, HotCornerPosition::TopLeft);
    add(HotCornerBit::TopRight, HotCornerPosition::TopRight);
    add(HotCornerBit::BottomLeft, HotCornerPosition::BottomLeft);
    add(HotCornerBit::BottomRight, HotCornerPosition::BottomRight);
    return out.empty() ? L"off" : out;
}

std::wstring Config::CornerLabel(HotCornerPosition c) {
    switch (c) {
    case HotCornerPosition::TopLeft: return L"Sol Üst";
    case HotCornerPosition::TopRight: return L"Sağ Üst";
    case HotCornerPosition::BottomLeft: return L"Sol Alt";
    case HotCornerPosition::BottomRight: return L"Sağ Alt";
    default: return L"Kapalı";
    }
}

std::wstring Config::CornersLabel(unsigned bits) {
    if (bits == 0) return L"Kapalı";
    std::wstring out;
    auto add = [&](unsigned bit, HotCornerPosition pos) {
        if (!(bits & bit)) return;
        if (!out.empty()) out += L", ";
        out += CornerLabel(pos);
    };
    add(HotCornerBit::TopLeft, HotCornerPosition::TopLeft);
    add(HotCornerBit::TopRight, HotCornerPosition::TopRight);
    add(HotCornerBit::BottomLeft, HotCornerPosition::BottomLeft);
    add(HotCornerBit::BottomRight, HotCornerPosition::BottomRight);
    return out;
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

    std::wstring fileText;
    if (!ReadTextFileUtf8(cfg.configPath, fileText)) return cfg;

    std::wstringstream in(fileText);
    std::wstring section;
    std::wstring line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (!line.empty() && line[0] == L'\xFEFF') line.erase(0, 1);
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
            if (key == L"corners") cfg.hotCorner.corners = ParseCorners(val);
            else if (key == L"corner") cfg.hotCorner.corners = PositionToBit(ParseCorner(val));
            else if (key == L"hotkey_enabled" || key == L"use_hotkey")
                cfg.hotCorner.hotkeyEnabled = (val == L"1" || ToLower(val) == L"true" || ToLower(val) == L"yes");
            else if (key == L"hotkey_modifiers") cfg.hotCorner.hotkey.modifiers = ParseModifiers(val);
            else if (key == L"hotkey_key") cfg.hotCorner.hotkey.vk = ParseKey(val);
            else if (key == L"threshold_px" || key == L"threshold")
                cfg.hotCorner.thresholdPx = (std::max)(1, _wtoi(val.c_str()));
            else if (key == L"delay_ms") cfg.hotCorner.delayMs = (std::max)(0, _wtoi(val.c_str()));
            else if (key == L"cooldown_ms") cfg.hotCorner.cooldownMs = (std::max)(0, _wtoi(val.c_str()));
        } else if (section == L"ui") {
            if (key == L"columns") {
                int c = _wtoi(val.c_str());
                if (c < 3) c = 3;
                if (c > 10) c = 10;
                cfg.ui.columns = c;
            } else if (key == L"rows") {
                int r = _wtoi(val.c_str());
                if (r < 2) r = 2;
                if (r > 6) r = 6;
                cfg.ui.rows = r;
            } else if (key == L"layout") {
                // layout=5x3 veya 5×3
                auto lower = ToLower(val);
                for (auto& ch : lower) {
                    if (ch == L'×' || ch == L'X') ch = L'x';
                }
                auto xpos = lower.find(L'x');
                if (xpos != std::wstring::npos) {
                    int c = _wtoi(lower.substr(0, xpos).c_str());
                    int r = _wtoi(lower.substr(xpos + 1).c_str());
                    if (c >= 3 && c <= 10) cfg.ui.columns = c;
                    if (r >= 2 && r <= 6) cfg.ui.rows = r;
                }
            } else if (key == L"icon_size" || key == L"iconsize") {
                // Eski anahtar — yok say (simge pencere + grid'den)
            } else if (key == L"window_size" || key == L"windowsize" || key == L"panel_size") {
                auto lower = ToLower(val);
                int s = -1;
                if (lower == L"0" || lower == L"small" || lower == L"kucuk" || lower == L"küçük" ||
                    lower == L"compact" || lower == L"kompakt")
                    s = 0;
                else if (lower == L"1" || lower == L"medium" || lower == L"orta" || lower == L"normal")
                    s = 1;
                else if (lower == L"2" || lower == L"large" || lower == L"buyuk" || lower == L"büyük")
                    s = 2;
                else if (lower == L"3" || lower == L"xlarge" || lower == L"xl" || lower == L"genis" ||
                         lower == L"geniş" || lower == L"wide")
                    s = 3;
                else {
                    s = _wtoi(val.c_str());
                    if (s < 0) s = 0;
                    if (s > 3) s = 3;
                }
                cfg.ui.windowSize = s;
            } else if (key == L"theme" || key == L"color_mode" || key == L"colormode") {
                auto lower = ToLower(val);
                if (lower == L"light" || lower == L"acik" || lower == L"açık" || lower == L"1")
                    cfg.ui.theme = ThemeMode::Light;
                else if (lower == L"dark" || lower == L"koyu" || lower == L"2")
                    cfg.ui.theme = ThemeMode::Dark;
                else
                    cfg.ui.theme = ThemeMode::System;
            } else if (key == L"font" || key == L"font_family" || key == L"fontfamily") {
                if (val.empty() || ToLower(val) == L"system" || ToLower(val) == L"sistem" ||
                    ToLower(val) == L"default")
                    cfg.ui.fontFamily.clear();
                else
                    cfg.ui.fontFamily = val;
            } else if (key == L"start_with_windows" || key == L"startup" || key == L"autostart") {
                cfg.ui.startWithWindows =
                    (val == L"1" || ToLower(val) == L"true" || ToLower(val) == L"yes");
            } else if (key == L"show_tray_icon" || key == L"tray_icon" || key == L"tray") {
                cfg.ui.showTrayIcon =
                    !(val == L"0" || ToLower(val) == L"false" || ToLower(val) == L"no");
            }
        }
    }
    // Kayıt defteri gerçek durumu yansıtır
    cfg.ui.startWithWindows = IsStartWithWindows();
    return cfg;
}

bool Config::Save(const AppConfig& cfg) {
    EnsureParentDir(cfg.configPath);
    std::wstring body;
    body.reserve(512);
    body += L"; Orbit yapılandırması\n";
    body += L"[spotlight]\n";
    body += L"modifiers=" + ModifiersToString(cfg.spotlightHotkey.modifiers) + L"\n";
    body += L"key=" + KeyToString(cfg.spotlightHotkey.vk) + L"\n\n";
    body += L"[hotcorner]\n";
    body += L"corners=" + CornersToString(cfg.hotCorner.corners) + L"\n";
    body += L"hotkey_enabled=";
    body += (cfg.hotCorner.hotkeyEnabled ? L"1" : L"0");
    body += L"\n";
    body += L"hotkey_modifiers=" + ModifiersToString(cfg.hotCorner.hotkey.modifiers) + L"\n";
    body += L"hotkey_key=" + KeyToString(cfg.hotCorner.hotkey.vk) + L"\n";
    body += L"threshold_px=" + std::to_wstring(cfg.hotCorner.thresholdPx) + L"\n";
    body += L"delay_ms=" + std::to_wstring(cfg.hotCorner.delayMs) + L"\n";
    body += L"cooldown_ms=" + std::to_wstring(cfg.hotCorner.cooldownMs) + L"\n\n";
    body += L"[ui]\n";
    body += L"columns=" + std::to_wstring(cfg.ui.columns) + L"\n";
    body += L"rows=" + std::to_wstring(cfg.ui.rows) + L"\n";
    body += L"window_size=" + std::to_wstring(cfg.ui.windowSize) + L"\n";
    body += L"theme=";
    if (cfg.ui.theme == ThemeMode::Light)
        body += L"light";
    else if (cfg.ui.theme == ThemeMode::Dark)
        body += L"dark";
    else
        body += L"system";
    body += L"\n";
    body += L"font=" + cfg.ui.fontFamily + L"\n";
    body += L"start_with_windows=";
    body += (cfg.ui.startWithWindows ? L"1" : L"0");
    body += L"\n";
    body += L"show_tray_icon=";
    body += (cfg.ui.showTrayIcon ? L"1" : L"0");
    body += L"\n";
    const bool ok = WriteTextFileAtomic(cfg.configPath, body);
    SetStartWithWindows(cfg.ui.startWithWindows);
    return ok;
}

namespace {
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"Orbit";
}  // namespace

bool Config::IsStartWithWindows() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &key) != ERROR_SUCCESS) return false;
    wchar_t buf[MAX_PATH * 2]{};
    DWORD type = 0;
    DWORD size = sizeof(buf);
    const LONG rc = RegQueryValueExW(key, kRunValue, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && type == REG_SZ && buf[0] != L'\0';
}

bool Config::SetStartWithWindows(bool enable) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    LONG rc = ERROR_SUCCESS;
    if (enable) {
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring cmd = L"\"";
        cmd += exe;
        cmd += L"\"";
        rc = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(key, kRunValue);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

std::wstring Config::HotkeyLabel(const HotkeyConfig& hk) {
    const std::wstring mods = ModifiersToString(hk.modifiers);
    const std::wstring key = KeyToString(hk.vk);
    if (mods.empty()) return key;
    return mods + L"+" + key;
}

std::wstring Config::FontLabel(const std::wstring& family) {
    if (family.empty()) return L"Sistem";
    return family;
}

const wchar_t* Config::ResolveUiFont(const std::wstring& family, IDWriteFactory* factory) {
    (void)factory;
    if (!family.empty()) return family.c_str();
    return DesktopIconFont();
}

const wchar_t* Config::ResolveDisplayFont(const std::wstring& family, IDWriteFactory* factory) {
    (void)factory;
    if (!family.empty()) return family.c_str();
    return DesktopIconFont();
}

const wchar_t* Config::ResolveGdiFont(const std::wstring& family) {
    if (!family.empty()) return family.c_str();
    return DesktopIconFont();
}

}  // namespace orbit
