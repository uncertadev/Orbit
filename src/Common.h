#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwrite_1.h>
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

// Dış pencere DWM ROUND ≈ 8px; ayarlar/grup paneli 20
inline constexpr float kCornerOuter = 8.f;
inline constexpr float kCornerWindow = 20.f;
// İç kontroller: dıştan küçük, inset’e göre iç içe (önceden 16 → dıştan daha yuvarlaktı)
inline constexpr float kCornerControl = 8.f;
inline constexpr float kCornerChip = 8.f;
// Nested: r_inner ≈ max(2, r_outer − inset)
inline float NestedCornerRadius(float inset, float outer = kCornerWindow) {
    return (std::max)(2.f, outer - inset);
}
// Ayarlar / Prompt ortak diyalog düğmesi köşesi
inline constexpr float kCornerDialogBtn = kCornerChip;
inline constexpr int kCornerDialogBtnPx = 8;

// Samsung One UI squircle — kenar yarıçapı ≈ %30
inline constexpr float kOneUiRadiusFrac = 0.30f;
inline constexpr float kOneUiIconPadFrac = 0.10f;
inline float OneUiRadius(float size) { return size * kOneUiRadiusFrac; }

// Açılış yumuşak; kapanış ~4× hızlı (önceki kapanışın yarısı süre)
inline constexpr float kUiAnimSpeed = 0.40f;     // açılış ~yarı süre (eski 0.22)
inline constexpr float kUiAnimSpeedOut = 0.88f;
inline constexpr float kUiAnimSnap = 0.012f;
inline constexpr float kUiAnimTravel = 14.f;

inline bool FontFamilyExists(IDWriteFactory* factory, const wchar_t* name) {
    if (!factory || !name) return false;
    ComPtr<IDWriteFontCollection> fonts;
    if (FAILED(factory->GetSystemFontCollection(&fonts)) || !fonts) return false;
    UINT32 index = 0;
    BOOL exists = FALSE;
    fonts->FindFamilyName(name, &index, &exists);
    return exists == TRUE;
}

// Gövde / UI — Variable Text; GDI diyaloglarda Segoe UI daha temiz
inline const wchar_t* SystemUiFont(IDWriteFactory* factory = nullptr) {
    static wchar_t face[LF_FACESIZE] = L"Segoe UI";
    static bool resolved = false;
    if (factory && !resolved) {
        resolved = true;
        if (FontFamilyExists(factory, L"Segoe UI Variable Text"))
            wcscpy_s(face, L"Segoe UI Variable Text");
        else if (FontFamilyExists(factory, L"Segoe UI Variable"))
            wcscpy_s(face, L"Segoe UI Variable");
        else if (FontFamilyExists(factory, L"Segoe UI"))
            wcscpy_s(face, L"Segoe UI");
    }
    return face;
}

inline const wchar_t* SystemDisplayFont(IDWriteFactory* factory = nullptr) {
    static wchar_t face[LF_FACESIZE] = L"Segoe UI";
    static bool resolved = false;
    if (factory && !resolved) {
        resolved = true;
        if (FontFamilyExists(factory, L"Segoe UI Variable Display"))
            wcscpy_s(face, L"Segoe UI Variable Display");
        else if (FontFamilyExists(factory, L"Segoe UI Variable"))
            wcscpy_s(face, L"Segoe UI Variable");
        else
            wcscpy_s(face, SystemUiFont(factory));
    }
    return face;
}

inline const wchar_t* SystemGdiFont() { return L"Segoe UI"; }

// Masaüstü simge yazı tipi (SPI_GETICONTITLELOGFONT)
inline const wchar_t* DesktopIconFont() {
    static wchar_t face[LF_FACESIZE] = L"Segoe UI";
    LOGFONTW lf{};
    if (SystemParametersInfoW(SPI_GETICONTITLELOGFONT, sizeof(lf), &lf, 0) && lf.lfFaceName[0] != L'\0') {
        wcscpy_s(face, lf.lfFaceName);
    }
    return face;
}

// Cam/acrylic üzerinde ClearType renk saçağı yapar; grayscale + Natural Symmetric
// + düşük contrast → ClearType kadar yumuşak, saçaksız.
inline void ApplySoftTextRendering(ID2D1RenderTarget* rt, IDWriteFactory* factory) {
    if (!rt || !factory) return;

    float gamma = 1.8f;
    DWRITE_PIXEL_GEOMETRY geometry = DWRITE_PIXEL_GEOMETRY_RGB;
    ComPtr<IDWriteRenderingParams> systemParams;
    if (SUCCEEDED(factory->CreateRenderingParams(&systemParams)) && systemParams) {
        gamma = systemParams->GetGamma();
        geometry = systemParams->GetPixelGeometry();
    }

    ComPtr<IDWriteFactory1> factory1;
    ComPtr<IDWriteRenderingParams1> custom1;
    if (SUCCEEDED(factory->QueryInterface(__uuidof(IDWriteFactory1),
                                          reinterpret_cast<void**>(factory1.GetAddressOf()))) &&
        SUCCEEDED(factory1->CreateCustomRenderingParams(
            gamma,
            0.3f,   // enhancedContrast (ClearType)
            0.35f,  // grayscaleEnhancedContrast — keskinliği kırar
            0.0f,   // clearTypeLevel (grayscale modunda kullanılmaz)
            geometry, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, &custom1)) &&
        custom1) {
        rt->SetTextRenderingParams(custom1.Get());
    } else {
        ComPtr<IDWriteRenderingParams> custom;
        if (SUCCEEDED(factory->CreateCustomRenderingParams(gamma, 0.3f, 0.0f, geometry,
                                                           DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, &custom)) &&
            custom) {
            rt->SetTextRenderingParams(custom.Get());
        }
    }

    // Opaque zeminde ClearType; yarı saydam camda grayscale (saçaksız AA)
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
}

