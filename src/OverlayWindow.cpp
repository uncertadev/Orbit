#include "OverlayWindow.h"

#include "Acrylic.h"
#include "AppScanner.h"

#include <shellapi.h>
#include <windowsx.h>

namespace orbit {
namespace {

constexpr float kSearchHeight = 44.f;
constexpr float kIconSize = 64.f;
constexpr float kLabelHeight = 36.f;
constexpr float kCellPadX = 18.f;
constexpr float kCellPadY = 22.f;
constexpr float kTopMargin = 72.f;
constexpr float kBottomMargin = 56.f;
constexpr UINT_PTR kTimerRender = 1;

NOTIFYICONDATAW MakeTrayData(HWND hwnd) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = OverlayWindow::kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = OverlayWindow::WM_TRAY;
    nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"Orbit — LaunchPad");
    return nid;
}

}  // namespace

OverlayWindow::OverlayWindow() = default;

OverlayWindow::~OverlayWindow() {
    EnsureHotkey(false);
    RemoveTrayIcon();
    DiscardDeviceResources();
    if (hwnd_) DestroyWindow(hwnd_);
}

bool OverlayWindow::Initialize(HINSTANCE instance, const AppConfig& config) {
    instance_ = instance;
    config_ = config;

    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf());
    if (FAILED(hr)) return false;
    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf()));
    if (FAILED(hr)) return false;

    if (!CreateUiWindow()) return false;
    AddTrayIcon();
    EnsureHotkey(true);
    RescanApps();
    return true;
}

bool OverlayWindow::CreateUiWindow() {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"OrbitOverlayWindow";
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        wc.lpszClassName,
        L"Orbit",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, instance_, this);

    return hwnd_ != nullptr;
}

int OverlayWindow::Run() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK OverlayWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OverlayWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<OverlayWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
    return self->HandleMessage(msg, wParam, lParam);
}

