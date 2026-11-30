#include "PopupMenu.h"

#include "Acrylic.h"

#include <windowsx.h>

#include <string>
#include <vector>

namespace orbit {
namespace {

constexpr int kItemH = 30;
constexpr int kPadY = 6;
constexpr int kPadX = 14;
constexpr int kSepH = 9;
constexpr int kMinW = 180;
constexpr int kMaxW = 360;
constexpr int kCorner = 10;
constexpr UINT kZ = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED;

struct PopupItem {
    UINT id = 0;
    std::wstring text;
    bool separator = false;
    bool disabled = false;
    HMENU submenu = nullptr;
};

struct PopupState {
    HWND hwnd = nullptr;
    HWND host = nullptr;  // Orbit overlay (topmost geri yükleme için)
    HWND backdrop = nullptr;
    ThemeColors theme{};
    std::vector<PopupItem> items;
    int hover = -1;
    int width = kMinW;
    int height = 0;
    int result = 0;
    bool done = false;
    HWND subHwnd = nullptr;
    int subParent = -1;
};

void LoadItems(HMENU menu, std::vector<PopupItem>& out) {
    out.clear();
    const int n = GetMenuItemCount(menu);
    for (int i = 0; i < n; ++i) {
        MENUITEMINFOW mii{sizeof(mii)};
        mii.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STATE | MIIM_STRING | MIIM_SUBMENU;
        wchar_t buf[256]{};
        mii.dwTypeData = buf;
        mii.cch = 255;
        if (!GetMenuItemInfoW(menu, i, TRUE, &mii)) continue;

        PopupItem it;
        if (mii.fType & MFT_SEPARATOR) {
            it.separator = true;
            out.push_back(std::move(it));
            continue;
        }
        it.id = mii.wID;
        it.text = buf;
        it.disabled = (mii.fState & (MFS_DISABLED | MFS_GRAYED)) != 0;
        it.submenu = mii.hSubMenu;
        out.push_back(std::move(it));
    }
}

int MeasureWidth(HDC hdc, const std::vector<PopupItem>& items) {
    int w = kMinW;
    for (const auto& it : items) {
        if (it.separator) continue;
        SIZE sz{};
        std::wstring t = it.text;
        if (it.submenu) t += L"  >";
        GetTextExtentPoint32W(hdc, t.c_str(), static_cast<int>(t.size()), &sz);
        w = (std::max)(w, static_cast<int>(sz.cx + kPadX * 2 + 12));
    }
    return (std::min)(kMaxW, w);
}

int ContentHeight(const std::vector<PopupItem>& items) {
    int h = kPadY * 2;
    for (const auto& it : items) h += it.separator ? kSepH : kItemH;
    return h;
}

int HitTest(const PopupState* s, int y) {
    int cy = kPadY;
    for (int i = 0; i < static_cast<int>(s->items.size()); ++i) {
        const int ih = s->items[i].separator ? kSepH : kItemH;
        if (y >= cy && y < cy + ih) return s->items[i].separator ? -1 : i;
        cy += ih;
    }
    return -1;
}

void CloseSub(PopupState* s) {
    if (s->subHwnd) {
        DestroyWindow(s->subHwnd);
        s->subHwnd = nullptr;
    }
    s->subParent = -1;
}

void StripTopmost(HWND h) {
    if (!h) return;
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOPMOST) SetWindowLongPtrW(h, GWL_EXSTYLE, ex & ~WS_EX_TOPMOST);
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, kZ);
}

void ApplyTopmost(HWND h) {
    if (!h) return;
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_TOPMOST);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, kZ);
}

