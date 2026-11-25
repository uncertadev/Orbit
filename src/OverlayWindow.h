#pragma once

#include "AppItem.h"
#include "Config.h"
#include "IconCache.h"

namespace orbit {

class OverlayWindow {
public:
    OverlayWindow();
    ~OverlayWindow();

    bool Initialize(HINSTANCE instance, const AppConfig& config);
    int Run();

    void ShowLauncher();
    void HideLauncher();
    bool IsVisible() const { return visible_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateUiWindow();
    bool CreateDeviceResources();
    void DiscardDeviceResources();
    void OnResize(UINT width, UINT height);
    void Render();
    void Layout();

    void RescanApps();
    void ApplyFilter();
    void LaunchItem(const AppItem& item);
    void OpenFolder(AppItem* folder);
    void CloseFolder();

    AppItem* HitTestItem(float x, float y);
    int HitTestPageDot(float x, float y);
    bool HitTestSearch(float x, float y) const;

    void EnsureHotkey(bool enable);
    void AddTrayIcon();
    void RemoveTrayIcon();
    void ShowTrayMenu();

    void OnChar(wchar_t ch);
    void OnKeyDown(WPARAM vk);
    void ClampPage();

public:
    static constexpr UINT kHotkeyId = 1;
    static constexpr UINT kTrayId = 1;
    static constexpr UINT WM_TRAY = WM_APP + 1;

private:
    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    AppConfig config_{};
    bool visible_ = false;
    bool trackingMouse_ = false;

    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brushWhite_;
    ComPtr<ID2D1SolidColorBrush> brushDim_;
    ComPtr<ID2D1SolidColorBrush> brushAccent_;
    ComPtr<ID2D1SolidColorBrush> brushPanel_;
    ComPtr<ID2D1SolidColorBrush> brushSearchBg_;
    ComPtr<IDWriteTextFormat> fontTitle_;
    ComPtr<IDWriteTextFormat> fontLabel_;
    ComPtr<IDWriteTextFormat> fontSearch_;
    ComPtr<IDWriteTextFormat> fontHint_;

    std::unique_ptr<IconCache> icons_;

    std::vector<AppItem> allApps_;
    std::vector<AppItem*> filtered_;
    std::wstring query_;
    bool searchFocused_ = true;
    int currentPage_ = 0;
    int pageCount_ = 1;

    AppItem* openFolder_ = nullptr;
    D2D1_RECT_F searchRect_{};
    D2D1_RECT_F gridRect_{};
    D2D1_RECT_F folderPanelRect_{};
    float pageAnim_ = 0.f;
};

}  // namespace orbit
