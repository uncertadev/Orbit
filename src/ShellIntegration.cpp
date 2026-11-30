#include "ShellIntegration.h"

#include <shellapi.h>

namespace orbit {
namespace {

bool WriteRegString(HKEY root, const wchar_t* subKey, const wchar_t* valueName, const std::wstring& data) {
    HKEY key = nullptr;
    DWORD disp = 0;
    if (RegCreateKeyExW(root, subKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, &disp) != ERROR_SUCCESS)
        return false;
    const LONG rc = RegSetValueExW(key, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()),
                                   static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

bool DeleteRegTree(HKEY root, const wchar_t* subKey) {
    return RegDeleteTreeW(root, subKey) == ERROR_SUCCESS || GetLastError() == ERROR_FILE_NOT_FOUND;
}

std::wstring QuotePath(const std::wstring& path) {
    return L"\"" + path + L"\"";
}

bool RegisterVerb(const wchar_t* shellKey, const std::wstring& exePath) {
    const std::wstring base = std::wstring(shellKey) + L"\\OrbitAdd";
    const std::wstring cmd = base + L"\\command";
    if (!WriteRegString(HKEY_CURRENT_USER, base.c_str(), nullptr, L"Orbit'e Ekle")) return false;
    if (!WriteRegString(HKEY_CURRENT_USER, base.c_str(), L"Icon", QuotePath(exePath) + L",0")) return false;
    if (!WriteRegString(HKEY_CURRENT_USER, base.c_str(), L"MuiVerb", L"Orbit'e Ekle")) return false;
    const std::wstring command = QuotePath(exePath) + L" --add \"%1\"";
    return WriteRegString(HKEY_CURRENT_USER, cmd.c_str(), nullptr, command);
}

}  // namespace

bool RegisterShellContextMenu(const std::wstring& exePath) {
    if (exePath.empty()) return false;
    // Dosyalar + klasörler
    if (!RegisterVerb(L"Software\\Classes\\*\\shell", exePath)) return false;
    if (!RegisterVerb(L"Software\\Classes\\Directory\\shell", exePath)) return false;
    // Klasör arka planı (boş alana sağ tık) — o anki klasör
    {
        const std::wstring base = L"Software\\Classes\\Directory\\Background\\shell\\OrbitAdd";
        const std::wstring cmd = base + L"\\command";
        if (!WriteRegString(HKEY_CURRENT_USER, base.c_str(), nullptr, L"Orbit'e Ekle")) return false;
        if (!WriteRegString(HKEY_CURRENT_USER, base.c_str(), L"Icon", QuotePath(exePath) + L",0")) return false;
        const std::wstring command = QuotePath(exePath) + L" --add \"%V\"";
        if (!WriteRegString(HKEY_CURRENT_USER, cmd.c_str(), nullptr, command)) return false;
    }
    return true;
}

bool UnregisterShellContextMenu() {
    DeleteRegTree(HKEY_CURRENT_USER, L"Software\\Classes\\*\\shell\\OrbitAdd");
    DeleteRegTree(HKEY_CURRENT_USER, L"Software\\Classes\\Directory\\shell\\OrbitAdd");
    DeleteRegTree(HKEY_CURRENT_USER, L"Software\\Classes\\Directory\\Background\\shell\\OrbitAdd");
    return true;
}

HWND FindOrbitWindow() { return FindWindowW(L"OrbitOverlayWindow", L"Orbit"); }

bool SendAddPathToOrbit(HWND hwnd, const std::wstring& path) {
    if (!hwnd || path.empty()) return false;
    COPYDATASTRUCT cds{};
    cds.dwData = kCopyDataAddPath;
    cds.cbData = static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t));
    cds.lpData = const_cast<wchar_t*>(path.c_str());
    return SendMessageW(hwnd, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds)) != 0;
}

CommandLineArgs ParseCommandLine(PWSTR /*cmdLine*/) {
    CommandLineArgs out;
    int argc = 0;
    // GetCommandLineW exe adını da içerir; wWinMain lpCmdLine içermez
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return out;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--register-shell" || a == L"/register-shell") {
            out.registerShell = true;
        } else if (a == L"--unregister-shell" || a == L"/unregister-shell") {
            out.unregisterShell = true;
        } else if (a == L"--reset-icons" || a == L"/reset-icons") {
            out.resetIcons = true;
        } else if (a == L"--add" || a == L"/add") {
            if (i + 1 < argc) out.addPaths.push_back(argv[++i]);
        } else if (a.rfind(L"--add=", 0) == 0) {
            out.addPaths.push_back(a.substr(6));
        } else if (!a.empty() && a[0] != L'-' && a[0] != L'/') {
            // Explorer bazen yalnızca yolu verir; yine de kabul et
            DWORD attr = GetFileAttributesW(a.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES) out.addPaths.push_back(a);
        }
    }
    LocalFree(argv);
    return out;
}

}  // namespace orbit
