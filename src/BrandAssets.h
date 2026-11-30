#pragma once

#include "Common.h"

namespace orbit {

HICON LoadBrandIcon(int cx = 0, int cy = 0);
void DestroyBrandIcon(HICON icon);

// Vektörel Orbit markası — her boyutta pürüzsüz
void DrawBrandMark(ID2D1RenderTarget* rt, ID2D1Factory* factory, const D2D1_RECT_F& rc);

// İsteğe bağlı bitmap cache (vektörden üretılır)
ComPtr<ID2D1Bitmap> CreateBrandLogoBitmap(ID2D1RenderTarget* rt, ID2D1Factory* factory, UINT px = 256);

// Eski API — vektörden bitmap üretir
ComPtr<ID2D1Bitmap> LoadBrandLogo(ID2D1RenderTarget* rt, IWICImagingFactory* wic = nullptr);

}  // namespace orbit