inline float EaseOutCubic(float t) {
    t = (std::max)(0.f, (std::min)(1.f, t));
    float u = 1.f - t;
    return 1.f - u * u * u;
}

inline float EaseInOutCubic(float t) {
    t = (std::max)(0.f, (std::min)(1.f, t));
    if (t < 0.5f) return 4.f * t * t * t;
    float u = -2.f * t + 2.f;
    return 1.f - (u * u * u) * 0.5f;
}

inline std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(::towlower(c));
    });
    return s;
}

// Arama: büyük/küçük + TR/EN diyakritik duyarsız (ı/i, ş/s, ğ/g, ü/u, ö/o, ç/c, …)
inline wchar_t FoldSearchChar(wchar_t c) {
    switch (c) {
        case L'İ':
        case L'I':
        case L'ı':
        case L'i':
            return L'i';
        case L'Ş':
        case L'ş':
            return L's';
        case L'Ğ':
        case L'ğ':
            return L'g';
        case L'Ü':
        case L'ü':
        case L'Û':
        case L'û':
            return L'u';
        case L'Ö':
        case L'ö':
        case L'Ô':
        case L'ô':
            return L'o';
        case L'Ç':
        case L'ç':
            return L'c';
        case L'Â':
        case L'â':
        case L'Ä':
        case L'ä':
        case L'À':
        case L'à':
            return L'a';
        case L'É':
        case L'é':
        case L'È':
        case L'è':
        case L'Ê':
        case L'ê':
            return L'e';
        default:
            return static_cast<wchar_t>(::towlower(c));
    }
}

inline std::wstring FoldForSearch(std::wstring s) {
    for (auto& c : s) c = FoldSearchChar(c);
    return s;
}

inline bool ContainsInsensitive(std::wstring_view hay, std::wstring_view needle) {
    if (needle.empty()) return true;
    auto h = FoldForSearch(std::wstring(hay));
    auto n = FoldForSearch(std::wstring(needle));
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

inline std::string WideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

inline std::wstring Utf8ToWide(std::string_view u) {
    if (u.empty()) return {};
    // UTF-8 BOM
    if (u.size() >= 3 && static_cast<unsigned char>(u[0]) == 0xEF && static_cast<unsigned char>(u[1]) == 0xBB &&
        static_cast<unsigned char>(u[2]) == 0xBF) {
        u.remove_prefix(3);
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, u.data(), static_cast<int>(u.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u.data(), static_cast<int>(u.size()), out.data(), n);
    return out;
}

inline bool ReadTextFileUtf8(const std::wstring& path, std::wstring& out) {
    out.clear();
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    fseek(f, 0, SEEK_END);
    const long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) {
        fclose(f);
        return false;
    }
    std::string bytes(static_cast<size_t>(sz), '\0');
    if (sz > 0) fread(bytes.data(), 1, static_cast<size_t>(sz), f);
    fclose(f);
    // Eski UTF-16 LE (BOM’lu) dosyaları da oku
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF &&
        static_cast<unsigned char>(bytes[1]) == 0xFE) {
        const wchar_t* w = reinterpret_cast<const wchar_t*>(bytes.data() + 2);
        const size_t count = (bytes.size() - 2) / sizeof(wchar_t);
        out.assign(w, w + count);
        return true;
    }
    out = Utf8ToWide(bytes);
    return true;
}

// tmp → ReplaceFile: kill/crash ortasında config/pins sıfırlanmasın (UTF-8)
inline bool WriteTextFileAtomic(const std::wstring& path, const std::wstring& content) {
    if (path.empty()) return false;
    auto slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        CreateDirectoryW(path.substr(0, slash).c_str(), nullptr);
    }
    const std::wstring tmp = path + L".tmp";
    const std::wstring bak = path + L".bak";
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) return false;
        const std::string utf8 = WideToUtf8(content);
        if (!utf8.empty()) fwrite(utf8.data(), 1, utf8.size(), f);
        fflush(f);
        fclose(f);
    }
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    }
    if (ReplaceFileW(path.c_str(), tmp.c_str(), bak.c_str(), REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) {
        DeleteFileW(bak.c_str());
        return true;
    }
    if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(bak.c_str());
        return true;
    }
    DeleteFileW(tmp.c_str());
    return false;
}

}  // namespace orbit
