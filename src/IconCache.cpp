#include "IconCache.h"

#include <shellapi.h>
#include <shlobj.h>
#include <unordered_map>

namespace orbit {

IconCache::IconCache(ID2D1RenderTarget* rt) : rt_(rt) {
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_));
}

void IconCache::SetRenderTarget(ID2D1RenderTarget* rt) {
    if (rt_ != rt) {
        Clear();
        rt_ = rt;
    }
}

void IconCache::Clear() {
    cache_.clear();
}

ComPtr<ID2D1Bitmap> IconCache::FromHIcon(HICON icon) {
    if (!rt_ || !wic_ || !icon) return nullptr;

    ComPtr<IWICBitmap> wicBmp;
    if (FAILED(wic_->CreateBitmapFromHICON(icon, &wicBmp))) return nullptr;

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic_->CreateFormatConverter(&converter))) return nullptr;
    if (FAILED(converter->Initialize(wicBmp.Get(), GUID_WICPixelFormat32bppPBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.f, WICBitmapPaletteTypeMedianCut))) {
        return nullptr;
    }

    ComPtr<ID2D1Bitmap> bmp;
    if (FAILED(rt_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &bmp))) return nullptr;
    return bmp;
}

ComPtr<ID2D1Bitmap> IconCache::LoadPath(const std::wstring& path, bool folderHint) {
    if (!rt_) return nullptr;

    HICON largeIcon = nullptr;
    HICON smallIcon = nullptr;

    auto takeFromSfi = [&](const SHFILEINFOW& sfi) {
        if (sfi.hIcon) largeIcon = sfi.hIcon;
    };

    if (!path.empty()) {
        // shell: / CLSID / ms-settings — PIDL üzerinden ikon
        if (path.rfind(L"shell:", 0) == 0 || path.rfind(L"::", 0) == 0 || path.rfind(L"ms-", 0) == 0) {
            PIDLIST_ABSOLUTE pidl = nullptr;
            if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &pidl, 0, nullptr)) && pidl) {
                SHFILEINFOW sfi{};
                if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi),
                                   SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON)) {
                    takeFromSfi(sfi);
                }
                CoTaskMemFree(pidl);
            }
            if (!largeIcon && path.rfind(L"ms-settings:", 0) == 0) {
                // Ayarlar için sistem ikonu
                ExtractIconExW((ExpandEnv(L"%SystemRoot%\\System32\\shell32.dll")).c_str(), 21, &largeIcon, &smallIcon, 1);
            }
        }

        if (!largeIcon && !smallIcon) {
            UINT count = ExtractIconExW(path.c_str(), 0, &largeIcon, &smallIcon, 1);
            if (count == 0 || (!largeIcon && !smallIcon)) {
                SHFILEINFOW sfi{};
                UINT flags = SHGFI_ICON | SHGFI_LARGEICON;
                DWORD attr = 0;
                if (folderHint) {
                    flags |= SHGFI_USEFILEATTRIBUTES;
                    attr = FILE_ATTRIBUTE_DIRECTORY;
                }
                if (SHGetFileInfoW(path.c_str(), attr, &sfi, sizeof(sfi), flags)) takeFromSfi(sfi);
            }
        }
    }

    if (!largeIcon && !smallIcon) {
        SHFILEINFOW sfi{};
        DWORD attr = folderHint ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        if (SHGetFileInfoW(L"*", attr, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES)) {
            takeFromSfi(sfi);
        }
    }

    HICON use = largeIcon ? largeIcon : smallIcon;
    auto bmp = FromHIcon(use);
    if (largeIcon) DestroyIcon(largeIcon);
    if (smallIcon && smallIcon != largeIcon) DestroyIcon(smallIcon);
    return bmp;
}

ID2D1Bitmap* IconCache::Get(const std::wstring& path, bool folderHint) {
    auto key = ToLower(path) + (folderHint ? L"#folder" : L"");
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second.Get();

    auto bmp = LoadPath(path, folderHint);
    ID2D1Bitmap* raw = bmp.Get();
    cache_[key] = std::move(bmp);
    return raw;
}

}  // namespace orbit
