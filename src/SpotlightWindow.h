#pragma once

#include "Config.h"
#include "IconCache.h"
#include "SearchEngine.h"
#include "Theme.h"

namespace orbit {

class SpotlightWindow {
public:
    SpotlightWindow();
    ~SpotlightWindow();

    bool Initialize(HINSTANCE instance, HWND ownerMessageHwnd);
    void SetApps(const std::vector<AppItem>* apps);

    void Show();
    void Hide();
    void RefreshTheme();
    bool IsVisible() const { return visible_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK BackdropProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateWindows();
    bool CreateDeviceResources();
    void DiscardDeviceResources();
    void Layout();
    void Render();
    void RunSearch();
    void ActivateSelected();
    void OnChar(wchar_t ch);
    void OnKeyDown(WPARAM vk);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND hwndBackdrop_ = nullptr;
    HWND owner_ = nullptr;
    bool visible_ = false;
    ThemeColors theme_{};

    const std::vector<AppItem>* apps_ = nullptr;
    std::wstring query_;
    std::vector<SearchHit> hits_;
    int selected_ = 0;

    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brushWhite_;
    ComPtr<ID2D1SolidColorBrush> brushDim_;
    ComPtr<ID2D1SolidColorBrush> brushSel_;
    ComPtr<ID2D1SolidColorBrush> brushBg_;
    ComPtr<IDWriteTextFormat> fontQuery_;
    ComPtr<IDWriteTextFormat> fontTitle_;
    ComPtr<IDWriteTextFormat> fontSub_;
    std::unique_ptr<IconCache> icons_;

    D2D1_RECT_F queryRect_{};
    std::vector<D2D1_RECT_F> rowRects_;

    static constexpr int kWidth = 720;
    static constexpr int kRowH = 52;
    static constexpr int kMaxVisibleRows = 8;
};

}  // namespace orbit
