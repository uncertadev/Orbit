#include "SessionAware.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <shobjidl_core.h>
#include <wrl/client.h>

#include <cstring>

#pragma comment(lib, "dwmapi.lib")

using Microsoft::WRL::ComPtr;

namespace orbit {
namespace SessionAware {
namespace {

bool IsScreensaverRunning() {
    BOOL running = FALSE;
    if (SystemParametersInfoW(SPI_GETSCREENSAVERRUNNING, 0, &running, 0) && running) return true;

    // SPI bazen SS başlangıcında gecikir; ön plandaki SS sınıfını da kontrol et
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    wchar_t cls[256]{};
    if (!GetClassNameW(fg, cls, 256) || !cls[0]) return false;
    // "WindowsScreenSaverClass", "ScreenSaverClass", …
    for (wchar_t* p = cls; *p; ++p) {
        if (*p >= L'A' && *p <= L'Z') *p = static_cast<wchar_t>(*p - L'A' + L'a');
    }
    return wcsstr(cls, L"screensaver") != nullptr;
}

bool IsNotificationStateBlocking() {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&state))) return false;
    switch (state) {
    case QUNS_NOT_PRESENT:
    case QUNS_BUSY:
    case QUNS_RUNNING_D3D_FULL_SCREEN:
    case QUNS_PRESENTATION_MODE:
        return true;
    default:
        return false;
    }
}

bool RectCoversMonitor(const RECT& window, const RECT& monitor) {
    const int tol = 2;
    return window.left <= monitor.left + tol && window.top <= monitor.top + tol &&
           window.right >= monitor.right - tol && window.bottom >= monitor.bottom - tol;
}

bool IsForegroundBorderlessFullscreen() {
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg)) return false;
    HWND shell = GetShellWindow();
    if (fg == shell) return false;
    LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    LONG_PTR ex = GetWindowLongPtrW(fg, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    if ((style & WS_MAXIMIZE) && (style & WS_CAPTION)) return false;
    RECT wr{};
    if (!GetWindowRect(fg, &wr)) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return false;
    return RectCoversMonitor(wr, mi.rcMonitor);
}

constexpr CLSID kClsidVirtualDesktopManager = {
    0xAA509086, 0x5CA9, 0x4C25, {0x8F, 0x95, 0x58, 0x9D, 0x3C, 0x07, 0xB4, 0x8A}};

bool ReadCurrentDesktopId(GUID* out) {
    if (!out) return false;
    *out = {};
    auto tryKey = [&](const wchar_t* path) -> bool {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) != ERROR_SUCCESS) return false;
        GUID value{};
        DWORD size = sizeof(GUID);
        DWORD type = 0;
        const LONG rc =
            RegQueryValueExW(key, L"CurrentVirtualDesktop", nullptr, &type, reinterpret_cast<BYTE*>(&value), &size);
        RegCloseKey(key);
        if (rc != ERROR_SUCCESS || size < sizeof(GUID)) return false;
        *out = value;
        return true;
    };
    if (tryKey(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops")) return true;
    DWORD sessionId = 0;
    if (ProcessIdToSessionId(GetCurrentProcessId(), &sessionId)) {
        wchar_t path[256]{};
        swprintf_s(path, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SessionInfo\\%lu\\VirtualDesktops",
                   sessionId);
        if (tryKey(path)) return true;
    }
    return false;
}

HWND g_notifyHwnd = nullptr;
UINT g_notifyMsg = 0;
GUID g_pinnedDesktopId{};
bool g_havePinnedId = false;
ComPtr<IVirtualDesktopManager> g_vdManager;
HWND g_boundWindows[8]{};
int g_boundCount = 0;
HANDLE g_regStop = nullptr;
HANDLE g_regThread = nullptr;
LONG g_switchLock = 0;
HWINEVENTHOOK g_cloakHook = nullptr;
HWINEVENTHOOK g_switcherHook = nullptr;

void EnsureVdManager() {
    if (g_vdManager) return;
    CoCreateInstance(kClsidVirtualDesktopManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&g_vdManager));
}