LRESULT OverlayWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_DESTROY:
        EnsureHotkey(false);
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    case WM_HOTKEY:
        if (wParam == kHotkeyId) {
            if (visible_) HideLauncher();
            else ShowLauncher();
        }
        return 0;
    case WM_TRAY:
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) ShowTrayMenu();
        else if (lParam == WM_LBUTTONUP) {
            if (visible_) HideLauncher();
            else ShowLauncher();
        }
        return 0;
    case WM_SIZE:
        OnResize(LOWORD(lParam), HIWORD(lParam));
        return 0;
    case WM_DISPLAYCHANGE:
        if (visible_) ShowLauncher();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        Render();
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wParam == kTimerRender) {
            pageAnim_ = Lerp(pageAnim_, static_cast<float>(currentPage_), 0.28f);
            if (std::fabs(pageAnim_ - static_cast<float>(currentPage_)) < 0.01f) {
                pageAnim_ = static_cast<float>(currentPage_);
                KillTimer(hwnd_, kTimerRender);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE: {
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        if (!trackingMouse_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            trackingMouse_ = true;
        }
        (void)x; (void)y;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSELEAVE:
        trackingMouse_ = false;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN: {
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        if (openFolder_) {
            if (!PtInRectF(folderPanelRect_, x, y)) {
                CloseFolder();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            for (auto& child : openFolder_->children) {
                if (PtInRectF(child.bounds, x, y)) {
                    LaunchItem(child);
                    return 0;
                }
            }
            return 0;
        }
        if (HitTestSearch(x, y)) {
            searchFocused_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        int dot = HitTestPageDot(x, y);
        if (dot >= 0) {
            currentPage_ = dot;
            SetTimer(hwnd_, kTimerRender, 16, nullptr);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (auto* item = HitTestItem(x, y)) {
            if (item->isFolder) OpenFolder(item);
            else LaunchItem(*item);
            return 0;
        }
        // Empty area closes launcher (LaunchPad feel)
        HideLauncher();
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (delta < 0 && currentPage_ + 1 < pageCount_) currentPage_++;
        else if (delta > 0 && currentPage_ > 0) currentPage_--;
        ClampPage();
        SetTimer(hwnd_, kTimerRender, 16, nullptr);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_CHAR:
        OnChar(static_cast<wchar_t>(wParam));
        return 0;
    case WM_KEYDOWN:
        OnKeyDown(wParam);
        return 0;
    case WM_SETFOCUS:
        searchFocused_ = true;
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void OverlayWindow::ShowLauncher() {
    MONITORINFO mi{sizeof(mi)};
    HMONITOR mon = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    GetMonitorInfoW(mon, &mi);
    RECT rc = mi.rcMonitor;

    if (config_.ui.showAllMonitors) {
        rc.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
        rc.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        rc.right = rc.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        rc.bottom = rc.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    }

    SetWindowPos(hwnd_, HWND_TOPMOST, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                 SWP_SHOWWINDOW);
    EnableAcrylicBlur(hwnd_, 160, RGB(18, 18, 22));
    visible_ = true;
    searchFocused_ = true;
    query_.clear();
    openFolder_ = nullptr;
    currentPage_ = 0;
    pageAnim_ = 0.f;
    ApplyFilter();
    CreateDeviceResources();
    Layout();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::HideLauncher() {
    visible_ = false;
    openFolder_ = nullptr;
    ShowWindow(hwnd_, SW_HIDE);
    DisableAcrylicBlur(hwnd_);
}

void OverlayWindow::EnsureHotkey(bool enable) {
    if (!hwnd_) return;
    UnregisterHotKey(hwnd_, kHotkeyId);
    if (enable) {
        if (!RegisterHotKey(hwnd_, kHotkeyId, config_.hotkey.modifiers | MOD_NOREPEAT, config_.hotkey.vk)) {
            // Fallback: Ctrl+Alt+Space if Ctrl+Space taken
            RegisterHotKey(hwnd_, kHotkeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_SPACE);
            config_.hotkey.modifiers = MOD_CONTROL | MOD_ALT;
            config_.hotkey.vk = VK_SPACE;
        }
    }
}

void OverlayWindow::AddTrayIcon() {
    auto nid = MakeTrayData(hwnd_);
    Shell_NotifyIconW(NIM_ADD, &nid);
}

void OverlayWindow::RemoveTrayIcon() {
    if (!hwnd_) return;
    auto nid = MakeTrayData(hwnd_);
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void OverlayWindow::ShowTrayMenu() {
    POINT pt;
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Orbit'i Aç");
    AppendMenuW(menu, MF_STRING, 2, L"Uygulamaları Yenile");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    std::wstring hk = L"Kısayol: " + Config::HotkeyLabel(config_.hotkey);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, hk.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 9, L"Çıkış");

    SetForegroundWindow(hwnd_);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd_, WM_NULL, 0, 0);

    if (cmd == 1) ShowLauncher();
    else if (cmd == 2) {
        RescanApps();
        if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (cmd == 9) {
        DestroyWindow(hwnd_);
    }
}

void OverlayWindow::RescanApps() {
    allApps_ = AppScanner::Scan();
    ApplyFilter();
}

void OverlayWindow::ApplyFilter() {
    filtered_.clear();
    openFolder_ = nullptr;
    for (auto& app : allApps_) {
        if (query_.empty()) {
            filtered_.push_back(&app);
            continue;
        }
        if (ContainsInsensitive(app.name, query_)) {
            filtered_.push_back(&app);
            continue;
        }
        if (app.isFolder) {
            for (auto& c : app.children) {
                if (ContainsInsensitive(c.name, query_)) {
                    filtered_.push_back(&c);
                }
            }
        }
    }
    currentPage_ = 0;
    pageAnim_ = 0.f;
    Layout();
}

void OverlayWindow::LaunchItem(const AppItem& item) {
    if (item.isFolder) {
        OpenFolder(const_cast<AppItem*>(&item));
        return;
    }
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.hwnd = hwnd_;
    sei.lpVerb = L"open";
    sei.lpFile = item.targetPath.c_str();
    if (!item.workingDir.empty()) sei.lpDirectory = item.workingDir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) {
        HideLauncher();
    }
}

void OverlayWindow::OpenFolder(AppItem* folder) {
    openFolder_ = folder;
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::CloseFolder() {
    openFolder_ = nullptr;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::OnChar(wchar_t ch) {
    if (!visible_) return;
    if (ch == 8) {  // backspace
        if (!query_.empty()) {
            query_.pop_back();
            ApplyFilter();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (ch == 27) return;  // escape handled in keydown
    if (ch >= 32) {
        query_.push_back(ch);
        ApplyFilter();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OverlayWindow::OnKeyDown(WPARAM vk) {
    if (!visible_) return;
    if (vk == VK_ESCAPE) {
        if (openFolder_) CloseFolder();
        else if (!query_.empty()) {
            query_.clear();
            ApplyFilter();
            InvalidateRect(hwnd_, nullptr, FALSE);
        } else {
            HideLauncher();
        }
        return;
    }
    if (vk == VK_RETURN) {
        if (!filtered_.empty()) {
            // Launch first item on current page
            int perPage = config_.ui.columns * config_.ui.rows;
            int idx = currentPage_ * perPage;
            if (idx >= 0 && idx < static_cast<int>(filtered_.size())) {
                LaunchItem(*filtered_[idx]);
            }
        }
        return;
    }
    if (vk == VK_LEFT || vk == VK_PRIOR) {
        if (currentPage_ > 0) {
            currentPage_--;
            SetTimer(hwnd_, kTimerRender, 16, nullptr);
        }
        return;
    }
    if (vk == VK_RIGHT || vk == VK_NEXT) {
        if (currentPage_ + 1 < pageCount_) {
            currentPage_++;
            SetTimer(hwnd_, kTimerRender, 16, nullptr);
        }
        return;
    }
    if (vk == VK_DELETE && (GetKeyState(VK_CONTROL) & 0x8000)) {
        query_.clear();
        ApplyFilter();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OverlayWindow::ClampPage() {
    if (pageCount_ < 1) pageCount_ = 1;
    if (currentPage_ < 0) currentPage_ = 0;
    if (currentPage_ >= pageCount_) currentPage_ = pageCount_ - 1;
}

bool OverlayWindow::CreateDeviceResources() {
    if (rt_) return true;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);
    HRESULT hr = d2dFactory_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                     D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED)),
        D2D1::HwndRenderTargetProperties(hwnd_, size),
        &rt_);
    if (FAILED(hr)) return false;

    rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.95f), &brushWhite_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.45f), &brushDim_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.72f, 1.f, 1.f), &brushAccent_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.08f, 0.1f, 0.72f), &brushPanel_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.14f), &brushSearchBg_);

    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 28.f, L"tr-TR",
                                     &fontTitle_);
    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.f, L"tr-TR",
                                     &fontLabel_);
    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 18.f, L"tr-TR",
                                     &fontSearch_);
    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.f, L"tr-TR",
                                     &fontHint_);
    if (fontLabel_) {
        fontLabel_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fontLabel_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        fontLabel_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    }
    if (fontTitle_) {
        fontTitle_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (fontSearch_) {
        fontSearch_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (fontHint_) {
        fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    icons_ = std::make_unique<IconCache>(rt_.Get());
    return true;
}

void OverlayWindow::DiscardDeviceResources() {
    if (icons_) icons_->Clear();
    icons_.reset();
    brushWhite_.Reset();
    brushDim_.Reset();
    brushAccent_.Reset();
    brushPanel_.Reset();
    brushSearchBg_.Reset();
    fontTitle_.Reset();
    fontLabel_.Reset();
    fontSearch_.Reset();
    fontHint_.Reset();
    rt_.Reset();
}

void OverlayWindow::OnResize(UINT width, UINT height) {
    if (rt_) {
        rt_->Resize(D2D1::SizeU(width, height));
        Layout();
    }
}

void OverlayWindow::Layout() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right - rc.left);
    float h = static_cast<float>(rc.bottom - rc.top);

    float searchW = (std::min)(520.f, w * 0.45f);
    searchRect_ = D2D1::RectF((w - searchW) * 0.5f, kTopMargin, (w + searchW) * 0.5f, kTopMargin + kSearchHeight);

    gridRect_ = D2D1::RectF(w * 0.08f, searchRect_.bottom + 36.f, w * 0.92f, h - kBottomMargin);

    int cols = (std::max)(1, config_.ui.columns);
    int rows = (std::max)(1, config_.ui.rows);
    int perPage = cols * rows;
    pageCount_ = (std::max)(1, static_cast<int>((filtered_.size() + perPage - 1) / perPage));
    ClampPage();

    float cellW = (gridRect_.right - gridRect_.left) / cols;
    float cellH = (gridRect_.bottom - gridRect_.top) / rows;

    for (size_t i = 0; i < filtered_.size(); ++i) {
        auto* item = filtered_[i];
        int page = static_cast<int>(i) / perPage;
        int local = static_cast<int>(i) % perPage;
        int c = local % cols;
        int r = local / cols;
        item->pageIndex = page;

        float cx = gridRect_.left + (c + 0.5f) * cellW;
        float cy = gridRect_.top + (r + 0.5f) * cellH - 8.f;
        float half = kIconSize * 0.5f;
        item->bounds = D2D1::RectF(cx - half - kCellPadX, cy - half - 8.f,
                                   cx + half + kCellPadX, cy + half + kLabelHeight + kCellPadY);
        // Store icon center in bounds via slightly tighter icon rect in render
    }

    if (openFolder_) {
        float pw = (std::min)(720.f, w * 0.7f);
        float ph = (std::min)(480.f, h * 0.55f);
        folderPanelRect_ = D2D1::RectF((w - pw) * 0.5f, (h - ph) * 0.5f, (w + pw) * 0.5f, (h + ph) * 0.5f);

        const int fcols = 5;
        float pad = 28.f;
        float iw = (folderPanelRect_.right - folderPanelRect_.left - pad * 2) / fcols;
        float top = folderPanelRect_.top + 64.f;
        for (size_t i = 0; i < openFolder_->children.size(); ++i) {
            int c = static_cast<int>(i) % fcols;
            int r = static_cast<int>(i) / fcols;
            float cx = folderPanelRect_.left + pad + (c + 0.5f) * iw;
            float cy = top + r * (kIconSize + kLabelHeight + 24.f) + kIconSize * 0.5f;
            float half = kIconSize * 0.5f;
            openFolder_->children[i].bounds =
                D2D1::RectF(cx - half - 10.f, cy - half - 4.f, cx + half + 10.f, cy + half + kLabelHeight + 8.f);
        }
    }
}

AppItem* OverlayWindow::HitTestItem(float x, float y) {
    for (auto* item : filtered_) {
        if (item->pageIndex != currentPage_) continue;
        // Icon-centric hit: shrink to icon+label area visually around center
        float cx = (item->bounds.left + item->bounds.right) * 0.5f;
        float cy = item->bounds.top + 8.f + kIconSize * 0.5f;
        D2D1_RECT_F hit = D2D1::RectF(cx - kIconSize * 0.7f, cy - kIconSize * 0.7f,
                                      cx + kIconSize * 0.7f, cy + kIconSize * 0.7f + kLabelHeight);
        if (PtInRectF(hit, x, y)) return item;
    }
    return nullptr;
}

int OverlayWindow::HitTestPageDot(float x, float y) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right);
    float h = static_cast<float>(rc.bottom);
    float spacing = 16.f;
    float total = (pageCount_ - 1) * spacing;
    float startX = (w - total) * 0.5f;
    float cy = h - 28.f;
    for (int i = 0; i < pageCount_; ++i) {
        float cx = startX + i * spacing;
        if (std::hypot(x - cx, y - cy) <= 10.f) return i;
    }
    return -1;
}

