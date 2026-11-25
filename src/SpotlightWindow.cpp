#include "SpotlightWindow.h"

#include "Acrylic.h"

#include <shellapi.h>
#include <windowsx.h>

#ifndef GET_X_LPARAM
#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))
#endif

// theme applied in Show/RefreshTheme

namespace orbit {

SpotlightWindow::SpotlightWindow() = default;

SpotlightWindow::~SpotlightWindow() {
    DiscardDeviceResources();
    if (hwnd_) DestroyWindow(hwnd_);
    if (hwndBackdrop_) DestroyWindow(hwndBackdrop_);
}

bool SpotlightWindow::Initialize(HINSTANCE instance, HWND ownerMessageHwnd) {
    instance_ = instance;
    owner_ = ownerMessageHwnd;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
        return false;
    }
    return CreateWindows();
}

void SpotlightWindow::SetApps(const std::vector<AppItem>* apps) {
    apps_ = apps;
}

bool SpotlightWindow::CreateWindows() {
    WNDCLASSEXW bwc{sizeof(bwc)};
    bwc.lpfnWndProc = BackdropProc;
    bwc.hInstance = instance_;
    bwc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    bwc.lpszClassName = L"OrbitSpotlightBackdrop";
    bwc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    RegisterClassExW(&bwc);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    wc.lpszClassName = L"OrbitSpotlightWindow";
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    hwndBackdrop_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                                    L"OrbitSpotlightBackdrop", L"", WS_POPUP,
                                    0, 0, 10, 10, nullptr, nullptr, instance_, this);
    SetLayeredWindowAttributes(hwndBackdrop_, 0, 70, LWA_ALPHA);

    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"OrbitSpotlightWindow", L"Orbit Spotlight",
                            WS_POPUP, 0, 0, kWidth, 120, nullptr, nullptr, instance_, this);
    return hwnd_ != nullptr;
}

LRESULT CALLBACK SpotlightWindow::BackdropProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* self = reinterpret_cast<SpotlightWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN)) {
        self->Hide();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK SpotlightWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SpotlightWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<SpotlightWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SpotlightWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
    return self->HandleMessage(msg, wParam, lParam);
}

