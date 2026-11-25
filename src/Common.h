#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;

namespace orbit {

inline std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(::towlower(c));
    });
    return s;
}

inline bool ContainsInsensitive(std::wstring_view hay, std::wstring_view needle) {
    if (needle.empty()) return true;
    auto h = ToLower(std::wstring(hay));
    auto n = ToLower(std::wstring(needle));
    return h.find(n) != std::wstring::npos;
}

inline std::wstring ExpandEnv(std::wstring_view path) {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = ExpandEnvironmentStringsW(std::wstring(path).c_str(), buf, static_cast<DWORD>(std::size(buf)));
    if (n == 0 || n >= std::size(buf)) return std::wstring(path);
    return buf;
}

inline D2D1_COLOR_F ColorF(float r, float g, float b, float a = 1.f) {
    return D2D1::ColorF(r, g, b, a);
}

inline bool PtInRectF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

inline float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

inline void ForceFocus(HWND hwnd) {
    if (!hwnd) return;
    HWND fg = GetForegroundWindow();
    DWORD fgThread = GetWindowThreadProcessId(fg, nullptr);
    DWORD thisThread = GetCurrentThreadId();
    if (fg && fgThread != thisThread) {
        AttachThreadInput(fgThread, thisThread, TRUE);
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
        AttachThreadInput(fgThread, thisThread, FALSE);
    } else {
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
    }
}

}  // namespace orbit
