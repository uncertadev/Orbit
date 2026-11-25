#include "Config.h"
#include "OverlayWindow.h"

#include <commctrl.h>
#include <shellapi.h>

namespace {

HANDLE g_singleInstance = nullptr;

bool AcquireSingleInstance() {
    g_singleInstance = CreateMutexW(nullptr, TRUE, L"Local\\OrbitLaunchPadSingleton");
    if (!g_singleInstance) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Signal existing instance by finding window and showing it — best effort
        HWND existing = FindWindowW(L"OrbitOverlayWindow", L"Orbit");
        if (existing) {
            PostMessageW(existing, WM_HOTKEY, 1, 0);
        }
        return false;
    }
    return true;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr)) return 1;

    if (!AcquireSingleInstance()) {
        CoUninitialize();
        return 0;
    }

    // Common controls for tray / menus
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);

    orbit::AppConfig config = orbit::Config::Load();
    orbit::OverlayWindow app;
    if (!app.Initialize(instance, config)) {
        MessageBoxW(nullptr, L"Orbit başlatılamadı.", L"Orbit", MB_ICONERROR);
        CoUninitialize();
        return 1;
    }

    // Open once on first launch so the user sees it immediately when testing
    app.ShowLauncher();

    int code = app.Run();

    if (g_singleInstance) {
        ReleaseMutex(g_singleInstance);
        CloseHandle(g_singleInstance);
    }
    CoUninitialize();
    return code;
}
