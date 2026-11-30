#pragma once

#include "AppItem.h"
#include "Config.h"
#include "HotCorner.h"
#include "IconCache.h"
#include "SpotlightWindow.h"
#include "Theme.h"

namespace orbit {

class OverlayWindow {
public:
    OverlayWindow();
    ~OverlayWindow();

    bool Initialize(HINSTANCE instance, const AppConfig& config);
    int Run();

    void ShowLauncher();
    void HideLauncher(bool immediate = false);
    void ShowSpotlight();
    bool IsVisible() const { return visible_ || animating_; }

    // Explorer "Orbit'e Ekle" / --add — canlı kütüphaneye ekler
    bool AddPathFromShell(const std::wstring& path);

    static constexpr UINT kHotkeyId = 1;           // Spotlight
    static constexpr UINT kHotkeyLaunchPad = 2;     // LaunchPad (opsiyonel)
    static constexpr UINT kTrayId = 1;
    static constexpr UINT kTimerHotCorner = 2;
    static constexpr UINT kTimerUnsuppress = 3;
    static constexpr UINT_PTR kTimerLongPress = 4;
    static constexpr UINT_PTR kTimerAnim = 5;
    static constexpr UINT_PTR kTimerDesktop = 8;
    static constexpr UINT WM_TRAY = WM_APP + 1;
    static constexpr UINT WM_DESKTOP_SWITCH = WM_APP + 2;
    static constexpr UINT WM_ICON_LOADED = WM_APP + 3;
    static constexpr UINT WM_DEFERRED_LAUNCH = WM_APP + 4;

private:
    static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK BackdropProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static void HotCornerThunk(void* ctx);
    LRESULT HandlePanelMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateWindows();
    bool CreateDeviceResources();
    void DiscardDeviceResources();
    void RefreshTheme();
    void ApplyThemeBrushes();
    void OnResize(UINT width, UINT height);
    void Render();
    void Layout();

    void ReloadLibrary();
    void PersistLibrary();
    void ApplyFilter();
    void LaunchItem(const AppItem& item);
    void ExecuteDeferredLaunch(LPARAM launchPayload);
    static bool ShellOpenPath(const std::wstring& file, const std::wstring& params, const std::wstring& dir);
    void OpenFolder(AppItem* folder);
    void CloseFolder();
    void ShowAddMenu(float clientX, float clientY);
    void PromptAddShortcut();
    void PromptAddFolder();
    void PromptAddGroup();
    void RemoveItem(AppItem* item);
    void CloseCtxMenu();
    void OpenCtxMenu(float clientX, float clientY);
    void LayoutCtxMenu(float clientX, float clientY);
    int HitTestCtxMenu(float x, float y) const;       // item index or -1
    int HitTestCtxSubmenu(float x, float y) const;    // submenu item index or -1
    bool HandleCtxMenuClick(float x, float y);
    void ExecuteCtxCommand(int id);
    void DrawCtxMenu();
    float IconSize() const;  // pencere hedefi + hücreye sığma
    void NormalizeLayoutPreset();  // columns/rows → bilinen önayar
    // One UI squircle simge / grup çizimi
    void DrawOneUiIcon(const D2D1_RECT_F& rc, ID2D1Bitmap* bmp, const AppItem* group = nullptr);
    void RenameItem(AppItem* item);
    void EditItemLocation(AppItem* item);  // hedef yol / adres
    void OpenItemLocation(AppItem* item);  // Explorer'da konumu aç
    void ChangeItemIcon(AppItem* item);
    void ResetItemIcon(AppItem* item);
    void MoveItemToGroup(AppItem* item, AppItem* group);  // group=nullptr → root
    void ToggleHotCornerBit(unsigned bit);
    void BeginHotkeyCapture(int target);  // 1=arama, 2=başlatıcı
    void CancelHotkeyCapture();
    bool ApplyHotkeyCapture(WPARAM vk);
    void ResetLaunchPadHotkey();
    void ResetSpotlightHotkey();
    void UseSystemFont();
    void PickUiFont();
    void ToggleStartWithWindows();
    void ToggleTrayIcon();
    void ApplyTrayIconVisibility();
    void RebuildFonts();
    void RestartHotCornerMonitor();
    void OpenSettings();
    void CloseSettings();
    void ApplySettingsAndSave();
    void ApplyPanelSize();  // config_.ui.windowSize — asla tam ekran
    bool HitTestSettingsButton(float x, float y) const;
    // 0=none, 2=icon-, 3=icon+, 5=close, 6=spotlight, 7=launchpad,
    // 8=font-system, 15=font-custom, 9=startup, 14=tray, 10–13=köşeler,
    // 16=launchpad-reset, 17=spotlight-reset, 20–23=pencere boyutu,
    // 30–32=tema, 40+=yerleşim a×b
    int HitTestSettingsControl(float x, float y) const;

    AppItem* HitTestItem(float x, float y);
    int HitTestPageDot(float x, float y);
    int FilteredIndexOf(const AppItem* item) const;
    int HitTestDropSlot(float x, float y) const;  // mutlak grid slot
    void BeginPress(AppItem* item, float x, float y);
    void StartDrag();
    void EndDrag(float x, float y);
    void PlaceAtSlot(AppItem* item, int slot);
    void EnsureGridSlots();
    void ClearDragState();

