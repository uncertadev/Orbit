#include "DesktopLabel.h"

#include <cmath>

namespace orbit {

void InitDesktopLabelPainting() {}
void UninitDesktopLabelPainting() {}

void DrawDesktopIconLabel(ID2D1RenderTarget* rt, const wchar_t* text, UINT32 length,
                          IDWriteTextFormat* format, const D2D1_RECT_F& layoutRect, bool darkTheme) {
    if (!rt || !format || !text || length == 0) return;

    // Beyaz metin + koyu halo; açık temada gölge biraz daha güçlü
    constexpr float pad = 8.f;
    const float lw = layoutRect.right - layoutRect.left;
    const float lh = layoutRect.bottom - layoutRect.top;
    const int bw = (std::max)(8, static_cast<int>(std::ceil(lw + pad * 2.f)));
    const int bh = (std::max)(8, static_cast<int>(std::ceil(lh + pad * 2.f)));

    const D2D1_SIZE_F sizeF = D2D1::SizeF(static_cast<float>(bw), static_cast<float>(bh));
    const D2D1_SIZE_U sizeU = D2D1::SizeU(static_cast<UINT32>(bw), static_cast<UINT32>(bh));
    const D2D1_PIXEL_FORMAT pf =
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);

    ComPtr<ID2D1BitmapRenderTarget> layer;
    if (FAILED(rt->CreateCompatibleRenderTarget(sizeF, sizeU, pf,
                                                D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, &layer)) ||
        !layer) {
        return;
    }

    layer->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    layer->BeginDraw();
    layer->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));

    ComPtr<ID2D1SolidColorBrush> shadow;
    ComPtr<ID2D1SolidColorBrush> fill;
    if (FAILED(layer->CreateSolidColorBrush(D2D1::ColorF(0.f, 0.f, 0.f, 1.f), &shadow)) ||
        FAILED(layer->CreateSolidColorBrush(D2D1::ColorF(1.f, 1.f, 1.f, 1.f), &fill)) || !shadow ||
        !fill) {
        layer->EndDraw();
        return;
    }

    const D2D1_RECT_F local =
        D2D1::RectF(pad, pad, static_cast<float>(bw) - pad, static_cast<float>(bh) - pad);

    auto drawRing = [&](ID2D1SolidColorBrush* brush, float radius, float opacity, int steps,
                        float yBias) {
        brush->SetOpacity(opacity);
        for (int i = 0; i < steps; ++i) {
            const float ang = (6.2831853f * static_cast<float>(i)) / static_cast<float>(steps);
            const float dx = std::cos(ang) * radius;
            const float dy = std::sin(ang) * radius + yBias;
            const D2D1_RECT_F r =
                D2D1::RectF(local.left + dx, local.top + dy, local.right + dx, local.bottom + dy);
            layer->DrawTextW(text, length, format, r, brush);
        }
    };

    if (darkTheme) {
        drawRing(shadow.Get(), 2.2f, 0.05f, 12, 0.6f);
        drawRing(shadow.Get(), 1.4f, 0.09f, 10, 0.6f);
        drawRing(shadow.Get(), 0.7f, 0.14f, 8, 0.6f);
    } else {
        drawRing(shadow.Get(), 3.0f, 0.08f, 14, 0.7f);
        drawRing(shadow.Get(), 2.0f, 0.13f, 12, 0.7f);
        drawRing(shadow.Get(), 1.2f, 0.20f, 10, 0.6f);
        drawRing(shadow.Get(), 0.6f, 0.26f, 8, 0.5f);
    }

    fill->SetOpacity(1.f);
    layer->DrawTextW(text, length, format, local, fill.Get());

    if (FAILED(layer->EndDraw())) return;

    ComPtr<ID2D1Bitmap> bmp;
    if (FAILED(layer->GetBitmap(&bmp)) || !bmp) return;

    // Tam piksel hizası + nearest → ekstra yumuşatma yok
    const float dx = std::floor(layoutRect.left - pad + 0.5f);
    const float dy = std::floor(layoutRect.top - pad + 0.5f);
    const D2D1_RECT_F dest = D2D1::RectF(dx, dy, dx + static_cast<float>(bw), dy + static_cast<float>(bh));
    rt->DrawBitmap(bmp.Get(), dest, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
}

}  // namespace orbit