LRESULT SpotlightWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_NCHITTEST: {
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        if (pt.x >= rc.left && pt.x < rc.right && pt.y >= rc.top && pt.y < rc.bottom) return HTCLIENT;
        return HTTRANSPARENT;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        Render();
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_CHAR:
        OnChar(static_cast<wchar_t>(wParam));
        return 0;
    case WM_KEYDOWN:
        OnKeyDown(wParam);
        return 0;
    case WM_LBUTTONDOWN: {
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        for (size_t i = 0; i < rowRects_.size(); ++i) {
            if (PtInRectF(rowRects_[i], x, y)) {
                selected_ = static_cast<int>(i);
                ActivateSelected();
                return 0;
            }
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void SpotlightWindow::Show() {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT& mon = mi.rcMonitor;

    SetWindowPos(hwndBackdrop_, HWND_TOPMOST, mon.left, mon.top, mon.right - mon.left, mon.bottom - mon.top,
                 SWP_SHOWWINDOW);

    query_.clear();
    selected_ = 0;
    RunSearch();
    Layout();

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int wh = rc.bottom - rc.top;
    int ww = rc.right - rc.left;
    if (ww <= 0) ww = kWidth;
    if (wh <= 0) wh = 120;
    int x = mon.left + ((mon.right - mon.left) - ww) / 2;
    int y = mon.top + static_cast<int>((mon.bottom - mon.top) * 0.18);

    theme_ = Theme::Current();
    SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, ww, wh, SWP_SHOWWINDOW);
    EnableGlassEffect(hwnd_, theme_);
    visible_ = true;
    CreateDeviceResources();
    ShowWindow(hwndBackdrop_, SW_SHOWNA);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SpotlightWindow::Hide() {
    visible_ = false;
    ShowWindow(hwnd_, SW_HIDE);
    ShowWindow(hwndBackdrop_, SW_HIDE);
    DisableGlassEffect(hwnd_);
}

void SpotlightWindow::RefreshTheme() {
    theme_ = Theme::Current();
    if (hwndBackdrop_) SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
    if (visible_ && hwnd_) {
        EnableGlassEffect(hwnd_, theme_);
        if (brushWhite_) brushWhite_->SetColor(theme_.text);
        if (brushDim_) brushDim_->SetColor(theme_.textDim);
        if (brushSel_) brushSel_->SetColor(theme_.searchBg);
        if (brushBg_) brushBg_->SetColor(theme_.clear);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SpotlightWindow::RunSearch() {
    static const std::vector<AppItem> empty;
    hits_ = SearchEngine::Query(query_, apps_ ? *apps_ : empty, 24);
    if (selected_ >= static_cast<int>(hits_.size())) selected_ = 0;
    Layout();
}

void SpotlightWindow::Layout() {
    int rows = (std::min)(kMaxVisibleRows, static_cast<int>(hits_.size()));
    int height = 64 + rows * kRowH + (rows > 0 ? 12 : 8);
    SetWindowPos(hwnd_, nullptr, 0, 0, kWidth, height, SWP_NOMOVE | SWP_NOZORDER);
    if (rt_) rt_->Resize(D2D1::SizeU(kWidth, height));

    queryRect_ = D2D1::RectF(20.f, 14.f, static_cast<float>(kWidth - 20), 54.f);
    rowRects_.clear();
    float y = 64.f;
    for (int i = 0; i < rows; ++i) {
        rowRects_.push_back(D2D1::RectF(12.f, y, static_cast<float>(kWidth - 12), y + kRowH - 4.f));
        y += kRowH;
    }
}

void SpotlightWindow::ActivateSelected() {
    if (hits_.empty() || selected_ < 0 || selected_ >= static_cast<int>(hits_.size())) return;
    const auto& hit = hits_[selected_];
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.hwnd = hwnd_;
    sei.lpVerb = L"open";
    sei.lpFile = hit.path.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) Hide();
}

void SpotlightWindow::OnChar(wchar_t ch) {
    if (!visible_) return;
    if (ch == 8) {
        if (!query_.empty()) {
            query_.pop_back();
            selected_ = 0;
            RunSearch();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (ch >= 32) {
        query_.push_back(ch);
        selected_ = 0;
        RunSearch();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SpotlightWindow::OnKeyDown(WPARAM vk) {
    if (!visible_) return;
    if (vk == VK_ESCAPE) {
        Hide();
        return;
    }
    if (vk == VK_RETURN) {
        ActivateSelected();
        return;
    }
    if (vk == VK_DOWN) {
        if (!hits_.empty()) {
            selected_ = (selected_ + 1) % static_cast<int>(hits_.size());
            if (selected_ >= kMaxVisibleRows) selected_ = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (vk == VK_UP) {
        if (!hits_.empty()) {
            selected_ = (selected_ - 1 + static_cast<int>(hits_.size())) % static_cast<int>(hits_.size());
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

bool SpotlightWindow::CreateDeviceResources() {
    if (rt_) return true;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    if (FAILED(d2dFactory_->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                         D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED)),
            D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(rc.right, rc.bottom)), &rt_))) {
        return false;
    }
    theme_ = Theme::Current();
    rt_->CreateSolidColorBrush(theme_.text, &brushWhite_);
    rt_->CreateSolidColorBrush(theme_.textDim, &brushDim_);
    rt_->CreateSolidColorBrush(theme_.searchBg, &brushSel_);
    rt_->CreateSolidColorBrush(theme_.clear, &brushBg_);

    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 22.f, L"tr-TR", &fontQuery_);
    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 15.f, L"tr-TR", &fontTitle_);
    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.f, L"tr-TR", &fontSub_);
    if (fontQuery_) fontQuery_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    icons_ = std::make_unique<IconCache>(rt_.Get());
    return true;
}

void SpotlightWindow::DiscardDeviceResources() {
    if (icons_) icons_->Clear();
    icons_.reset();
    brushWhite_.Reset();
    brushDim_.Reset();
    brushSel_.Reset();
    brushBg_.Reset();
    fontQuery_.Reset();
    fontTitle_.Reset();
    fontSub_.Reset();
    rt_.Reset();
}

void SpotlightWindow::Render() {
    if (!visible_ || !CreateDeviceResources()) return;

    rt_->BeginDraw();
    rt_->Clear(theme_.clear);

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right);
    float h = static_cast<float>(rc.bottom);

    brushWhite_->SetOpacity(0.22f);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f), 16.f, 16.f),
                              brushWhite_.Get(), 1.1f);

    // Query field
    brushSel_->SetOpacity(0.14f);
    rt_->FillRoundedRectangle(D2D1::RoundedRect(queryRect_, 12.f, 12.f), brushSel_.Get());

    std::wstring qtext = query_.empty() ? L"Uygulama veya dosya ara…" : query_;
    brushWhite_->SetOpacity(query_.empty() ? 0.4f : 0.95f);
    rt_->DrawTextW(qtext.c_str(), static_cast<UINT32>(qtext.size()), fontQuery_.Get(),
                   D2D1::RectF(queryRect_.left + 14.f, queryRect_.top, queryRect_.right - 14.f, queryRect_.bottom),
                   brushWhite_.Get());

    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd_, &cursor);

    int rows = static_cast<int>(rowRects_.size());
    for (int i = 0; i < rows; ++i) {
        const auto& hit = hits_[i];
        const auto& row = rowRects_[i];
        bool hover = PtInRectF(row, static_cast<float>(cursor.x), static_cast<float>(cursor.y));
        bool sel = (i == selected_) || hover;
        if (sel) {
            brushSel_->SetOpacity(0.16f);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(row, 10.f, 10.f), brushSel_.Get());
        }

        D2D1_RECT_F iconRc = D2D1::RectF(row.left + 10.f, row.top + 8.f, row.left + 42.f, row.top + 40.f);
        if (icons_) {
            auto* bmp = icons_->Get(hit.iconPath.empty() ? hit.path : hit.iconPath, hit.kind == SearchKind::Folder);
            if (bmp) rt_->DrawBitmap(bmp, iconRc);
        }

        brushWhite_->SetOpacity(0.95f);
        rt_->DrawTextW(hit.title.c_str(), static_cast<UINT32>(hit.title.size()), fontTitle_.Get(),
                       D2D1::RectF(row.left + 52.f, row.top + 6.f, row.right - 12.f, row.top + 28.f), brushWhite_.Get());
        brushDim_->SetOpacity(0.7f);
        rt_->DrawTextW(hit.subtitle.c_str(), static_cast<UINT32>(hit.subtitle.size()), fontSub_.Get(),
                       D2D1::RectF(row.left + 52.f, row.top + 28.f, row.right - 12.f, row.bottom - 4.f), brushDim_.Get());
    }

    if (query_.size() >= 2 && hits_.empty()) {
        brushDim_->SetOpacity(0.7f);
        const wchar_t* empty = L"Sonuç bulunamadı";
        rt_->DrawTextW(empty, static_cast<UINT32>(wcslen(empty)), fontSub_.Get(),
                       D2D1::RectF(20.f, 70.f, w - 20.f, 100.f), brushDim_.Get());
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

}  // namespace orbit