void ExcludeFromTaskbar(HWND hwnd) {
    ComPtr<ITaskbarList> tb;
    if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&tb)))) return;
    if (FAILED(tb->HrInit())) return;
    tb->DeleteTab(hwnd);
}

// WS_EX_TOOLWINDOW → Explorer tüm sanal masaüstlerinde gösterir; affinity bozulur.
void StripToolWindowStyle(HWND hwnd) {
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_TOOLWINDOW) == 0) return;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~WS_EX_TOOLWINDOW);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    ExcludeFromTaskbar(hwnd);
}

void NotifySwitch() {
    if (InterlockedCompareExchange(&g_switchLock, 1, 0) != 0) return;
    if (g_notifyHwnd && IsWindow(g_notifyHwnd) && g_notifyMsg)
        PostMessageW(g_notifyHwnd, g_notifyMsg, 0, 0);
}

bool WindowCloaked(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd)) return false;
    DWORD cloaked = 0;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) return false;
    return cloaked != 0;
}

bool IsHotkeySwitcher(HWND hwnd) {
    if (!hwnd) return false;
    wchar_t cls[64]{};
    if (!GetClassNameW(hwnd, cls, 64)) return false;
    return _wcsicmp(cls, L"VirtualDesktopHotkeySwitcher") == 0;
}

void CALLBACK CloakWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
    if (event != EVENT_OBJECT_CLOAKED || idObject != OBJID_WINDOW || !hwnd) return;
    for (int i = 0; i < g_boundCount; ++i) {
        if (g_boundWindows[i] == hwnd) {
            NotifySwitch();
            return;
        }
    }
}

// Win+Ctrl+←/→ : shell switcher penceresi tuşa basılır basılmaz oluşur (~200ms erken)
void CALLBACK SwitcherWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
    if (idObject != OBJID_WINDOW || !hwnd) return;
    if (event != EVENT_OBJECT_SHOW && event != EVENT_OBJECT_CREATE) return;
    if (!IsHotkeySwitcher(hwnd)) return;
    if (g_boundCount <= 0) return;
    NotifySwitch();
}

DWORD WINAPI RegWatchThread(LPVOID) {
    const wchar_t* path = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops";
    while (g_regStop && WaitForSingleObject(g_regStop, 0) != WAIT_OBJECT_0) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_NOTIFY, &key) != ERROR_SUCCESS) {
            if (WaitForSingleObject(g_regStop, 250) != WAIT_TIMEOUT) break;
            continue;
        }
        HANDLE evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!evt) {
            RegCloseKey(key);
            break;
        }
        if (RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET, evt, TRUE) != ERROR_SUCCESS) {
            CloseHandle(evt);
            RegCloseKey(key);
            if (WaitForSingleObject(g_regStop, 250) != WAIT_TIMEOUT) break;
            continue;
        }
        HANDLE waits[2] = {evt, g_regStop};
        const DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        CloseHandle(evt);
        RegCloseKey(key);
        if (wr != WAIT_OBJECT_0) break;

        for (int i = 0; i < 40; ++i) {
            if (WaitForSingleObject(g_regStop, 5) != WAIT_TIMEOUT) return 0;
            GUID now{};
            if (!ReadCurrentDesktopId(&now)) continue;
            if (!g_havePinnedId) {
                g_pinnedDesktopId = now;
                g_havePinnedId = true;
                continue;
            }
            if (std::memcmp(&now, &g_pinnedDesktopId, sizeof(GUID)) != 0) {
                NotifySwitch();
                break;
            }
        }
    }
    return 0;
}

void StopRegThread() {
    if (g_regStop) SetEvent(g_regStop);
    if (g_regThread) {
        WaitForSingleObject(g_regThread, 3000);
        CloseHandle(g_regThread);
        g_regThread = nullptr;
    }
    if (g_regStop) {
        CloseHandle(g_regStop);
        g_regStop = nullptr;
    }
}

}  // namespace

bool ShouldBlock() {
    if (IsScreensaverRunning()) return true;
    if (IsNotificationStateBlocking()) return true;
    if (IsForegroundBorderlessFullscreen()) return true;
    return false;
}

