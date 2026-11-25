#include "OverlayWindow.h"

#include "Acrylic.h"
#include "AppLibrary.h"

#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>

namespace orbit {
namespace {

constexpr float kSearchHeight = 40.f;
constexpr float kIconSize = 72.f;
constexpr float kLabelHeight = 34.f;

NOTIFYICONDATAW MakeTrayData(HWND hwnd) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = OverlayWindow::kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = OverlayWindow::WM_TRAY;
    nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"Orbit");
    return nid;
}

}  // namespace

OverlayWindow::OverlayWindow() {
    addButton_.name = L"Ekle";
    addButton_.isAddButton = true;
}

OverlayWindow::~OverlayWindow() {
    EnsureHotkey(false);
    if (hwnd_) hotCorner_.Stop(hwnd_, kTimerHotCorner);
    RemoveTrayIcon();
    DiscardDeviceResources();
    if (hwnd_) DestroyWindow(hwnd_);
    if (hwndBackdrop_) DestroyWindow(hwndBackdrop_);
}

void OverlayWindow::HotCornerThunk(void* ctx) {
    auto* self = static_cast<OverlayWindow*>(ctx);
    if (!self) return;
    if (self->spotlight_.IsVisible()) self->spotlight_.Hide();
    if (!self->visible_) self->ShowLauncher();
}

bool OverlayWindow::Initialize(HINSTANCE instance, const AppConfig& config) {
    instance_ = instance;
    config_ = config;

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
        return false;
    }

    if (!CreateWindows()) return false;
    if (!spotlight_.Initialize(instance, hwnd_)) return false;

    AddTrayIcon();
    EnsureHotkey(true);
    ReloadLibrary();
    spotlight_.SetApps(&allApps_);

    hotCorner_.Configure(config_.hotCorner);
    hotCorner_.SetCallback(&OverlayWindow::HotCornerThunk, this);
    hotCorner_.Start(hwnd_, kTimerHotCorner);
    return true;
}

bool OverlayWindow::CreateWindows() {
    WNDCLASSEXW backdropWc{sizeof(backdropWc)};
    backdropWc.lpfnWndProc = BackdropProc;
    backdropWc.hInstance = instance_;
    backdropWc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    backdropWc.lpszClassName = L"OrbitBackdrop";
    backdropWc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    RegisterClassExW(&backdropWc);

    WNDCLASSEXW panelWc{sizeof(panelWc)};
    panelWc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    panelWc.lpfnWndProc = PanelProc;
    panelWc.hInstance = instance_;
    panelWc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    panelWc.lpszClassName = L"OrbitOverlayWindow";
    panelWc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    if (!RegisterClassExW(&panelWc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    hwndBackdrop_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"OrbitBackdrop", L"",
                                    WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance_, this);
    if (!hwndBackdrop_) return false;
    SetLayeredWindowAttributes(hwndBackdrop_, 0, 90, LWA_ALPHA);

    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"OrbitOverlayWindow", L"Orbit", WS_POPUP, 0, 0,
                            kPanelW, kPanelH, nullptr, nullptr, instance_, this);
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

LRESULT CALLBACK OverlayWindow::BackdropProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) {
        self->HideLauncher();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK OverlayWindow::PanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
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
    return self->HandlePanelMessage(msg, wParam, lParam);
}