    void EnsureHotkey(bool enable);
    void AddTrayIcon();
    void RemoveTrayIcon();
    void ShowTrayMenu();
    void ShowItemContextMenu(AppItem* item, float clientX, float clientY);
    bool ConfirmQuit();  // çıkış onay diyalogu
    void RequestQuit();  // onay → DestroyWindow
    int TrackOrbitPopup(HMENU menu, POINT screenPt);  // tepsi (cam dışı)

    struct CtxItem {
        int id = 0;
        std::wstring label;
        bool separator = false;
        bool submenu = false;
    };

    void OnChar(wchar_t ch);
    void OnKeyDown(WPARAM vk);
    void ClampScroll();
    void TickAnim();
    void FinishHide();
    void EnsureAnimTimer();
    void BeginModalOpen();
    void BeginModalClose();

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND hwndBackdrop_ = nullptr;
    AppConfig config_{};
    ThemeColors theme_{};
    bool visible_ = false;
    bool trackingMouse_ = false;
    bool suppressBackdropClose_ = false;
    bool animating_ = false;
    bool animatingOut_ = false;
    float uiAnim_ = 0.f;  // 0..1 opacity / settle
    float modalAnim_ = 0.f;  // ayarlar / grup paneli
    bool modalClosing_ = false;

    HotCornerMonitor hotCorner_;
    SpotlightWindow spotlight_;

    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brushText_;
    ComPtr<ID2D1SolidColorBrush> brushDim_;
    ComPtr<ID2D1SolidColorBrush> brushAccent_;
    ComPtr<ID2D1SolidColorBrush> brushPanel_;
    ComPtr<ID2D1SolidColorBrush> brushSearchBg_;
    ComPtr<ID2D1SolidColorBrush> brushHover_;
    ComPtr<IDWriteTextFormat> fontTitle_;
    ComPtr<IDWriteTextFormat> fontLabel_;
    ComPtr<IDWriteTextFormat> fontSearch_;
    ComPtr<IDWriteTextFormat> fontHint_;
    ComPtr<IDWriteTextFormat> fontIcon_;  // Segoe MDL2 / Fluent Icons

    std::unique_ptr<IconCache> icons_;

    std::vector<AppItem> allApps_;
    std::vector<AppItem*> filtered_;

    AppItem* openFolder_ = nullptr;
    bool settingsOpen_ = false;
    int hotkeyCaptureTarget_ = 0;  // 0=yok, 1=arama, 2=başlatıcı
    D2D1_RECT_F gridRect_{};
    D2D1_RECT_F folderPanelRect_{};
    D2D1_RECT_F settingsBtnRect_{};
    D2D1_RECT_F settingsPanelRect_{};
    D2D1_RECT_F settingsCornerRects_[4]{};  // TL, TR, BL, BR
    D2D1_RECT_F settingsLaunchHotkeyRect_{};
    D2D1_RECT_F settingsLaunchHotkeyResetRect_{};
    D2D1_RECT_F settingsWindowSizeRects_[4]{};  // Küçük…Geniş
    D2D1_RECT_F settingsLayoutRects_[8]{};      // 4×3 … 10×5
    D2D1_RECT_F settingsThemeRects_[3]{};       // Sistem / Açık / Koyu
    D2D1_RECT_F settingsHotkeyRect_{};
    D2D1_RECT_F settingsHotkeyResetRect_{};
    D2D1_RECT_F settingsFontSystemRect_{};
    D2D1_RECT_F settingsFontCustomRect_{};
    D2D1_RECT_F settingsStartupRect_{};
    D2D1_RECT_F settingsTrayRect_{};
    D2D1_RECT_F settingsCloseRect_{};

    // Dikey kaydırma (tek sayfa grid)
    float scrollOffsetY_ = 0.f;
    float scrollMaxY_ = 0.f;
    float cellW_ = 120.f;
    float cellH_ = 120.f;

    // Uzun bas → sürükle (grid'e oturur)
    AppItem* pressItem_ = nullptr;
    bool pressPending_ = false;
    bool pressMoved_ = false;
    bool dragging_ = false;
    bool committingDrag_ = false;
    float pressX_ = 0.f;
    float pressY_ = 0.f;
    float dragX_ = 0.f;
    float dragY_ = 0.f;
    int dragFromIndex_ = -1;   // gridSlot
    int dropTargetIndex_ = -1; // gridSlot
    int gridCols_ = 5;
    int gridRows_ = 3;  // görünür satır sayısı
    float derivedIconSize_ = 72.f;

    // Panel-içi sağ tık menüsü (D2D — DWM z-order yok)
    bool ctxOpen_ = false;
    bool ctxSubOpen_ = false;
    int ctxHover_ = -1;
    int ctxSubHover_ = -1;
    D2D1_RECT_F ctxRect_{};
    D2D1_RECT_F ctxSubRect_{};
    std::vector<CtxItem> ctxItems_;
    std::vector<CtxItem> ctxSubItems_;
    AppItem* ctxItem_ = nullptr;
    std::vector<AppItem*> ctxGroups_;

    static constexpr int kPanelW = 980;
    static constexpr int kPanelH = 680;
    static constexpr UINT_PTR kTimerRender = 1;
    static constexpr UINT kLongPressMs = 380;
    int panelX_ = 0;
    int panelY_ = 0;
    int panelW_ = kPanelW;
    int panelH_ = kPanelH;
};

}  // namespace orbit
