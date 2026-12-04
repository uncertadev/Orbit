#pragma once

#include "Config.h"
#include "IconCache.h"
#include "SearchEngine.h"
#include "Theme.h"

#include <atomic>
#include <memory>
#include <unordered_set>
#include <vector>

namespace orbit {

class SpotlightWindow {
public:
    SpotlightWindow();
    ~SpotlightWindow();

    bool Initialize(HINSTANCE instance, HWND ownerMessageHwnd);
    void SetApps(const std::vector<AppItem>* apps);

    void Show(const std::wstring& initialQuery = {});
    void Hide(bool immediate = false);
    void RefreshTheme();
    void SetFontFamily(const std::wstring& family);
    bool IsVisible() const { return visible_ || animating_; }
    HWND Hwnd() const { return hwnd_; }
    HWND HwndBackdrop() const { return hwndBackdrop_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK BackdropProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateWindows();
    bool CreateDeviceResources();
    void DiscardDeviceResources();
    void Layout();
    void Render();
    void ScheduleSearch();
    void StartSearchAsync();
    void StartDeepSearchAsync();
    void ApplySearchResults(ULONGLONG gen, std::vector<SearchHit> hits);
    void QueueDeepBatch(ULONGLONG gen, std::vector<SearchHit> batch, bool finished);
    void FlushPendingDeep();
    void CancelPendingSearch();
    void ActivateSelected();
    void OnChar(wchar_t ch);
    void OnKeyDown(WPARAM vk);
    void ClampScroll();
    void EnsureSelectionVisible();
    int VisibleRowCount() const;
    int HitIndexAtRow(int row) const;
    void TickAnim();
    void TickSearchPulse();
    void FinishHide();
    void DrawSearchSpinner();
    void RebuildHitPathSet();
    void RequestBackgroundSort(bool force);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND hwndBackdrop_ = nullptr;
    HWND owner_ = nullptr;
    bool visible_ = false;
    bool animating_ = false;
    bool animatingOut_ = false;
    float uiAnim_ = 0.f;
    int posX_ = 0;
    int posY_ = 0;
    ThemeColors theme_{};
    std::wstring fontFamily_;

    const std::vector<AppItem>* apps_ = nullptr;
    std::wstring query_;
    std::vector<SearchHit> hits_;
    std::unordered_set<std::wstring> hitPaths_;
    std::vector<SearchHit> pendingDeep_;
    bool pendingDeepFinished_ = false;
    ULONGLONG pendingDeepGen_ = 0;
    int selected_ = 0;
    int scrollOffset_ = 0;
    bool searching_ = false;
    float searchSpin_ = 0.f;
    ULONGLONG searchGen_ = 0;
    std::shared_ptr<std::atomic<bool>> searchCancel_;
    bool deepRunning_ = false;
    bool deepDone_ = false;
    int layoutRows_ = -1;
    bool sortInFlight_ = false;
    bool sortDirty_ = false;
    size_t sortedAtCount_ = 0;
    ULONGLONG lastSortMs_ = 0;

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
    // Faz 1 (indeks) hızlı kalsın; derin tarama ayrı tavanla devam eder
    static constexpr int kMaxPhase1Results = 48;
    static constexpr int kMaxResults = 100000;
    static constexpr int kMaxDeepExtResults = 100000;
    static constexpr UINT_PTR kTimerAnim = 7;
    static constexpr UINT_PTR kTimerDebounce = 8;
    static constexpr UINT_PTR kTimerSearchPulse = 9;
    static constexpr UINT_PTR kTimerDeepUi = 10;
    static constexpr UINT kSearchDebounceMs = 180;
    static constexpr UINT kDeepUiCoalesceMs = 120;
    static constexpr UINT WM_SEARCH_DONE = WM_APP + 40;
    static constexpr UINT WM_SEARCH_DEEP_BATCH = WM_APP + 41;
    static constexpr UINT WM_ICON_LOADED = WM_APP + 42;
    static constexpr UINT WM_SEARCH_SORTED = WM_APP + 43;
};

}  // namespace orbit
