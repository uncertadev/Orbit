#include "BrandAssets.h"
#include "resource.h"

#include <cmath>

namespace orbit {
namespace {

constexpr float kPi = 3.14159265358979323846f;

HINSTANCE ModuleInstance() {
    HMODULE mod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ModuleInstance), &mod);
    return mod ? reinterpret_cast<HINSTANCE>(mod) : GetModuleHandleW(nullptr);
}

D2D1_POINT_2F Polar(float cx, float cy, float r, float deg) {
    const float a = deg * kPi / 180.f;
    return D2D1::Point2F(cx + std::cos(a) * r, cy + std::sin(a) * r);
}

ComPtr<ID2D1PathGeometry> MakeArc(ID2D1Factory* factory, D2D1_POINT_2F start, D2D1_POINT_2F end, float radius,
                                  bool largeArc) {
    ComPtr<ID2D1PathGeometry> path;
    if (!factory || FAILED(factory->CreatePathGeometry(&path))) return nullptr;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(&sink))) return nullptr;
    sink->BeginFigure(start, D2D1_FIGURE_BEGIN_FILLED);
    sink->AddArc(D2D1::ArcSegment(end, D2D1::SizeF(radius, radius), 0.f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                  largeArc ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    return path;
}

ComPtr<ID2D1LinearGradientBrush> MakeLinear(ID2D1RenderTarget* rt, D2D1_POINT_2F a, D2D1_POINT_2F b,
                                            D2D1_COLOR_F c0, D2D1_COLOR_F c1, D2D1_COLOR_F cMid,
                                            bool hasMid) {
    D2D1_GRADIENT_STOP stops[3]{};
    UINT n = 2;
    stops[0] = {0.f, c0};
    if (hasMid) {
        stops[1] = {0.5f, cMid};
        stops[2] = {1.f, c1};
        n = 3;
    } else {
        stops[1] = {1.f, c1};
    }
    ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(rt->CreateGradientStopCollection(stops, n, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &collection))) {
        return nullptr;
    }
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (FAILED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(a, b), collection.Get(), &brush))) {
        return nullptr;
    }
    return brush;
}

}  // namespace

HICON LoadBrandIcon(int cx, int cy) {
    HINSTANCE inst = ModuleInstance();
    if (cx <= 0 || cy <= 0) {
        return static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(IDI_ORBIT), IMAGE_ICON, 0, 0,
                                             LR_DEFAULTSIZE | LR_SHARED));
    }
    return static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(IDI_ORBIT), IMAGE_ICON, cx, cy, 0));
}

void DestroyBrandIcon(HICON icon) {
    if (icon) DestroyIcon(icon);
}

void DrawBrandMark(ID2D1RenderTarget* rt, ID2D1Factory* factory, const D2D1_RECT_F& rc) {
    if (!rt || !factory) return;

    const float w = rc.right - rc.left;
    const float h = rc.bottom - rc.top;
    const float size = (std::min)(w, h);
    if (size < 4.f) return;

    const float cx = (rc.left + rc.right) * 0.5f;
    const float cy = (rc.top + rc.bottom) * 0.5f;

    // PNG’ye yakın oranlar
    const float ringR = size * 0.355f;   // halka merkez yarıçapı
    const float stroke = size * 0.195f;  // halka kalınlığı
    const float coreR = size * 0.205f;   // iç daire

    ComPtr<ID2D1StrokeStyle> roundStroke;
    factory->CreateStrokeStyle(
        D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                    D2D1_LINE_JOIN_ROUND, 10.f, D2D1_DASH_STYLE_SOLID, 0.f),
        nullptr, 0, &roundStroke);

    // İki yarım yay — boşluklar ~NE ve ~SW, hafif bindirme
    const float a0 = 218.f;
    const float a1 = 38.f;
    const float b0 = 38.f;
    const float b1 = 218.f;

    auto arcA = MakeArc(factory, Polar(cx, cy, ringR, a0), Polar(cx, cy, ringR, a1), ringR, true);
    auto arcB = MakeArc(factory, Polar(cx, cy, ringR, b0), Polar(cx, cy, ringR, b1), ringR, true);

    // Sol-üst yay: sarı → turuncu → magenta
    if (arcA) {
        auto brush = MakeLinear(rt, Polar(cx, cy, ringR, 250.f), Polar(cx, cy, ringR, 10.f),
                                D2D1::ColorF(1.f, 0.82f, 0.18f, 1.f),   // sarı
                                D2D1::ColorF(0.91f, 0.12f, 0.55f, 1.f),  // magenta
                                D2D1::ColorF(1.f, 0.45f, 0.22f, 1.f), true);
        if (brush) rt->DrawGeometry(arcA.Get(), brush.Get(), stroke, roundStroke.Get());
    }

    // Sağ-alt yay: magenta → mercan → turuncu
    if (arcB) {
        auto brush = MakeLinear(rt, Polar(cx, cy, ringR, 70.f), Polar(cx, cy, ringR, 190.f),
                                D2D1::ColorF(0.93f, 0.20f, 0.58f, 1.f),  // pink
                                D2D1::ColorF(1.f, 0.55f, 0.25f, 1.f),    // orange
                                D2D1::ColorF(0.95f, 0.35f, 0.40f, 1.f), true);
        if (brush) rt->DrawGeometry(arcB.Get(), brush.Get(), stroke, roundStroke.Get());
    }

    // Merkez çekirdek: teal → cyan
    D2D1_ELLIPSE core = D2D1::Ellipse(D2D1::Point2F(cx, cy), coreR, coreR);
    auto coreBrush =
        MakeLinear(rt, D2D1::Point2F(cx, cy - coreR), D2D1::Point2F(cx, cy + coreR),
                   D2D1::ColorF(0.18f, 0.78f, 0.62f, 1.f), D2D1::ColorF(0.05f, 0.72f, 0.88f, 1.f),
                   D2D1::ColorF(0, 0, 0, 0), false);
    if (coreBrush) rt->FillEllipse(core, coreBrush.Get());
}

ComPtr<ID2D1Bitmap> CreateBrandLogoBitmap(ID2D1RenderTarget* rt, ID2D1Factory* factory, UINT px) {
    if (!rt || !factory || px == 0) return nullptr;
    ComPtr<ID2D1BitmapRenderTarget> compat;
    if (FAILED(rt->CreateCompatibleRenderTarget(D2D1::SizeF(static_cast<float>(px), static_cast<float>(px)),
                                                &compat))) {
        return nullptr;
    }
    compat->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    compat->BeginDraw();
    compat->Clear(D2D1::ColorF(0, 0, 0, 0));
    DrawBrandMark(compat.Get(), factory,
                  D2D1::RectF(0.f, 0.f, static_cast<float>(px), static_cast<float>(px)));
    if (FAILED(compat->EndDraw())) return nullptr;
    ComPtr<ID2D1Bitmap> bmp;
    if (FAILED(compat->GetBitmap(&bmp))) return nullptr;
    return bmp;
}

ComPtr<ID2D1Bitmap> LoadBrandLogo(ID2D1RenderTarget* rt, IWICImagingFactory* /*wic*/) {
    // Factory’yi rt üzerinden alamıyoruz — çağıran CreateBrandLogoBitmap kullanmalı.
    // Geriye dönük: boş bırak, UI DrawBrandMark kullanır.
    (void)rt;
    return nullptr;
}

}  // namespace orbit