void PaintPopup(HWND hwnd, PopupState* s) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);

    const COLORREF bg = s->theme.gdiBg;
    const COLORREF text = s->theme.gdiText;
    const COLORREF dim = s->theme.dark ? RGB(160, 164, 176) : RGB(110, 114, 124);
    const COLORREF hover = s->theme.dark ? RGB(55, 58, 68) : RGB(232, 234, 240);
    const COLORREF sep = s->theme.dark ? RGB(70, 74, 86) : RGB(210, 212, 220);

    HBRUSH brBg = CreateSolidBrush(bg);
    FillRect(hdc, &rc, brBg);
    DeleteObject(brBg);

    HFONT font = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT old = (HFONT)SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);

    int cy = kPadY;
    for (int i = 0; i < static_cast<int>(s->items.size()); ++i) {
        const auto& it = s->items[i];
        if (it.separator) {
            HPEN pen = CreatePen(PS_SOLID, 1, sep);
            HGDIOBJ oldPen = SelectObject(hdc, pen);
            const int mid = cy + kSepH / 2;
            MoveToEx(hdc, kPadX, mid, nullptr);
            LineTo(hdc, s->width - kPadX, mid);
            SelectObject(hdc, oldPen);
            DeleteObject(pen);
            cy += kSepH;
            continue;
        }

        RECT irc{0, cy, s->width, cy + kItemH};
        if (i == s->hover && !it.disabled) {
            HBRUSH br = CreateSolidBrush(hover);
            RECT hot = irc;
            InflateRect(&hot, -4, -2);
            RoundRect(hdc, hot.left, hot.top, hot.right, hot.bottom, 8, 8);
            DeleteObject(br);
        }

        SetTextColor(hdc, it.disabled ? dim : text);
        RECT tr = irc;
        tr.left += kPadX;
        tr.right -= kPadX;
        DrawTextW(hdc, it.text.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (it.submenu) {
            RECT ar = irc;
            ar.left = ar.right - 22;
            DrawTextW(hdc, L">", -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        cy += kItemH;
    }

    SelectObject(hdc, old);
    DeleteObject(font);
    EndPaint(hwnd, &ps);
}

LRESULT CALLBACK PopupWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

HWND CreatePopupWindow(PopupState* state, HINSTANCE instance, int x, int y) {
    static ATOM atom = 0;
    if (!atom) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = PopupWndProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = L"OrbitPopupMenu";
        atom = RegisterClassExW(&wc);
    }

    // Layered değil — accent cam ile aynı DWM bandında topmost olsun
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"OrbitPopupMenu", L"", WS_POPUP, x,
                                y, state->width, state->height, nullptr, nullptr, instance, state);
    if (!hwnd) return nullptr;

    HRGN rgn = CreateRoundRectRgn(0, 0, state->width + 1, state->height + 1, kCorner * 2, kCorner * 2);
    if (rgn) SetWindowRgn(hwnd, rgn, TRUE);
    EnableGlassEffect(hwnd, state->theme);
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, state->width, state->height, SWP_SHOWWINDOW);
    BringWindowToTop(hwnd);
    return hwnd;
}

void OpenSubmenu(PopupState* parent, HINSTANCE instance, int index) {
    if (index < 0 || index >= static_cast<int>(parent->items.size())) return;
    const auto& it = parent->items[index];
    if (!it.submenu || it.disabled) return;
    if (parent->subParent == index && parent->subHwnd) return;

    CloseSub(parent);

    auto* child = new PopupState();
    child->host = parent->host;
    child->backdrop = parent->backdrop;
    child->theme = parent->theme;
    LoadItems(it.submenu, child->items);

    HDC hdc = GetDC(nullptr);
    HFONT font = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ old = SelectObject(hdc, font);
    child->width = MeasureWidth(hdc, child->items);
    SelectObject(hdc, old);
    DeleteObject(font);
    ReleaseDC(nullptr, hdc);
    child->height = ContentHeight(child->items);

    RECT pr{};
    GetWindowRect(parent->hwnd, &pr);
    int cy = kPadY;
    for (int i = 0; i < index; ++i) cy += parent->items[i].separator ? kSepH : kItemH;
    int sx = pr.right - 4;
    int sy = pr.top + cy;
    HMONITOR mon = MonitorFromPoint(POINT{sx, sy}, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    if (sx + child->width > mi.rcWork.right) sx = pr.left - child->width + 4;
    if (sy + child->height > mi.rcWork.bottom) sy = mi.rcWork.bottom - child->height;
    if (sy < mi.rcWork.top) sy = mi.rcWork.top;

    parent->subHwnd = CreatePopupWindow(child, instance, sx, sy);
    parent->subParent = index;
    if (!parent->subHwnd) {
        delete child;
        parent->subParent = -1;
    }
}

LRESULT CALLBACK PopupWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PopupState* s = reinterpret_cast<PopupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        s = reinterpret_cast<PopupState*>(cs->lpCreateParams);
        s->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
        return TRUE;
    }
    if (!s) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        PaintPopup(hwnd, s);
        return 0;
    case WM_MOUSEMOVE: {
        const int hit = HitTest(s, GET_Y_LPARAM(lParam));
        if (hit != s->hover) {
            s->hover = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (hit >= 0 && s->items[hit].submenu) {
            OpenSubmenu(s, reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE)), hit);
        } else if (hit >= 0) {
            CloseSub(s);
        }
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        const int hit = HitTest(s, GET_Y_LPARAM(lParam));
        if (hit < 0) return 0;
        const auto& it = s->items[hit];
        if (it.disabled) return 0;
        if (it.submenu) {
            OpenSubmenu(s, reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE)), hit);
            return 0;
        }
        s->result = static_cast<int>(it.id);
        s->done = true;
        return 0;
    }
    case WM_MOUSELEAVE:
        s->hover = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_DESTROY:
        CloseSub(s);
        return 0;
    case WM_NCDESTROY:
        delete s;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool PtInPopupTree(HWND root, POINT screen) {
    HWND h = root;
    while (h) {
        RECT r{};
        GetWindowRect(h, &r);
        if (PtInRect(&r, screen)) return true;
        PopupState* st = reinterpret_cast<PopupState*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        h = st ? st->subHwnd : nullptr;
    }
    return false;
}

