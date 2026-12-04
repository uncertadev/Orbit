#include "OverlayWindow.h"

#include "Acrylic.h"
#include "AppLibrary.h"
#include "BrandAssets.h"
#include "DesktopLabel.h"
#include "Prompt.h"
#include "SearchEngine.h"
#include "SessionAware.h"
#include "ShellIntegration.h"

#include <commdlg.h>
#include <shlobj.h>
#include <shldisp.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <map>
#include <thread>

namespace orbit {
namespace {

constexpr float kLabelHeight = 32.f;
constexpr float kLabelGap = 4.f;
constexpr float kLabelHalfW = 52.f;
constexpr float kCellPadX = 16.f;
constexpr float kCellPadY = 12.f;

struct LayoutPreset {
    int cols;
    int rows;
    const wchar_t* label;
};

constexpr LayoutPreset kLayoutPresets[] = {
    {4, 3, L"4×3"},
    {5, 3, L"5×3"},
    {6, 4, L"6×4"},
    {7, 4, L"7×4"},
    {8, 5, L"8×5"},
    {9, 5, L"9×5"},
    {10, 5, L"10×5"},
};

struct DeferredLaunch {
    std::wstring file;
    std::wstring params;
    std::wstring dir;
};
constexpr int kLayoutPresetCount = static_cast<int>(std::size(kLayoutPresets));

// Pencere boyutu → hedef simge (px)
constexpr int kIconTargetByWindow[] = {52, 60, 68, 78};

// Simge + (çok satırlı) etiket — hover / hit alanı
D2D1_RECT_F IconHoverFrame(float cx, float cy, float iconSize) {
    const float half = iconSize * 0.5f;
    return D2D1::RectF(cx - kLabelHalfW - 2.f, cy - half - 8.f, cx + kLabelHalfW + 2.f,
                       cy + half + kLabelGap + kLabelHeight + 4.f);
}

int LayoutPresetIndex(int cols, int rows) {
    for (int i = 0; i < kLayoutPresetCount; ++i) {
        if (kLayoutPresets[i].cols == cols && kLayoutPresets[i].rows == rows) return i;
    }
    return 1;  // 5×3 varsayılan
}

HICON g_trayIcon = nullptr;

NOTIFYICONDATAW MakeTrayData(HWND hwnd) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = OverlayWindow::kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = OverlayWindow::WM_TRAY;
    if (!g_trayIcon) g_trayIcon = LoadBrandIcon(16, 16);
    nid.hIcon = g_trayIcon ? g_trayIcon : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"Orbit");
    return nid;
}

}  // namespace

OverlayWindow::OverlayWindow() {
    theme_ = Theme::Current();
}

OverlayWindow::~OverlayWindow() {
    SessionAware::StopDesktopSwitchWatch();
    if (hwnd_) KillTimer(hwnd_, kTimerDesktop);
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
    else if (!SessionAware::ShouldBlock()) self->ShowLauncher();
}

