#include "AppLibrary.h"
#include "Config.h"
#include "DesktopLabel.h"
#include "OverlayWindow.h"
#include "ShellIntegration.h"
#include "Theme.h"

#include <commctrl.h>
#include <shellapi.h>

namespace {

HANDLE g_singleInstance = nullptr;

bool AcquireSingleInstance() {
    g_singleInstance = CreateMutexW(nullptr, TRUE, L"Local\\OrbitLaunchPadSingleton");
    if (!g_singleInstance) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) return false;
    return true;
}

std::wstring ModuleExePath() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return buf;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR cmdLine, int) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr)) return 1;

    const orbit::CommandLineArgs args = orbit::ParseCommandLine(cmdLine);

    if (args.registerShell) {
        const bool ok = orbit::RegisterShellContextMenu(ModuleExePath());
        CoUninitialize();
        return ok ? 0 : 1;
    }
    if (args.unregisterShell) {
        orbit::UnregisterShellContextMenu();
        CoUninitialize();
        return 0;
    }
    if (args.resetIcons) {
        const bool ok = orbit::AppLibrary::ResetIconsToDefault();
        CoUninitialize();
        return ok ? 0 : 1;
    }

    if (!args.addPaths.empty()) {
        HWND existing = orbit::FindOrbitWindow();
        if (existing) {
            for (const auto& p : args.addPaths) orbit::SendAddPathToOrbit(existing, p);
            CoUninitialize();
            return 0;
        }
        // Orbit kapalıysa sessizce pins.txt'ye yaz; UI açma
        for (const auto& p : args.addPaths) orbit::AppLibrary::AddPath(p);
        CoUninitialize();
        return 0;
    }

    if (!AcquireSingleInstance()) {
        HWND existing = orbit::FindOrbitWindow();
        if (existing) PostMessageW(existing, WM_HOTKEY, 1, 0);
        CoUninitialize();
        return 0;
    }

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);

    orbit::Theme::InitFluentApp();
    orbit::InitDesktopLabelPainting();

    orbit::AppConfig config = orbit::Config::Load();
    orbit::OverlayWindow app;
    if (!app.Initialize(instance, config)) {
        MessageBoxW(nullptr, L"Orbit başlatılamadı.", L"Orbit", MB_ICONERROR);
        orbit::UninitDesktopLabelPainting();
        CoUninitialize();
        return 1;
    }

    int code = app.Run();

    if (g_singleInstance) {
        ReleaseMutex(g_singleInstance);
        CloseHandle(g_singleInstance);
    }
    orbit::UninitDesktopLabelPainting();
    CoUninitialize();
    return code;
}
