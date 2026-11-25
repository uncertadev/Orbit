#include "Prompt.h"

namespace orbit {
namespace {

struct PromptUi {
    HWND hwnd = nullptr;
    HWND edit = nullptr;
    const wchar_t* prompt = nullptr;
    const wchar_t* initial = nullptr;
    std::wstring result;
    bool done = false;
    bool ok = false;
};

LRESULT CALLBACK PromptWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* ui = reinterpret_cast<PromptUi*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        ui = static_cast<PromptUi*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ui));
        CreateWindowExW(0, L"STATIC", ui->prompt ? ui->prompt : L"", WS_CHILD | WS_VISIBLE, 12, 12, 360, 20,
                        hwnd, nullptr, cs->hInstance, nullptr);
        ui->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", ui->initial ? ui->initial : L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 12, 40, 360, 28, hwnd,
                                   nullptr, cs->hInstance, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Tamam", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 200, 84,
                        80, 28, hwnd, reinterpret_cast<HMENU>(IDOK), cs->hInstance, nullptr);
        CreateWindowExW(0, L"BUTTON", L"İptal", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 292, 84, 80,
                        28, hwnd, reinterpret_cast<HMENU>(IDCANCEL), cs->hInstance, nullptr);
        return 0;
    }
    case WM_COMMAND: {
        if (!ui) return 0;
        const int id = LOWORD(wParam);
        if (id == IDOK) {
            wchar_t buf[256]{};
            GetWindowTextW(ui->edit, buf, 256);
            ui->result = buf;
            // trim
            while (!ui->result.empty() && iswspace(ui->result.front())) ui->result.erase(ui->result.begin());
            while (!ui->result.empty() && iswspace(ui->result.back())) ui->result.pop_back();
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
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

std::optional<std::wstring> PromptText(HWND owner, const wchar_t* title, const wchar_t* prompt,
                                       const wchar_t* initial) {
    static bool registered = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = PromptWndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = L"OrbitPromptDialog";
        RegisterClassExW(&wc);
        registered = true;
    }

    PromptUi ui{};
    ui.prompt = prompt;
    ui.initial = initial;

    RECT ownerRc{200, 200, 800, 600};
    if (owner) GetWindowRect(owner, &ownerRc);
    const int w = 400, h = 160;
    int x = ownerRc.left + ((ownerRc.right - ownerRc.left) - w) / 2;
    int y = ownerRc.top + 80;

    ui.hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"OrbitPromptDialog",
                              title ? title : L"Orbit", WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, w, h, owner,
                              nullptr, inst, &ui);
    if (!ui.hwnd) return std::nullopt;

    if (ui.edit) {
        SetFocus(ui.edit);
        SendMessageW(ui.edit, EM_SETSEL, 0, -1);
    }

    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(ui.hwnd, SW_SHOW);
    UpdateWindow(ui.hwnd);

    MSG msg{};
    while (!ui.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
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

}  // namespace orbit