int CollectResult(HWND root) {
    PopupState* s = reinterpret_cast<PopupState*>(GetWindowLongPtrW(root, GWLP_USERDATA));
    if (!s) return 0;
    if (s->subHwnd) {
        PopupState* c = reinterpret_cast<PopupState*>(GetWindowLongPtrW(s->subHwnd, GWLP_USERDATA));
        if (c && c->done) return c->result;
    }
    return s->done ? s->result : 0;
}

bool IsTreeDone(HWND root) {
    PopupState* s = reinterpret_cast<PopupState*>(GetWindowLongPtrW(root, GWLP_USERDATA));
    if (!s) return true;
    if (s->done) return true;
    if (s->subHwnd) {
        PopupState* c = reinterpret_cast<PopupState*>(GetWindowLongPtrW(s->subHwnd, GWLP_USERDATA));
        if (c && c->done) return true;
    }
    return false;
}

}  // namespace

int RunOrbitPopup(HINSTANCE instance, HWND hostTopmost, HMENU menu, POINT screenPt, const ThemeColors& theme,
                  HWND backdropTopmost) {
    if (!menu || !instance) return 0;

    auto* state = new PopupState();
    state->host = hostTopmost;
    state->backdrop = backdropTopmost;
    state->theme = theme;
    LoadItems(menu, state->items);
    if (state->items.empty()) {
        delete state;
        return 0;
    }

    HDC hdc = GetDC(nullptr);
    HFONT font = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ old = SelectObject(hdc, font);
    state->width = MeasureWidth(hdc, state->items);
    SelectObject(hdc, old);
    DeleteObject(font);
    ReleaseDC(nullptr, hdc);
    state->height = ContentHeight(state->items);

    HMONITOR mon = MonitorFromPoint(screenPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    int x = screenPt.x;
    int y = screenPt.y;
    if (y + state->height > mi.rcWork.bottom) y = screenPt.y - state->height;
    if (y < mi.rcWork.top) y = mi.rcWork.top;
    if (x + state->width > mi.rcWork.right) x = mi.rcWork.right - state->width;
    if (x < mi.rcWork.left) x = mi.rcWork.left;

    // Cam açık kalsın; yalnızca topmost düşürülür. Menü aynı accent bandında üste çıkar.
    StripTopmost(backdropTopmost);
    StripTopmost(hostTopmost);

    HWND hwnd = CreatePopupWindow(state, instance, x, y);
    if (!hwnd) {
        ApplyTopmost(backdropTopmost);
        ApplyTopmost(hostTopmost);
        delete state;
        return 0;
    }

    TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
    TrackMouseEvent(&tme);

    int cmd = 0;
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) break;
        if (msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN || msg.message == WM_NCLBUTTONDOWN) {
            if (!PtInPopupTree(hwnd, msg.pt)) break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (IsTreeDone(hwnd)) {
            cmd = CollectResult(hwnd);
            break;
        }
    }

    PopupState* root = reinterpret_cast<PopupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (root && root->subHwnd) DestroyWindow(root->subHwnd);
    DestroyWindow(hwnd);

    ApplyTopmost(backdropTopmost);
    ApplyTopmost(hostTopmost);
    if (hostTopmost) SetWindowPos(hostTopmost, HWND_TOPMOST, 0, 0, 0, 0, kZ);
    return cmd;
}

}  // namespace orbit
