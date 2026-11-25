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
    void HideLauncher();
    void ShowSpotlight();
    bool IsVisible() const { return visible_; }

    static constexpr UINT kHotkeyId = 1;
    static constexpr UINT kTrayId = 1;
    static constexpr UINT kTimerHotCorner = 2;
    static constexpr UINT kTimerUnsuppress = 3;
    static constexpr UINT WM_TRAY = WM_APP + 1;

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
    void OpenFolder(AppItem* folder);
    void CloseFolder();
    void ShowAddMenu();
    void PromptAddShortcut();
    void PromptAddFolder();
    void PromptAddGroup();
    void RemoveItem(AppItem* item);
    float IconSize() const;
    void RenameItem(AppItem* item);
    void MoveItemToGroup(AppItem* item, AppItem* group);  // group=nullptr → root
    void CycleHotCorner();

    AppItem* HitTestItem(float x, float y);
    int HitTestPageDot(float x, float y);
    bool HitTestSearch(float x, float y) const;
    bool HitTestAddButton(float x, float y) const;

    void EnsureHotkey(bool enable);
    void AddTrayIcon();
    void RemoveTrayIcon();
    void ShowTrayMenu();
    void ShowItemContextMenu(AppItem* item, POINT screenPt);

    void OnChar(wchar_t ch);
    void OnKeyDown(WPARAM vk);
    void ClampPage();

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND hwndBackdrop_ = nullptr;
    AppConfig config_{};
    ThemeColors theme_{};
    bool visible_ = false;
    bool trackingMouse_ = false;
    bool suppressBackdropClose_ = false;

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

    std::unique_ptr<IconCache> icons_;

    std::vector<AppItem> allApps_;
    std::vector<AppItem*> filtered_;
    AppItem addButton_{};
    std::wstring query_;
    bool searchFocused_ = true;
    int currentPage_ = 0;
    int pageCount_ = 1;

    AppItem* openFolder_ = nullptr;
    D2D1_RECT_F searchRect_{};
    D2D1_RECT_F gridRect_{};
    D2D1_RECT_F folderPanelRect_{};
    D2D1_RECT_F addButtonRect_{};
    float pageAnim_ = 0.f;

    static constexpr int kPanelW = 980;
    static constexpr int kPanelH = 680;
    static constexpr UINT_PTR kTimerRender = 1;
};

}  // namespace orbit