bool StartDesktopSwitchWatch(HWND notifyHwnd, UINT msg) {
    StopDesktopSwitchWatch();
    if (!notifyHwnd || !msg) return false;
    g_notifyHwnd = notifyHwnd;
    g_notifyMsg = msg;
    InterlockedExchange(&g_switchLock, 0);
    EnsureVdManager();
    PinDesktopSentinel();
    g_cloakHook = SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_CLOAKED, nullptr, CloakWinEvent, GetCurrentProcessId(),
                                  0, WINEVENT_OUTOFCONTEXT);
    // Sistem genelinde — hotkey switcher bizim process'te değil
    g_switcherHook = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_SHOW, nullptr, SwitcherWinEvent, 0, 0,
                                     WINEVENT_OUTOFCONTEXT);
    g_regStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_regStop) g_regThread = CreateThread(nullptr, 0, RegWatchThread, nullptr, 0, nullptr);
    return true;
}

void StopDesktopSwitchWatch() {
    StopRegThread();
    if (g_cloakHook) {
        UnhookWinEvent(g_cloakHook);
        g_cloakHook = nullptr;
    }
    if (g_switcherHook) {
        UnhookWinEvent(g_switcherHook);
        g_switcherHook = nullptr;
    }
    g_boundCount = 0;
    g_vdManager.Reset();
    g_havePinnedId = false;
    g_pinnedDesktopId = {};
    g_notifyHwnd = nullptr;
    g_notifyMsg = 0;
    InterlockedExchange(&g_switchLock, 0);
}

void PinDesktopSentinel() {
    InterlockedExchange(&g_switchLock, 0);
    g_boundCount = 0;
    g_havePinnedId = ReadCurrentDesktopId(&g_pinnedDesktopId);
}

void ClearBoundWindows() {
    g_boundCount = 0;
}

void BindWindowToCurrentDesktop(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    EnsureVdManager();

    // TOOLWINDOW kaldır → tek VD'ye bağlanabilir; taskbar için DeleteTab
    StripToolWindowStyle(hwnd);
    ExcludeFromTaskbar(hwnd);

    GUID id{};
    if (ReadCurrentDesktopId(&id) && g_vdManager) {
        // TOPMOST pencereler MoveWindowToDesktop'u yok sayabiliyor → geçici düşür
        const bool topmost = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (topmost) {
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        g_vdManager->MoveWindowToDesktop(hwnd, id);
        if (topmost) {
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
    // Takip listesi (cloak / IsWindowOnCurrentVirtualDesktop)
    for (int i = 0; i < g_boundCount; ++i) {
        if (g_boundWindows[i] == hwnd) return;
    }
    if (g_boundCount < static_cast<int>(std::size(g_boundWindows))) g_boundWindows[g_boundCount++] = hwnd;
}

bool IsDesktopSentinelCloaked() {
    // 1) Registry GUID değişti mi? (PowerToys yöntemi)
    GUID now{};
    if (ReadCurrentDesktopId(&now)) {
        if (!g_havePinnedId) {
            g_pinnedDesktopId = now;
            g_havePinnedId = true;
        } else if (std::memcmp(&now, &g_pinnedDesktopId, sizeof(GUID)) != 0) {
            return true;
        }
    }

    // 2) Bağlı pencereler bu VD’de mi / cloaked mı?
    if (g_vdManager) {
        for (int i = 0; i < g_boundCount; ++i) {
            HWND h = g_boundWindows[i];
            if (!h || !IsWindow(h) || !IsWindowVisible(h)) continue;
            BOOL onCurrent = TRUE;
            if (SUCCEEDED(g_vdManager->IsWindowOnCurrentVirtualDesktop(h, &onCurrent)) && !onCurrent) return true;
            if (WindowCloaked(h)) return true;
        }
    } else {
        for (int i = 0; i < g_boundCount; ++i) {
            if (WindowCloaked(g_boundWindows[i])) return true;
        }
    }
    return false;
}

}  // namespace SessionAware
}  // namespace orbit
