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
    if (upper.rfind(L"0X", 0) == 0 || (upper.size() > 0 && iswdigit(upper[0]))) {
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
    std::wstring dir = path.substr(0, pos);
    CreateDirectoryW(dir.c_str(), nullptr);
}

void ApplyDefaultFileIfMissing(const std::wstring& dest) {
    if (GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES) return;

    wchar_t module[MAX_PATH]{};
    GetModuleFileNameW(nullptr, module, MAX_PATH);
    std::wstring dir(module);
    auto slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir.resize(slash + 1);
    std::wstring src = dir + L"config.default.ini";

    EnsureParentDir(dest);
    CopyFileW(src.c_str(), dest.c_str(), TRUE);

    if (GetFileAttributesW(dest.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::wofstream out(dest);
        out << L"; Orbit yapılandırması\n[hotkey]\nmodifiers=CTRL\nkey=SPACE\n\n"
            << L"[ui]\ncolumns=7\nrows=4\nshow_all_monitors=0\n";
    }
}

}  // namespace

std::wstring Config::DefaultConfigPath() {
    wchar_t appdata[MAX_PATH]{};
    ExpandEnvironmentStringsW(L"%APPDATA%\\Orbit\\config.ini", appdata, MAX_PATH);
    return appdata;
}

AppConfig Config::Load() {
    AppConfig cfg;
    cfg.configPath = DefaultConfigPath();
    ApplyDefaultFileIfMissing(cfg.configPath);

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

        if (section == L"hotkey") {
            if (key == L"modifiers") cfg.hotkey.modifiers = ParseModifiers(val);
            else if (key == L"key") cfg.hotkey.vk = ParseKey(val);
        } else if (section == L"ui") {
            if (key == L"columns") cfg.ui.columns = (std::max)(3, _wtoi(val.c_str()));
            else if (key == L"rows") cfg.ui.rows = (std::max)(2, _wtoi(val.c_str()));
            else if (key == L"show_all_monitors") cfg.ui.showAllMonitors = (_wtoi(val.c_str()) != 0);
        }
    }
    return cfg;
}

bool Config::Save(const AppConfig& cfg) {
    EnsureParentDir(cfg.configPath);
    std::wofstream out(cfg.configPath);
    if (!out) return false;
    out << L"; Orbit yapılandırması\n"
        << L"[hotkey]\n"
        << L"modifiers=" << ModifiersToString(cfg.hotkey.modifiers) << L"\n"
        << L"key=" << KeyToString(cfg.hotkey.vk) << L"\n\n"
        << L"[ui]\n"
        << L"columns=" << cfg.ui.columns << L"\n"
        << L"rows=" << cfg.ui.rows << L"\n"
        << L"show_all_monitors=" << (cfg.ui.showAllMonitors ? 1 : 0) << L"\n";
    return true;
}

std::wstring Config::HotkeyLabel(const HotkeyConfig& hk) {
    return ModifiersToString(hk.modifiers) + L"+" + KeyToString(hk.vk);
}

}  // namespace orbit