bool OverlayWindow::Initialize(HINSTANCE instance, const AppConfig& config) {
    instance_ = instance;
    config_ = config;
    Theme::SetMode(config_.ui.theme);
    NormalizeLayoutPreset();
    theme_ = Theme::Current();

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
        return false;
    }

    if (!CreateWindows()) return false;
    if (!spotlight_.Initialize(instance, hwnd_)) return false;
    spotlight_.SetFontFamily(config_.ui.fontFamily);

    ApplyTrayIconVisibility();
    EnsureHotkey(true);
    ReloadLibrary();
    spotlight_.SetApps(&allApps_);

    // Start Menü indeksini arka planda ısıt (Spotlight gecikmesin)
    std::thread([] {
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            SearchEngine::RefreshAppIndex();
            CoUninitialize();
        }
    }).detach();

    hotCorner_.Configure(config_.hotCorner);
    hotCorner_.SetCallback(&OverlayWindow::HotCornerThunk, this);
    hotCorner_.Start(hwnd_, kTimerHotCorner);
    SessionAware::StartDesktopSwitchWatch(hwnd_, WM_DESKTOP_SWITCH);
    SetTimer(hwnd_, kTimerDesktop, 16, nullptr);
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
    panelWc.hIcon = LoadBrandIcon(32, 32);
    panelWc.hIconSm = LoadBrandIcon(16, 16);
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
        SessionAware::StopDesktopSwitchWatch();
        KillTimer(hwnd_, kTimerDesktop);
        EnsureHotkey(false);
        hotCorner_.Stop(hwnd_, kTimerHotCorner);
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    case WM_ICON_LOADED: {
        if (icons_ && icons_->ApplyLoaded(reinterpret_cast<IconLoadedPayload*>(lParam))) {
            InvalidateRect(hwnd_, nullptr, FALSE);
        } else if (lParam) {
            delete reinterpret_cast<IconLoadedPayload*>(lParam);
        }
        return 0;
    }
    case WM_DEFERRED_LAUNCH: {
        ExecuteDeferredLaunch(lParam);
        return 0;
    }
    case WM_DESKTOP_SWITCH: {
        // Sanal masaüstü değişti — DWM cam silüeti yeni VD'ye sızmasın
        suppressBackdropClose_ = false;
        CloseOpenPrompts();
        if (spotlight_.IsVisible()) spotlight_.Hide(true);
        else {
            ForceVanishWindow(spotlight_.Hwnd());
            ForceVanishWindow(spotlight_.HwndBackdrop());
        }
        settingsOpen_ = false;
        openFolder_ = nullptr;
        modalAnim_ = 0.f;
        modalClosing_ = false;
        if (visible_ || animating_) {
            KillTimer(hwnd_, kTimerLongPress);
            KillTimer(hwnd_, kTimerAnim);
            if (GetCapture() == hwnd_) ReleaseCapture();
            ClearDragState();
            FinishHide();
        } else {
            ForceVanishWindow(hwnd_);
            ForceVanishWindow(hwndBackdrop_);
        }
        SessionAware::PinDesktopSentinel();  // yeni masaüstüne sabitle (tekrar tetiklenmesin)
        return 0;
    }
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
        // Masaüstü simge fontu değişince (Sistem modu)
        if (config_.ui.fontFamily.empty()) RebuildFonts();
        return 0;
    case WM_HOTKEY:
        if (wParam == kHotkeyId) {
            if (spotlight_.IsVisible() || !SessionAware::ShouldBlock()) ShowSpotlight();
        } else if (wParam == kHotkeyLaunchPad) {
            if (visible_) HideLauncher();
            else if (!SessionAware::ShouldBlock()) ShowLauncher();
        }
        return 0;
    case WM_TIMER:
        if (wParam == kTimerUnsuppress) {
            KillTimer(hwnd_, kTimerUnsuppress);
            suppressBackdropClose_ = false;
            return 0;
        }
        if (wParam == kTimerLongPress) {
            KillTimer(hwnd_, kTimerLongPress);
            if (pressPending_ && pressItem_) StartDrag();
            return 0;
        }
        if (wParam == kTimerDesktop) {
            if ((visible_ || animating_ || spotlight_.IsVisible()) && SessionAware::IsDesktopSentinelCloaked()) {
                // Aynı UI thread — PostMessage kuyruk gecikmesi olmasın
                SendMessageW(hwnd_, WM_DESKTOP_SWITCH, 0, 0);
            }
            return 0;
        }
        if (wParam == kTimerHotCorner) {
            // LaunchPad açıkken de dinle — köşeye tekrar gelince kapansın.
            // Kapalıyken ShouldBlock (SS/kilit) HotCorner içinde; açıkken kapatmaya izin var.
            if (!spotlight_.IsVisible() && !suppressBackdropClose_) {
                hotCorner_.OnTimer(visible_ || animating_);
            }
            return 0;
        }
        if (wParam == kTimerAnim) {
            TickAnim();
            return 0;
        }
        if (wParam == kTimerRender) {
            InvalidateRect(hwnd_, nullptr, FALSE);
            KillTimer(hwnd_, kTimerRender);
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
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        if (ctxOpen_) {
            int h = HitTestCtxMenu(x, y);
            int sh = HitTestCtxSubmenu(x, y);
            if (h >= 0 && ctxItems_[h].submenu && !ctxSubOpen_) {
                HandleCtxMenuClick(x, y);  // alt menüyü hover ile aç
            } else if (ctxSubOpen_ && sh < 0 &&
                       (h < 0 || !ctxItems_[h].submenu) && !PtInRectF(ctxSubRect_, x, y)) {
                ctxSubOpen_ = false;
                ctxSubHover_ = -1;
            }
            if (h != ctxHover_ || sh != ctxSubHover_) {
                ctxHover_ = h;
                ctxSubHover_ = sh;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (pressPending_ || dragging_) {
            dragX_ = x;
            dragY_ = y;
            if (std::hypot(x - pressX_, y - pressY_) > 10.f) pressMoved_ = true;
            if (dragging_) {
                dropTargetIndex_ = HitTestDropSlot(x, y);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (pressPending_) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        } else {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        trackingMouse_ = false;
        if (!dragging_) InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN: {
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        ForceFocus(hwnd_);

        if (ctxOpen_) {
            if (!HandleCtxMenuClick(x, y)) CloseCtxMenu();
            return 0;
        }

        if (settingsOpen_) {
            if (modalClosing_) return 0;
            if (!PtInRectF(settingsPanelRect_, x, y)) {
                CloseSettings();
                return 0;
            }
            switch (const int hit = HitTestSettingsControl(x, y); hit) {
            case 10:
                ToggleHotCornerBit(HotCornerBit::TopLeft);
                break;
            case 11:
                ToggleHotCornerBit(HotCornerBit::TopRight);
                break;
            case 12:
                ToggleHotCornerBit(HotCornerBit::BottomLeft);
                break;
            case 13:
                ToggleHotCornerBit(HotCornerBit::BottomRight);
                break;
            case 20:
            case 21:
            case 22:
            case 23:
                config_.ui.windowSize = hit - 20;
                ApplyPanelSize();
                ApplySettingsAndSave();
                break;
            case 30:
            case 31:
            case 32:
                config_.ui.theme = static_cast<ThemeMode>(hit - 30);
                Theme::SetMode(config_.ui.theme);
                RefreshTheme();
                if (visible_ && hwnd_) EnableGlassEffect(hwnd_, theme_);
                ApplySettingsAndSave();
                break;
            case 5:
                CloseSettings();
                break;
            case 6:
                BeginHotkeyCapture(1);
                break;
            case 7:
                BeginHotkeyCapture(2);
                break;
            case 16:
                ResetLaunchPadHotkey();
                break;
            case 17:
                ResetSpotlightHotkey();
                break;
            case 8:
                UseSystemFont();
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case 15:
                PickUiFont();
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case 9:
                ToggleStartWithWindows();
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case 14:
                ToggleTrayIcon();
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            default:
                if (hit >= 40 && hit < 40 + kLayoutPresetCount) {
                    const int li = hit - 40;
                    config_.ui.columns = kLayoutPresets[li].cols;
                    config_.ui.rows = kLayoutPresets[li].rows;
                    ApplySettingsAndSave();
                }
                break;
            }
            return 0;
        }

        if (openFolder_) {
            if (modalClosing_) return 0;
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
        if (auto* item = HitTestItem(x, y)) {
            BeginPress(item, x, y);
        } else {
            // Simge olmayan boş alan → kapat
            HideLauncher();
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        KillTimer(hwnd_, kTimerLongPress);
        if (dragging_) {
            EndDrag(x, y);
        } else if (pressPending_ && pressItem_ && !pressMoved_) {
            AppItem* item = pressItem_;
            ClearDragState();
            committingDrag_ = true;
            if (GetCapture() == hwnd_) ReleaseCapture();
            committingDrag_ = false;
            if (item->isFolder) OpenFolder(item);
            else LaunchItem(*item);
        } else {
            ClearDragState();
            committingDrag_ = true;
            if (GetCapture() == hwnd_) ReleaseCapture();
            committingDrag_ = false;
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (!committingDrag_ && reinterpret_cast<HWND>(lParam) != hwnd_) {
            KillTimer(hwnd_, kTimerLongPress);
            if (dragging_ && pressItem_ && dropTargetIndex_ >= 0 &&
                pressItem_->gridSlot != dropTargetIndex_) {
                AppItem* item = pressItem_;
                int to = dropTargetIndex_;
                ClearDragState();
                PlaceAtSlot(item, to);
            } else {
                ClearDragState();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        return 0;
    case WM_RBUTTONUP: {
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        if (ctxOpen_) {
            if (!HandleCtxMenuClick(x, y)) CloseCtxMenu();
            return 0;
        }
        if (openFolder_ && !modalClosing_) {
            if (!PtInRectF(folderPanelRect_, x, y)) {
                CloseFolder();
                return 0;
            }
            for (auto& child : openFolder_->children) {
                if (PtInRectF(child.bounds, x, y)) {
                    ShowItemContextMenu(&child, x, y);
                    return 0;
                }
            }
            ShowAddMenu(x, y);
            return 0;
        }
        if (auto* item = HitTestItem(x, y); item && !item->isAddButton) {
            ShowItemContextMenu(item, x, y);
        } else {
            ShowAddMenu(x, y);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (settingsOpen_ || openFolder_) return 0;
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        const float step = (cellH_ > 1.f ? cellH_ : 100.f) * 0.85f;
        scrollOffsetY_ -= (delta / static_cast<float>(WHEEL_DELTA)) * step;
        ClampScroll();
        Layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_CHAR:
        OnChar(static_cast<wchar_t>(wParam));
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        OnKeyDown(wParam);
        return 0;
    case WM_DROPFILES: {
        auto drop = reinterpret_cast<HDROP>(wParam);
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        bool added = false;
        for (UINT i = 0; i < count; ++i) {
            wchar_t path[MAX_PATH]{};
            DragQueryFileW(drop, i, path, MAX_PATH);
            if (AddPathFromShell(path)) added = true;
        }
        DragFinish(drop);
        if (added) InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_COPYDATA: {
        auto* cds = reinterpret_cast<COPYDATASTRUCT*>(lParam);
        if (!cds || cds->dwData != kCopyDataAddPath || !cds->lpData || cds->cbData < sizeof(wchar_t))
            return FALSE;
        const size_t nChars = cds->cbData / sizeof(wchar_t);
        std::wstring path(static_cast<const wchar_t*>(cds->lpData), nChars);
        if (!path.empty() && path.back() == L'\0') path.pop_back();
        return AddPathFromShell(path) ? TRUE : FALSE;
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
    if (spotlight_.IsVisible()) {
        spotlight_.Hide();
        return;
    }
    if (SessionAware::ShouldBlock()) return;
    SessionAware::PinDesktopSentinel();
    spotlight_.SetApps(&allApps_);
    spotlight_.Show();
    SessionAware::BindWindowToCurrentDesktop(spotlight_.Hwnd());
    SessionAware::BindWindowToCurrentDesktop(spotlight_.HwndBackdrop());
}

void OverlayWindow::ShowLauncher() {
    if (spotlight_.IsVisible()) spotlight_.Hide();
    if (!(visible_ || animating_) && SessionAware::ShouldBlock()) return;
    SessionAware::PinDesktopSentinel();
    if (animatingOut_) {
        animatingOut_ = false;
    }
    theme_ = Theme::Current();

    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT& monRc = mi.rcMonitor;

    SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
    SetWindowPos(hwndBackdrop_, HWND_TOPMOST, monRc.left, monRc.top, monRc.right - monRc.left,
                 monRc.bottom - monRc.top, SWP_SHOWWINDOW);

    ApplyPanelSize();

    PrepareWindowForShow(hwnd_);
    PrepareWindowForShow(hwndBackdrop_);
    EnableGlassEffect(hwnd_, theme_);
    DragAcceptFiles(hwnd_, TRUE);

    visible_ = true;
    openFolder_ = nullptr;
    settingsOpen_ = false;
    CloseCtxMenu();
    ClearDragState();
    scrollOffsetY_ = 0.f;
    uiAnim_ = 1.f;
    animating_ = false;
    animatingOut_ = false;
    ApplyFilter();
    CreateDeviceResources();
    ApplyThemeBrushes();
    Layout();
    SetLayeredWindowAttributes(hwndBackdrop_, 0, 1, LWA_ALPHA);
    ShowWindow(hwndBackdrop_, SW_SHOWNA);
    modalAnim_ = 0.f;
    modalClosing_ = false;
    SetWindowPos(hwnd_, HWND_TOPMOST, panelX_, panelY_, panelW_, panelH_, SWP_SHOWWINDOW);
    ApplyOuterCornerRadius(hwnd_);
    // TOOLWINDOW kaldırılıp tek VD'ye bağlanır — tüm masaüstlerinde gölge bırakmaz
    SessionAware::BindWindowToCurrentDesktop(hwndBackdrop_);
    SessionAware::BindWindowToCurrentDesktop(hwnd_);
    ForceFocus(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::HideLauncher(bool immediate) {
    (void)immediate;
    if (suppressBackdropClose_) return;
    if (!visible_ && !animating_) return;
    KillTimer(hwnd_, kTimerLongPress);
    if (GetCapture() == hwnd_) ReleaseCapture();
    ClearDragState();
    CloseCtxMenu();
    openFolder_ = nullptr;
    settingsOpen_ = false;
    modalAnim_ = 0.f;
    modalClosing_ = false;
    FinishHide();
}

void OverlayWindow::FinishHide() {
    KillTimer(hwnd_, kTimerAnim);
    animating_ = false;
    animatingOut_ = false;
    uiAnim_ = 0.f;
    modalAnim_ = 0.f;
    modalClosing_ = false;
    visible_ = false;
    openFolder_ = nullptr;
    settingsOpen_ = false;
    // ForceVanish DWMWA_CLOAK kullanır; bağlı listede kalırsa sahte WM_DESKTOP_SWITCH üretir
    SessionAware::ClearBoundWindows();
    ForceVanishWindow(hwnd_);
    ForceVanishWindow(hwndBackdrop_);
    hotCorner_.NotifyClosed();
}

void OverlayWindow::EnsureAnimTimer() {
    if (hwnd_) SetTimer(hwnd_, kTimerAnim, 16, nullptr);
}

void OverlayWindow::BeginModalOpen() {
    modalClosing_ = false;
    if (modalAnim_ < 0.05f) modalAnim_ = 0.f;
    EnsureAnimTimer();
}

void OverlayWindow::BeginModalClose() {
    if (modalClosing_) return;
    if (!settingsOpen_ && !openFolder_) return;
    modalClosing_ = true;
    EnsureAnimTimer();
}

void OverlayWindow::TickAnim() {
    bool busy = false;

    if (animating_) {
        const float target = animatingOut_ ? 0.f : 1.f;
        const float speed = animatingOut_ ? kUiAnimSpeedOut : kUiAnimSpeed;
        uiAnim_ = Lerp(uiAnim_, target, speed);
        if (std::fabs(uiAnim_ - target) < kUiAnimSnap) uiAnim_ = target;

        const float e = EaseOutCubic(uiAnim_);
        const int yOff = static_cast<int>((1.f - e) * kUiAnimTravel);
        if (hwnd_) {
            SetWindowPos(hwnd_, HWND_TOPMOST, panelX_, panelY_ + yOff, panelW_, panelH_,
                         SWP_NOACTIVATE | SWP_NOSIZE | SWP_SHOWWINDOW);
        }
        if (uiAnim_ == target) {
            animating_ = false;
            if (animatingOut_) {
                FinishHide();
                return;
            }
        } else {
            busy = true;
        }
    }

    const bool modalWanted = (settingsOpen_ || openFolder_) && !modalClosing_;
    const float modalTarget = modalWanted ? 1.f : 0.f;
    if (settingsOpen_ || openFolder_ || modalAnim_ > 0.f || modalClosing_) {
        const float modalSpeed = modalClosing_ ? kUiAnimSpeedOut : kUiAnimSpeed;
        modalAnim_ = Lerp(modalAnim_, modalTarget, modalSpeed);
        if (std::fabs(modalAnim_ - modalTarget) < kUiAnimSnap) modalAnim_ = modalTarget;
        if (modalAnim_ != modalTarget) busy = true;
        if (modalAnim_ == 0.f && modalClosing_) {
            modalClosing_ = false;
            settingsOpen_ = false;
            openFolder_ = nullptr;
        }
    }

    InvalidateRect(hwnd_, nullptr, FALSE);
    if (!busy && !animating_) KillTimer(hwnd_, kTimerAnim);
}

void OverlayWindow::EnsureHotkey(bool enable) {
    if (!hwnd_) return;
    UnregisterHotKey(hwnd_, kHotkeyId);
    UnregisterHotKey(hwnd_, kHotkeyLaunchPad);
    if (!enable) return;

    auto& hk = config_.spotlightHotkey;
    if (!RegisterHotKey(hwnd_, kHotkeyId, hk.modifiers | MOD_NOREPEAT, hk.vk)) {
        RegisterHotKey(hwnd_, kHotkeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_SPACE);
        config_.spotlightHotkey.modifiers = MOD_CONTROL | MOD_ALT;
        config_.spotlightHotkey.vk = VK_SPACE;
    }

    if (config_.hotCorner.hotkeyEnabled) {
        auto& lhk = config_.hotCorner.hotkey;
        // Spotlight ile aynı tuşa düşmesin
        if (lhk.modifiers == config_.spotlightHotkey.modifiers && lhk.vk == config_.spotlightHotkey.vk) {
            lhk.modifiers = MOD_CONTROL | MOD_SHIFT;
            lhk.vk = VK_SPACE;
        }
        if (!RegisterHotKey(hwnd_, kHotkeyLaunchPad, lhk.modifiers | MOD_NOREPEAT, lhk.vk)) {
            config_.hotCorner.hotkeyEnabled = false;
        }
    }
}

void OverlayWindow::AddTrayIcon() {
    if (!hwnd_) return;
    auto nid = MakeTrayData(hwnd_);
    Shell_NotifyIconW(NIM_ADD, &nid);
}

void OverlayWindow::RemoveTrayIcon() {
    if (!hwnd_) return;
    auto nid = MakeTrayData(hwnd_);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    if (g_trayIcon) {
        DestroyBrandIcon(g_trayIcon);
        g_trayIcon = nullptr;
    }
}

void OverlayWindow::ApplyTrayIconVisibility() {
    if (config_.ui.showTrayIcon) AddTrayIcon();
    else RemoveTrayIcon();
}

void OverlayWindow::ToggleTrayIcon() {
    config_.ui.showTrayIcon = !config_.ui.showTrayIcon;
    ApplyTrayIconVisibility();
    Config::Save(config_);
}

void OverlayWindow::RestartHotCornerMonitor() {
    hotCorner_.Stop(hwnd_, kTimerHotCorner);
    hotCorner_.Configure(config_.hotCorner);
    if (config_.hotCorner.AnyCorner()) hotCorner_.Start(hwnd_, kTimerHotCorner);
}

void OverlayWindow::ToggleHotCornerBit(unsigned bit) {
    // Son açık köşeyi kapatmayı engelle — aksi halde başlatıcıya yol kalmaz
    if (config_.hotCorner.Has(bit) && (config_.hotCorner.corners & ~bit) == 0) return;
    config_.hotCorner.Toggle(bit);
    RestartHotCornerMonitor();
    Config::Save(config_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::BeginHotkeyCapture(int target) {
    if (target != 1 && target != 2) return;
    if (hotkeyCaptureTarget_ == target) {
        CancelHotkeyCapture();
        return;
    }
    hotkeyCaptureTarget_ = target;
    EnsureHotkey(false);  // kayıtlı tuşlar çakışmasın
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::CancelHotkeyCapture() {
    if (hotkeyCaptureTarget_ == 0) return;
    hotkeyCaptureTarget_ = 0;
    EnsureHotkey(true);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool OverlayWindow::ApplyHotkeyCapture(WPARAM vk) {
    if (hotkeyCaptureTarget_ == 0) return false;

    if (vk == VK_ESCAPE) {
        CancelHotkeyCapture();
        return true;
    }

    // Başlatıcı: Backspace / Delete → tuşu kapat
    if (hotkeyCaptureTarget_ == 2 && (vk == VK_BACK || vk == VK_DELETE)) {
        config_.hotCorner.hotkeyEnabled = false;
        hotkeyCaptureTarget_ = 0;
        EnsureHotkey(true);
        Config::Save(config_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }

    // Yalnızca değiştirici tuşları yoksay
    if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_CONTROL || vk == VK_LCONTROL ||
        vk == VK_RCONTROL || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU || vk == VK_LWIN ||
        vk == VK_RWIN || vk == VK_CAPITAL || vk == VK_NUMLOCK || vk == VK_SCROLL) {
        return true;
    }

    UINT mods = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
    if (GetAsyncKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
    if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;

    const bool isFunction = (vk >= VK_F1 && vk <= VK_F24);
    // Harf/rakam/boşluk için en az bir değiştirici zorunlu
    if (!isFunction && mods == 0) return true;

    const UINT key = (vk >= 'a' && vk <= 'z') ? static_cast<UINT>(vk - 32) : static_cast<UINT>(vk);

    if (hotkeyCaptureTarget_ == 1) {
        config_.spotlightHotkey.modifiers = mods;
        config_.spotlightHotkey.vk = key;
    } else {
        config_.hotCorner.hotkeyEnabled = true;
        config_.hotCorner.hotkey.modifiers = mods;
        config_.hotCorner.hotkey.vk = key;
    }

    hotkeyCaptureTarget_ = 0;
    EnsureHotkey(true);
    Config::Save(config_);
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void OverlayWindow::ResetLaunchPadHotkey() {
    CancelHotkeyCapture();
    config_.hotCorner.hotkeyEnabled = false;
    config_.hotCorner.hotkey = HotkeyConfig{MOD_CONTROL | MOD_SHIFT, VK_SPACE};
    EnsureHotkey(true);
    Config::Save(config_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::ResetSpotlightHotkey() {
    CancelHotkeyCapture();
    config_.spotlightHotkey = HotkeyConfig{MOD_CONTROL, VK_SPACE};
    EnsureHotkey(true);
    Config::Save(config_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::UseSystemFont() {
    if (config_.ui.fontFamily.empty()) return;
    config_.ui.fontFamily.clear();
    RebuildFonts();
    Config::Save(config_);
}

void OverlayWindow::PickUiFont() {
    suppressBackdropClose_ = true;
    auto picked = PromptFont(hwnd_, dwriteFactory_.Get(), config_.ui.fontFamily);
    SetTimer(hwnd_, kTimerUnsuppress, 250, nullptr);
    if (!picked) return;
    // Font diyaloğunda "Sistem" → masaüstü simge fontu
    config_.ui.fontFamily = std::move(*picked);
    RebuildFonts();
    Config::Save(config_);
}

void OverlayWindow::ToggleStartWithWindows() {
    config_.ui.startWithWindows = !config_.ui.startWithWindows;
    Config::SetStartWithWindows(config_.ui.startWithWindows);
    config_.ui.startWithWindows = Config::IsStartWithWindows();
    Config::Save(config_);
}

void OverlayWindow::RebuildFonts() {
    if (!dwriteFactory_) return;
    fontTitle_.Reset();
    fontLabel_.Reset();
    fontSearch_.Reset();
    fontHint_.Reset();
    const wchar_t* displayFont = Config::ResolveDisplayFont(config_.ui.fontFamily, dwriteFactory_.Get());
    const wchar_t* uiFont = Config::ResolveUiFont(config_.ui.fontFamily, dwriteFactory_.Get());
    dwriteFactory_->CreateTextFormat(displayFont, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 22.f, L"tr-TR", &fontTitle_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.f, L"tr-TR", &fontLabel_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 15.f, L"tr-TR", &fontSearch_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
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
    spotlight_.SetFontFamily(config_.ui.fontFamily);
}

void OverlayWindow::OpenSettings() {
    const bool alreadyOpen = (settingsOpen_ || openFolder_) && !modalClosing_ && modalAnim_ > 0.4f;
    openFolder_ = nullptr;
    settingsOpen_ = true;
    if (!alreadyOpen) modalAnim_ = 0.f;
    BeginModalOpen();
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::CloseSettings() {
    if (!settingsOpen_) return;
    CancelHotkeyCapture();
    BeginModalClose();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::ApplySettingsAndSave() {
    Config::Save(config_);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::ApplyPanelSize() {
    MONITORINFO mi{sizeof(mi)};
    HWND ref = (hwnd_ && IsWindowVisible(hwnd_)) ? hwnd_ : GetForegroundWindow();
    GetMonitorInfoW(MonitorFromWindow(ref ? ref : hwnd_, MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT& monRc = mi.rcMonitor;
    const int mw = monRc.right - monRc.left;
    const int mh = monRc.bottom - monRc.top;

    // Oran + üst sınır; asla monitörü doldurmaz. Küçük bile ayarlar paneline sığmalı.
    static const struct {
        float fw;
        float fh;
        int capW;
        int capH;
    } kPresets[] = {
        {0.58f, 0.58f, 760, 580},   // Küçük
        {0.66f, 0.64f, 860, 640},   // Orta
        {0.74f, 0.70f, 960, 720},   // Büyük
        {0.82f, 0.76f, 1080, 800},  // Geniş
    };
    int idx = config_.ui.windowSize;
    if (idx < 0) idx = 0;
    if (idx > 3) idx = 3;
    const auto& p = kPresets[idx];

    constexpr int kMargin = 40;
    constexpr int kMinPanelW = 720;  // ayarlar ~460 + boşluk
    constexpr int kMinPanelH = 640;  // ayarlar (2 sıra yerleşim) sığsın
    const int maxW = (std::max)(320, mw - kMargin * 2);
    const int maxH = (std::max)(280, mh - kMargin * 2);

    int wantW = (std::min)(p.capW, static_cast<int>(mw * p.fw + 0.5f));
    int wantH = (std::min)(p.capH, static_cast<int>(mh * p.fh + 0.5f));
    wantW = (std::max)(wantW, (std::min)(kMinPanelW, maxW));
    wantH = (std::max)(wantH, (std::min)(kMinPanelH, maxH));
    panelW_ = (std::min)(wantW, maxW);
    panelH_ = (std::min)(wantH, maxH);
    if (panelW_ >= mw) panelW_ = maxW;
    if (panelH_ >= mh) panelH_ = maxH;

    panelX_ = monRc.left + (mw - panelW_) / 2;
    panelY_ = monRc.top + (mh - panelH_) / 2;

    if (visible_ && hwnd_) {
        SetWindowPos(hwnd_, HWND_TOPMOST, panelX_, panelY_, panelW_, panelH_, SWP_SHOWWINDOW);
        ApplyOuterCornerRadius(hwnd_);
    }
}

bool OverlayWindow::HitTestSettingsButton(float /*x*/, float /*y*/) const {
    return false;
}

int OverlayWindow::HitTestSettingsControl(float x, float y) const {
    for (int i = 0; i < 4; ++i) {
        if (PtInRectF(settingsCornerRects_[i], x, y)) return 10 + i;
    }
    if (PtInRectF(settingsLaunchHotkeyRect_, x, y)) return 7;
    if (PtInRectF(settingsLaunchHotkeyResetRect_, x, y)) return 16;
    for (int i = 0; i < 4; ++i) {
        if (PtInRectF(settingsWindowSizeRects_[i], x, y)) return 20 + i;
    }
    for (int i = 0; i < kLayoutPresetCount; ++i) {
        if (PtInRectF(settingsLayoutRects_[i], x, y)) return 40 + i;
    }
    for (int i = 0; i < 3; ++i) {
        if (PtInRectF(settingsThemeRects_[i], x, y)) return 30 + i;
    }
    if (PtInRectF(settingsHotkeyRect_, x, y)) return 6;
    if (PtInRectF(settingsHotkeyResetRect_, x, y)) return 17;
    if (PtInRectF(settingsFontSystemRect_, x, y)) return 8;
    if (PtInRectF(settingsFontCustomRect_, x, y)) return 15;
    if (PtInRectF(settingsStartupRect_, x, y)) return 9;
    if (PtInRectF(settingsTrayRect_, x, y)) return 14;
    if (PtInRectF(settingsCloseRect_, x, y)) return 5;
    return 0;
}

int OverlayWindow::TrackOrbitPopup(HMENU menu, POINT screenPt) {
    // Tepsi menüsü — cam overlay yokken sistem menüsü sorunsuz
    if (!menu || !hwnd_) return 0;
    Theme::SyncPopupMenus();
    SetForegroundWindow(hwnd_);
    const int cmd =
        TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY,
                         screenPt.x, screenPt.y, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    return cmd;
}

namespace {
constexpr float kCtxItemH = 32.f;
constexpr float kCtxSepH = 9.f;
constexpr float kCtxPad = 6.f;
constexpr float kCtxMinW = 200.f;
}  // namespace

void OverlayWindow::CloseCtxMenu() {
    if (!ctxOpen_ && !ctxSubOpen_) return;
    ctxOpen_ = false;
    ctxSubOpen_ = false;
    ctxHover_ = -1;
    ctxSubHover_ = -1;
    ctxItems_.clear();
    ctxSubItems_.clear();
    ctxItem_ = nullptr;
    ctxGroups_.clear();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::LayoutCtxMenu(float clientX, float clientY) {
    float h = kCtxPad * 2.f;
    for (const auto& it : ctxItems_) h += it.separator ? kCtxSepH : kCtxItemH;
    float w = kCtxMinW;
    if (fontHint_ && dwriteFactory_) {
        for (const auto& it : ctxItems_) {
            if (it.separator) continue;
            ComPtr<IDWriteTextLayout> layout;
            std::wstring label = it.label;
            if (it.submenu) label += L"  >";
            if (SUCCEEDED(dwriteFactory_->CreateTextLayout(label.c_str(), static_cast<UINT32>(label.size()),
                                                           fontHint_.Get(), 400.f, kCtxItemH, &layout)) &&
                layout) {
                DWRITE_TEXT_METRICS m{};
                layout->GetMetrics(&m);
                w = (std::max)(w, m.width + 36.f);
            }
        }
    }
    w = (std::min)(w, 320.f);
    float x = clientX;
    float y = clientY;
    const float pw = static_cast<float>(panelW_);
    const float ph = static_cast<float>(panelH_);
    if (x + w > pw - 8.f) x = pw - w - 8.f;
    if (y + h > ph - 8.f) y = ph - h - 8.f;
    if (x < 8.f) x = 8.f;
    if (y < 8.f) y = 8.f;
    ctxRect_ = D2D1::RectF(x, y, x + w, y + h);
    ctxSubOpen_ = false;
    ctxSubHover_ = -1;
}

void OverlayWindow::OpenCtxMenu(float clientX, float clientY) {
    LayoutCtxMenu(clientX, clientY);
    ctxOpen_ = true;
    ctxHover_ = -1;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

int OverlayWindow::HitTestCtxMenu(float x, float y) const {
    if (!ctxOpen_ || !PtInRectF(ctxRect_, x, y)) return -1;
    float cy = ctxRect_.top + kCtxPad;
    for (int i = 0; i < static_cast<int>(ctxItems_.size()); ++i) {
        const float ih = ctxItems_[i].separator ? kCtxSepH : kCtxItemH;
        if (y >= cy && y < cy + ih) return ctxItems_[i].separator ? -1 : i;
        cy += ih;
    }
    return -1;
}

int OverlayWindow::HitTestCtxSubmenu(float x, float y) const {
    if (!ctxSubOpen_ || !PtInRectF(ctxSubRect_, x, y)) return -1;
    float cy = ctxSubRect_.top + kCtxPad;
    for (int i = 0; i < static_cast<int>(ctxSubItems_.size()); ++i) {
        const float ih = ctxSubItems_[i].separator ? kCtxSepH : kCtxItemH;
        if (y >= cy && y < cy + ih) return ctxSubItems_[i].separator ? -1 : i;
        cy += ih;
    }
    return -1;
}

void OverlayWindow::ExecuteCtxCommand(int id) {
    AppItem* item = ctxItem_;
    std::vector<AppItem*> groups = ctxGroups_;
    CloseCtxMenu();
    if (id == 10 && !item) {
        RequestQuit();
        return;
    }
    if (id == 11 && !item) {
        OpenSettings();
        return;
    }
    if (id == 1 && !item) PromptAddShortcut();
    else if (id == 2 && !item) PromptAddFolder();
    else if (id == 3 && !item) PromptAddGroup();
    else if (!item) return;
    else if (id == 1) LaunchItem(*item);
    else if (id == 2) RenameItem(item);
    else if (id == 3) RemoveItem(item);
    else if (id == 4) ChangeItemIcon(item);
    else if (id == 5) ResetItemIcon(item);
    else if (id == 8) EditItemLocation(item);
    else if (id == 9) OpenItemLocation(item);
    else if (id == 100) MoveItemToGroup(item, nullptr);
    else if (id >= 101 && id < 101 + static_cast<int>(groups.size())) MoveItemToGroup(item, groups[id - 101]);
}

bool OverlayWindow::HandleCtxMenuClick(float x, float y) {
    if (ctxSubOpen_) {
        const int sub = HitTestCtxSubmenu(x, y);
        if (sub >= 0) {
            ExecuteCtxCommand(ctxSubItems_[sub].id);
            return true;
        }
        if (PtInRectF(ctxSubRect_, x, y)) return true;
    }
    const int hit = HitTestCtxMenu(x, y);
    if (hit < 0) return false;
    const auto& it = ctxItems_[hit];
    if (it.submenu) {
        // Alt menüyü sağa aç
        ctxSubItems_.clear();
        ctxSubItems_.push_back({100, L"Kök (Grup Dışı)", false, false});
        int id = 101;
        for (auto* g : ctxGroups_) {
            ctxSubItems_.push_back({id++, g->name, false, false});
        }
        float sh = kCtxPad * 2.f;
        for (const auto& s : ctxSubItems_) sh += s.separator ? kCtxSepH : kCtxItemH;
        float sw = 180.f;
        float sx = ctxRect_.right - 4.f;
        float cy = ctxRect_.top + kCtxPad;
        for (int i = 0; i < hit; ++i) cy += ctxItems_[i].separator ? kCtxSepH : kCtxItemH;
        float sy = cy;
        if (sx + sw > static_cast<float>(panelW_) - 8.f) sx = ctxRect_.left - sw + 4.f;
        if (sy + sh > static_cast<float>(panelH_) - 8.f) sy = static_cast<float>(panelH_) - sh - 8.f;
        ctxSubRect_ = D2D1::RectF(sx, sy, sx + sw, sy + sh);
        ctxSubOpen_ = true;
        ctxSubHover_ = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    ExecuteCtxCommand(it.id);
    return true;
}

void OverlayWindow::DrawCtxMenu() {
    if (!ctxOpen_ || !rt_) return;

    auto drawPanel = [&](const D2D1_RECT_F& rc, const std::vector<CtxItem>& items, int hover) {
        ComPtr<ID2D1SolidColorBrush> bg;
        D2D1_COLOR_F c = theme_.dark ? D2D1::ColorF(0.06f, 0.07f, 0.08f, 0.96f)
                                      : D2D1::ColorF(0.97f, 0.95f, 0.91f, 0.94f);
        rt_->CreateSolidColorBrush(c, &bg);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rc, 10.f, 10.f), bg.Get());
        brushDim_->SetColor(theme_.dark ? D2D1::ColorF(1, 1, 1, 0.12f) : D2D1::ColorF(0, 0, 0, 0.10f));
        brushDim_->SetOpacity(1.f);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(rc, 10.f, 10.f), brushDim_.Get(), 1.f);
        brushDim_->SetColor(theme_.textDim);

        float cy = rc.top + kCtxPad;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const auto& it = items[i];
            if (it.separator) {
                const float mid = cy + kCtxSepH * 0.5f;
                brushDim_->SetColor(theme_.dark ? D2D1::ColorF(1, 1, 1, 0.10f) : D2D1::ColorF(0, 0, 0, 0.08f));
                rt_->DrawLine(D2D1::Point2F(rc.left + 12.f, mid), D2D1::Point2F(rc.right - 12.f, mid), brushDim_.Get(),
                              1.f);
                brushDim_->SetColor(theme_.textDim);
                cy += kCtxSepH;
                continue;
            }
            D2D1_RECT_F row = D2D1::RectF(rc.left + 4.f, cy + 1.f, rc.right - 4.f, cy + kCtxItemH - 1.f);
            if (i == hover) {
                brushHover_->SetOpacity(1.f);
                rt_->FillRoundedRectangle(D2D1::RoundedRect(row, 7.f, 7.f), brushHover_.Get());
            }
            brushText_->SetOpacity(0.95f);
            if (fontHint_) {
                fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            D2D1_RECT_F tr = D2D1::RectF(rc.left + 14.f, cy, rc.right - (it.submenu ? 28.f : 12.f), cy + kCtxItemH);
            rt_->DrawTextW(it.label.c_str(), static_cast<UINT32>(it.label.size()), fontHint_.Get(), tr,
                           brushText_.Get());
            if (it.submenu) {
                const wchar_t* arrow = L">";
                D2D1_RECT_F ar = D2D1::RectF(rc.right - 26.f, cy, rc.right - 10.f, cy + kCtxItemH);
                if (fontHint_) fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                rt_->DrawTextW(arrow, 1, fontHint_.Get(), ar, brushDim_.Get());
            }
            cy += kCtxItemH;
        }
        brushText_->SetOpacity(1.f);
    };

    drawPanel(ctxRect_, ctxItems_, ctxHover_);
    if (ctxSubOpen_) drawPanel(ctxSubRect_, ctxSubItems_, ctxSubHover_);
}

void OverlayWindow::ShowTrayMenu() {
    POINT pt;
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Başlatıcıyı Aç");
    AppendMenuW(menu, MF_STRING, 2, L"Aramayı Aç");
    AppendMenuW(menu, MF_STRING, 8, L"Ayarlar");
    AppendMenuW(menu, MF_STRING, 3, L"Uygulama / Kısayol Ekle…");
    AppendMenuW(menu, MF_STRING, 7, L"Klasör Ekle…");
    AppendMenuW(menu, MF_STRING, 6, L"Grup Oluştur…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    std::wstring corner = L"Köşeler: " + Config::CornersLabel(config_.hotCorner.corners);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, corner.c_str());
    std::wstring lphk = config_.hotCorner.hotkeyEnabled
                            ? (L"Başlatıcı: " + Config::HotkeyLabel(config_.hotCorner.hotkey))
                            : L"Başlatıcı Tuşu: Kapalı";
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, lphk.c_str());
    std::wstring hk = L"Arama: " + Config::HotkeyLabel(config_.spotlightHotkey);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, hk.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 5, L"Varsayılan Kısayollara Sıfırla");
    AppendMenuW(menu, MF_STRING, 9, L"Orbit'ten Çık…");

    suppressBackdropClose_ = true;
    int cmd = TrackOrbitPopup(menu, pt);
    DestroyMenu(menu);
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
    } else if (cmd == 5) {
        allApps_ = AppLibrary::DefaultItems();
        PersistLibrary();
        ApplyFilter();
        if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (cmd == 9) {
        RequestQuit();
    }
}

bool OverlayWindow::ConfirmQuit() {
    return MessageBoxW(hwnd_ ? hwnd_ : nullptr, L"Orbit kapatılsın mı?", L"Orbit",
                       MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND | MB_TOPMOST) == IDYES;
}

void OverlayWindow::RequestQuit() {
    if (!ConfirmQuit()) return;
    DestroyWindow(hwnd_);
}

void OverlayWindow::NormalizeLayoutPreset() {
    const int idx = LayoutPresetIndex(config_.ui.columns, config_.ui.rows);
    config_.ui.columns = kLayoutPresets[idx].cols;
    config_.ui.rows = kLayoutPresets[idx].rows;
}

float OverlayWindow::IconSize() const {
    return derivedIconSize_;
}

void OverlayWindow::DrawOneUiIcon(const D2D1_RECT_F& rc, ID2D1Bitmap* bmp, const AppItem* group) {
    if (!rt_ || !d2dFactory_) return;
    const float size = rc.right - rc.left;
    if (size < 4.f) return;
    const float rad = OneUiRadius(size);
    const D2D1_ROUNDED_RECT outer = D2D1::RoundedRect(rc, rad, rad);

    auto pushRoundClip = [&](const D2D1_ROUNDED_RECT& rr, auto&& draw) {
        ComPtr<ID2D1RoundedRectangleGeometry> geo;
        if (FAILED(d2dFactory_->CreateRoundedRectangleGeometry(rr, &geo)) || !geo) {
            draw();
            return;
        }
        ComPtr<ID2D1Layer> layer;
        if (FAILED(rt_->CreateLayer(nullptr, &layer)) || !layer) {
            draw();
            return;
        }
        D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(
            D2D1::InfiniteRect(), geo.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::Matrix3x2F::Identity(), 1.f);
        rt_->PushLayer(lp, layer.Get());
        draw();
        rt_->PopLayer();
    };

    auto drawBmp = [&](ID2D1Bitmap* image, float padFrac) {
        if (!image) return;
        const float pad = size * padFrac;
        const D2D1_RECT_F inner = D2D1::RectF(rc.left + pad, rc.top + pad, rc.right - pad, rc.bottom - pad);
        const float ir = NestedCornerRadius(pad, rad);
        pushRoundClip(D2D1::RoundedRect(inner, ir, ir),
                      [&] { rt_->DrawBitmap(image, inner, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR); });
    };

    // Gruplar: kutu + 2×2 önizleme / özel simge
    if (group) {
        ComPtr<ID2D1SolidColorBrush> plate;
        D2D1_COLOR_F plateColor =
            theme_.dark ? D2D1::ColorF(0.42f, 0.58f, 0.98f, 0.28f) : D2D1::ColorF(0.92f, 0.88f, 0.82f, 0.55f);
        rt_->CreateSolidColorBrush(plateColor, &plate);
        if (plate) rt_->FillRoundedRectangle(outer, plate.Get());
        brushDim_->SetColor(theme_.dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(0, 0, 0, 0.08f));
        brushDim_->SetOpacity(1.f);
        rt_->DrawRoundedRectangle(outer, brushDim_.Get(), 1.f);
        brushDim_->SetColor(theme_.textDim);

        const bool customIcon = !group->iconPath.empty() &&
                                ToLower(group->iconPath) != ToLower(group->targetPath);
        if (customIcon && bmp) {
            drawBmp(bmp, kOneUiIconPadFrac);
            return;
        }
        if (!group->children.empty()) {
            const float pad = size * 0.14f;
            const float gap = size * 0.06f;
            const float cell = (size - pad * 2.f - gap) * 0.5f;
            const float cellRad = NestedCornerRadius(pad, rad);
            const int n = static_cast<int>(group->children.size());
            for (int i = 0; i < 4; ++i) {
                const int col = i % 2;
                const int row = i / 2;
                const float x = rc.left + pad + col * (cell + gap);
                const float y = rc.top + pad + row * (cell + gap);
                const D2D1_RECT_F cellRc = D2D1::RectF(x, y, x + cell, y + cell);
                const D2D1_ROUNDED_RECT cellRr = D2D1::RoundedRect(cellRc, cellRad, cellRad);

                ComPtr<ID2D1SolidColorBrush> cellBg;
                D2D1_COLOR_F cbg = theme_.dark ? D2D1::ColorF(1, 1, 1, 0.14f) : D2D1::ColorF(1.f, 0.99f, 0.96f, 0.72f);
                rt_->CreateSolidColorBrush(cbg, &cellBg);
                if (cellBg) rt_->FillRoundedRectangle(cellRr, cellBg.Get());

                if (i < n && icons_) {
                    const auto& ch = group->children[i];
                    auto* cbmp = icons_->Get(ch.iconPath.empty() ? ch.targetPath : ch.iconPath, false);
                    if (cbmp) {
                        const float ip = cell * kOneUiIconPadFrac;
                        const D2D1_RECT_F ib =
                            D2D1::RectF(cellRc.left + ip, cellRc.top + ip, cellRc.right - ip, cellRc.bottom - ip);
                        pushRoundClip(
                            D2D1::RoundedRect(ib, NestedCornerRadius(ip, cellRad), NestedCornerRadius(ip, cellRad)),
                            [&] { rt_->DrawBitmap(cbmp, ib, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR); });
                    }
                }
            }
            return;
        }
        if (bmp) {
            drawBmp(bmp, kOneUiIconPadFrac);
            return;
        }
        brushAccent_->SetOpacity(0.85f);
        rt_->FillRoundedRectangle(outer, brushAccent_.Get());
        return;
    }

    // Normal kısayol: kutu yok, yalnızca ikon
    if (bmp) {
        drawBmp(bmp, 0.02f);
        return;
    }
    brushAccent_->SetOpacity(0.85f);
    rt_->FillRoundedRectangle(outer, brushAccent_.Get());
}

void OverlayWindow::ShowAddMenu(float clientX, float clientY) {
    CloseCtxMenu();
    ctxItem_ = nullptr;
    ctxGroups_.clear();
    ctxItems_ = {
        {1, L"Uygulama / Kısayol Ekle…"},
        {2, L"Klasör Ekle…"},
        {3, L"Grup Oluştur…"},
        {0, L"", true, false},
        {11, L"Ayarlar"},
        {0, L"", true, false},
        {10, L"Orbit'ten Çık…"},
    };
    OpenCtxMenu(clientX, clientY);
}

void OverlayWindow::ShowItemContextMenu(AppItem* item, float clientX, float clientY) {
    if (!item) return;
    CloseCtxMenu();
    ctxItem_ = item;
    ctxGroups_.clear();
    ctxItems_.clear();
    ctxItems_.push_back({1, item->isFolder ? L"Aç" : L"Başlat"});
    ctxItems_.push_back({2, L"Yeniden Adlandır"});
    if (!item->isFolder) {
        ctxItems_.push_back({9, L"Konumu Aç"});
        ctxItems_.push_back({8, L"Konumu Değiştir…"});
    }
    ctxItems_.push_back({4, L"Simgeyi Değiştir…"});
    const bool customIcon =
        !item->iconPath.empty() && ToLower(item->iconPath) != ToLower(item->targetPath);
    if (customIcon) ctxItems_.push_back({5, L"Varsayılan Simge"});
    if (!item->isFolder) {
        ctxItems_.push_back({0, L"", true, false});
        for (auto& a : allApps_) {
            if (a.isFolder && &a != item) ctxGroups_.push_back(&a);
        }
        ctxItems_.push_back({0, L"Gruba Taşı", false, true});
    }
    ctxItems_.push_back({0, L"", true, false});
    ctxItems_.push_back({3, L"Orbit'ten Kaldır"});
    OpenCtxMenu(clientX, clientY);
}

void OverlayWindow::ReloadLibrary() {
    allApps_ = AppLibrary::LoadOrCreateDefaults();
    ApplyFilter();
}

void OverlayWindow::PersistLibrary() { AppLibrary::Save(allApps_); }

bool OverlayWindow::AddPathFromShell(const std::wstring& path) {
    auto item = AppLibrary::FromPath(path);
    if (!item) return false;

    const auto key = ToLower(item->targetPath.empty() ? path : item->targetPath);
    auto sameTarget = [&](const AppItem& a) {
        return ToLower(a.targetPath) == key || ToLower(a.iconPath) == ToLower(path);
    };
    for (const auto& a : allApps_) {
        if (sameTarget(a)) return false;
        for (const auto& c : a.children) {
            if (sameTarget(c)) return false;
        }
    }

    item->gridSlot = -1;
    if (openFolder_) openFolder_->children.push_back(std::move(*item));
    else allApps_.push_back(std::move(*item));
    EnsureGridSlots();
    PersistLibrary();
    ApplyFilter();
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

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

    EnsureGridSlots();
    for (auto& app : allApps_) filtered_.push_back(&app);
    Layout();
}

bool OverlayWindow::ShellOpenPath(const std::wstring& file, const std::wstring& params,
                                  const std::wstring& dir) {
    if (file.empty()) return false;

    const auto lower = ToLower(file);
    const bool isExplorerExe = (lower == L"explorer.exe" || lower.ends_with(L"\\explorer.exe"));

    // explorer.exe /select — Konumu Aç
    if (isExplorerExe) {
        return (INT_PTR)ShellExecuteW(nullptr, L"open", file.c_str(),
                                      params.empty() ? nullptr : params.c_str(), nullptr, SW_SHOWNORMAL) > 32;
    }

    // .exe + argümanlar (Chrome --new-window): cmd start
    if (lower.ends_with(L".exe") && !params.empty()) {
        std::wstring cmd = L"/c start \"\" \"" + file + L"\" " + params;
        std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
        mutableCmd.push_back(L'\0');
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        const wchar_t* cwd =
            (!dir.empty() && GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES) ? dir.c_str() : nullptr;
        wchar_t cmdExe[MAX_PATH]{};
        GetSystemDirectoryW(cmdExe, MAX_PATH);
        wcscat_s(cmdExe, L"\\cmd.exe");
        if (CreateProcessW(cmdExe, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, cwd, &si,
                           &pi)) {
            if (pi.hThread) CloseHandle(pi.hThread);
            if (pi.hProcess) CloseHandle(pi.hProcess);
            return true;
        }
    }

    // IShellDispatch2 — Drive'ım apostrofu / Google Drive için Win32 ShellExecute'dan güvenilir
    {
        ComPtr<IShellDispatch2> shell;
        if (SUCCEEDED(CoCreateInstance(CLSID_Shell, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell))) && shell) {
            VARIANT vArgs;
            VariantInit(&vArgs);
            if (!params.empty()) {
                vArgs.vt = VT_BSTR;
                vArgs.bstrVal = SysAllocString(params.c_str());
            }
            VARIANT vDir;
            VariantInit(&vDir);
            if (!dir.empty()) {
                vDir.vt = VT_BSTR;
                vDir.bstrVal = SysAllocString(dir.c_str());
            }
            VARIANT vOp;
            VariantInit(&vOp);
            vOp.vt = VT_BSTR;
            vOp.bstrVal = SysAllocString(L"open");
            VARIANT vShow;
            VariantInit(&vShow);
            vShow.vt = VT_I4;
            vShow.lVal = SW_SHOWNORMAL;
            BSTR bfile = SysAllocString(file.c_str());
            // UNICODE makrosu ShellExecute → ShellExecuteW yapıyor; COM metodu çakışmasın
#pragma push_macro("ShellExecute")
#undef ShellExecute
            const HRESULT hr = shell->ShellExecute(bfile, vArgs, vDir, vOp, vShow);
#pragma pop_macro("ShellExecute")
            if (bfile) SysFreeString(bfile);
            VariantClear(&vArgs);
            VariantClear(&vDir);
            VariantClear(&vOp);
            VariantClear(&vShow);
            if (SUCCEEDED(hr)) return true;
        }
    }

    // Yedek: klasik ShellExecuteEx (apostrofsuz yollar)
    if (file.find(L'\'') == std::wstring::npos) {
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.lpVerb = L"open";
        sei.lpFile = file.c_str();
        if (!params.empty()) sei.lpParameters = params.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei)) return true;
    }
    return false;
}

void OverlayWindow::ExecuteDeferredLaunch(LPARAM launchPayload) {
    std::unique_ptr<DeferredLaunch> job(reinterpret_cast<DeferredLaunch*>(launchPayload));
    if (!job) return;
    ShellOpenPath(job->file, job->params, job->dir);
}

void OverlayWindow::LaunchItem(const AppItem& item) {
    if (item.isFolder) {
        OpenFolder(const_cast<AppItem*>(&item));
        return;
    }

    // .lnk/.url tercih et (eski pin'ler exe'ye çözülmüş olabilir)
    std::wstring launch = item.targetPath;
    const auto iconLower = ToLower(item.iconPath);
    if ((iconLower.ends_with(L".lnk") || iconLower.ends_with(L".url")) &&
        GetFileAttributesW(item.iconPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        launch = item.iconPath;
    }

    // .lnk/.url'yi çözme — Shell kısayolu açsın (argümanlar, GD/apostrof hedefleri korunur).
    // ResolveShortcut → Drive'ım yolu Win32 ShellExecute'da kırılıyor.
    const auto launchLower = ToLower(launch);
    const bool isShortcut = launchLower.ends_with(L".lnk") || launchLower.ends_with(L".url");
    std::wstring file = launch;
    std::wstring params;
    std::wstring dir = isShortcut ? std::wstring{} : item.workingDir;

    // Önce aç, sonra kapat — ertelenmiş açış GD/apostrof yollarında güvenilmezdi
    ShellOpenPath(file, params, dir);
    HideLauncher(true);
}

void OverlayWindow::OpenFolder(AppItem* folder) {
    const bool alreadyOpen = (settingsOpen_ || openFolder_) && !modalClosing_ && modalAnim_ > 0.4f;
    settingsOpen_ = false;
    openFolder_ = folder;
    if (!alreadyOpen) modalAnim_ = 0.f;
    BeginModalOpen();
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::CloseFolder() {
    if (!openFolder_) return;
    BeginModalClose();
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
    auto name = PromptText(hwnd_, L"Yeni grup", L"Grup adı:", L"Yeni Grup",
                           Config::ResolveGdiFont(config_.ui.fontFamily));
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
    auto name = PromptText(hwnd_, L"Yeniden Adlandır", L"Yeni Ad:", item->name.c_str(),
                           Config::ResolveGdiFont(config_.ui.fontFamily));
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

void OverlayWindow::OpenItemLocation(AppItem* item) {
    if (!item || item->isFolder) return;

    std::wstring path = item->targetPath;
    const auto iconLower = ToLower(item->iconPath);
    if ((iconLower.ends_with(L".lnk") || iconLower.ends_with(L".url")) &&
        GetFileAttributesW(item->iconPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        path = item->iconPath;
    }
    if (path.empty()) return;

    const auto lower = ToLower(path);
    if (lower.rfind(L"shell:", 0) == 0 || lower.rfind(L"ms-", 0) == 0 || lower.rfind(L"::", 0) == 0 ||
        lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0) {
        auto* job = new DeferredLaunch{std::move(path), {}, {}};
        HideLauncher(true);
        if (!PostMessageW(hwnd_, WM_DEFERRED_LAUNCH, 0, reinterpret_cast<LPARAM>(job))) {
            ExecuteDeferredLaunch(reinterpret_cast<LPARAM>(job));
        }
        return;
    }

    const DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(hwnd_, L"Bu yol bulunamadı.", L"Orbit", MB_OK | MB_ICONWARNING);
        return;
    }

    HideLauncher(true);
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        auto* job = new DeferredLaunch{std::move(path), {}, {}};
        if (!PostMessageW(hwnd_, WM_DEFERRED_LAUNCH, 0, reinterpret_cast<LPARAM>(job))) {
            ExecuteDeferredLaunch(reinterpret_cast<LPARAM>(job));
        }
    } else {
        // Explorer'da seç — kuyrukta explorer.exe /select
        const std::wstring selectArgs = L"/select,\"" + path + L"\"";
        auto* job = new DeferredLaunch{L"explorer.exe", selectArgs, {}};
        if (!PostMessageW(hwnd_, WM_DEFERRED_LAUNCH, 0, reinterpret_cast<LPARAM>(job))) {
            ShellExecuteW(nullptr, L"open", L"explorer.exe", selectArgs.c_str(), nullptr, SW_SHOWNORMAL);
            delete job;
        }
    }
}

void OverlayWindow::EditItemLocation(AppItem* item) {
    if (!item || item->isFolder) return;

    suppressBackdropClose_ = true;
    ShowWindow(hwndBackdrop_, SW_HIDE);
    auto entered = PromptText(hwnd_, L"Konumu Değiştir", L"Yol / Adres:", item->targetPath.c_str(),
                              Config::ResolveGdiFont(config_.ui.fontFamily));
    if (visible_) {
        SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
        ShowWindow(hwndBackdrop_, SW_SHOWNA);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
    }
    suppressBackdropClose_ = false;
    if (!entered) return;

    std::wstring path = ExpandEnv(*entered);
    while (!path.empty() && (path.front() == L' ' || path.front() == L'\t')) path.erase(path.begin());
    while (!path.empty() && (path.back() == L' ' || path.back() == L'\t' || path.back() == L'"')) path.pop_back();
    if (!path.empty() && path.front() == L'"') path.erase(path.begin());
    if (path.empty()) return;

    const auto lower = ToLower(path);
    const bool special = lower.rfind(L"shell:", 0) == 0 || lower.rfind(L"ms-", 0) == 0 ||
                         lower.rfind(L"::", 0) == 0 || lower.rfind(L"http://", 0) == 0 ||
                         lower.rfind(L"https://", 0) == 0;
    const DWORD attr = GetFileAttributesW(path.c_str());
    if (!special && attr == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(hwnd_, L"Bu yol bulunamadı. Dosya, klasör veya shell: / ms- adresi girin.", L"Orbit",
                    MB_OK | MB_ICONWARNING);
        return;
    }

    const bool iconWasDefault =
        item->iconPath.empty() || ToLower(item->iconPath) == ToLower(item->targetPath);
    item->targetPath = path;
    if (iconWasDefault) item->iconPath = path;

    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        item->workingDir = path;
    } else {
        const auto slash = path.find_last_of(L"\\/");
        item->workingDir = (slash != std::wstring::npos) ? path.substr(0, slash) : L"";
    }

    if (icons_) icons_->Clear();
    PersistLibrary();
    ApplyFilter();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::ChangeItemIcon(AppItem* item) {
    if (!item) return;
    suppressBackdropClose_ = true;
    ShowWindow(hwndBackdrop_, SW_HIDE);

    using PickIconDlgFn = BOOL(WINAPI*)(HWND, PWSTR, UINT, int*);
    static PickIconDlgFn pickIcon = reinterpret_cast<PickIconDlgFn>(
        GetProcAddress(GetModuleHandleW(L"shell32.dll"), "PickIconDlg"));

    wchar_t path[MAX_PATH]{};
    int index = 0;
    // Mevcut "dosya,indeks" veya shell32
    {
        std::wstring cur = item->iconPath.empty() ? item->targetPath : item->iconPath;
        const auto comma = cur.find_last_of(L',');
        bool parsed = false;
        if (comma != std::wstring::npos && comma + 1 < cur.size()) {
            const std::wstring tail = cur.substr(comma + 1);
            bool num = !tail.empty();
            for (wchar_t c : tail) {
                if (!(iswdigit(c) || c == L'-' || iswspace(c))) {
                    num = false;
                    break;
                }
            }
            if (num) {
                std::wstring file = ExpandEnv(cur.substr(0, comma));
                wcsncpy_s(path, file.c_str(), _TRUNCATE);
                index = _wtoi(tail.c_str());
                parsed = path[0] != L'\0';
            }
        }
        if (!parsed) {
            const auto lower = ToLower(cur);
            if (lower.ends_with(L".exe") || lower.ends_with(L".dll") || lower.ends_with(L".ico")) {
                wcsncpy_s(path, ExpandEnv(cur).c_str(), _TRUNCATE);
            } else {
                ExpandEnvironmentStringsW(L"%SystemRoot%\\System32\\shell32.dll", path, MAX_PATH);
            }
        }
    }

    BOOL ok = FALSE;
    if (pickIcon) ok = pickIcon(hwnd_, path, MAX_PATH, &index);

    if (visible_) {
        SetLayeredWindowAttributes(hwndBackdrop_, 0, theme_.backdropAlpha, LWA_ALPHA);
        ShowWindow(hwndBackdrop_, SW_SHOWNA);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
    }
    suppressBackdropClose_ = false;
    if (!ok || !path[0]) return;

    item->iconPath = std::wstring(path) + L"," + std::to_wstring(index);
    if (icons_) icons_->Clear();
    PersistLibrary();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::ResetItemIcon(AppItem* item) {
    if (!item) return;
    item->iconPath = item->targetPath;
    if (icons_) icons_->Clear();
    PersistLibrary();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::MoveItemToGroup(AppItem* item, AppItem* group) {
    if (!item || item->isFolder) return;

    AppItem copy = *item;
    // erase sonrası pointer geçersiz olur — hedef grubu isimle tut
    const std::wstring groupName = group ? group->name : L"";

    allApps_.erase(std::remove_if(allApps_.begin(), allApps_.end(),
                                  [&](const AppItem& a) {
                                      return !a.isFolder && a.targetPath == copy.targetPath && a.name == copy.name;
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

    if (!groupName.empty()) {
        for (auto& a : allApps_) {
            if (a.isFolder && a.name == groupName) {
                a.children.push_back(std::move(copy));
                break;
            }
        }
    } else {
        copy.gridSlot = -1;
        allApps_.push_back(std::move(copy));
    }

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
    if (!visible_ || settingsOpen_ || openFolder_) return;
    if (GetKeyState(VK_CONTROL) & 0x8000) return;
    if (ch < 32) return;
    // Klavye girişi → Spotlight (yazılan karakterle)
    std::wstring initial(1, ch);
    HideLauncher();
    if (SessionAware::ShouldBlock()) return;
    SessionAware::PinDesktopSentinel();
    spotlight_.SetApps(&allApps_);
    spotlight_.Show(initial);
    SessionAware::BindWindowToCurrentDesktop(spotlight_.Hwnd());
    SessionAware::BindWindowToCurrentDesktop(spotlight_.HwndBackdrop());
}

void OverlayWindow::OnKeyDown(WPARAM vk) {
    if (!visible_) return;
    if (ApplyHotkeyCapture(vk)) return;
    if (vk == VK_ESCAPE) {
        if (ctxOpen_) CloseCtxMenu();
        else if (settingsOpen_) CloseSettings();
        else if (openFolder_) CloseFolder();
        else HideLauncher();
        return;
    }
    if (vk == VK_RETURN) {
        for (auto* item : filtered_) {
            if (item->isAddButton) continue;
            if (item->bounds.bottom < gridRect_.top || item->bounds.top > gridRect_.bottom) continue;
            LaunchItem(*item);
            return;
        }
        return;
    }
    const float pageStep = cellH_ * static_cast<float>((std::max)(1, gridRows_));
    if (vk == VK_PRIOR || vk == VK_UP) {
        scrollOffsetY_ -= (vk == VK_UP ? cellH_ : pageStep);
        ClampScroll();
        Layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (vk == VK_NEXT || vk == VK_DOWN) {
        scrollOffsetY_ += (vk == VK_DOWN ? cellH_ : pageStep);
        ClampScroll();
        Layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OverlayWindow::ClampScroll() {
    if (scrollOffsetY_ < 0.f) scrollOffsetY_ = 0.f;
    if (scrollOffsetY_ > scrollMaxY_) scrollOffsetY_ = scrollMaxY_;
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
    ApplySoftTextRendering(rt_.Get(), dwriteFactory_.Get());

    rt_->CreateSolidColorBrush(theme_.text, &brushText_);
    rt_->CreateSolidColorBrush(theme_.textDim, &brushDim_);
    rt_->CreateSolidColorBrush(theme_.accent, &brushAccent_);
    rt_->CreateSolidColorBrush(theme_.panel, &brushPanel_);
    rt_->CreateSolidColorBrush(theme_.searchBg, &brushSearchBg_);
    rt_->CreateSolidColorBrush(theme_.hover, &brushHover_);

    const wchar_t* displayFont = Config::ResolveDisplayFont(config_.ui.fontFamily, dwriteFactory_.Get());
    const wchar_t* uiFont = Config::ResolveUiFont(config_.ui.fontFamily, dwriteFactory_.Get());
    dwriteFactory_->CreateTextFormat(displayFont, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 22.f, L"tr-TR", &fontTitle_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.f, L"tr-TR", &fontLabel_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 15.f, L"tr-TR", &fontSearch_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.f, L"tr-TR", &fontHint_);
    // Ayarlar dişlisi — sistem ikon fontu
    if (FAILED(dwriteFactory_->CreateTextFormat(L"Segoe Fluent Icons", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 16.f, L"en-US",
                                                &fontIcon_))) {
        dwriteFactory_->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 16.f, L"en-US",
                                         &fontIcon_);
    }
    if (fontIcon_) {
        fontIcon_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fontIcon_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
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
    icons_->SetNotifyHwnd(hwnd_, WM_ICON_LOADED);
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
    fontIcon_.Reset();
    rt_.Reset();
}

void OverlayWindow::OnResize(UINT width, UINT height) {
    ApplyOuterCornerRadius(hwnd_);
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

    constexpr float kGridPad = 24.f;
    gridRect_ = D2D1::RectF(kGridPad, kGridPad, w - kGridPad, h - kGridPad);
    settingsBtnRect_ = {};

    // Ayarlar — sabit etiket sütunu + sağa hizalı kontrol sütunu
    const float pad = 22.f;
    const float labelW = 148.f;
    const float colGap = 14.f;
    const float gap = 8.f;
    const float rowH = 32.f;
    const float rowGap = 8.f;
    const float resetW = 32.f;
    // başlık(52) + köşe etiketi(22) + 2×chip + ara(12) + 9 satır (yerleşim 2 sıra) + Tamam + pad
    constexpr float kSettingsContentH =
        52.f + 22.f + (32.f * 2.f + 8.f) + 12.f + 9.f * (32.f + 8.f) + 10.f + 32.f + 22.f;
    float settingsW = (std::min)(460.f, w * 0.88f);
    float settingsH = (std::min)(kSettingsContentH, h - 20.f);
    settingsPanelRect_ = D2D1::RectF((w - settingsW) * 0.5f, (h - settingsH) * 0.5f, (w + settingsW) * 0.5f,
                                     (h + settingsH) * 0.5f);
    const float sLeft = settingsPanelRect_.left + pad;
    const float sRight = settingsPanelRect_.right - pad;
    const float ctrlLeft = sLeft + labelW + colGap;

    // Başlık + Aktif Köşeler etiketi + 2×2 grid (tam genişlik)
    float sy = settingsPanelRect_.top + 52.f;
    sy += 22.f;  // section label
    const float chipW = ((sRight - sLeft) - gap) * 0.5f;
    settingsCornerRects_[0] = D2D1::RectF(sLeft, sy, sLeft + chipW, sy + rowH);
    settingsCornerRects_[1] = D2D1::RectF(sLeft + chipW + gap, sy, sRight, sy + rowH);
    settingsCornerRects_[2] = D2D1::RectF(sLeft, sy + rowH + gap, sLeft + chipW, sy + rowH * 2.f + gap);
    settingsCornerRects_[3] = D2D1::RectF(sLeft + chipW + gap, sy + rowH + gap, sRight, sy + rowH * 2.f + gap);
    sy = settingsCornerRects_[2].bottom + 12.f;

    auto row = [&](float& y) {
        const float top = y;
        const float bot = y + rowH;
        y += rowH + rowGap;
        return D2D1::RectF(ctrlLeft, top, sRight, bot);
    };

    // Başlatıcı tuşu + reset
    {
        D2D1_RECT_F r = row(sy);
        settingsLaunchHotkeyResetRect_ = D2D1::RectF(r.right - resetW, r.top, r.right, r.bottom);
        settingsLaunchHotkeyRect_ = D2D1::RectF(r.left, r.top, r.right - resetW - gap, r.bottom);
    }
    // Pencere boyutu: 4 önayar (tam ekran yok) — simge bundan türetilir
    {
        D2D1_RECT_F r = row(sy);
        const float cw = ((r.right - r.left) - gap * 3.f) * 0.25f;
        for (int i = 0; i < 4; ++i) {
            const float x0 = r.left + static_cast<float>(i) * (cw + gap);
            settingsWindowSizeRects_[i] = D2D1::RectF(x0, r.top, x0 + cw, r.bottom);
        }
    }
    // Yerleşim a×b — 2 sıra (4 + 3)
    {
        constexpr int kRow0 = 4;
        constexpr int kRow1 = 3;
        D2D1_RECT_F r0 = row(sy);
        const float cw0 = ((r0.right - r0.left) - gap * static_cast<float>(kRow0 - 1)) / static_cast<float>(kRow0);
        for (int i = 0; i < kRow0; ++i) {
            const float x0 = r0.left + static_cast<float>(i) * (cw0 + gap);
            settingsLayoutRects_[i] = D2D1::RectF(x0, r0.top, x0 + cw0, r0.bottom);
        }
        D2D1_RECT_F r1 = row(sy);
        const float cw1 = ((r1.right - r1.left) - gap * static_cast<float>(kRow1 - 1)) / static_cast<float>(kRow1);
        for (int i = 0; i < kRow1; ++i) {
            const float x0 = r1.left + static_cast<float>(i) * (cw1 + gap);
            settingsLayoutRects_[kRow0 + i] = D2D1::RectF(x0, r1.top, x0 + cw1, r1.bottom);
        }
        for (int i = kRow0 + kRow1; i < static_cast<int>(std::size(settingsLayoutRects_)); ++i)
            settingsLayoutRects_[i] = {};
    }
    // Tema: Sistem / Açık / Koyu
    {
        D2D1_RECT_F r = row(sy);
        const float cw = ((r.right - r.left) - gap * 2.f) / 3.f;
        for (int i = 0; i < 3; ++i) {
            const float x0 = r.left + static_cast<float>(i) * (cw + gap);
            settingsThemeRects_[i] = D2D1::RectF(x0, r.top, x0 + cw, r.bottom);
        }
    }
    // Arama + reset
    {
        D2D1_RECT_F r = row(sy);
        settingsHotkeyResetRect_ = D2D1::RectF(r.right - resetW, r.top, r.right, r.bottom);
        settingsHotkeyRect_ = D2D1::RectF(r.left, r.top, r.right - resetW - gap, r.bottom);
    }
    // Yazı tipi: iki eşit chip
    {
        D2D1_RECT_F r = row(sy);
        const float half = ((r.right - r.left) - gap) * 0.5f;
        settingsFontSystemRect_ = D2D1::RectF(r.left, r.top, r.left + half, r.bottom);
        settingsFontCustomRect_ = D2D1::RectF(r.left + half + gap, r.top, r.right, r.bottom);
    }
    settingsStartupRect_ = row(sy);
    settingsTrayRect_ = row(sy);

    // Tamam — tepsi satırının altında (sabit alt kenara yapıştırma → üst üste binmesin)
    sy += 2.f;
    settingsCloseRect_ = D2D1::RectF(ctrlLeft, sy, sRight, sy + rowH);

    // Yerleşim a×b sabit; hücre = grid / a×b; simge = pencere hedefi ∩ hücre
    NormalizeLayoutPreset();
    float gw = (std::max)(1.f, gridRect_.right - gridRect_.left);
    float gh = (std::max)(1.f, gridRect_.bottom - gridRect_.top);
    const int cols = (std::max)(1, config_.ui.columns);
    const int rows = (std::max)(1, config_.ui.rows);
    gridCols_ = cols;
    gridRows_ = rows;
    cellW_ = gw / static_cast<float>(cols);
    cellH_ = gh / static_cast<float>(rows);

    int wIdx = config_.ui.windowSize;
    if (wIdx < 0) wIdx = 0;
    if (wIdx > 3) wIdx = 3;
    const float target = static_cast<float>(kIconTargetByWindow[wIdx]);
    const float fit = (std::min)(cellW_ - kCellPadX, cellH_ - kLabelHeight - kCellPadY);
    float icon = (std::min)(target, fit);
    if (icon < 48.f) icon = 48.f;
    if (icon > 128.f) icon = 128.f;
    derivedIconSize_ = icon;

    int maxSlot = 0;
    for (auto* item : filtered_) {
        if (item->gridSlot > maxSlot) maxSlot = item->gridSlot;
    }
    const int contentRows = (std::max)(1, maxSlot / cols + 1);
    const float contentH = static_cast<float>(contentRows) * cellH_;
    scrollMaxY_ = (std::max)(0.f, contentH - gh);
    ClampScroll();

    // İkon + etiket bloğunu hücrede dikey ortala → üst/alt görsel padding eşit
    const float stackH = derivedIconSize_ + kLabelGap + kLabelHeight;
    for (auto* item : filtered_) {
        int slot = (std::max)(0, item->gridSlot);
        int c = slot % cols;
        int r = slot / cols;
        item->pageIndex = 0;
        float cx = gridRect_.left + (c + 0.5f) * cellW_;
        float cellMidY = gridRect_.top + (r + 0.5f) * cellH_ - scrollOffsetY_;
        float cy = cellMidY - (stackH - derivedIconSize_) * 0.5f;
        float half = derivedIconSize_ * 0.5f;
        item->bounds = D2D1::RectF(cx - half - 8.f, cy - half - 6.f, cx + half + 8.f,
                                   cy + half + kLabelGap + kLabelHeight + 6.f);
    }

    if (openFolder_) {
        float pw = (std::min)(560.f, w * 0.86f);
        float ph = (std::min)(380.f, h * 0.72f);
        folderPanelRect_ = D2D1::RectF((w - pw) * 0.5f, (h - ph) * 0.5f, (w + pw) * 0.5f, (h + ph) * 0.5f);
        const int fcols = 4;
        float fpad = 16.f;
        float iw = (folderPanelRect_.right - folderPanelRect_.left - fpad * 2) / fcols;
        float top = folderPanelRect_.top + 78.f;  // başlık (~52) altında boşluk
        for (size_t i = 0; i < openFolder_->children.size(); ++i) {
            int c = static_cast<int>(i) % fcols;
            int r = static_cast<int>(i) / fcols;
            float cx = folderPanelRect_.left + fpad + (c + 0.5f) * iw;
            float cy = top + r * (IconSize() + kLabelHeight + 12.f) + IconSize() * 0.5f;
            float half = IconSize() * 0.5f;
            openFolder_->children[i].bounds =
                D2D1::RectF(cx - half - 6.f, cy - half - 4.f, cx + half + 6.f, cy + half + kLabelHeight + 6.f);
        }
    }
}

AppItem* OverlayWindow::HitTestItem(float x, float y) {
    if (!PtInRectF(gridRect_, x, y)) return nullptr;
    for (auto* item : filtered_) {
        if (item->bounds.bottom < gridRect_.top || item->bounds.top > gridRect_.bottom) continue;
        float cx = (item->bounds.left + item->bounds.right) * 0.5f;
        float cy = item->bounds.top + 8.f + IconSize() * 0.5f;
        if (PtInRectF(D2D1::RectF(cx - 48.f, cy - 48.f, cx + 48.f, cy + 70.f), x, y)) return item;
    }
    return nullptr;
}

int OverlayWindow::HitTestPageDot(float /*x*/, float /*y*/) {
    return -1;
}

int OverlayWindow::FilteredIndexOf(const AppItem* item) const {
    if (!item) return -1;
    for (int i = 0; i < static_cast<int>(filtered_.size()); ++i) {
        if (filtered_[i] == item) return i;
    }
    return -1;
}

int OverlayWindow::HitTestDropSlot(float x, float y) const {
    const int cols = (std::max)(1, gridCols_);
    const float cellW = (std::max)(1.f, cellW_);
    const float cellH = (std::max)(1.f, cellH_);
    const float yContent = y + scrollOffsetY_;

    int c = static_cast<int>((x - gridRect_.left) / cellW);
    int r = static_cast<int>((yContent - gridRect_.top) / cellH);
    if (c < 0) c = 0;
    if (c >= cols) c = cols - 1;
    if (r < 0) r = 0;
    return r * cols + c;
}

void OverlayWindow::EnsureGridSlots() {
    std::map<int, bool> used;
    for (auto& a : allApps_) {
        if (a.gridSlot >= 0) {
            if (used[a.gridSlot]) a.gridSlot = -1;  // çakışma
            else used[a.gridSlot] = true;
        }
    }
    int next = 0;
    for (auto& a : allApps_) {
        if (a.gridSlot >= 0) continue;
        while (used[next]) ++next;
        a.gridSlot = next;
        used[next] = true;
        ++next;
    }
}

void OverlayWindow::BeginPress(AppItem* item, float x, float y) {
    if (!item) return;
    ClearDragState();
    pressItem_ = item;
    pressPending_ = true;
    pressMoved_ = false;
    dragging_ = false;
    pressX_ = dragX_ = x;
    pressY_ = dragY_ = y;
    dragFromIndex_ = item->gridSlot;
    dropTargetIndex_ = dragFromIndex_;
    SetCapture(hwnd_);
    SetTimer(hwnd_, kTimerLongPress, kLongPressMs, nullptr);
}

void OverlayWindow::ClearDragState() {
    pressItem_ = nullptr;
    pressPending_ = false;
    pressMoved_ = false;
    dragging_ = false;
    dragFromIndex_ = -1;
    dropTargetIndex_ = -1;
}

void OverlayWindow::StartDrag() {
    if (!pressItem_) {
        ClearDragState();
        return;
    }
    pressPending_ = false;
    dragging_ = true;
    dragFromIndex_ = pressItem_->gridSlot;
    dropTargetIndex_ = dragFromIndex_;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::EndDrag(float x, float y) {
    dropTargetIndex_ = HitTestDropSlot(x, y);
    AppItem* item = pressItem_;
    int to = dropTargetIndex_;
    ClearDragState();
    committingDrag_ = true;
    if (GetCapture() == hwnd_) ReleaseCapture();
    committingDrag_ = false;
    if (item && to >= 0 && item->gridSlot != to) {
        PlaceAtSlot(item, to);
    } else {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OverlayWindow::PlaceAtSlot(AppItem* item, int slot) {
    if (!item || slot < 0) return;
    if (item->gridSlot == slot) return;

    // Hedefte biri varsa yer değiştir
    for (auto& a : allApps_) {
        if (&a != item && a.gridSlot == slot) {
            a.gridSlot = item->gridSlot;
            break;
        }
    }
    item->gridSlot = slot;
    PersistLibrary();

    openFolder_ = nullptr;
    filtered_.clear();
    for (auto& app : allApps_) filtered_.push_back(&app);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OverlayWindow::Render() {
    if ((!visible_ && !animating_) || !CreateDeviceResources()) return;

    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd_, &cursor);
    float mx = static_cast<float>(cursor.x);
    float my = static_cast<float>(cursor.y);

    rt_->BeginDraw();
    const float fade = EaseOutCubic((std::max)(0.f, uiAnim_));
    D2D1_COLOR_F clear = theme_.clear;
    clear.a *= (0.25f + 0.75f * fade);
    // Tam dikdörtgen dolgu — dış yuvarlaklığı DWM ROUND keser (blur ile aynı eğri)
    rt_->Clear(clear);

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right);
    float h = static_cast<float>(rc.bottom);

    ComPtr<ID2D1Layer> layer;
    bool layered = false;
    if (fade < 0.999f && SUCCEEDED(rt_->CreateLayer(nullptr, &layer))) {
        D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(
            D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::Matrix3x2F::Identity(), fade);
        rt_->PushLayer(lp, layer.Get());
        layered = true;
    }

    {
    rt_->PushAxisAlignedClip(gridRect_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // Bırakma hedefi vurgusu
    if (dragging_ && dropTargetIndex_ >= 0) {
        const int cols = (std::max)(1, gridCols_);
        int c = dropTargetIndex_ % cols;
        int r = dropTargetIndex_ / cols;
        float scx = gridRect_.left + (c + 0.5f) * cellW_;
        float scy = gridRect_.top + (r + 0.5f) * cellH_ - scrollOffsetY_;
        if (scy + 64.f >= gridRect_.top && scy - 52.f <= gridRect_.bottom) {
            brushAccent_->SetOpacity(0.22f);
            rt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(scx - 52.f, scy - 52.f, scx + 52.f, scy + 64.f), kCornerControl,
                                  kCornerControl),
                brushAccent_.Get());
            brushAccent_->SetOpacity(0.85f);
            rt_->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(scx - 52.f, scy - 52.f, scx + 52.f, scy + 64.f), kCornerControl,
                                  kCornerControl),
                brushAccent_.Get(), 1.5f);
        }
    }

    for (auto* item : filtered_) {
        if (item->bounds.bottom < gridRect_.top - 8.f || item->bounds.top > gridRect_.bottom + 8.f) continue;
        if (dragging_ && item == pressItem_) continue;

        float cx = (item->bounds.left + item->bounds.right) * 0.5f;
        float cy = item->bounds.top + 8.f + IconSize() * 0.5f;
        const float baseIcon = IconSize();
        bool hover = !dragging_ && !openFolder_ && !settingsOpen_ && !ctxOpen_ &&
                     PtInRectF(IconHoverFrame(cx, cy, baseIcon), mx, my);
        float icon = baseIcon * (hover ? 1.08f : 1.f);
        D2D1_RECT_F iconRc = D2D1::RectF(cx - icon * 0.5f, cy - icon * 0.5f, cx + icon * 0.5f, cy + icon * 0.5f);

        if (hover) {
            brushHover_->SetOpacity(1.f);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(IconHoverFrame(cx, cy, icon), kCornerControl, kCornerControl),
                                      brushHover_.Get());
        }

        {
            const bool customIcon =
                !item->iconPath.empty() && ToLower(item->iconPath) != ToLower(item->targetPath);
            ID2D1Bitmap* bmp = nullptr;
            if (icons_) {
                const std::wstring& ip = item->iconPath.empty() ? item->targetPath : item->iconPath;
                bmp = icons_->Get(ip, item->isFolder && !customIcon);
            }
            DrawOneUiIcon(iconRc, bmp, item->isFolder ? item : nullptr);
        }

        DrawDesktopIconLabel(
            rt_.Get(), item->name.c_str(), static_cast<UINT32>(item->name.size()), fontLabel_.Get(),
            D2D1::RectF(cx - kLabelHalfW, iconRc.bottom + kLabelGap, cx + kLabelHalfW,
                        iconRc.bottom + kLabelGap + kLabelHeight),
            theme_.dark);
    }

    rt_->PopAxisAlignedClip();

    // Sürüklenen simge (clip dışında — imleci takip eder)
    if (dragging_ && pressItem_) {
        float icon = IconSize() * 1.12f;
        float cx = dragX_;
        float cy = dragY_;
        D2D1_RECT_F iconRc = D2D1::RectF(cx - icon * 0.5f, cy - icon * 0.5f, cx + icon * 0.5f, cy + icon * 0.5f);
        const bool customIcon = !pressItem_->iconPath.empty() &&
                                ToLower(pressItem_->iconPath) != ToLower(pressItem_->targetPath);
        ID2D1Bitmap* bmp = nullptr;
        if (icons_) {
            const std::wstring& ip =
                pressItem_->iconPath.empty() ? pressItem_->targetPath : pressItem_->iconPath;
            bmp = icons_->Get(ip, pressItem_->isFolder && !customIcon);
        }
        DrawOneUiIcon(iconRc, bmp, pressItem_->isFolder ? pressItem_ : nullptr);
        DrawDesktopIconLabel(
            rt_.Get(), pressItem_->name.c_str(), static_cast<UINT32>(pressItem_->name.size()), fontLabel_.Get(),
            D2D1::RectF(cx - kLabelHalfW, iconRc.bottom + 4.f, cx + kLabelHalfW,
                        iconRc.bottom + 4.f + kLabelHeight),
            theme_.dark);
    }

    // İnce kaydırma çubuğu
    if (scrollMaxY_ > 1.f && !openFolder_ && !settingsOpen_) {
        const float trackH = gridRect_.bottom - gridRect_.top;
        const float thumbH = (std::max)(28.f, trackH * trackH / (trackH + scrollMaxY_));
        const float thumbY = gridRect_.top + (trackH - thumbH) * (scrollOffsetY_ / scrollMaxY_);
        brushDim_->SetColor(theme_.dark ? D2D1::ColorF(1, 1, 1, 0.28f) : D2D1::ColorF(0, 0, 0, 0.22f));
        brushDim_->SetOpacity(1.f);
        rt_->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(w - 14.f, thumbY, w - 8.f, thumbY + thumbH), 3.f, 3.f), brushDim_.Get());
        brushDim_->SetColor(theme_.textDim);
    }
    }  // grid

    if (settingsOpen_) {
        const float me = EaseOutCubic((std::max)(0.f, modalAnim_));
        const float ySlide = (1.f - me) * kUiAnimTravel;
        D2D1_RECT_F panel = settingsPanelRect_;
        panel.top += ySlide;
        panel.bottom += ySlide;

        ComPtr<ID2D1Layer> modalLayer;
        bool modalLayered = false;
        if (me < 0.999f && SUCCEEDED(rt_->CreateLayer(nullptr, &modalLayer))) {
            D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(
                D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::Matrix3x2F::Identity(), me);
            rt_->PushLayer(lp, modalLayer.Get());
            modalLayered = true;
        }

        // Dim — ayarlar okunaklı kalsın
        ComPtr<ID2D1SolidColorBrush> dimBg;
        D2D1_COLOR_F dim = theme_.dark ? D2D1::ColorF(0, 0, 0, 0.32f * me) : D2D1::ColorF(0.35f, 0.30f, 0.24f, 0.18f * me);
        rt_->CreateSolidColorBrush(dim, &dimBg);
        rt_->FillRectangle(D2D1::RectF(0, 0, w, h), dimBg.Get());

        ComPtr<ID2D1SolidColorBrush> settingsBg;
        D2D1_COLOR_F bg = theme_.dark ? D2D1::ColorF(0.05f, 0.055f, 0.07f, 0.96f)
                                      : D2D1::ColorF(0.97f, 0.95f, 0.91f, 0.94f);
        rt_->CreateSolidColorBrush(bg, &settingsBg);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(panel, kCornerWindow, kCornerWindow), settingsBg.Get());
        brushDim_->SetColor(theme_.dark ? D2D1::ColorF(1, 1, 1, 0.14f) : D2D1::ColorF(0, 0, 0, 0.08f));
        brushDim_->SetOpacity(1.f);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(panel, kCornerWindow, kCornerWindow), brushDim_.Get(), 1.f);
        brushDim_->SetColor(theme_.textDim);

        const float dy = ySlide;
        const float left = panel.left + 22.f;
        const float right = panel.right - 22.f;
        const float labelW = 148.f;

        brushText_->SetOpacity(0.96f);
        if (fontTitle_) fontTitle_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        const wchar_t* stitle = L"Ayarlar";
        rt_->DrawTextW(stitle, static_cast<UINT32>(wcslen(stitle)), fontTitle_.Get(),
                       D2D1::RectF(left, panel.top + 16.f, right, panel.top + 46.f), brushText_.Get());

        auto shift = [dy](D2D1_RECT_F r) {
            r.top += dy;
            r.bottom += dy;
            return r;
        };

        auto drawLabelFor = [&](const D2D1_RECT_F& ctrl, const wchar_t* text) {
            D2D1_RECT_F lr = shift(D2D1::RectF(left, ctrl.top, left + labelW, ctrl.bottom));
            brushDim_->SetOpacity(1.f);
            if (fontHint_) {
                fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            rt_->DrawTextW(text, static_cast<UINT32>(wcslen(text)), fontHint_.Get(), lr, brushDim_.Get());
        };
        auto drawChip = [&](const D2D1_RECT_F& r, const std::wstring& label, bool selected = false) {
            D2D1_RECT_F rr = shift(r);
            bool hover = !modalClosing_ && PtInRectF(rr, mx, my);
            ComPtr<ID2D1SolidColorBrush> chip;
            D2D1_COLOR_F c;
            if (selected) {
                c = theme_.accent;
                c.a = hover ? 0.85f : 0.72f;
            } else {
                c = theme_.dark ? D2D1::ColorF(1, 1, 1, hover ? 0.16f : 0.10f)
                                : D2D1::ColorF(1.f, 0.99f, 0.96f, hover ? 0.72f : 0.48f);
            }
            rt_->CreateSolidColorBrush(c, &chip);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(rr, kCornerChip, kCornerChip), chip.Get());
            brushText_->SetOpacity(selected ? 1.f : 0.95f);
            if (fontHint_) {
                fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            rt_->DrawTextW(label.c_str(), static_cast<UINT32>(label.size()), fontHint_.Get(), rr, brushText_.Get());
        };

        {
            const float titleY = settingsCornerRects_[0].top - 22.f;
            brushDim_->SetOpacity(1.f);
            if (fontHint_) {
                fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            const wchar_t* cornersTitle = L"Aktif Köşeler";
            rt_->DrawTextW(cornersTitle, static_cast<UINT32>(wcslen(cornersTitle)), fontHint_.Get(),
                           D2D1::RectF(left, titleY + dy, right, titleY + 22.f + dy), brushDim_.Get());
        }
        {
            static const unsigned bits[4] = {HotCornerBit::TopLeft, HotCornerBit::TopRight, HotCornerBit::BottomLeft,
                                             HotCornerBit::BottomRight};
            static const wchar_t* labels[4] = {L"Sol Üst", L"Sağ Üst", L"Sol Alt", L"Sağ Alt"};
            for (int i = 0; i < 4; ++i)
                drawChip(settingsCornerRects_[i], labels[i], config_.hotCorner.Has(bits[i]));
        }

        drawLabelFor(settingsLaunchHotkeyRect_, L"Başlatıcı Tuşu");
        {
            std::wstring lpLabel = hotkeyCaptureTarget_ == 2
                                       ? L"Tuşa Bas…"
                                       : (config_.hotCorner.hotkeyEnabled
                                              ? Config::HotkeyLabel(config_.hotCorner.hotkey)
                                              : L"Kapalı");
            drawChip(settingsLaunchHotkeyRect_, lpLabel,
                     config_.hotCorner.hotkeyEnabled || hotkeyCaptureTarget_ == 2);
            drawChip(settingsLaunchHotkeyResetRect_, L"↺");
        }

        drawLabelFor(settingsWindowSizeRects_[0], L"Pencere");
        {
            static const wchar_t* sizeLabels[4] = {L"Küçük", L"Orta", L"Büyük", L"Geniş"};
            int sel = config_.ui.windowSize;
            if (sel < 0) sel = 0;
            if (sel > 3) sel = 3;
            for (int i = 0; i < 4; ++i) drawChip(settingsWindowSizeRects_[i], sizeLabels[i], i == sel);
        }

        drawLabelFor(settingsLayoutRects_[0], L"Yerleşim");
        {
            const int sel = LayoutPresetIndex(config_.ui.columns, config_.ui.rows);
            for (int i = 0; i < kLayoutPresetCount; ++i)
                drawChip(settingsLayoutRects_[i], kLayoutPresets[i].label, i == sel);
        }

        drawLabelFor(settingsThemeRects_[0], L"Tema");
        {
            static const wchar_t* themeLabels[3] = {L"Sistem", L"Açık", L"Koyu"};
            const int sel = static_cast<int>(config_.ui.theme);
            for (int i = 0; i < 3; ++i) drawChip(settingsThemeRects_[i], themeLabels[i], i == sel);
        }

        drawLabelFor(settingsHotkeyRect_, L"Arama");
        {
            const std::wstring spLabel =
                hotkeyCaptureTarget_ == 1 ? L"Tuşa Bas…" : Config::HotkeyLabel(config_.spotlightHotkey);
            drawChip(settingsHotkeyRect_, spLabel, hotkeyCaptureTarget_ == 1);
            drawChip(settingsHotkeyResetRect_, L"↺");
        }

        drawLabelFor(settingsFontSystemRect_, L"Yazı Tipi");
        {
            const bool custom = !config_.ui.fontFamily.empty();
            drawChip(settingsFontSystemRect_, L"Sistem", !custom);
            std::wstring customLabel = custom ? config_.ui.fontFamily : L"Özel";
            if (customLabel.size() > 14) customLabel = customLabel.substr(0, 13) + L"…";
            drawChip(settingsFontCustomRect_, customLabel, custom);
        }

        drawLabelFor(settingsStartupRect_, L"Açılışta Başlat");
        drawChip(settingsStartupRect_, config_.ui.startWithWindows ? L"Açık" : L"Kapalı",
                 config_.ui.startWithWindows);

        drawLabelFor(settingsTrayRect_, L"Sistem Tepsisi");
        drawChip(settingsTrayRect_, config_.ui.showTrayIcon ? L"Açık" : L"Kapalı", config_.ui.showTrayIcon);

        {
            D2D1_RECT_F ok = shift(settingsCloseRect_);
            bool hoverOk = !modalClosing_ && PtInRectF(ok, mx, my);
            const float btnR = kCornerDialogBtn;
            ComPtr<ID2D1SolidColorBrush> fill;
            ComPtr<ID2D1SolidColorBrush> border;
            D2D1_COLOR_F fillC = theme_.dark ? D2D1::ColorF(0.14f, 0.15f, 0.17f, hoverOk ? 1.f : 0.96f)
                                             : D2D1::ColorF(0.95f, 0.92f, 0.87f, 1.f);
            if (hoverOk && !theme_.dark) fillC = D2D1::ColorF(0.92f, 0.88f, 0.82f, 1.f);
            D2D1_COLOR_F borderC = theme_.dark ? D2D1::ColorF(0.55f, 0.56f, 0.58f, 1.f)
                                               : D2D1::ColorF(0.72f, 0.66f, 0.58f, 0.85f);
            rt_->CreateSolidColorBrush(fillC, &fill);
            rt_->CreateSolidColorBrush(borderC, &border);
            if (fill) rt_->FillRoundedRectangle(D2D1::RoundedRect(ok, btnR, btnR), fill.Get());
            if (border) rt_->DrawRoundedRectangle(D2D1::RoundedRect(ok, btnR, btnR), border.Get(), 1.f);
            brushText_->SetColor(theme_.dark ? D2D1::ColorF(1.f, 1.f, 1.f, 0.96f)
                                             : D2D1::ColorF(0.20f, 0.18f, 0.16f, 0.96f));
            brushText_->SetOpacity(1.f);
            if (fontHint_) {
                fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            const wchar_t* okLabel = L"Tamam";
            rt_->DrawTextW(okLabel, static_cast<UINT32>(wcslen(okLabel)), fontHint_.Get(), ok, brushText_.Get());
            brushText_->SetColor(theme_.text);
        }

        if (modalLayered) rt_->PopLayer();
    }

    if (openFolder_) {
        const float me = EaseOutCubic((std::max)(0.f, modalAnim_));
        const float ySlide = (1.f - me) * kUiAnimTravel;

        ComPtr<ID2D1Layer> modalLayer;
        bool modalLayered = false;
        if (me < 0.999f && SUCCEEDED(rt_->CreateLayer(nullptr, &modalLayer))) {
            D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(
                D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::Matrix3x2F::Identity(), me);
            rt_->PushLayer(lp, modalLayer.Get());
            modalLayered = true;
        }

        ComPtr<ID2D1SolidColorBrush> dimBg;
        D2D1_COLOR_F dim = theme_.dark ? D2D1::ColorF(0, 0, 0, 0.35f) : D2D1::ColorF(0.35f, 0.30f, 0.24f, 0.22f);
        rt_->CreateSolidColorBrush(dim, &dimBg);
        rt_->FillRectangle(D2D1::RectF(0, 0, w, h), dimBg.Get());

        D2D1_RECT_F panel = folderPanelRect_;
        panel.top += ySlide;
        panel.bottom += ySlide;

        ComPtr<ID2D1SolidColorBrush> folderBg;
        D2D1_COLOR_F fbg = theme_.dark ? D2D1::ColorF(0.05f, 0.055f, 0.07f, 0.97f)
                                       : D2D1::ColorF(0.97f, 0.95f, 0.91f, 0.94f);
        rt_->CreateSolidColorBrush(fbg, &folderBg);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(panel, kCornerWindow, kCornerWindow), folderBg.Get());
        brushDim_->SetOpacity(0.35f);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(panel, kCornerWindow, kCornerWindow), brushDim_.Get(), 1.f);

        brushText_->SetOpacity(0.95f);
        if (fontTitle_) fontTitle_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        rt_->DrawTextW(openFolder_->name.c_str(), static_cast<UINT32>(openFolder_->name.size()), fontTitle_.Get(),
                       D2D1::RectF(panel.left + 24.f, panel.top + 18.f, panel.right - 24.f, panel.top + 52.f),
                       brushText_.Get());

        if (openFolder_->children.empty()) {
            brushDim_->SetOpacity(1.f);
            if (fontHint_) {
                fontHint_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                fontHint_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            const wchar_t* emptyHint = L"Bu grup boş — sağ tık ile uygulamayı buraya taşı";
            rt_->DrawTextW(emptyHint, static_cast<UINT32>(wcslen(emptyHint)), fontHint_.Get(),
                           D2D1::RectF(panel.left + 24.f, panel.top + 80.f, panel.right - 24.f, panel.bottom - 24.f),
                           brushDim_.Get());
        }

        for (auto& child : openFolder_->children) {
            float cx = (child.bounds.left + child.bounds.right) * 0.5f;
            float cy = child.bounds.top + 4.f + IconSize() * 0.5f + ySlide;
            float icon = IconSize();
            D2D1_RECT_F iconRc = D2D1::RectF(cx - icon * 0.5f, cy - icon * 0.5f, cx + icon * 0.5f, cy + icon * 0.5f);
            bool hover = !modalClosing_ && !ctxOpen_ &&
                         PtInRectF(IconHoverFrame(cx, cy, icon), mx, my);
            if (hover) {
                brushHover_->SetOpacity(1.f);
                rt_->FillRoundedRectangle(D2D1::RoundedRect(IconHoverFrame(cx, cy, icon), kCornerControl, kCornerControl),
                                          brushHover_.Get());
            }
            ID2D1Bitmap* bmp = nullptr;
            if (icons_) bmp = icons_->Get(child.iconPath.empty() ? child.targetPath : child.iconPath, false);
            DrawOneUiIcon(iconRc, bmp, nullptr);
            if (fontLabel_) fontLabel_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            DrawDesktopIconLabel(
                rt_.Get(), child.name.c_str(), static_cast<UINT32>(child.name.size()), fontLabel_.Get(),
                D2D1::RectF(cx - kLabelHalfW, iconRc.bottom + kLabelGap, cx + kLabelHalfW,
                            iconRc.bottom + kLabelGap + kLabelHeight),
                theme_.dark);
        }

        if (modalLayered) rt_->PopLayer();
    }

    if (layered) rt_->PopLayer();

    DrawCtxMenu();

    // Dış çerçeve — DWM ROUND (~8px) ile aynı eğri
    {
        ComPtr<ID2D1SolidColorBrush> frame;
        D2D1_COLOR_F fc = theme_.frame;
        fc.a *= fade;
        if (SUCCEEDED(rt_->CreateSolidColorBrush(fc, &frame)) && frame) {
            const float inset = 0.5f;
            const D2D1_RECT_F edge = D2D1::RectF(inset, inset, w - inset, h - inset);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(edge, kCornerOuter, kCornerOuter), frame.Get(), 1.35f);
        }
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

}  // namespace orbit