LRESULT OverlayWindow::HandlePanelMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_DESTROY:
        EnsureHotkey(false);
        hotCorner_.Stop(hwnd_, kTimerHotCorner);
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    case WM_HOTKEY:
        if (wParam == kHotkeyId) ShowSpotlight();
        return 0;
    case WM_TIMER:
        if (wParam == kTimerHotCorner) {
            if (!visible_ && !spotlight_.IsVisible()) hotCorner_.OnTimer();
            return 0;
        }
        if (wParam == kTimerRender) {
            pageAnim_ = Lerp(pageAnim_, static_cast<float>(currentPage_), 0.28f);
            if (std::fabs(pageAnim_ - static_cast<float>(currentPage_)) < 0.01f) {
                pageAnim_ = static_cast<float>(currentPage_);
                KillTimer(hwnd_, kTimerRender);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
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
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        Render();
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!trackingMouse_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            trackingMouse_ = true;
        }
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
        if (HitTestAddButton(x, y)) {
            PromptAddItem();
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
            if (item->isAddButton) PromptAddItem();
            else if (item->isFolder) OpenFolder(item);
            else LaunchItem(*item);
        }
        return 0;
    }
    case WM_RBUTTONUP: {
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        if (auto* item = HitTestItem(x, y); item && !item->isAddButton) {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(hwnd_, &pt);
            ShowItemContextMenu(item, pt);
        }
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
    case WM_DROPFILES: {
        auto drop = reinterpret_cast<HDROP>(wParam);
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        bool added = false;
        for (UINT i = 0; i < count; ++i) {
            wchar_t path[MAX_PATH]{};
            DragQueryFileW(drop, i, path, MAX_PATH);
            if (auto item = AppLibrary::FromPath(path)) {
                allApps_.push_back(std::move(*item));
                added = true;
            }
        }
        DragFinish(drop);
        if (added) {
            PersistLibrary();
            ApplyFilter();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void OverlayWindow::ShowSpotlight() {
    if (visible_) HideLauncher();
    if (spotlight_.IsVisible()) spotlight_.Hide();
    else {
        spotlight_.SetApps(&allApps_);
        spotlight_.Show();
    }
}

void OverlayWindow::ShowLauncher() {
    if (spotlight_.IsVisible()) spotlight_.Hide();

    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT& monRc = mi.rcMonitor;

    SetWindowPos(hwndBackdrop_, HWND_TOPMOST, monRc.left, monRc.top, monRc.right - monRc.left,
                 monRc.bottom - monRc.top, SWP_SHOWWINDOW);

    int panelW = (std::min)(kPanelW, static_cast<int>((monRc.right - monRc.left) * 0.82));
    int panelH = (std::min)(kPanelH, static_cast<int>((monRc.bottom - monRc.top) * 0.78));
    int x = monRc.left + ((monRc.right - monRc.left) - panelW) / 2;
    int y = monRc.top + ((monRc.bottom - monRc.top) - panelH) / 2;

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, panelW, panelH, SWP_SHOWWINDOW);
    EnableGlassEffect(hwnd_);
    DragAcceptFiles(hwnd_, TRUE);

    visible_ = true;
    searchFocused_ = true;
    query_.clear();
    openFolder_ = nullptr;
    currentPage_ = 0;
    pageAnim_ = 0.f;
    ApplyFilter();
    CreateDeviceResources();
    Layout();
    ShowWindow(hwndBackdrop_, SW_SHOWNA);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::HideLauncher() {
    visible_ = false;
    openFolder_ = nullptr;
    ShowWindow(hwnd_, SW_HIDE);
    ShowWindow(hwndBackdrop_, SW_HIDE);
    DisableGlassEffect(hwnd_);
    hotCorner_.NotifyClosed();
}

void OverlayWindow::EnsureHotkey(bool enable) {
    if (!hwnd_) return;
    UnregisterHotKey(hwnd_, kHotkeyId);
    if (enable) {
        auto& hk = config_.spotlightHotkey;
        if (!RegisterHotKey(hwnd_, kHotkeyId, hk.modifiers | MOD_NOREPEAT, hk.vk)) {
            RegisterHotKey(hwnd_, kHotkeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_SPACE);
            config_.spotlightHotkey.modifiers = MOD_CONTROL | MOD_ALT;
            config_.spotlightHotkey.vk = VK_SPACE;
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

void OverlayWindow::CycleHotCorner() {
    switch (config_.hotCorner.corner) {
    case HotCornerPosition::TopLeft: config_.hotCorner.corner = HotCornerPosition::TopRight; break;
    case HotCornerPosition::TopRight: config_.hotCorner.corner = HotCornerPosition::BottomRight; break;
    case HotCornerPosition::BottomRight: config_.hotCorner.corner = HotCornerPosition::BottomLeft; break;
    case HotCornerPosition::BottomLeft: config_.hotCorner.corner = HotCornerPosition::Disabled; break;
    default: config_.hotCorner.corner = HotCornerPosition::TopLeft; break;
    }
    hotCorner_.Configure(config_.hotCorner);
    Config::Save(config_);
    if (config_.hotCorner.corner == HotCornerPosition::Disabled) hotCorner_.Stop(hwnd_, kTimerHotCorner);
    else hotCorner_.Start(hwnd_, kTimerHotCorner);
}

void OverlayWindow::ShowTrayMenu() {
    POINT pt;
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"LaunchPad'i Aç");
    AppendMenuW(menu, MF_STRING, 2, L"Spotlight'ı Aç");
    AppendMenuW(menu, MF_STRING, 3, L"Kısayol Ekle…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    std::wstring corner = L"Köşe: " + Config::CornerLabel(config_.hotCorner.corner) + L" (değiştir)";
    AppendMenuW(menu, MF_STRING, 4, corner.c_str());
    std::wstring hk = L"Spotlight: " + Config::HotkeyLabel(config_.spotlightHotkey);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, hk.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 5, L"Varsayılan kısayollara sıfırla");
    AppendMenuW(menu, MF_STRING, 9, L"Çıkış");

    SetForegroundWindow(hwnd_);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd_, WM_NULL, 0, 0);

    if (cmd == 1) ShowLauncher();
    else if (cmd == 2) ShowSpotlight();
    else if (cmd == 3) {
        ShowLauncher();
        PromptAddItem();
    } else if (cmd == 4) {
        CycleHotCorner();
    } else if (cmd == 5) {
        allApps_ = AppLibrary::DefaultItems();
        PersistLibrary();
        ApplyFilter();
        if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (cmd == 9) {
        DestroyWindow(hwnd_);
    }
}

void OverlayWindow::ShowItemContextMenu(AppItem* item, POINT screenPt) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Aç");
    AppendMenuW(menu, MF_STRING, 2, L"Orbit'ten Kaldır");
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, screenPt.x, screenPt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) LaunchItem(*item);
    else if (cmd == 2) RemoveItem(item);
}

void OverlayWindow::ReloadLibrary() {
    allApps_ = AppLibrary::LoadOrCreateDefaults();
    ApplyFilter();
}

void OverlayWindow::PersistLibrary() {
    AppLibrary::Save(allApps_);
}

void OverlayWindow::ApplyFilter() {
    filtered_.clear();
    openFolder_ = nullptr;
    for (auto& app : allApps_) {
        if (query_.empty() || ContainsInsensitive(app.name, query_)) {
            filtered_.push_back(&app);
            continue;
        }
        if (app.isFolder) {
            for (auto& c : app.children) {
                if (ContainsInsensitive(c.name, query_)) filtered_.push_back(&c);
            }
        }
    }
    if (query_.empty()) filtered_.push_back(&addButton_);
    currentPage_ = 0;
    pageAnim_ = 0.f;
    Layout();
}

void OverlayWindow::LaunchItem(const AppItem& item) {
    if (item.isAddButton) {
        PromptAddItem();
        return;
    }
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
    if (ShellExecuteExW(&sei)) HideLauncher();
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

void OverlayWindow::PromptAddItem() {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Uygulama / Kısayol\0*.lnk;*.exe;*.bat;*.cmd\0Tüm Dosyalar\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    ofn.lpstrTitle = L"Orbit'e kısayol ekle";
    if (!GetOpenFileNameW(&ofn)) return;
    if (auto item = AppLibrary::FromPath(file)) {
        allApps_.push_back(std::move(*item));
        PersistLibrary();
        ApplyFilter();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OverlayWindow::RemoveItem(AppItem* item) {
    if (!item || item->isAddButton) return;
    allApps_.erase(std::remove_if(allApps_.begin(), allApps_.end(),
                                  [&](const AppItem& a) {
                                      return &a == item ||
                                             (a.targetPath == item->targetPath && a.name == item->name);
                                  }),
                   allApps_.end());
    PersistLibrary();
    ApplyFilter();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::OnChar(wchar_t ch) {
    if (!visible_) return;
    if (ch == 8) {
        if (!query_.empty()) {
            query_.pop_back();
            ApplyFilter();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (ch == 27) return;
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
        for (auto* item : filtered_) {
            if (item->pageIndex == currentPage_ && !item->isAddButton) {
                LaunchItem(*item);
                return;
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
    if (FAILED(d2dFactory_->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                         D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED)),
            D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(rc.right, rc.bottom)), &rt_))) {
        return false;
    }

    rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.95f), &brushWhite_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.45f), &brushDim_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.72f, 1.f, 1.f), &brushAccent_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.08f, 0.1f, 0.55f), &brushPanel_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.14f), &brushSearchBg_);

    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 22.f, L"tr-TR", &fontTitle_);
    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.f, L"tr-TR", &fontLabel_);
    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 16.f, L"tr-TR", &fontSearch_);
    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.f, L"tr-TR", &fontHint_);
    if (fontLabel_) {
        fontLabel_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fontLabel_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    }
    if (fontTitle_) fontTitle_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    if (fontSearch_) fontSearch_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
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

    float searchW = (std::min)(420.f, w * 0.48f);
    searchRect_ = D2D1::RectF((w - searchW) * 0.5f, 56.f, (w + searchW) * 0.5f, 56.f + kSearchHeight);
    gridRect_ = D2D1::RectF(48.f, searchRect_.bottom + 28.f, w - 48.f, h - 48.f);

    int cols = (std::max)(1, config_.ui.columns);
    int rows = (std::max)(1, config_.ui.rows);
    int perPage = cols * rows;
    pageCount_ = (std::max)(1, static_cast<int>((filtered_.size() + perPage - 1) / perPage));
    ClampPage();

    float cellW = (gridRect_.right - gridRect_.left) / cols;
    float cellH = (gridRect_.bottom - gridRect_.top) / rows;
    addButtonRect_ = {};

    for (size_t i = 0; i < filtered_.size(); ++i) {
        auto* item = filtered_[i];
        int page = static_cast<int>(i) / perPage;
        int local = static_cast<int>(i) % perPage;
        int c = local % cols;
        int r = local / cols;
        item->pageIndex = page;
        float cx = gridRect_.left + (c + 0.5f) * cellW;
        float cy = gridRect_.top + (r + 0.5f) * cellH - 6.f;
        float half = kIconSize * 0.5f;
        item->bounds = D2D1::RectF(cx - half - 16.f, cy - half - 8.f, cx + half + 16.f, cy + half + kLabelHeight + 16.f);
        if (item->isAddButton) addButtonRect_ = item->bounds;
    }

    if (openFolder_) {
        float pw = (std::min)(640.f, w * 0.82f);
        float ph = (std::min)(420.f, h * 0.7f);
        folderPanelRect_ = D2D1::RectF((w - pw) * 0.5f, (h - ph) * 0.5f, (w + pw) * 0.5f, (h + ph) * 0.5f);
    }
}

