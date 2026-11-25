#pragma once

#include "Common.h"

#include <unordered_map>

namespace orbit {

class IconCache {
public:
    explicit IconCache(ID2D1RenderTarget* rt);
    void SetRenderTarget(ID2D1RenderTarget* rt);
    void Clear();

    ID2D1Bitmap* Get(const std::wstring& path, bool folderHint);

private:
    ID2D1RenderTarget* rt_ = nullptr;
    ComPtr<IWICImagingFactory> wic_;
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>> cache_;

    ComPtr<ID2D1Bitmap> FromHIcon(HICON icon);
    ComPtr<ID2D1Bitmap> LoadPath(const std::wstring& path, bool folderHint);
};

}  // namespace orbit