bool OverlayWindow::HitTestSearch(float x, float y) const {
    return PtInRectF(searchRect_, x, y);
}

void OverlayWindow::Render() {
    if (!visible_) return;
    if (!CreateDeviceResources()) return;

    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd_, &cursor);
    float mx = static_cast<float>(cursor.x);
    float my = static_cast<float>(cursor.y);

    rt_->BeginDraw();
    // Transparent clear so acrylic shows through
    rt_->Clear(D2D1::ColorF(0.05f, 0.05f, 0.07f, 0.35f));

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right);
    float h = static_cast<float>(rc.bottom);

    // Brand
    brushWhite_->SetOpacity(0.9f);
    rt_->DrawTextW(L"Orbit", 5, fontTitle_.Get(), D2D1::RectF(0, 18, w, 56), brushWhite_.Get());

    // Search box
    D2D1_ROUNDED_RECT searchRR = D2D1::RoundedRect(searchRect_, 22.f, 22.f);
    brushSearchBg_->SetOpacity(searchFocused_ ? 0.22f : 0.14f);
    rt_->FillRoundedRectangle(searchRR, brushSearchBg_.Get());
    brushWhite_->SetOpacity(0.35f);
    rt_->DrawRoundedRectangle(searchRR, brushWhite_.Get(), 1.f);

    std::wstring searchText = query_.empty() ? L"Uygulama ara…" : query_;
    brushWhite_->SetOpacity(query_.empty() ? 0.45f : 0.95f);
    D2D1_RECT_F textRc = D2D1::RectF(searchRect_.left + 18.f, searchRect_.top, searchRect_.right - 18.f, searchRect_.bottom);
    rt_->DrawTextW(searchText.c_str(), static_cast<UINT32>(searchText.size()), fontSearch_.Get(), textRc, brushWhite_.Get());

    // Hint
    std::wstring hint = Config::HotkeyLabel(config_.hotkey) + L"  ·  Esc kapat  ·  Fare tekeri sayfa";
    brushDim_->SetOpacity(0.7f);
    rt_->DrawTextW(hint.c_str(), static_cast<UINT32>(hint.size()), fontHint_.Get(),
                   D2D1::RectF(0, searchRect_.bottom + 8.f, w, searchRect_.bottom + 30.f), brushDim_.Get());

    if (filtered_.empty()) {
        brushWhite_->SetOpacity(0.55f);
        const wchar_t* empty = L"Uygulama bulunamadı";
        rt_->DrawTextW(empty, static_cast<UINT32>(wcslen(empty)), fontSearch_.Get(),
                       D2D1::RectF(0, h * 0.45f, w, h * 0.45f + 40.f), brushWhite_.Get());
    } else {
        float pageWidth = gridRect_.right - gridRect_.left + 40.f;
        float offset = (pageAnim_ - static_cast<float>(currentPage_)) * pageWidth;

        for (auto* item : filtered_) {
            if (item->pageIndex < currentPage_ - 1 || item->pageIndex > currentPage_ + 1) continue;

            float pageShift = (static_cast<float>(item->pageIndex) - pageAnim_) * pageWidth;
            float cx = (item->bounds.left + item->bounds.right) * 0.5f + pageShift - offset * 0.0f;
            // Use pageAnim based shift from layout coords that were computed for absolute pages
            cx = (item->bounds.left + item->bounds.right) * 0.5f +
                 (static_cast<float>(item->pageIndex) - pageAnim_) * pageWidth;
            float cy = item->bounds.top + 8.f + kIconSize * 0.5f;

            bool hover = !openFolder_ && std::fabs(static_cast<float>(item->pageIndex) - pageAnim_) < 0.1f &&
                         PtInRectF(D2D1::RectF(cx - 48, cy - 48, cx + 48, cy + 70), mx, my);
            float scale = hover ? 1.08f : 1.f;
            float icon = kIconSize * scale;
            D2D1_RECT_F iconRc = D2D1::RectF(cx - icon * 0.5f, cy - icon * 0.5f, cx + icon * 0.5f, cy + icon * 0.5f);

            if (hover) {
                D2D1_ROUNDED_RECT glow = D2D1::RoundedRect(
                    D2D1::RectF(cx - 46, cy - 46, cx + 46, cy + 58), 18.f, 18.f);
                brushSearchBg_->SetOpacity(0.18f);
                rt_->FillRoundedRectangle(glow, brushSearchBg_.Get());
            }

            if (icons_) {
                auto* bmp = icons_->Get(item->iconPath.empty() ? item->targetPath : item->iconPath, item->isFolder);
                if (bmp) {
                    rt_->DrawBitmap(bmp, iconRc, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                } else {
                    brushAccent_->SetOpacity(0.9f);
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(iconRc, 14.f, 14.f), brushAccent_.Get());
                }
            }

            if (item->isFolder) {
                // Small badge
                D2D1_ELLIPSE badge = D2D1::Ellipse(D2D1::Point2F(iconRc.right - 4.f, iconRc.top + 4.f), 7.f, 7.f);
                brushAccent_->SetOpacity(1.f);
                rt_->FillEllipse(badge, brushAccent_.Get());
            }

            brushWhite_->SetOpacity(0.92f);
            D2D1_RECT_F labelRc = D2D1::RectF(cx - 54.f, iconRc.bottom + 6.f, cx + 54.f, iconRc.bottom + 6.f + kLabelHeight);
            rt_->DrawTextW(item->name.c_str(), static_cast<UINT32>(item->name.size()), fontLabel_.Get(), labelRc,
                           brushWhite_.Get());
        }
    }

    // Page dots
    if (pageCount_ > 1 && !openFolder_) {
        float spacing = 16.f;
        float total = (pageCount_ - 1) * spacing;
        float startX = (w - total) * 0.5f;
        float cy = h - 28.f;
        for (int i = 0; i < pageCount_; ++i) {
            float cx = startX + i * spacing;
            float radius = (i == currentPage_) ? 4.5f : 3.2f;
            brushWhite_->SetOpacity(i == currentPage_ ? 0.95f : 0.35f);
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brushWhite_.Get());
        }
    }

    // Folder panel
    if (openFolder_) {
        brushPanel_->SetOpacity(0.55f);
        rt_->FillRectangle(D2D1::RectF(0, 0, w, h), brushPanel_.Get());

        D2D1_ROUNDED_RECT panel = D2D1::RoundedRect(folderPanelRect_, 24.f, 24.f);
        brushPanel_->SetOpacity(0.92f);
        // darker panel fill
        ComPtr<ID2D1SolidColorBrush> panelBrush;
        rt_->CreateSolidColorBrush(D2D1::ColorF(0.12f, 0.12f, 0.14f, 0.94f), &panelBrush);
        rt_->FillRoundedRectangle(panel, panelBrush.Get());
        brushWhite_->SetOpacity(0.2f);
        rt_->DrawRoundedRectangle(panel, brushWhite_.Get(), 1.2f);

        brushWhite_->SetOpacity(0.95f);
        std::wstring title = openFolder_->name;
        rt_->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), fontSearch_.Get(),
                       D2D1::RectF(folderPanelRect_.left, folderPanelRect_.top + 18.f, folderPanelRect_.right,
                                   folderPanelRect_.top + 52.f),
                       brushWhite_.Get());

        for (auto& child : openFolder_->children) {
            float cx = (child.bounds.left + child.bounds.right) * 0.5f;
            float cy = child.bounds.top + 4.f + kIconSize * 0.5f;
            bool hover = PtInRectF(child.bounds, mx, my);
            float icon = kIconSize * (hover ? 1.08f : 1.f);
            D2D1_RECT_F iconRc = D2D1::RectF(cx - icon * 0.5f, cy - icon * 0.5f, cx + icon * 0.5f, cy + icon * 0.5f);
            if (icons_) {
                auto* bmp = icons_->Get(child.iconPath.empty() ? child.targetPath : child.iconPath, false);
                if (bmp) rt_->DrawBitmap(bmp, iconRc);
            }
            brushWhite_->SetOpacity(0.92f);
            D2D1_RECT_F labelRc = D2D1::RectF(cx - 50.f, iconRc.bottom + 6.f, cx + 50.f, iconRc.bottom + 34.f);
            rt_->DrawTextW(child.name.c_str(), static_cast<UINT32>(child.name.size()), fontLabel_.Get(), labelRc,
                           brushWhite_.Get());
        }
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
    }
}

}  // namespace orbit