AppItem* OverlayWindow::HitTestItem(float x, float y) {
    for (auto* item : filtered_) {
        if (item->pageIndex != currentPage_) continue;
        float cx = (item->bounds.left + item->bounds.right) * 0.5f;
        float cy = item->bounds.top + 8.f + kIconSize * 0.5f;
        if (PtInRectF(D2D1::RectF(cx - 48.f, cy - 48.f, cx + 48.f, cy + 70.f), x, y)) return item;
    }
    return nullptr;
}

int OverlayWindow::HitTestPageDot(float x, float y) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right);
    float h = static_cast<float>(rc.bottom);
    float spacing = 14.f;
    float total = (pageCount_ - 1) * spacing;
    float startX = (w - total) * 0.5f;
    float cy = h - 22.f;
    for (int i = 0; i < pageCount_; ++i) {
        if (std::hypot(x - (startX + i * spacing), y - cy) <= 9.f) return i;
    }
    return -1;
}

bool OverlayWindow::HitTestSearch(float x, float y) const { return PtInRectF(searchRect_, x, y); }
bool OverlayWindow::HitTestAddButton(float x, float y) const { return PtInRectF(addButtonRect_, x, y); }

void OverlayWindow::Render() {
    if (!visible_ || !CreateDeviceResources()) return;

    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd_, &cursor);
    float mx = static_cast<float>(cursor.x);
    float my = static_cast<float>(cursor.y);

    rt_->BeginDraw();
    rt_->Clear(D2D1::ColorF(0.10f, 0.12f, 0.16f, 0.70f));

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right);
    float h = static_cast<float>(rc.bottom);

    brushWhite_->SetOpacity(0.22f);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f), 20.f, 20.f),
                              brushWhite_.Get(), 1.2f);

    brushWhite_->SetOpacity(0.95f);
    rt_->DrawTextW(L"Orbit", 5, fontTitle_.Get(), D2D1::RectF(28.f, 18.f, 200.f, 48.f), brushWhite_.Get());
    brushDim_->SetOpacity(0.7f);
    const wchar_t* subtitle = L"Uygulamalar";
    rt_->DrawTextW(subtitle, static_cast<UINT32>(wcslen(subtitle)), fontHint_.Get(),
                   D2D1::RectF(28.f, 42.f, 220.f, 60.f), brushDim_.Get());

    D2D1_ROUNDED_RECT searchRR = D2D1::RoundedRect(searchRect_, 20.f, 20.f);
    brushSearchBg_->SetOpacity(searchFocused_ ? 0.20f : 0.12f);
    rt_->FillRoundedRectangle(searchRR, brushSearchBg_.Get());
    brushWhite_->SetOpacity(0.28f);
    rt_->DrawRoundedRectangle(searchRR, brushWhite_.Get(), 1.f);

    std::wstring searchText = query_.empty() ? L"Uygulama ara…" : query_;
    brushWhite_->SetOpacity(query_.empty() ? 0.42f : 0.95f);
    rt_->DrawTextW(searchText.c_str(), static_cast<UINT32>(searchText.size()), fontSearch_.Get(),
                   D2D1::RectF(searchRect_.left + 16.f, searchRect_.top, searchRect_.right - 16.f, searchRect_.bottom),
                   brushWhite_.Get());

    float pageWidth = gridRect_.right - gridRect_.left + 32.f;
    for (auto* item : filtered_) {
        if (item->pageIndex < currentPage_ - 1 || item->pageIndex > currentPage_ + 1) continue;
        float cx = (item->bounds.left + item->bounds.right) * 0.5f +
                   (static_cast<float>(item->pageIndex) - pageAnim_) * pageWidth;
        float cy = item->bounds.top + 8.f + kIconSize * 0.5f;
        bool hover = !openFolder_ && std::fabs(static_cast<float>(item->pageIndex) - pageAnim_) < 0.1f &&
                     PtInRectF(D2D1::RectF(cx - 48, cy - 48, cx + 48, cy + 70), mx, my);
        float icon = kIconSize * (hover ? 1.08f : 1.f);
        D2D1_RECT_F iconRc = D2D1::RectF(cx - icon * 0.5f, cy - icon * 0.5f, cx + icon * 0.5f, cy + icon * 0.5f);

        if (hover) {
            brushSearchBg_->SetOpacity(0.16f);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 50, cy - 50, cx + 50, cy + 62), 18.f, 18.f),
                                      brushSearchBg_.Get());
        }

        if (item->isAddButton) {
            brushSearchBg_->SetOpacity(0.14f);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(iconRc, 18.f, 18.f), brushSearchBg_.Get());
            brushWhite_->SetOpacity(0.85f);
            float midX = (iconRc.left + iconRc.right) * 0.5f;
            float midY = (iconRc.top + iconRc.bottom) * 0.5f;
            rt_->DrawLine(D2D1::Point2F(midX - 14, midY), D2D1::Point2F(midX + 14, midY), brushWhite_.Get(), 3.f);
            rt_->DrawLine(D2D1::Point2F(midX, midY - 14), D2D1::Point2F(midX, midY + 14), brushWhite_.Get(), 3.f);
        } else if (icons_) {
            auto* bmp = icons_->Get(item->iconPath.empty() ? item->targetPath : item->iconPath, item->isFolder);
            if (bmp) rt_->DrawBitmap(bmp, iconRc, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            else {
                brushAccent_->SetOpacity(0.9f);
                rt_->FillRoundedRectangle(D2D1::RoundedRect(iconRc, 16.f, 16.f), brushAccent_.Get());
            }
        }

        brushWhite_->SetOpacity(0.92f);
        rt_->DrawTextW(item->name.c_str(), static_cast<UINT32>(item->name.size()), fontLabel_.Get(),
                       D2D1::RectF(cx - 56.f, iconRc.bottom + 6.f, cx + 56.f, iconRc.bottom + 6.f + kLabelHeight),
                       brushWhite_.Get());
    }

    if (pageCount_ > 1 && !openFolder_) {
        float spacing = 14.f;
        float total = (pageCount_ - 1) * spacing;
        float startX = (w - total) * 0.5f;
        for (int i = 0; i < pageCount_; ++i) {
            brushWhite_->SetOpacity(i == currentPage_ ? 0.95f : 0.32f);
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(startX + i * spacing, h - 22.f),
                                           i == currentPage_ ? 4.2f : 3.f, i == currentPage_ ? 4.2f : 3.f),
                             brushWhite_.Get());
        }
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

}  // namespace orbit
