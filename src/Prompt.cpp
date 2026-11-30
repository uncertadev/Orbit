#include "Prompt.h"

#include "Acrylic.h"
#include "SessionAware.h"
#include "Theme.h"

#include <dwmapi.h>
#include <uxtheme.h>

#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "dwmapi.lib")

namespace orbit {
namespace {

struct PromptUi {
    HWND hwnd = nullptr;
    HWND edit = nullptr;
    HWND btnOk = nullptr;
    HWND btnCancel = nullptr;
    const wchar_t* title = nullptr;
    const wchar_t* prompt = nullptr;
    const wchar_t* initial = nullptr;
    const wchar_t* fontFace = nullptr;
    ThemeColors theme{};
    HBRUSH bgBrush = nullptr;
    HBRUSH editBrush = nullptr;
    std::wstring result;
    bool done = false;
    bool ok = false;
};

void StyleChild(HWND child, bool dark) {
    if (!child) return;
    SetWindowTheme(child, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}

// Ayarlar paneliyle aynı dil: soft zemin + chip köşe
COLORREF SettingsPanelBg(const ThemeColors& t) {
    return t.dark ? RGB(31, 33, 41) : RGB(252, 252, 255);
}
COLORREF SettingsChipFill(const ThemeColors& t, bool hot, bool primary) {
    if (primary) {
        // Tamam — Ayarlar’daki diyalog düğmesi
        if (t.dark) return hot ? RGB(64, 66, 72) : RGB(56, 58, 66);
        return hot ? RGB(235, 235, 237) : RGB(245, 245, 245);
    }
    if (t.dark) return hot ? RGB(55, 57, 64) : RGB(48, 50, 56);
    return hot ? RGB(230, 230, 233) : RGB(240, 240, 242);
}
COLORREF SettingsChipBorder(const ThemeColors& t) {
    return t.dark ? RGB(140, 142, 148) : RGB(115, 115, 115);
}
COLORREF SettingsFieldFill(const ThemeColors& t) {
    return t.dark ? RGB(45, 47, 54) : RGB(255, 255, 255);
}
COLORREF SettingsFieldBorder(const ThemeColors& t) {
    return t.dark ? RGB(70, 72, 80) : RGB(210, 212, 218);
}
COLORREF SettingsDimText(const ThemeColors& t) {
    return t.dark ? RGB(180, 182, 190) : RGB(110, 112, 120);
}

void FillRoundRectGdi(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    const int d = (std::max)(2, radius * 2);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, d, d);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

// DWM ROUND + kare FillRect = köşe sızıntısı. Prompt’ta region ile kırp.
void ApplyPromptWindowShape(HWND hwnd) {
    if (!hwnd) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;
    const int rad = static_cast<int>(kCornerWindow);
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, rad * 2, rad * 2);
    SetWindowRgn(hwnd, rgn, TRUE);
    const int pref = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
}

// EDIT/LISTBOX GDI boyaması kare — region ile kCornerControl’e kırp
void ApplyControlRoundShape(HWND hwnd, int radiusPx = kCornerDialogBtnPx) {
    if (!hwnd || !IsWindow(hwnd)) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;
    const int d = (std::max)(2, radiusPx * 2);
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, d, d);
    SetWindowRgn(hwnd, rgn, TRUE);
}

void DrawSettingsButton(const DRAWITEMSTRUCT* dis, const ThemeColors& theme, bool primary) {
    if (!dis) return;
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool hot = (dis->itemState & ODS_HOTLIGHT) != 0 || pressed;
    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;

    RECT rc = dis->rcItem;
    // Parent arka planını temizle (köşeler)
    HBRUSH bg = CreateSolidBrush(SettingsPanelBg(theme));
    FillRect(dis->hDC, &rc, bg);
    DeleteObject(bg);

    COLORREF fill = SettingsChipFill(theme, hot || pressed, primary);
    if (pressed) {
        if (theme.dark) fill = RGB(48, 50, 56);
        else fill = RGB(225, 225, 228);
    }
    FillRoundRectGdi(dis->hDC, rc, kCornerDialogBtnPx, fill, SettingsChipBorder(theme));

    wchar_t text[64]{};
    GetWindowTextW(dis->hwndItem, text, 64);
    SetBkMode(dis->hDC, TRANSPARENT);
    SetTextColor(dis->hDC, disabled ? SettingsDimText(theme) : theme.gdiText);
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(dis->hwndItem, WM_GETFONT, 0, 0));
    HGDIOBJ old = font ? SelectObject(dis->hDC, font) : nullptr;
    DrawTextW(dis->hDC, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (old) SelectObject(dis->hDC, old);
}

void DrawFieldChrome(HDC hdc, HWND field, const ThemeColors& theme) {
    if (!field || !IsWindow(field)) return;
    RECT rc{};
    GetWindowRect(field, &rc);
    MapWindowPoints(HWND_DESKTOP, GetParent(field), reinterpret_cast<POINT*>(&rc), 2);
    InflateRect(&rc, 1, 1);
    FillRoundRectGdi(hdc, rc, kCornerDialogBtnPx, SettingsFieldFill(theme), SettingsFieldBorder(theme));
}

std::wstring TrimLocal(std::wstring s) {
    auto notSpace = [](wchar_t c) { return !iswspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

void CenterEditText(HWND edit) {
    if (!edit || !IsWindow(edit)) return;
    RECT client{};
    GetClientRect(edit, &client);
    if (client.bottom <= client.top) return;

    HDC hdc = GetDC(edit);
    if (!hdc) return;
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(edit, WM_GETFONT, 0, 0));
    HGDIOBJ old = font ? SelectObject(hdc, font) : nullptr;
    TEXTMETRICW tm{};
    GetTextMetricsW(hdc, &tm);
    if (old) SelectObject(hdc, old);
    ReleaseDC(edit, hdc);

    const int textH = tm.tmHeight;
    int padY = (client.bottom - client.top - textH) / 2;
    if (padY < 0) padY = 0;

    RECT fmt = client;
    fmt.left += 12;
    fmt.right -= 12;
    fmt.top += padY;
    fmt.bottom = fmt.top + textH;
    SendMessageW(edit, EM_SETRECT, 0, reinterpret_cast<LPARAM>(&fmt));
}

LRESULT CALLBACK PromptWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* ui = reinterpret_cast<PromptUi*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        ui = static_cast<PromptUi*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ui));
        return TRUE;
    }
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        ui = static_cast<PromptUi*>(cs->lpCreateParams);
        ui->theme = Theme::Current();
        ui->bgBrush = CreateSolidBrush(SettingsPanelBg(ui->theme));
        ui->editBrush = CreateSolidBrush(SettingsFieldFill(ui->theme));

        Theme::ApplyToWindow(hwnd);

        // Etiket — Ayarlar dim label
        CreateWindowExW(0, L"STATIC", ui->prompt ? ui->prompt : L"", WS_CHILD | WS_VISIBLE | SS_LEFT, 28, 64,
                        344, 22, hwnd, nullptr, cs->hInstance, nullptr);

        // ES_MULTILINE: EM_SETRECT ile dikey ortalama; kenarlık parent’ta çizilir
        ui->edit = CreateWindowExW(0, L"EDIT", ui->initial ? ui->initial : L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_MULTILINE, 28, 92, 344,
                                   40, hwnd, nullptr, cs->hInstance, nullptr);

        ui->btnOk = CreateWindowExW(0, L"BUTTON", L"Tamam",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 196, 152, 88, 36, hwnd,
                                    reinterpret_cast<HMENU>(IDOK), cs->hInstance, nullptr);
        ui->btnCancel = CreateWindowExW(0, L"BUTTON", L"İptal",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 292, 152, 88, 36, hwnd,
                                        reinterpret_cast<HMENU>(IDCANCEL), cs->hInstance, nullptr);

        const wchar_t* gdiFont =
            (ui->fontFace && ui->fontFace[0]) ? ui->fontFace : SystemGdiFont();
        HFONT font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_SWISS, gdiFont);
        HFONT fontTitle = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH | FF_SWISS, gdiFont);
        EnumChildWindows(
            hwnd,
            [](HWND child, LPARAM lp) -> BOOL {
                SendMessageW(child, WM_SETFONT, lp, TRUE);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(font));
        SetPropW(hwnd, L"OrbitFont", font);
        SetPropW(hwnd, L"OrbitFontTitle", fontTitle);

        // Temalı EDIT kenarlığı kare — kaldır, chrome parent’ta
        SetWindowTheme(ui->edit, L"", L"");
        HWND first = GetWindow(hwnd, GW_CHILD);
        while (first) {
            wchar_t cls[32]{};
            GetClassNameW(first, cls, 32);
            if (_wcsicmp(cls, L"STATIC") == 0) StyleChild(first, ui->theme.dark);
            first = GetWindow(first, GW_HWNDNEXT);
        }

        CenterEditText(ui->edit);
        ApplyControlRoundShape(ui->edit);
        ApplyPromptWindowShape(hwnd);
        return 0;
    }
    case WM_SIZE:
        ApplyPromptWindowShape(hwnd);
        if (ui && ui->edit) {
            ApplyControlRoundShape(ui->edit);
            CenterEditText(ui->edit);
        }
        return 0;
    case WM_ERASEBKGND: {
        if (!ui) break;
        HDC hdc = reinterpret_cast<HDC>(wParam);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRoundRectGdi(hdc, rc, static_cast<int>(kCornerWindow), SettingsPanelBg(ui->theme),
                         SettingsPanelBg(ui->theme));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (ui) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRoundRectGdi(hdc, rc, static_cast<int>(kCornerWindow), SettingsPanelBg(ui->theme),
                             SettingsFieldBorder(ui->theme));
            DrawFieldChrome(hdc, ui->edit, ui->theme);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, ui->theme.gdiText);
            HFONT titleFont = static_cast<HFONT>(GetPropW(hwnd, L"OrbitFontTitle"));
            HFONT old = titleFont ? static_cast<HFONT>(SelectObject(hdc, titleFont)) : nullptr;
            const wchar_t* title = ui->title ? ui->title : L"Orbit";
            TextOutW(hdc, 28, 22, title, static_cast<int>(wcslen(title)));
            if (old) SelectObject(hdc, old);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        if (!ui) break;
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (dis && dis->CtlType == ODT_BUTTON) {
            DrawSettingsButton(dis, ui->theme, dis->hwndItem == ui->btnOk);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: {
        if (!ui) break;
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, SettingsDimText(ui->theme));
        SetBkColor(hdc, SettingsPanelBg(ui->theme));
        return reinterpret_cast<LRESULT>(ui->bgBrush);
    }
    case WM_CTLCOLOREDIT: {
        if (!ui) break;
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, ui->theme.gdiText);
        SetBkColor(hdc, SettingsFieldFill(ui->theme));
        return reinterpret_cast<LRESULT>(ui->editBrush);
    }
    case WM_COMMAND: {
        if (!ui) return 0;
        const int id = LOWORD(wParam);
        if (id == IDOK) {
            wchar_t buf[256]{};
            GetWindowTextW(ui->edit, buf, 256);
            ui->result = buf;
            while (!ui->result.empty() && iswspace(ui->result.front())) ui->result.erase(ui->result.begin());
            while (!ui->result.empty() && iswspace(ui->result.back())) ui->result.pop_back();
            // ES_MULTILINE tek satırda \r\n bırakabilir
            for (auto& ch : ui->result) {
                if (ch == L'\r' || ch == L'\n') ch = L' ';
            }
            ui->ok = !ui->result.empty();
            ui->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDCANCEL) {
            ui->ok = false;
            ui->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        if (ui) {
            ui->ok = false;
            ui->done = true;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: {
        if (HFONT f = static_cast<HFONT>(RemovePropW(hwnd, L"OrbitFont"))) DeleteObject(f);
        if (HFONT f = static_cast<HFONT>(RemovePropW(hwnd, L"OrbitFontTitle"))) DeleteObject(f);
        if (ui) {
            if (ui->bgBrush) {
                DeleteObject(ui->bgBrush);
                ui->bgBrush = nullptr;
            }
            if (ui->editBrush) {
                DeleteObject(ui->editBrush);
                ui->editBrush = nullptr;
            }
        }
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

std::optional<std::wstring> PromptText(HWND owner, const wchar_t* title, const wchar_t* prompt,
                                       const wchar_t* initial, const wchar_t* fontFace) {
    static bool registered = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = PromptWndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"OrbitPromptDialog";
        RegisterClassExW(&wc);
        registered = true;
    }

    Theme::SyncPopupMenus();

    PromptUi ui{};
    ui.title = title;
    ui.prompt = prompt;
    ui.initial = initial;
    ui.fontFace = fontFace;
    ui.theme = Theme::Current();

    RECT ownerRc{200, 200, 800, 600};
    if (owner) GetWindowRect(owner, &ownerRc);
    const int w = 400, h = 212;
    int x = ownerRc.left + ((ownerRc.right - ownerRc.left) - w) / 2;
    int y = ownerRc.top + ((ownerRc.bottom - ownerRc.top) - h) / 3;

    ui.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"OrbitPromptDialog", title ? title : L"Orbit",
                              WS_POPUP | WS_CLIPCHILDREN, x, y, w, h, owner, nullptr, inst, &ui);
    if (!ui.hwnd) return std::nullopt;

    Theme::ApplyToWindow(ui.hwnd);
    ApplyPromptWindowShape(ui.hwnd);
    SessionAware::BindWindowToCurrentDesktop(ui.hwnd);

    if (ui.edit) {
        CenterEditText(ui.edit);
        SetFocus(ui.edit);
        SendMessageW(ui.edit, EM_SETSEL, 0, -1);
    }

    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(ui.hwnd, SW_SHOW);
    UpdateWindow(ui.hwnd);

    MSG msg{};
    while (!ui.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (SessionAware::IsDesktopSentinelCloaked()) {
            PostMessageW(ui.hwnd, WM_CLOSE, 0, 0);
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            PostMessageW(ui.hwnd, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            PostMessageW(ui.hwnd, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(ui.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(ui.hwnd)) ui.done = true;
    }
    if (owner) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }

    if (ui.ok) return ui.result;
    return std::nullopt;
}

namespace {

struct FontPromptUi {
    HWND hwnd = nullptr;
    HWND filter = nullptr;
    HWND list = nullptr;
    HWND btnOk = nullptr;
    HWND btnCancel = nullptr;
    HWND btnSystem = nullptr;
    ThemeColors theme{};
    HBRUSH bgBrush = nullptr;
    HBRUSH editBrush = nullptr;
    std::vector<std::wstring> allFonts;
    std::wstring current;
    std::wstring result;
    bool done = false;
    bool ok = false;
};

std::vector<std::wstring> EnumerateFontFamilies(IDWriteFactory* factory) {
    std::vector<std::wstring> out;
    if (!factory) return out;
    ComPtr<IDWriteFontCollection> collection;
    if (FAILED(factory->GetSystemFontCollection(&collection)) || !collection) return out;

    const UINT32 count = collection->GetFontFamilyCount();
    out.reserve(count);
    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<IDWriteFontFamily> family;
        if (FAILED(collection->GetFontFamily(i, &family)) || !family) continue;
        ComPtr<IDWriteLocalizedStrings> names;
        if (FAILED(family->GetFamilyNames(&names)) || !names) continue;

        UINT32 index = 0;
        BOOL exists = FALSE;
        names->FindLocaleName(L"en-us", &index, &exists);
        if (!exists) names->FindLocaleName(L"tr-tr", &index, &exists);
        if (!exists) index = 0;

        UINT32 length = 0;
        names->GetStringLength(index, &length);
        std::wstring name(length + 1, L'\0');
        names->GetString(index, name.data(), length + 1);
        name.resize(wcslen(name.c_str()));
        if (name.empty()) continue;

        // Sadece sembol / özel ikon fontlarını ele
        const auto lower = ToLower(name);
        if (lower.find(L"mdl2") != std::wstring::npos) continue;
        if (lower.find(L"fluent icons") != std::wstring::npos) continue;
        if (lower.find(L"emoji") != std::wstring::npos) continue;
        if (lower.find(L"symbol") != std::wstring::npos) continue;
        if (lower.find(L"wingdings") != std::wstring::npos) continue;
        if (lower.find(L"webdings") != std::wstring::npos) continue;
        if (lower.find(L"marlett") != std::wstring::npos) continue;

        out.push_back(std::move(name));
    }
    std::sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    });
    out.erase(std::unique(out.begin(), out.end(),
                          [](const std::wstring& a, const std::wstring& b) {
                              return _wcsicmp(a.c_str(), b.c_str()) == 0;
                          }),
              out.end());
    return out;
}

void FontPromptRefill(FontPromptUi* ui) {
    if (!ui || !ui->list) return;
    SendMessageW(ui->list, LB_RESETCONTENT, 0, 0);

    wchar_t filterBuf[128]{};
    if (ui->filter) GetWindowTextW(ui->filter, filterBuf, 128);
    const auto filter = FoldForSearch(TrimLocal(std::wstring(filterBuf)));

    int select = 0;
    int index = 0;
    for (const auto& name : ui->allFonts) {
        if (!filter.empty() && FoldForSearch(name).find(filter) == std::wstring::npos) continue;
        const int i = static_cast<int>(SendMessageW(ui->list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str())));
        if (i < 0) continue;
        if (!ui->current.empty() && _wcsicmp(name.c_str(), ui->current.c_str()) == 0) select = index;
        ++index;
    }
    if (index > 0) {
        SendMessageW(ui->list, LB_SETCURSEL, select, 0);
        SendMessageW(ui->list, LB_SETTOPINDEX, (std::max)(0, select - 4), 0);
    }
}

std::wstring FontPromptSelected(FontPromptUi* ui) {
    if (!ui || !ui->list) return {};
    const int sel = static_cast<int>(SendMessageW(ui->list, LB_GETCURSEL, 0, 0));
    if (sel < 0) return {};
    const int len = static_cast<int>(SendMessageW(ui->list, LB_GETTEXTLEN, sel, 0));
    if (len <= 0) return {};
    std::wstring name(static_cast<size_t>(len) + 1, L'\0');
    SendMessageW(ui->list, LB_GETTEXT, sel, reinterpret_cast<LPARAM>(name.data()));
    name.resize(wcslen(name.c_str()));
    return name;
}

LRESULT CALLBACK FontPromptWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* ui = reinterpret_cast<FontPromptUi*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        ui = static_cast<FontPromptUi*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ui));
        return TRUE;
    }
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        ui = static_cast<FontPromptUi*>(cs->lpCreateParams);
        ui->theme = Theme::Current();
        ui->bgBrush = CreateSolidBrush(SettingsPanelBg(ui->theme));
        ui->editBrush = CreateSolidBrush(SettingsFieldFill(ui->theme));
        Theme::ApplyToWindow(hwnd);

        CreateWindowExW(0, L"STATIC", L"Yazı Tipi Ara:", WS_CHILD | WS_VISIBLE | SS_LEFT, 28, 64, 384, 20, hwnd,
                        nullptr, cs->hInstance, nullptr);

        ui->filter = CreateWindowExW(0, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_MULTILINE, 28, 90, 384,
                                     40, hwnd, reinterpret_cast<HMENU>(1001), cs->hInstance, nullptr);

        ui->list = CreateWindowExW(0, L"LISTBOX", L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                   28, 146, 384, 236, hwnd, reinterpret_cast<HMENU>(1002), cs->hInstance, nullptr);

        ui->btnSystem = CreateWindowExW(0, L"BUTTON", L"Sistem", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                        28, 400, 96, 36, hwnd, reinterpret_cast<HMENU>(1003), cs->hInstance, nullptr);
        ui->btnOk = CreateWindowExW(0, L"BUTTON", L"Tamam", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 236,
                                    400, 88, 36, hwnd, reinterpret_cast<HMENU>(IDOK), cs->hInstance, nullptr);
        ui->btnCancel = CreateWindowExW(0, L"BUTTON", L"İptal", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                        332, 400, 88, 36, hwnd, reinterpret_cast<HMENU>(IDCANCEL), cs->hInstance,
                                        nullptr);

        const wchar_t* gdiFont = SystemGdiFont();
        HFONT font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_SWISS, gdiFont);
        HFONT fontTitle = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH | FF_SWISS, gdiFont);
        EnumChildWindows(
            hwnd,
            [](HWND child, LPARAM lp) -> BOOL {
                SendMessageW(child, WM_SETFONT, lp, TRUE);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(font));
        SetPropW(hwnd, L"OrbitFont", font);
        SetPropW(hwnd, L"OrbitFontTitle", fontTitle);

        SetWindowTheme(ui->filter, L"", L"");
        SetWindowTheme(ui->list, L"", L"");
        HWND first = GetWindow(hwnd, GW_CHILD);
        while (first) {
            wchar_t cls[32]{};
            GetClassNameW(first, cls, 32);
            if (_wcsicmp(cls, L"STATIC") == 0) StyleChild(first, ui->theme.dark);
            first = GetWindow(first, GW_HWNDNEXT);
        }

        CenterEditText(ui->filter);
        ApplyControlRoundShape(ui->filter);
        ApplyControlRoundShape(ui->list);
        FontPromptRefill(ui);
        ApplyPromptWindowShape(hwnd);
        return 0;
    }
    case WM_SIZE:
        ApplyPromptWindowShape(hwnd);
        if (ui) {
            if (ui->filter) {
                ApplyControlRoundShape(ui->filter);
                CenterEditText(ui->filter);
            }
            if (ui->list) ApplyControlRoundShape(ui->list);
        }
        return 0;
    case WM_ERASEBKGND: {
        if (!ui) break;
        HDC hdc = reinterpret_cast<HDC>(wParam);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRoundRectGdi(hdc, rc, static_cast<int>(kCornerWindow), SettingsPanelBg(ui->theme),
                         SettingsPanelBg(ui->theme));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (ui) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRoundRectGdi(hdc, rc, static_cast<int>(kCornerWindow), SettingsPanelBg(ui->theme),
                             SettingsFieldBorder(ui->theme));
            DrawFieldChrome(hdc, ui->filter, ui->theme);
            if (ui->list) {
                RECT lrc{};
                GetWindowRect(ui->list, &lrc);
                MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&lrc), 2);
                InflateRect(&lrc, 1, 1);
                FillRoundRectGdi(hdc, lrc, kCornerDialogBtnPx, SettingsFieldFill(ui->theme),
                                 SettingsFieldBorder(ui->theme));
            }
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, ui->theme.gdiText);
            HFONT titleFont = static_cast<HFONT>(GetPropW(hwnd, L"OrbitFontTitle"));
            HFONT old = titleFont ? static_cast<HFONT>(SelectObject(hdc, titleFont)) : nullptr;
            const wchar_t* title = L"Yazı Tipi Seç";
            TextOutW(hdc, 28, 22, title, static_cast<int>(wcslen(title)));
            if (old) SelectObject(hdc, old);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        if (!ui) break;
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (dis && dis->CtlType == ODT_BUTTON) {
            const bool primary = dis->hwndItem == ui->btnOk;
            DrawSettingsButton(dis, ui->theme, primary);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: {
        if (!ui) break;
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, SettingsDimText(ui->theme));
        SetBkColor(hdc, SettingsPanelBg(ui->theme));
        return reinterpret_cast<LRESULT>(ui->bgBrush);
    }
    case WM_CTLCOLORLISTBOX: {
        if (!ui) break;
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, ui->theme.gdiText);
        SetBkColor(hdc, SettingsFieldFill(ui->theme));
        return reinterpret_cast<LRESULT>(ui->editBrush);
    }
    case WM_CTLCOLOREDIT: {
        if (!ui) break;
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, ui->theme.gdiText);
        SetBkColor(hdc, SettingsFieldFill(ui->theme));
        return reinterpret_cast<LRESULT>(ui->editBrush);
    }
    case WM_COMMAND: {
        if (!ui) return 0;
        const int id = LOWORD(wParam);
        const int code = HIWORD(wParam);
        if (id == 1001 && code == EN_CHANGE) {
            FontPromptRefill(ui);
            return 0;
        }
        if (id == 1002 && code == LBN_DBLCLK) {
            PostMessageW(hwnd, WM_COMMAND, IDOK, 0);
            return 0;
        }
        if (id == 1003) {
            ui->result.clear();
            ui->ok = true;
            ui->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDOK) {
            ui->result = FontPromptSelected(ui);
            if (ui->result.empty() && SendMessageW(ui->list, LB_GETCOUNT, 0, 0) > 0) return 0;
            ui->ok = true;
            ui->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDCANCEL) {
            ui->ok = false;
            ui->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        if (ui) {
            ui->ok = false;
            ui->done = true;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: {
        if (HFONT f = static_cast<HFONT>(RemovePropW(hwnd, L"OrbitFont"))) DeleteObject(f);
        if (HFONT f = static_cast<HFONT>(RemovePropW(hwnd, L"OrbitFontTitle"))) DeleteObject(f);
        if (ui) {
            if (ui->bgBrush) {
                DeleteObject(ui->bgBrush);
                ui->bgBrush = nullptr;
            }
            if (ui->editBrush) {
                DeleteObject(ui->editBrush);
                ui->editBrush = nullptr;
            }
        }
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

std::optional<std::wstring> PromptFont(HWND owner, IDWriteFactory* factory, const std::wstring& current) {
    static bool registered = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = FontPromptWndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"OrbitFontPromptDialog";
        RegisterClassExW(&wc);
        registered = true;
    }

    Theme::SyncPopupMenus();

    FontPromptUi ui{};
    ui.theme = Theme::Current();
    ui.current = current;
    ui.allFonts = EnumerateFontFamilies(factory);

    RECT ownerRc{200, 200, 800, 600};
    if (owner) GetWindowRect(owner, &ownerRc);
    const int w = 440, h = 460;
    int x = ownerRc.left + ((ownerRc.right - ownerRc.left) - w) / 2;
    int y = ownerRc.top + ((ownerRc.bottom - ownerRc.top) - h) / 3;

    ui.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"OrbitFontPromptDialog", L"Yazı Tipi",
                              WS_POPUP | WS_CLIPCHILDREN, x, y, w, h, owner, nullptr, inst, &ui);
    if (!ui.hwnd) return std::nullopt;

    Theme::ApplyToWindow(ui.hwnd);
    ApplyPromptWindowShape(ui.hwnd);
    SessionAware::BindWindowToCurrentDesktop(ui.hwnd);

    if (ui.filter) {
        CenterEditText(ui.filter);
        SetFocus(ui.filter);
    }

    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(ui.hwnd, SW_SHOW);
    UpdateWindow(ui.hwnd);

    MSG msg{};
    while (!ui.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (SessionAware::IsDesktopSentinelCloaked()) {
            PostMessageW(ui.hwnd, WM_CLOSE, 0, 0);
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            // Arama kutusundayken Enter → seçimi onayla
            PostMessageW(ui.hwnd, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            PostMessageW(ui.hwnd, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(ui.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(ui.hwnd)) ui.done = true;
    }
    if (owner) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }

    if (ui.ok) return ui.result;
    return std::nullopt;
}

void CloseOpenPrompts() {
    EnumWindows(
        [](HWND hwnd, LPARAM) -> BOOL {
            wchar_t cls[64]{};
            if (!GetClassNameW(hwnd, cls, 64)) return TRUE;
            if (_wcsicmp(cls, L"OrbitPromptDialog") != 0 && _wcsicmp(cls, L"OrbitFontPromptDialog") != 0)
                return TRUE;
            if (IsWindow(hwnd)) SendMessageW(hwnd, WM_CLOSE, 0, 0);
            return TRUE;
        },
        0);
}

}  // namespace orbit
