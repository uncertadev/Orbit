#include "SpotlightWindow.h"

#include "Acrylic.h"
#include "BrandAssets.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <set>
#include <thread>
#include <utility>

namespace orbit {
namespace {

struct SearchDonePayload {
    ULONGLONG gen = 0;
    std::vector<SearchHit> hits;
};

struct DeepBatchPayload {
    ULONGLONG gen = 0;
    std::vector<SearchHit> hits;
    bool finished = false;
};

struct SortedHitsPayload {
    ULONGLONG gen = 0;
    std::vector<SearchHit> hits;
};

}  // namespace

SpotlightWindow::SpotlightWindow() = default;

SpotlightWindow::~SpotlightWindow() {
    CancelPendingSearch();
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

void SpotlightWindow::SetApps(const std::vector<AppItem>* apps) { apps_ = apps; }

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
    wc.hIcon = LoadBrandIcon(32, 32);
    wc.hIconSm = LoadBrandIcon(16, 16);
    wc.lpszClassName = L"OrbitSpotlightWindow";
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    hwndBackdrop_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"OrbitSpotlightBackdrop", L"",
                                    WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, instance_, this);
    SetLayeredWindowAttributes(hwndBackdrop_, 0, 1, LWA_ALPHA);

    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"OrbitSpotlightWindow", L"Orbit Spotlight", WS_POPUP, 0,
                            0, kWidth, 72, nullptr, nullptr, instance_, this);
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
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS;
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
    case WM_TIMER:
        if (wParam == kTimerAnim) {
            TickAnim();
            return 0;
        }
        if (wParam == kTimerDebounce) {
            KillTimer(hwnd_, kTimerDebounce);
            StartSearchAsync();
            return 0;
        }
        if (wParam == kTimerSearchPulse) {
            TickSearchPulse();
            return 0;
        }
        if (wParam == kTimerDeepUi) {
            FlushPendingDeep();
            return 0;
        }
        return 0;
    case WM_SEARCH_DONE: {
        auto* payload = reinterpret_cast<SearchDonePayload*>(lParam);
        if (payload) {
            ApplySearchResults(payload->gen, std::move(payload->hits));
            delete payload;
        }
        return 0;
    }
    case WM_SEARCH_DEEP_BATCH: {
        auto* payload = reinterpret_cast<DeepBatchPayload*>(lParam);
        if (payload) {
            QueueDeepBatch(payload->gen, std::move(payload->hits), payload->finished);
            delete payload;
        }
        return 0;
    }
    case WM_ICON_LOADED: {
        if (icons_ && icons_->ApplyLoaded(reinterpret_cast<IconLoadedPayload*>(lParam))) {
            InvalidateRect(hwnd_, nullptr, FALSE);
        } else if (lParam) {
            delete reinterpret_cast<IconLoadedPayload*>(lParam);
        }
        return 0;
    }
    case WM_SEARCH_SORTED: {
        auto* payload = reinterpret_cast<SortedHitsPayload*>(lParam);
        sortInFlight_ = false;
        if (payload) {
            if (payload->gen == searchGen_) {
                // Sıralama sırasında eklenen yeni hit'leri koru
                std::unordered_set<std::wstring> inSorted;
                inSorted.reserve(payload->hits.size() * 2 + 8);
                for (const auto& h : payload->hits) {
                    if (!h.path.empty()) inSorted.insert(ToLower(h.path));
                }
                std::vector<SearchHit> extras;
                for (const auto& h : hits_) {
                    if (h.path.empty()) continue;
                    if (!inSorted.count(ToLower(h.path))) extras.push_back(h);
                }
                hits_ = std::move(payload->hits);
                if (!extras.empty()) {
                    hits_.insert(hits_.end(), std::make_move_iterator(extras.begin()),
                                 std::make_move_iterator(extras.end()));
                    sortDirty_ = true;
                }
                RebuildHitPathSet();
                sortedAtCount_ = hits_.size();
                selected_ = (std::min)(selected_, (std::max)(0, static_cast<int>(hits_.size()) - 1));
                ClampScroll();
                InvalidateRect(hwnd_, nullptr, FALSE);
                if (sortDirty_ || deepRunning_) RequestBackgroundSort(false);
            }
            delete payload;
        }
        return 0;
    }
    case WM_CHAR:
        OnChar(static_cast<wchar_t>(wParam));
        return 0;
    case WM_KEYDOWN:
        OnKeyDown(wParam);
        return 0;
    case WM_LBUTTONDOWN: {
        ForceFocus(hwnd_);
        float x = static_cast<float>(GET_X_LPARAM(lParam));
        float y = static_cast<float>(GET_Y_LPARAM(lParam));
        for (size_t i = 0; i < rowRects_.size(); ++i) {
            if (PtInRectF(rowRects_[i], x, y)) {
                selected_ = HitIndexAtRow(static_cast<int>(i));
                ActivateSelected();
                return 0;
            }
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (hits_.empty()) return 0;
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        int steps = delta / WHEEL_DELTA;
        if (steps == 0) steps = (delta > 0) ? 1 : -1;
        scrollOffset_ -= steps;
        ClampScroll();
        // Seçimi görünür alanda tut
        if (selected_ < scrollOffset_) selected_ = scrollOffset_;
        int last = scrollOffset_ + VisibleRowCount() - 1;
        if (selected_ > last) selected_ = last;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE:
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void SpotlightWindow::Show(const std::wstring& initialQuery) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT& mon = mi.rcMonitor;

    theme_ = Theme::Current();
    SetLayeredWindowAttributes(hwndBackdrop_, 0, 1, LWA_ALPHA);
    SetWindowPos(hwndBackdrop_, HWND_TOPMOST, mon.left, mon.top, mon.right - mon.left, mon.bottom - mon.top,
                 SWP_SHOWWINDOW);

    query_ = initialQuery;
    selected_ = 0;
    scrollOffset_ = 0;
    hits_.clear();
    hitPaths_.clear();
    pendingDeep_.clear();
    pendingDeepFinished_ = false;
    layoutRows_ = -1;
    deepRunning_ = false;
    deepDone_ = false;
    Layout();
    StartSearchAsync();

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int wh = (std::max)(72, static_cast<int>(rc.bottom - rc.top));
    int ww = kWidth;
    posX_ = mon.left + ((mon.right - mon.left) - ww) / 2;
    posY_ = mon.top + static_cast<int>((mon.bottom - mon.top) * 0.16);

    EnableGlassEffect(hwnd_, theme_);
    Theme::ApplyToWindow(hwnd_);
    visible_ = true;
    animating_ = true;
    animatingOut_ = false;
    uiAnim_ = 0.f;
    CreateDeviceResources();
    RefreshTheme();
    ShowWindow(hwndBackdrop_, SW_SHOWNA);
    SetWindowPos(hwnd_, HWND_TOPMOST, posX_, posY_ + static_cast<int>(kUiAnimTravel), ww, wh, SWP_SHOWWINDOW);
    ApplyOuterCornerRadius(hwnd_);
    ForceFocus(hwnd_);
    SetTimer(hwnd_, kTimerAnim, 16, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SpotlightWindow::Hide() {
    if (!visible_ && !animating_) return;
    if (animatingOut_) return;
    CancelPendingSearch();
    animating_ = true;
    animatingOut_ = true;
    SetTimer(hwnd_, kTimerAnim, 16, nullptr);
}

void SpotlightWindow::FinishHide() {
    CancelPendingSearch();
    KillTimer(hwnd_, kTimerAnim);
    animating_ = false;
    animatingOut_ = false;
    uiAnim_ = 0.f;
    visible_ = false;
    ShowWindow(hwnd_, SW_HIDE);
    ShowWindow(hwndBackdrop_, SW_HIDE);
    DisableGlassEffect(hwnd_);
}

void SpotlightWindow::TickAnim() {
    const float target = animatingOut_ ? 0.f : 1.f;
    const float speed = animatingOut_ ? kUiAnimSpeedOut : kUiAnimSpeed;
    uiAnim_ = Lerp(uiAnim_, target, speed);
    if (std::fabs(uiAnim_ - target) < kUiAnimSnap) uiAnim_ = target;

    const float e = EaseOutCubic(uiAnim_);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int wh = (std::max)(72, static_cast<int>(rc.bottom - rc.top));
    int yOff = static_cast<int>((1.f - e) * kUiAnimTravel);
    SetWindowPos(hwnd_, HWND_TOPMOST, posX_, posY_ + yOff, kWidth, wh, SWP_NOACTIVATE | SWP_NOSIZE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd_, nullptr, FALSE);

    if (uiAnim_ == target) {
        KillTimer(hwnd_, kTimerAnim);
        animating_ = false;
        if (animatingOut_) FinishHide();
    }
}

void SpotlightWindow::RefreshTheme() {
    theme_ = Theme::Current();
    if (hwndBackdrop_) SetLayeredWindowAttributes(hwndBackdrop_, 0, 1, LWA_ALPHA);
    if (visible_ && hwnd_) {
        EnableGlassEffect(hwnd_, theme_);
        if (brushWhite_) brushWhite_->SetColor(theme_.text);
        if (brushDim_) brushDim_->SetColor(theme_.textDim);
        if (brushSel_) brushSel_->SetColor(theme_.searchBg);
        if (brushBg_) brushBg_->SetColor(theme_.clear);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SpotlightWindow::CancelPendingSearch() {
    ++searchGen_;
    if (searchCancel_) searchCancel_->store(true, std::memory_order_relaxed);
    searching_ = false;
    searchSpin_ = 0.f;
    deepRunning_ = false;
    deepDone_ = false;
    pendingDeep_.clear();
    pendingDeepFinished_ = false;
    sortInFlight_ = false;
    sortDirty_ = false;
    sortedAtCount_ = 0;
    if (hwnd_) {
        KillTimer(hwnd_, kTimerDebounce);
        KillTimer(hwnd_, kTimerSearchPulse);
        KillTimer(hwnd_, kTimerDeepUi);
    }
}

void SpotlightWindow::RebuildHitPathSet() {
    hitPaths_.clear();
    hitPaths_.reserve(hits_.size() * 2 + 16);
    for (const auto& h : hits_) {
        if (!h.path.empty()) hitPaths_.insert(ToLower(h.path));
    }
}

void SpotlightWindow::RequestBackgroundSort(bool force) {
    if (!hwnd_ || hits_.empty()) return;
    if (sortInFlight_) {
        sortDirty_ = true;
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (!force) {
        // Arama sürerken sık sıralama CPU'yu yakmasın
        if (hits_.size() < sortedAtCount_ + 64 && (now - lastSortMs_) < 400) return;
    }
    sortInFlight_ = true;
    sortDirty_ = false;
    lastSortMs_ = now;

    const ULONGLONG gen = searchGen_;
    const HWND hwnd = hwnd_;
    std::vector<SearchHit> copy = hits_;
    std::thread([gen, hwnd, hits = std::move(copy)]() mutable {
        std::stable_sort(hits.begin(), hits.end(), [](const SearchHit& a, const SearchHit& b) {
            if (a.rankTime != b.rankTime) return a.rankTime > b.rankTime;  // yeniden → eskiye
            return a.title < b.title;
        });
        auto* payload = new SortedHitsPayload{gen, std::move(hits)};
        if (!PostMessageW(hwnd, WM_SEARCH_SORTED, 0, reinterpret_cast<LPARAM>(payload))) {
            delete payload;
        }
    }).detach();
}

void SpotlightWindow::ScheduleSearch() {
    if (!hwnd_) return;
    KillTimer(hwnd_, kTimerDebounce);
    SetTimer(hwnd_, kTimerDebounce, kSearchDebounceMs, nullptr);
}

void SpotlightWindow::StartSearchAsync() {
    if (!hwnd_) return;
    KillTimer(hwnd_, kTimerDebounce);

    if (searchCancel_) searchCancel_->store(true, std::memory_order_relaxed);
    const ULONGLONG gen = ++searchGen_;
    searching_ = true;
    searchSpin_ = 0.f;
    deepRunning_ = false;
    deepDone_ = false;
    pendingDeep_.clear();
    pendingDeepFinished_ = false;
    SetTimer(hwnd_, kTimerSearchPulse, 33, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);

    const std::wstring q = query_;
    std::vector<AppItem> appsCopy = apps_ ? *apps_ : std::vector<AppItem>{};
    const HWND hwnd = hwnd_;
    const int maxResults = kMaxPhase1Results;

    std::thread([gen, q, apps = std::move(appsCopy), hwnd, maxResults]() mutable {
        std::vector<SearchHit> hits;
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            hits = SearchEngine::Query(q, apps, maxResults);
            CoUninitialize();
        }
        auto* payload = new SearchDonePayload{gen, std::move(hits)};
        if (!PostMessageW(hwnd, WM_SEARCH_DONE, 0, reinterpret_cast<LPARAM>(payload))) {
            delete payload;
        }
    }).detach();
}

void SpotlightWindow::StartDeepSearchAsync() {
    if (!hwnd_ || deepRunning_ || deepDone_) return;
    if (!SearchEngine::QueryEligibleForDeep(query_)) return;

    deepRunning_ = true;
    searching_ = true;
    searchSpin_ = 0.f;
    SetTimer(hwnd_, kTimerSearchPulse, 16, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    searchCancel_ = cancel;
    const ULONGLONG gen = searchGen_;
    const std::wstring q = query_;
    const HWND hwnd = hwnd_;
    const int totalCap =
        SearchEngine::IsExtensionQuery(query_) ? kMaxDeepExtResults : kMaxResults;
    const int remain = (std::max)(0, totalCap - static_cast<int>(hits_.size()));

    std::set<std::wstring> exclude;
    for (const auto& h : hits_) {
        if (!h.path.empty()) exclude.insert(ToLower(h.path));
    }

    if (remain <= 0) {
        deepRunning_ = false;
        deepDone_ = true;
        searching_ = false;
        KillTimer(hwnd_, kTimerSearchPulse);
        return;
    }

    std::thread([gen, q, exclude = std::move(exclude), remain, cancel, hwnd]() mutable {
        SearchEngine::DeepQuery(q, exclude, remain, cancel.get(),
                                [gen, hwnd](std::vector<SearchHit>&& batch, bool finished) {
                                    auto* payload = new DeepBatchPayload{gen, std::move(batch), finished};
                                    if (!PostMessageW(hwnd, WM_SEARCH_DEEP_BATCH, 0,
                                                      reinterpret_cast<LPARAM>(payload))) {
                                        delete payload;
                                    }
                                });
    }).detach();
}

void SpotlightWindow::ApplySearchResults(ULONGLONG gen, std::vector<SearchHit> hits) {
    if (gen != searchGen_) return;
    hits_ = std::move(hits);
    RebuildHitPathSet();
    selected_ = 0;
    scrollOffset_ = 0;
    searching_ = false;
    deepRunning_ = false;
    deepDone_ = false;
    pendingDeep_.clear();
    pendingDeepFinished_ = false;
    KillTimer(hwnd_, kTimerSearchPulse);
    KillTimer(hwnd_, kTimerDeepUi);

    // Pencere açıkken indeks yetmese de derin taramayı otomatik sürdür
    if (SearchEngine::QueryEligibleForDeep(query_)) {
        StartDeepSearchAsync();
    }

    layoutRows_ = -1;
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SpotlightWindow::QueueDeepBatch(ULONGLONG gen, std::vector<SearchHit> batch, bool finished) {
    if (gen != searchGen_) return;
    pendingDeepGen_ = gen;
    if (!batch.empty()) {
        pendingDeep_.insert(pendingDeep_.end(), std::make_move_iterator(batch.begin()),
                            std::make_move_iterator(batch.end()));
    }
    if (finished) pendingDeepFinished_ = true;

    searching_ = true;
    deepRunning_ = true;
    SetTimer(hwnd_, kTimerSearchPulse, 33, nullptr);  // ~30fps spinner, UI'yi yorma

    if (finished) {
        KillTimer(hwnd_, kTimerDeepUi);
        FlushPendingDeep();
    } else {
        // Birleştir: ~120ms'de bir UI güncelle
        SetTimer(hwnd_, kTimerDeepUi, kDeepUiCoalesceMs, nullptr);
    }
}

void SpotlightWindow::FlushPendingDeep() {
    KillTimer(hwnd_, kTimerDeepUi);
    if (pendingDeepGen_ != searchGen_) {
        pendingDeep_.clear();
        pendingDeepFinished_ = false;
        return;
    }

    const int totalCap =
        SearchEngine::IsExtensionQuery(query_) ? kMaxDeepExtResults : kMaxResults;
    const bool finished = pendingDeepFinished_;

    bool added = false;
    if (!pendingDeep_.empty()) {
        hits_.reserve(hits_.size() + pendingDeep_.size());
        for (auto& h : pendingDeep_) {
            if (static_cast<int>(hits_.size()) >= totalCap) break;
            auto key = ToLower(h.path);
            if (key.empty() || hitPaths_.count(key)) continue;
            hitPaths_.insert(key);
            hits_.push_back(std::move(h));
            added = true;
        }
        pendingDeep_.clear();
    }

    if (finished) {
        pendingDeepFinished_ = false;
        deepRunning_ = false;
        deepDone_ = true;
        searching_ = false;
        KillTimer(hwnd_, kTimerSearchPulse);
        RequestBackgroundSort(true);
    } else if (added) {
        RequestBackgroundSort(false);
    }

    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SpotlightWindow::TickSearchPulse() {
    if (!searching_ && !deepRunning_) {
        KillTimer(hwnd_, kTimerSearchPulse);
        return;
    }
    searchSpin_ += 0.35f;
    if (searchSpin_ > 6.2831853f) searchSpin_ -= 6.2831853f;
    // Sadece üst sorgu şeridi + alt sayaç — tam liste yeniden boyanmasın
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    RECT top{0, 0, rc.right, 72};
    RECT bottom{0, (std::max)(0, static_cast<int>(rc.bottom) - 28), rc.right, rc.bottom};
    InvalidateRect(hwnd_, &top, FALSE);
    InvalidateRect(hwnd_, &bottom, FALSE);
}

int SpotlightWindow::VisibleRowCount() const {
    return (std::min)(kMaxVisibleRows, static_cast<int>(hits_.size()));
}

int SpotlightWindow::HitIndexAtRow(int row) const {
    return scrollOffset_ + row;
}

void SpotlightWindow::ClampScroll() {
    int vis = VisibleRowCount();
    int maxOff = (std::max)(0, static_cast<int>(hits_.size()) - vis);
    if (scrollOffset_ < 0) scrollOffset_ = 0;
    if (scrollOffset_ > maxOff) scrollOffset_ = maxOff;
}

void SpotlightWindow::EnsureSelectionVisible() {
    int vis = VisibleRowCount();
    if (vis <= 0) {
        scrollOffset_ = 0;
        return;
    }
    if (selected_ < scrollOffset_) scrollOffset_ = selected_;
    if (selected_ >= scrollOffset_ + vis) scrollOffset_ = selected_ - vis + 1;
    ClampScroll();
}

void SpotlightWindow::Layout() {
    ClampScroll();
    int rows = VisibleRowCount();
    // Satır sayısı aynıysa (derin aramada çoğu zaman 8) pahalı resize yapma
    if (rows == layoutRows_ && !rowRects_.empty()) {
        queryRect_ = D2D1::RectF(16.f, 12.f, static_cast<float>(kWidth - 16), 60.f);
        return;
    }
    layoutRows_ = rows;

    // Altta "N Sonuç" için ekstra boşluk
    int height = 72 + (rows > 0 ? 8 + rows * kRowH + 28 : 8);
    SetWindowPos(hwnd_, nullptr, 0, 0, kWidth, height, SWP_NOMOVE | SWP_NOZORDER);
    ApplyOuterCornerRadius(hwnd_);
    if (rt_) rt_->Resize(D2D1::SizeU(kWidth, height));

    queryRect_ = D2D1::RectF(16.f, 12.f, static_cast<float>(kWidth - 16), 60.f);
    rowRects_.clear();
    float y = 76.f;
    for (int i = 0; i < rows; ++i) {
        rowRects_.push_back(D2D1::RectF(14.f, y, static_cast<float>(kWidth - 14), y + kRowH - 6.f));
        y += kRowH;
    }
}

void SpotlightWindow::ActivateSelected() {
    if (hits_.empty() || selected_ < 0 || selected_ >= static_cast<int>(hits_.size())) return;
    const auto& hit = hits_[selected_];
    if (hit.path.empty()) return;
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
    if (GetKeyState(VK_CONTROL) & 0x8000) return;
    if (ch == 8) {
        if (!query_.empty()) {
            query_.pop_back();
            selected_ = 0;
            ScheduleSearch();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (ch < 32) return;
    query_.push_back(ch);
    selected_ = 0;
    ScheduleSearch();
    InvalidateRect(hwnd_, nullptr, FALSE);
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
    if (vk == VK_DOWN && !hits_.empty()) {
        selected_ = (selected_ + 1) % static_cast<int>(hits_.size());
        EnsureSelectionVisible();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (vk == VK_UP && !hits_.empty()) {
        int n = static_cast<int>(hits_.size());
        selected_ = (selected_ - 1 + n) % n;
        EnsureSelectionVisible();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (vk == VK_PRIOR && !hits_.empty()) {
        selected_ = (std::max)(0, selected_ - kMaxVisibleRows);
        EnsureSelectionVisible();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (vk == VK_NEXT && !hits_.empty()) {
        selected_ = (std::min)(static_cast<int>(hits_.size()) - 1, selected_ + kMaxVisibleRows);
        EnsureSelectionVisible();
        InvalidateRect(hwnd_, nullptr, FALSE);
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
    ApplySoftTextRendering(rt_.Get(), dwriteFactory_.Get());
    theme_ = Theme::Current();
    rt_->CreateSolidColorBrush(theme_.text, &brushWhite_);
    rt_->CreateSolidColorBrush(theme_.textDim, &brushDim_);
    rt_->CreateSolidColorBrush(theme_.searchBg, &brushSel_);
    rt_->CreateSolidColorBrush(theme_.clear, &brushBg_);

    const wchar_t* uiFont = Config::ResolveUiFont(fontFamily_, dwriteFactory_.Get());
    const wchar_t* displayFont = Config::ResolveDisplayFont(fontFamily_, dwriteFactory_.Get());
    dwriteFactory_->CreateTextFormat(displayFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 18.f, L"tr-TR", &fontQuery_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 14.f, L"tr-TR", &fontTitle_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"tr-TR", &fontSub_);
    if (fontQuery_) fontQuery_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    icons_ = std::make_unique<IconCache>(rt_.Get());
    icons_->SetNotifyHwnd(hwnd_, WM_ICON_LOADED);
    return true;
}

void SpotlightWindow::SetFontFamily(const std::wstring& family) {
    if (fontFamily_ == family) return;
    fontFamily_ = family;
    if (!dwriteFactory_ || !rt_) return;
    fontQuery_.Reset();
    fontTitle_.Reset();
    fontSub_.Reset();
    const wchar_t* uiFont = Config::ResolveUiFont(fontFamily_, dwriteFactory_.Get());
    const wchar_t* displayFont = Config::ResolveDisplayFont(fontFamily_, dwriteFactory_.Get());
    dwriteFactory_->CreateTextFormat(displayFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 18.f, L"tr-TR", &fontQuery_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 14.f, L"tr-TR", &fontTitle_);
    dwriteFactory_->CreateTextFormat(uiFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"tr-TR", &fontSub_);
    if (fontQuery_) fontQuery_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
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
    if ((!visible_ && !animating_) || !CreateDeviceResources()) return;

    rt_->BeginDraw();
    const float fade = EaseOutCubic((std::max)(0.f, uiAnim_));
    D2D1_COLOR_F clear = theme_.clear;
    clear.a *= (0.25f + 0.75f * fade);
    rt_->Clear(clear);

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = static_cast<float>(rc.right);

    ComPtr<ID2D1Layer> layer;
    bool layered = false;
    if (fade < 0.999f && SUCCEEDED(rt_->CreateLayer(nullptr, &layer))) {
        D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(
            D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::Matrix3x2F::Identity(), fade);
        rt_->PushLayer(lp, layer.Get());
        layered = true;
    }

    brushSel_->SetOpacity(1.f);
    const float queryRad = NestedCornerRadius(16.f);
    rt_->FillRoundedRectangle(D2D1::RoundedRect(queryRect_, queryRad, queryRad), brushSel_.Get());

    const float logo = 28.f;
    const float logoPad = 12.f;
    const float ly = queryRect_.top + (queryRect_.bottom - queryRect_.top - logo) * 0.5f;
    D2D1_RECT_F logoRc =
        D2D1::RectF(queryRect_.left + logoPad, ly, queryRect_.left + logoPad + logo, ly + logo);
    DrawBrandMark(rt_.Get(), d2dFactory_.Get(), logoRc);
    float textLeft = logoRc.right + 12.f;

    std::wstring qtext = query_.empty() ? L"Ara…" : query_;
    if (!query_.empty()) qtext.push_back(L'|');
    brushWhite_->SetOpacity(query_.empty() ? 0.45f : 0.96f);
    const bool showSpinner = searching_ || deepRunning_;
    const float queryTextRight = showSpinner ? (queryRect_.right - 46.f) : (queryRect_.right - 22.f);
    rt_->DrawTextW(qtext.c_str(), static_cast<UINT32>(qtext.size()), fontQuery_.Get(),
                   D2D1::RectF(textLeft, queryRect_.top, queryTextRight, queryRect_.bottom),
                   brushWhite_.Get());
    if (showSpinner) DrawSearchSpinner();

    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd_, &cursor);

    for (int i = 0; i < static_cast<int>(rowRects_.size()); ++i) {
        int hitIdx = HitIndexAtRow(i);
        if (hitIdx < 0 || hitIdx >= static_cast<int>(hits_.size())) continue;
        const auto& hit = hits_[hitIdx];
        const auto& row = rowRects_[i];
        bool hover = PtInRectF(row, static_cast<float>(cursor.x), static_cast<float>(cursor.y));
        bool sel = (hitIdx == selected_) || hover;
        if (sel) {
            brushSel_->SetOpacity(0.9f);
            const float rowRad = NestedCornerRadius(14.f);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(row, rowRad, rowRad), brushSel_.Get());
        }

        D2D1_RECT_F iconRc = D2D1::RectF(row.left + 14.f, row.top + 8.f, row.left + 46.f, row.top + 40.f);
        const float iconSize = iconRc.right - iconRc.left;
        const float iconRad = kCornerControl;
        const D2D1_ROUNDED_RECT iconRr = D2D1::RoundedRect(iconRc, iconRad, iconRad);
        ComPtr<ID2D1SolidColorBrush> plate;
        D2D1_COLOR_F plateColor = theme_.dark ? D2D1::ColorF(1, 1, 1, 0.12f) : D2D1::ColorF(1.f, 0.99f, 0.96f, 0.50f);
        rt_->CreateSolidColorBrush(plateColor, &plate);
        if (plate) rt_->FillRoundedRectangle(iconRr, plate.Get());
        if (icons_ && d2dFactory_) {
            auto* bmp = icons_->Get(hit.iconPath.empty() ? hit.path : hit.iconPath, hit.kind == SearchKind::Folder);
            if (bmp) {
                const float pad = iconSize * kOneUiIconPadFrac;
                D2D1_RECT_F inner =
                    D2D1::RectF(iconRc.left + pad, iconRc.top + pad, iconRc.right - pad, iconRc.bottom - pad);
                const float ir = NestedCornerRadius(pad, iconRad);
                ComPtr<ID2D1RoundedRectangleGeometry> geo;
                if (SUCCEEDED(d2dFactory_->CreateRoundedRectangleGeometry(
                        D2D1::RoundedRect(inner, ir, ir),
                        &geo)) &&
                    geo) {
                    ComPtr<ID2D1Layer> clip;
                    if (SUCCEEDED(rt_->CreateLayer(nullptr, &clip)) && clip) {
                        D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(
                            D2D1::InfiniteRect(), geo.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                            D2D1::Matrix3x2F::Identity(), 1.f);
                        rt_->PushLayer(lp, clip.Get());
                        rt_->DrawBitmap(bmp, inner, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        rt_->PopLayer();
                    } else {
                        rt_->DrawBitmap(bmp, inner, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    }
                } else {
                    rt_->DrawBitmap(bmp, inner, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            }
        }

        brushWhite_->SetOpacity(0.96f);
        rt_->DrawTextW(hit.title.c_str(), static_cast<UINT32>(hit.title.size()), fontTitle_.Get(),
                       D2D1::RectF(row.left + 56.f, row.top + 7.f, row.right - 14.f, row.top + 27.f), brushWhite_.Get());
        brushDim_->SetOpacity(1.f);
        rt_->DrawTextW(hit.subtitle.c_str(), static_cast<UINT32>(hit.subtitle.size()), fontSub_.Get(),
                       D2D1::RectF(row.left + 56.f, row.top + 26.f, row.right - 14.f, row.bottom - 6.f), brushDim_.Get());
    }

    // Sağ alt: sonuç sayısı
    if (!hits_.empty()) {
        wchar_t countBuf[48]{};
        swprintf_s(countBuf, L"%d Sonuç", static_cast<int>(hits_.size()));
        brushDim_->SetOpacity(0.7f);
        if (fontSub_) fontSub_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        rt_->DrawTextW(countBuf, static_cast<UINT32>(wcslen(countBuf)), fontSub_.Get(),
                       D2D1::RectF(w - 160.f, static_cast<float>(rc.bottom) - 24.f, w - 16.f,
                                   static_cast<float>(rc.bottom) - 6.f),
                       brushDim_.Get());
        if (fontSub_) fontSub_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }

    if (!searching_ && !deepRunning_ && query_.size() >= 2 && hits_.empty()) {
        brushDim_->SetOpacity(1.f);
        const wchar_t* empty = L"Sonuç bulunamadı";
        rt_->DrawTextW(empty, static_cast<UINT32>(wcslen(empty)), fontSub_.Get(),
                       D2D1::RectF(24.f, 80.f, w - 24.f, 110.f), brushDim_.Get());
    }

    if (layered) rt_->PopLayer();

    {
        ComPtr<ID2D1SolidColorBrush> frame;
        D2D1_COLOR_F fc = theme_.frame;
        fc.a *= fade;
        if (SUCCEEDED(rt_->CreateSolidColorBrush(fc, &frame)) && frame) {
            RECT crc{};
            GetClientRect(hwnd_, &crc);
            const float cw = static_cast<float>(crc.right);
            const float ch = static_cast<float>(crc.bottom);
            const float inset = 0.5f;
            rt_->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(inset, inset, cw - inset, ch - inset), kCornerOuter, kCornerOuter),
                frame.Get(), 1.35f);
        }
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

void SpotlightWindow::DrawSearchSpinner() {
    if (!rt_ || !d2dFactory_ || !brushWhite_) return;

    // Sorgu kutusunun sağ iç kenarına yaslı indeterminate arc
    const float cx = queryRect_.right - 22.f;
    const float cy = (queryRect_.top + queryRect_.bottom) * 0.5f;
    const float radius = 7.f;
    const float sweep = 4.0f;  // ~229°
    const float a0 = searchSpin_;
    const float a1 = searchSpin_ + sweep;
    const D2D1_POINT_2F p0 = D2D1::Point2F(cx + radius * std::cos(a0), cy + radius * std::sin(a0));
    const D2D1_POINT_2F p1 = D2D1::Point2F(cx + radius * std::cos(a1), cy + radius * std::sin(a1));

    ComPtr<ID2D1PathGeometry> path;
    if (FAILED(d2dFactory_->CreatePathGeometry(&path)) || !path) return;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(&sink)) || !sink) return;

    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    D2D1_ARC_SEGMENT arc{};
    arc.point = p1;
    arc.size = D2D1::SizeF(radius, radius);
    arc.rotationAngle = 0.f;
    arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
    arc.arcSize = D2D1_ARC_SIZE_LARGE;
    sink->AddArc(arc);
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();

    brushWhite_->SetOpacity(0.75f);
    rt_->DrawGeometry(path.Get(), brushWhite_.Get(), 2.4f);
}

}  // namespace orbit
