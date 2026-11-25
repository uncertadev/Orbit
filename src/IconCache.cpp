#include "IconCache.h"

#include <shellapi.h>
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

    if (!path.empty()) {
        // Extract from file / shortcut
        UINT count = ExtractIconExW(path.c_str(), 0, &largeIcon, &smallIcon, 1);
        if (count == 0 || (!largeIcon && !smallIcon)) {
            SHFILEINFOW sfi{};
            UINT flags = SHGFI_ICON | SHGFI_LARGEICON;
            if (folderHint) flags |= SHGFI_USEFILEATTRIBUTES;
            DWORD attr = folderHint ? FILE_ATTRIBUTE_DIRECTORY : 0;
            if (SHGetFileInfoW(path.c_str(), attr, &sfi, sizeof(sfi), flags) && sfi.hIcon) {
                largeIcon = sfi.hIcon;
            }
        }
    }

    if (!largeIcon && !smallIcon && folderHint) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) && sfi.hIcon) {
            largeIcon = sfi.hIcon;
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
