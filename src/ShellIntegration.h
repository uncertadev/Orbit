#pragma once

#include "Common.h"

#include <vector>

namespace orbit {

// Explorer sağ tık: "Orbit'e Ekle" (HKCU — yönetici gerekmez)
// Installer: Orbit.exe --register-shell  /  --unregister-shell
bool RegisterShellContextMenu(const std::wstring& exePath);
bool UnregisterShellContextMenu();

// WM_COPYDATA dwData — çalışan örneğe yol ilet
inline constexpr ULONG_PTR kCopyDataAddPath = 0x4F524241u;  // 'ORBA'

HWND FindOrbitWindow();
bool SendAddPathToOrbit(HWND hwnd, const std::wstring& path);

struct CommandLineArgs {
    std::vector<std::wstring> addPaths;
    bool registerShell = false;
    bool unregisterShell = false;
    bool resetIcons = false;
};

CommandLineArgs ParseCommandLine(PWSTR cmdLine);

}  // namespace orbit
