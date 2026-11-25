#include "OverlayWindow.h"

#include "Acrylic.h"
#include "AppLibrary.h"
#include "Prompt.h"

#include <commdlg.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <windowsx.h>

namespace orbit {
namespace {

constexpr float kSearchHeight = 40.f;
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
    theme_ = Theme::Current();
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
    // Köşeye tekrar gelince: açıksa kapat, kapalıysa aç
    if (self->visible_) self->HideLauncher();
    else self->ShowLauncher();
}

bool OverlayWindow::Initialize(HINSTANCE instance, const AppConfig& config) {
    instance_ = instance;
    config_ = config;
    theme_ = Theme::Current();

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
    SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);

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
    if ((msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) && !self->suppressBackdropClose_) {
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
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS;
    case WM_NCHITTEST: {
        // Acrylic / şeffaf cam tıklamayı alta (backdrop) geçirmesin
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        if (pt.x >= rc.left && pt.x < rc.right && pt.y >= rc.top && pt.y < rc.bottom) {
            return HTCLIENT;
        }
        return HTTRANSPARENT;
    }
    case WM_SETTINGCHANGE:
        if (lParam && wcscmp(reinterpret_cast<LPCWSTR>(lParam), L"ImmersiveColorSet") == 0) {
            RefreshTheme();
        }
        return 0;
    case WM_HOTKEY:
        if (wParam == kHotkeyId) ShowSpotlight();
        return 0;
    case WM_TIMER:
        if (wParam == kTimerUnsuppress) {
            KillTimer(hwnd_, kTimerUnsuppress);
            suppressBackdropClose_ = false;
            return 0;
        }
        if (wParam == kTimerHotCorner) {
            // LaunchPad açıkken de dinle — köşeye tekrar gelince kapansın
            if (!spotlight_.IsVisible() && !suppressBackdropClose_) hotCorner_.OnTimer();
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
        ForceFocus(hwnd_);

        if (settingsOpen_) {
            if (!PtInRectF(settingsPanelRect_, x, y)) {
                CloseSettings();
                return 0;
            }
            switch (HitTestSettingsControl(x, y)) {
            case 1:
                CycleHotCorner();
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case 2:
                config_.ui.iconSize = (std::max)(48, config_.ui.iconSize - 8);
                ApplySettingsAndSave();
                break;
            case 3:
                config_.ui.iconSize = (std::min)(128, config_.ui.iconSize + 8);
                ApplySettingsAndSave();
                break;
            case 4: {
                wchar_t cfg[MAX_PATH]{};
                ExpandEnvironmentStringsW(L"%APPDATA%\\Orbit\\config.ini", cfg, MAX_PATH);
                ShellExecuteW(hwnd_, L"open", cfg, nullptr, nullptr, SW_SHOWNORMAL);
                break;
            }
            case 5:
                CloseSettings();
                break;
            default:
                break;
            }
            return 0;
        }

        // Arama önce — ikon hit-test arama alanını yutmasın
        if (HitTestSearch(x, y)) {
            searchFocused_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        if (HitTestSettingsButton(x, y)) {
            OpenSettings();
            return 0;
        }

        if (openFolder_) {
            if (!PtInRectF(folderPanelRect_, x, y)) {
                CloseFolder();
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
        if (HitTestAddButton(x, y)) {
            ShowAddMenu();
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
            if (item->isAddButton) ShowAddMenu();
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
        } else {
            // Boş alana sağ tık → ekle menüsü
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(hwnd_, &pt);
            // reuse add menu at cursor
            ShowAddMenu();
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
                if (openFolder_) openFolder_->children.push_back(std::move(*item));
                else allApps_.push_back(std::move(*item));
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

void OverlayWindow::RefreshTheme() {
    theme_ = Theme::Current();
    if (hwndBackdrop_) SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
    if (visible_ && hwnd_) EnableGlassEffect(hwnd_, theme_);
    ApplyThemeBrushes();
    if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
    spotlight_.RefreshTheme();
}

void OverlayWindow::ApplyThemeBrushes() {
    if (!rt_) return;
    if (brushText_) brushText_->SetColor(theme_.text);
    if (brushDim_) brushDim_->SetColor(theme_.textDim);
    if (brushAccent_) brushAccent_->SetColor(theme_.accent);
    if (brushPanel_) brushPanel_->SetColor(theme_.panel);
    if (brushSearchBg_) brushSearchBg_->SetColor(theme_.searchBg);
    if (brushHover_) brushHover_->SetColor(theme_.hover);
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
    theme_ = Theme::Current();

    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT& monRc = mi.rcMonitor;

    SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
    SetWindowPos(hwndBackdrop_, HWND_TOPMOST, monRc.left, monRc.top, monRc.right - monRc.left,
                 monRc.bottom - monRc.top, SWP_SHOWWINDOW);

    int panelW = (std::min)(kPanelW, static_cast<int>((monRc.right - monRc.left) * 0.82));
    int panelH = (std::min)(kPanelH, static_cast<int>((monRc.bottom - monRc.top) * 0.78));
    int x = monRc.left + ((monRc.right - monRc.left) - panelW) / 2;
    int y = monRc.top + ((monRc.bottom - monRc.top) - panelH) / 2;

    EnableGlassEffect(hwnd_, theme_);
    DragAcceptFiles(hwnd_, TRUE);

    visible_ = true;
    searchFocused_ = true;
    query_.clear();
    openFolder_ = nullptr;
    settingsOpen_ = false;
    currentPage_ = 0;
    pageAnim_ = 0.f;
    ApplyFilter();
    CreateDeviceResources();
    ApplyThemeBrushes();
    Layout();
    // Dim yok: neredeyse görünmez tık yakalayıcı (dışarı tık = kapat)
    SetLayeredWindowAttributes(hwndBackdrop_, 0, 1, LWA_ALPHA);
    ShowWindow(hwndBackdrop_, SW_SHOWNA);
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, panelW, panelH, SWP_SHOWWINDOW);
    ForceFocus(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::HideLauncher() {
    if (suppressBackdropClose_) return;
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

void OverlayWindow::OpenSettings() {
    settingsOpen_ = true;
    openFolder_ = nullptr;
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::CloseSettings() {
    settingsOpen_ = false;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::ApplySettingsAndSave() {
    Config::Save(config_);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool OverlayWindow::HitTestSettingsButton(float x, float y) const {
    return PtInRectF(settingsBtnRect_, x, y);
}

int OverlayWindow::HitTestSettingsControl(float x, float y) const {
    if (PtInRectF(settingsCornerRect_, x, y)) return 1;
    if (PtInRectF(settingsIconMinusRect_, x, y)) return 2;
    if (PtInRectF(settingsIconPlusRect_, x, y)) return 3;
    if (PtInRectF(settingsOpenIniRect_, x, y)) return 4;
    if (PtInRectF(settingsCloseRect_, x, y)) return 5;
    return 0;
}

void OverlayWindow::ShowTrayMenu() {
    POINT pt;
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"LaunchPad'i Aç");
    AppendMenuW(menu, MF_STRING, 2, L"Spotlight'ı Aç");
    AppendMenuW(menu, MF_STRING, 8, L"Ayarlar");
    AppendMenuW(menu, MF_STRING, 3, L"Uygulama / kısayol ekle…");
    AppendMenuW(menu, MF_STRING, 7, L"Klasör ekle…");
    AppendMenuW(menu, MF_STRING, 6, L"Grup oluştur…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    std::wstring corner = L"Köşe: " + Config::CornerLabel(config_.hotCorner.corner) + L" (değiştir)";
    AppendMenuW(menu, MF_STRING, 4, corner.c_str());
    std::wstring hk = L"Spotlight: " + Config::HotkeyLabel(config_.spotlightHotkey);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, hk.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 5, L"Varsayılan kısayollara sıfırla");
    AppendMenuW(menu, MF_STRING, 9, L"Çıkış");

    suppressBackdropClose_ = true;
    SetForegroundWindow(hwnd_);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    SetTimer(hwnd_, kTimerUnsuppress, 250, nullptr);

    if (cmd == 1) ShowLauncher();
    else if (cmd == 2) ShowSpotlight();
    else if (cmd == 8) {
        if (!visible_) ShowLauncher();
        OpenSettings();
    } else if (cmd == 3) {
        if (!visible_) ShowLauncher();
        PromptAddShortcut();
    } else if (cmd == 7) {
        if (!visible_) ShowLauncher();
        PromptAddFolder();
    } else if (cmd == 6) {
        if (!visible_) ShowLauncher();
        PromptAddGroup();
    } else if (cmd == 4) CycleHotCorner();
    else if (cmd == 5) {
        allApps_ = AppLibrary::DefaultItems();
        PersistLibrary();
        ApplyFilter();
        if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (cmd == 9) DestroyWindow(hwnd_);
}

float OverlayWindow::IconSize() const {
    int s = config_.ui.iconSize;
    if (s < 48) s = 48;
    if (s > 128) s = 128;
    return static_cast<float>(s);
}

void OverlayWindow::ShowAddMenu() {
    POINT pt;
    GetCursorPos(&pt);
    // TrackPopupMenu sonrası sahte tık backdrop'a düşmesin
    suppressBackdropClose_ = true;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Uygulama / kısayol ekle…");
    AppendMenuW(menu, MF_STRING, 2, L"Klasör ekle…");
    AppendMenuW(menu, MF_STRING, 3, L"Grup oluştur…");
    SetForegroundWindow(hwnd_);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    SetTimer(hwnd_, kTimerUnsuppress, 250, nullptr);
    if (cmd == 1) PromptAddShortcut();
    else if (cmd == 2) PromptAddFolder();
    else if (cmd == 3) PromptAddGroup();
}

void OverlayWindow::ShowItemContextMenu(AppItem* item, POINT screenPt) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, item->isFolder ? L"Aç" : L"Başlat");
    AppendMenuW(menu, MF_STRING, 2, L"Yeniden adlandır");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU moveMenu = CreatePopupMenu();
    AppendMenuW(moveMenu, MF_STRING, 100, L"Kök (grup dışı)");
    int moveId = 101;
    std::vector<AppItem*> groups;
    for (auto& a : allApps_) {
        if (a.isFolder && &a != item) {
            AppendMenuW(moveMenu, MF_STRING, moveId++, a.name.c_str());
            groups.push_back(&a);
        }
    }
    if (!item->isFolder) AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(moveMenu), L"Gruba taşı");
    else DestroyMenu(moveMenu);

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3, L"Orbit'ten Kaldır");

    suppressBackdropClose_ = true;
    SetForegroundWindow(hwnd_);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screenPt.x, screenPt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    SetTimer(hwnd_, kTimerUnsuppress, 250, nullptr);

    if (cmd == 1) LaunchItem(*item);
    else if (cmd == 2) RenameItem(item);
    else if (cmd == 3) RemoveItem(item);
    else if (cmd == 100) MoveItemToGroup(item, nullptr);
    else if (cmd >= 101 && cmd < 101 + static_cast<int>(groups.size())) {
        MoveItemToGroup(item, groups[cmd - 101]);
    }
}

void OverlayWindow::ReloadLibrary() {
    allApps_ = AppLibrary::LoadOrCreateDefaults();
    ApplyFilter();
}

void OverlayWindow::PersistLibrary() { AppLibrary::Save(allApps_); }

void OverlayWindow::ApplyFilter() {
    filtered_.clear();
    // openFolder_ pointer may be invalidated after reload — keep only if still in allApps_
    if (openFolder_) {
        bool ok = false;
        for (auto& a : allApps_) {
            if (&a == openFolder_) {
                ok = true;
                break;
            }
        }
        if (!ok) openFolder_ = nullptr;
    }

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
        ShowAddMenu();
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

void OverlayWindow::PromptAddShortcut() {
    suppressBackdropClose_ = true;
    ShowWindow(hwndBackdrop_, SW_HIDE);

    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Uygulama / Kısayol\0*.lnk;*.exe;*.bat;*.cmd\0Tüm Dosyalar\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    ofn.lpstrTitle = L"Orbit'e kısayol ekle";

    const BOOL ok = GetOpenFileNameW(&ofn);

    if (visible_) {
        SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
        ShowWindow(hwndBackdrop_, SW_SHOWNA);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
    }
    suppressBackdropClose_ = false;

    if (!ok) return;
    if (auto item = AppLibrary::FromPath(file)) {
        if (openFolder_) openFolder_->children.push_back(std::move(*item));
        else allApps_.push_back(std::move(*item));
        PersistLibrary();
        ApplyFilter();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OverlayWindow::PromptAddFolder() {
    suppressBackdropClose_ = true;
    ShowWindow(hwndBackdrop_, SW_HIDE);

    ComPtr<IFileOpenDialog> dlg;
    std::wstring chosen;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dlg->SetTitle(L"Orbit'e klasör ekle");
        if (SUCCEEDED(dlg->Show(hwnd_))) {
            ComPtr<IShellItem> item;
            if (SUCCEEDED(dlg->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    chosen = path;
                    CoTaskMemFree(path);
                }
            }
        }
    }

    if (visible_) {
        SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
        ShowWindow(hwndBackdrop_, SW_SHOWNA);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
    }
    suppressBackdropClose_ = false;

    if (chosen.empty()) return;
    if (auto item = AppLibrary::FromPath(chosen)) {
        if (openFolder_) openFolder_->children.push_back(std::move(*item));
        else allApps_.push_back(std::move(*item));
        PersistLibrary();
        ApplyFilter();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OverlayWindow::PromptAddGroup() {
    suppressBackdropClose_ = true;
    ShowWindow(hwndBackdrop_, SW_HIDE);
    auto name = PromptText(hwnd_, L"Yeni grup", L"Grup adı:", L"Yeni Grup");
    if (visible_) {
        SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
        ShowWindow(hwndBackdrop_, SW_SHOWNA);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
    }
    suppressBackdropClose_ = false;
    if (!name) return;

    AppItem group;
    group.name = *name;
    group.isFolder = true;
    group.targetPath = L"group:" + *name;
    allApps_.push_back(std::move(group));
    PersistLibrary();
    ApplyFilter();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::RenameItem(AppItem* item) {
    if (!item) return;
    suppressBackdropClose_ = true;
    ShowWindow(hwndBackdrop_, SW_HIDE);
    auto name = PromptText(hwnd_, L"Yeniden adlandır", L"Yeni ad:", item->name.c_str());
    if (visible_) {
        ShowWindow(hwndBackdrop_, SW_SHOWNA);
        SetForegroundWindow(hwnd_);
    }
    suppressBackdropClose_ = false;
    if (!name) return;
    item->name = *name;
    if (item->isFolder) item->targetPath = L"group:" + *name;
    PersistLibrary();
    ApplyFilter();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::MoveItemToGroup(AppItem* item, AppItem* group) {
    if (!item || item->isFolder) return;

    AppItem copy = *item;
    // remove from root or any group
    allApps_.erase(std::remove_if(allApps_.begin(), allApps_.end(),
                                  [&](const AppItem& a) {
                                      return !a.isFolder && a.targetPath == item->targetPath && a.name == item->name;
                                  }),
                   allApps_.end());
    for (auto& a : allApps_) {
        if (!a.isFolder) continue;
        a.children.erase(std::remove_if(a.children.begin(), a.children.end(),
                                        [&](const AppItem& c) {
                                            return c.targetPath == copy.targetPath && c.name == copy.name;
                                        }),
                         a.children.end());
    }

    if (group) group->children.push_back(std::move(copy));
    else allApps_.push_back(std::move(copy));

    openFolder_ = nullptr;
    PersistLibrary();
    ApplyFilter();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::RemoveItem(AppItem* item) {
    if (!item || item->isAddButton) return;

    // remove from root
    allApps_.erase(std::remove_if(allApps_.begin(), allApps_.end(),
                                  [&](const AppItem& a) {
                                      return (&a == item) ||
                                             (!a.isFolder && a.targetPath == item->targetPath && a.name == item->name);
                                  }),
                   allApps_.end());
    // remove from groups
    for (auto& a : allApps_) {
        if (!a.isFolder) continue;
        a.children.erase(std::remove_if(a.children.begin(), a.children.end(),
                                        [&](const AppItem& c) {
                                            return c.targetPath == item->targetPath && c.name == item->name;
                                        }),
                         a.children.end());
    }
    openFolder_ = nullptr;
    PersistLibrary();
    ApplyFilter();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::OnChar(wchar_t ch) {
    if (!visible_ || settingsOpen_) return;
    // Ctrl kombinasyonlarını yok say
    if (GetKeyState(VK_CONTROL) & 0x8000) return;
    if (ch == 8) {
        if (!query_.empty()) {
            query_.pop_back();
            ApplyFilter();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (ch == 27 || ch == 13 || ch == 9) return;
    if (ch >= 32) {
        searchFocused_ = true;
        query_.push_back(ch);
        ApplyFilter();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OverlayWindow::OnKeyDown(WPARAM vk) {
    if (!visible_) return;
    if (vk == VK_ESCAPE) {
        if (settingsOpen_) CloseSettings();
        else if (openFolder_) CloseFolder();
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
    if ((vk == VK_LEFT || vk == VK_PRIOR) && currentPage_ > 0) {
        currentPage_--;
        SetTimer(hwnd_, kTimerRender, 16, nullptr);
    }
    if ((vk == VK_RIGHT || vk == VK_NEXT) && currentPage_ + 1 < pageCount_) {
        currentPage_++;
        SetTimer(hwnd_, kTimerRender, 16, nullptr);
    }
}

void OverlayWindow::ClampPage() {
    if (pageCount_ < 1) pageCount_ = 1;
    if (currentPage_ < 0) currentPage_ = 0;
    if (currentPage_ >= pageCount_) currentPage_ = pageCount_ - 1;
}

bool OverlayWindow::CreateDeviceResources() {
    if (rt_) {
        ApplyThemeBrushes();
        return true;
    }
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    if (FAILED(d2dFactory_->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                         D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED)),
            D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(rc.right, rc.bottom)), &rt_))) {
        return false;
    }

    rt_->CreateSolidColorBrush(theme_.text, &brushText_);
    rt_->CreateSolidColorBrush(theme_.textDim, &brushDim_);
    rt_->CreateSolidColorBrush(theme_.accent, &brushAccent_);
    rt_->CreateSolidColorBrush(theme_.panel, &brushPanel_);
    rt_->CreateSolidColorBrush(theme_.searchBg, &brushSearchBg_);
    rt_->CreateSolidColorBrush(theme_.hover, &brushHover_);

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
    brushText_.Reset();
    brushDim_.Reset();
    brushAccent_.Reset();
    brushPanel_.Reset();
    brushSearchBg_.Reset();
    brushHover_.Reset();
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
    settingsBtnRect_ = D2D1::RectF(w - 88.f, 18.f, w - 24.f, 48.f);

    // Ayarlar paneli — Render ile aynı geometri
    float settingsW = (std::min)(420.f, w * 0.7f);
    float settingsH = 340.f;
    settingsPanelRect_ = D2D1::RectF((w - settingsW) * 0.5f, (h - settingsH) * 0.5f, (w + settingsW) * 0.5f,
                                     (h + settingsH) * 0.5f);
    float sLeft = settingsPanelRect_.left + 28.f;
    float sRight = settingsPanelRect_.right - 28.f;
    float sy = settingsPanelRect_.top + 76.f;
    settingsCornerRect_ = D2D1::RectF(sRight - 160.f, sy + 2.f, sRight, sy + 38.f);
    sy += 52.f;
    settingsIconMinusRect_ = D2D1::RectF(sRight - 160.f, sy + 2.f, sRight - 116.f, sy + 38.f);
    settingsIconPlusRect_ = D2D1::RectF(sRight - 44.f, sy + 2.f, sRight, sy + 38.f);
    sy += 52.f + 56.f;
    settingsOpenIniRect_ = D2D1::RectF(sLeft, sy, sRight, sy + 40.f);
    settingsCloseRect_ = D2D1::RectF(sRight - 100.f, settingsPanelRect_.bottom - 52.f, sRight,
                                     settingsPanelRect_.bottom - 20.f);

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
        float half = IconSize() * 0.5f;
        item->bounds = D2D1::RectF(cx - half - 16.f, cy - half - 8.f, cx + half + 16.f, cy + half + kLabelHeight + 16.f);
        if (item->isAddButton) addButtonRect_ = item->bounds;
    }

    if (openFolder_) {
        float pw = (std::min)(640.f, w * 0.82f);
        float ph = (std::min)(420.f, h * 0.7f);
        folderPanelRect_ = D2D1::RectF((w - pw) * 0.5f, (h - ph) * 0.5f, (w + pw) * 0.5f, (h + ph) * 0.5f);
        const int fcols = 4;
        float pad = 24.f;
        float iw = (folderPanelRect_.right - folderPanelRect_.left - pad * 2) / fcols;
        float top = folderPanelRect_.top + 56.f;
        for (size_t i = 0; i < openFolder_->children.size(); ++i) {
            int c = static_cast<int>(i) % fcols;
            int r = static_cast<int>(i) / fcols;
            float cx = folderPanelRect_.left + pad + (c + 0.5f) * iw;
            float cy = top + r * (IconSize() + kLabelHeight + 20.f) + IconSize() * 0.5f;
            float half = IconSize() * 0.5f;
            openFolder_->children[i].bounds =
                D2D1::RectF(cx - half - 8.f, cy - half - 4.f, cx + half + 8.f, cy + half + kLabelHeight + 8.f);
        }
    }
}

AppItem* OverlayWindow::HitTestItem(float x, float y) {
    for (auto* item : filtered_) {
        if (item->pageIndex != currentPage_) continue;
        float cx = (item->bounds.left + item->bounds.right) * 0.5f;
        float cy = item->bounds.top + 8.f + IconSize() * 0.5f;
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

bool OverlayWindow::HitTestSearch(float x, float y) const {
    // Görsel kutudan biraz geniş hit alanı (tıklama kaçmasın)
    D2D1_RECT_F r = searchRect_;
    r.left -= 12.f;
    r.right += 12.f;
    r.top -= 10.f;
    r.bottom += 10.f;
    return PtInRectF(r, x, y);
}
bool OverlayWindow::HitTestAddButton(float x, float y) const { return PtInRectF(addButtonRect_, x, y); }

void OverlayWindow::Render() {
    if (!visible_ || !CreateDeviceResources()) return;

    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd_, &cursor);
    float mx = static_cast<float>(cursor.x);
    float my = static_cast<float>(cursor.y);

    rt_->BeginDraw();
    rt_->Clear(theme_.clear);

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right);
    float h = static_cast<float>(rc.bottom);

    // Dış çerçeveyi D2D ile çizmiyoruz — DWM yuvarlak köşe tek çizgi verir (çift çizgi önlenir)

    brushText_->SetOpacity(0.95f);
    rt_->DrawTextW(L"Orbit", 5, fontTitle_.Get(), D2D1::RectF(28.f, 18.f, 200.f, 48.f), brushText_.Get());
    brushDim_->SetOpacity(1.f);
    const wchar_t* subtitle = L"Uygulamalar";
    rt_->DrawTextW(subtitle, static_cast<UINT32>(wcslen(subtitle)), fontHint_.Get(),
                   D2D1::RectF(28.f, 42.f, 220.f, 60.f), brushDim_.Get());

    // Ayarlar butonu (sağ üst)
    {
        bool hoverGear = PtInRectF(settingsBtnRect_, mx, my);
        brushSearchBg_->SetOpacity(hoverGear ? 1.f : 0.75f);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(settingsBtnRect_, 10.f, 10.f), brushSearchBg_.Get());
        brushText_->SetOpacity(0.9f);
        if (fontHint_) fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        const wchar_t* gear = L"···";
        rt_->DrawTextW(gear, static_cast<UINT32>(wcslen(gear)), fontHint_.Get(), settingsBtnRect_, brushText_.Get());
        if (fontHint_) fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    brushSearchBg_->SetOpacity(1.f);
    rt_->FillRoundedRectangle(D2D1::RoundedRect(searchRect_, 20.f, 20.f), brushSearchBg_.Get());
    if (searchFocused_) {
        brushAccent_->SetOpacity(0.9f);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(searchRect_, 20.f, 20.f), brushAccent_.Get(), 2.f);
    } else {
        brushDim_->SetOpacity(0.55f);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(searchRect_, 20.f, 20.f), brushDim_.Get(), 1.f);
    }

    std::wstring searchText = query_.empty() ? L"Uygulama ara…" : query_;
    if (searchFocused_ && !query_.empty()) searchText.push_back(L'|');
    else if (searchFocused_ && query_.empty()) searchText = L"|";
    brushText_->SetOpacity(query_.empty() && !(searchFocused_ && query_.empty()) ? 0.5f : 0.95f);
    if (searchFocused_ && query_.empty()) brushText_->SetOpacity(0.85f);
    rt_->DrawTextW(searchText.c_str(), static_cast<UINT32>(searchText.size()), fontSearch_.Get(),
                   D2D1::RectF(searchRect_.left + 16.f, searchRect_.top, searchRect_.right - 16.f, searchRect_.bottom),
                   brushText_.Get());

    if (settingsOpen_) {
        // Ayarlar açıkken grid çizme — alttan taşmasın
    } else {
    float pageWidth = gridRect_.right - gridRect_.left + 32.f;
    for (auto* item : filtered_) {
        if (item->pageIndex < currentPage_ - 1 || item->pageIndex > currentPage_ + 1) continue;
        float cx = (item->bounds.left + item->bounds.right) * 0.5f +
                   (static_cast<float>(item->pageIndex) - pageAnim_) * pageWidth;
        float cy = item->bounds.top + 8.f + IconSize() * 0.5f;
        bool hover = !openFolder_ && std::fabs(static_cast<float>(item->pageIndex) - pageAnim_) < 0.1f &&
                     PtInRectF(D2D1::RectF(cx - 48, cy - 48, cx + 48, cy + 70), mx, my);
        float icon = IconSize() * (hover ? 1.08f : 1.f);
        D2D1_RECT_F iconRc = D2D1::RectF(cx - icon * 0.5f, cy - icon * 0.5f, cx + icon * 0.5f, cy + icon * 0.5f);

        if (hover) {
            brushHover_->SetOpacity(1.f);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 50, cy - 50, cx + 50, cy + 62), 18.f, 18.f),
                                      brushHover_.Get());
        }

        if (item->isAddButton) {
            brushSearchBg_->SetOpacity(1.f);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(iconRc, 18.f, 18.f), brushSearchBg_.Get());
            brushText_->SetOpacity(0.85f);
            float midX = (iconRc.left + iconRc.right) * 0.5f;
            float midY = (iconRc.top + iconRc.bottom) * 0.5f;
            rt_->DrawLine(D2D1::Point2F(midX - 14, midY), D2D1::Point2F(midX + 14, midY), brushText_.Get(), 3.f);
            rt_->DrawLine(D2D1::Point2F(midX, midY - 14), D2D1::Point2F(midX, midY + 14), brushText_.Get(), 3.f);
        } else if (item->isFolder) {
            // Grup: klasör ikonu + rozet
            if (icons_) {
                auto* bmp = icons_->Get(L"shell:Personal", true);
                if (bmp) rt_->DrawBitmap(bmp, iconRc, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                else {
                    brushAccent_->SetOpacity(0.9f);
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(iconRc, 16.f, 16.f), brushAccent_.Get());
                }
            }
            brushAccent_->SetOpacity(1.f);
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(iconRc.right - 2.f, iconRc.top + 4.f), 6.f, 6.f),
                             brushAccent_.Get());
        } else if (icons_) {
            auto* bmp = icons_->Get(item->iconPath.empty() ? item->targetPath : item->iconPath, false);
            if (bmp) rt_->DrawBitmap(bmp, iconRc, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            else {
                brushAccent_->SetOpacity(0.9f);
                rt_->FillRoundedRectangle(D2D1::RoundedRect(iconRc, 16.f, 16.f), brushAccent_.Get());
            }
        }

        brushText_->SetOpacity(0.92f);
        rt_->DrawTextW(item->name.c_str(), static_cast<UINT32>(item->name.size()), fontLabel_.Get(),
                       D2D1::RectF(cx - 56.f, iconRc.bottom + 6.f, cx + 56.f, iconRc.bottom + 6.f + kLabelHeight),
                       brushText_.Get());
    }

    if (pageCount_ > 1 && !openFolder_) {
        float spacing = 14.f;
        float total = (pageCount_ - 1) * spacing;
        float startX = (w - total) * 0.5f;
        for (int i = 0; i < pageCount_; ++i) {
            brushText_->SetOpacity(i == currentPage_ ? 0.95f : 0.35f);
            float r = i == currentPage_ ? 4.2f : 3.f;
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(startX + i * spacing, h - 22.f), r, r), brushText_.Get());
        }
    }
    }  // !settingsOpen_

    if (settingsOpen_) {
        // Opak kart — alttaki ikonlar görünmesin
        ComPtr<ID2D1SolidColorBrush> settingsBg;
        D2D1_COLOR_F bg = theme_.dark ? D2D1::ColorF(0.11f, 0.12f, 0.15f, 0.97f)
                                      : D2D1::ColorF(0.99f, 0.99f, 1.f, 0.97f);
        rt_->CreateSolidColorBrush(bg, &settingsBg);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(settingsPanelRect_, 16.f, 16.f), settingsBg.Get());
        brushDim_->SetOpacity(0.35f);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(settingsPanelRect_, 16.f, 16.f), brushDim_.Get(), 1.f);

        float left = settingsPanelRect_.left + 28.f;
        float right = settingsPanelRect_.right - 28.f;
        float y = settingsPanelRect_.top + 28.f;

        brushText_->SetOpacity(0.96f);
        if (fontTitle_) fontTitle_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        const wchar_t* stitle = L"Ayarlar";
        rt_->DrawTextW(stitle, static_cast<UINT32>(wcslen(stitle)), fontTitle_.Get(),
                       D2D1::RectF(left, y, right, y + 32.f), brushText_.Get());
        y += 48.f;

        auto drawLabel = [&](float ly, const wchar_t* text) {
            brushDim_->SetOpacity(1.f);
            if (fontHint_) {
                fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            rt_->DrawTextW(text, static_cast<UINT32>(wcslen(text)), fontHint_.Get(),
                           D2D1::RectF(left, ly, left + 140.f, ly + 40.f), brushDim_.Get());
        };
        auto drawChip = [&](const D2D1_RECT_F& r, const std::wstring& label) {
            bool hover = PtInRectF(r, mx, my);
            ComPtr<ID2D1SolidColorBrush> chip;
            D2D1_COLOR_F c = theme_.dark ? D2D1::ColorF(1, 1, 1, hover ? 0.16f : 0.10f)
                                         : D2D1::ColorF(0, 0, 0, hover ? 0.10f : 0.06f);
            rt_->CreateSolidColorBrush(c, &chip);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 10.f, 10.f), chip.Get());
            brushText_->SetOpacity(0.95f);
            if (fontHint_) {
                fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            rt_->DrawTextW(label.c_str(), static_cast<UINT32>(label.size()), fontHint_.Get(), r, brushText_.Get());
        };

        drawLabel(y, L"Hot corner");
        drawChip(settingsCornerRect_, Config::CornerLabel(config_.hotCorner.corner));
        y += 52.f;

        drawLabel(y, L"Simge boyutu");
        drawChip(settingsIconMinusRect_, L"−");
        drawChip(settingsIconPlusRect_, L"+");
        {
            std::wstring isize = std::to_wstring(config_.ui.iconSize) + L" px";
            brushText_->SetOpacity(0.9f);
            if (fontHint_) fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            rt_->DrawTextW(isize.c_str(), static_cast<UINT32>(isize.size()), fontHint_.Get(),
                           D2D1::RectF(settingsIconMinusRect_.right + 4.f, settingsIconMinusRect_.top,
                                       settingsIconPlusRect_.left - 4.f, settingsIconMinusRect_.bottom),
                           brushText_.Get());
        }
        y += 52.f;

        drawLabel(y, L"Spotlight");
        {
            std::wstring hk = Config::HotkeyLabel(config_.spotlightHotkey);
            brushText_->SetOpacity(0.9f);
            if (fontHint_) fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            rt_->DrawTextW(hk.c_str(), static_cast<UINT32>(hk.size()), fontHint_.Get(),
                           D2D1::RectF(left + 140.f, y, right, y + 40.f), brushText_.Get());
        }

        drawChip(settingsOpenIniRect_, L"config.ini dosyasını düzenle…");
        drawChip(settingsCloseRect_, L"Tamam");
    }

    if (openFolder_) {
        brushPanel_->SetOpacity(0.4f);
        rt_->FillRectangle(D2D1::RectF(0, 0, w, h), brushPanel_.Get());
        brushPanel_->SetOpacity(1.f);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(folderPanelRect_, 22.f, 22.f), brushPanel_.Get());
        brushDim_->SetOpacity(0.6f);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(folderPanelRect_, 22.f, 22.f), brushDim_.Get(), 1.f);

        brushText_->SetOpacity(0.95f);
        rt_->DrawTextW(openFolder_->name.c_str(), static_cast<UINT32>(openFolder_->name.size()), fontSearch_.Get(),
                       D2D1::RectF(folderPanelRect_.left + 20.f, folderPanelRect_.top + 16.f,
                                   folderPanelRect_.right - 20.f, folderPanelRect_.top + 48.f),
                       brushText_.Get());

        for (auto& child : openFolder_->children) {
            float cx = (child.bounds.left + child.bounds.right) * 0.5f;
            float cy = child.bounds.top + 4.f + IconSize() * 0.5f;
            D2D1_RECT_F iconRc =
                D2D1::RectF(cx - IconSize() * 0.5f, cy - IconSize() * 0.5f, cx + IconSize() * 0.5f, cy + IconSize() * 0.5f);
            if (icons_) {
                auto* bmp = icons_->Get(child.iconPath.empty() ? child.targetPath : child.iconPath, false);
                if (bmp) rt_->DrawBitmap(bmp, iconRc);
            }
            brushText_->SetOpacity(0.92f);
            rt_->DrawTextW(child.name.c_str(), static_cast<UINT32>(child.name.size()), fontLabel_.Get(),
                           D2D1::RectF(cx - 50.f, iconRc.bottom + 6.f, cx + 50.f, iconRc.bottom + 34.f),
                           brushText_.Get());
        }
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

}  // namespace orbit
