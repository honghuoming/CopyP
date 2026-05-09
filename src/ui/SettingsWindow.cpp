#include "SettingsWindow.h"

#include "Theme.h"

#include <commctrl.h>

#include <string>

namespace copyp {

namespace {

constexpr wchar_t kClassName[] = L"CopyP_SettingsWindow";

constexpr int IDC_HOTKEY    = 2001;
constexpr int IDC_RETENTION = 2002;
constexpr int IDC_MAX       = 2003;
constexpr int IDC_W         = 2004;
constexpr int IDC_H         = 2005;
constexpr int IDC_AUTOSTART = 2006;
constexpr int IDC_SAVE      = 2010;
constexpr int IDC_CANCEL    = 2011;

HFONT MakeFont(int px, int weight = FW_NORMAL) {
    LOGFONTW lf{};
    lf.lfHeight = -px;
    lf.lfWeight = weight;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
    return CreateFontIndirectW(&lf);
}

HWND MakeLabel(HWND parent, HINSTANCE hi, int x, int y, int w, int h,
               const wchar_t* txt, HFONT font) {
    HWND wnd = CreateWindowExW(0, L"STATIC", txt, WS_CHILD | WS_VISIBLE | SS_LEFT,
                               x, y, w, h, parent, nullptr, hi, nullptr);
    SendMessageW(wnd, WM_SETFONT, (WPARAM)font, TRUE);
    return wnd;
}

HWND MakeEdit(HWND parent, HINSTANCE hi, int id, int x, int y, int w, int h,
              HFONT font, DWORD extra = 0) {
    HWND wnd = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extra,
                               x, y, w, h, parent, (HMENU)(intptr_t)id, hi, nullptr);
    SendMessageW(wnd, WM_SETFONT, (WPARAM)font, TRUE);
    return wnd;
}

HWND MakeButton(HWND parent, HINSTANCE hi, int id, int x, int y, int w, int h,
                const wchar_t* txt, HFONT font, DWORD extra = 0) {
    HWND wnd = CreateWindowExW(0, L"BUTTON", txt,
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | extra,
                               x, y, w, h, parent, (HMENU)(intptr_t)id, hi, nullptr);
    SendMessageW(wnd, WM_SETFONT, (WPARAM)font, TRUE);
    return wnd;
}

uint32_t ReadU32(HWND edit, uint32_t fallback) {
    wchar_t buf[32]{};
    GetWindowTextW(edit, buf, 31);
    try { return (uint32_t)std::stoul(buf); }
    catch (...) { return fallback; }
}

}  // namespace

std::wstring SettingsWindow::DescribeHotkey(UINT mods, UINT vk) {
    std::wstring s;
    if (mods & MOD_CONTROL) s += L"Ctrl+";
    if (mods & MOD_ALT)     s += L"Alt+";
    if (mods & MOD_SHIFT)   s += L"Shift+";
    if (mods & MOD_WIN)     s += L"Win+";
    if (vk == 0) { s += L"<未设置>"; return s; }
    wchar_t name[64]{};
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16;
    if (GetKeyNameTextW((LONG)scan, name, 63) > 0) {
        s += name;
    } else if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
        s += (wchar_t)vk;
    } else {
        s += L"VK_" + std::to_wstring(vk);
    }
    return s;
}

LRESULT CALLBACK SettingsWindow::HotkeyEditProc(HWND h, UINT m, WPARAM wp, LPARAM lp,
                                                UINT_PTR, DWORD_PTR ref) {
    auto* self = reinterpret_cast<SettingsWindow*>(ref);
    if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) {
        UINT vk = (UINT)wp;
        if (vk == VK_CONTROL || vk == VK_MENU || vk == VK_SHIFT ||
            vk == VK_LWIN || vk == VK_RWIN ||
            vk == VK_LCONTROL || vk == VK_RCONTROL ||
            vk == VK_LMENU || vk == VK_RMENU ||
            vk == VK_LSHIFT || vk == VK_RSHIFT) {
            return 0;
        }
        if (vk == VK_ESCAPE || vk == VK_TAB) {
            return DefSubclassProc(h, m, wp, lp);
        }
        UINT mods = 0;
        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU)    & 0x8000) mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT)   & 0x8000) mods |= MOD_SHIFT;
        if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) mods |= MOD_WIN;
        self->cap_mods_ = mods;
        self->cap_vk_   = vk;
        self->RenderHotkey();
        return 0;
    }
    if (m == WM_CHAR || m == WM_SYSCHAR) return 0;
    return DefSubclassProc(h, m, wp, lp);
}

void SettingsWindow::RenderHotkey() {
    SetWindowTextW(edit_hotkey_, DescribeHotkey(cap_mods_, cap_vk_).c_str());
}

void SettingsWindow::BuildControls(HWND parent) {
    HINSTANCE hi = (HINSTANCE)GetWindowLongPtrW(parent, GWLP_HINSTANCE);
    static HFONT font = MakeFont(14);

    int x_lbl = 20, x_edit = 160, w_edit = 220, h = 26, y = 20, gap = 38;

    MakeLabel(parent, hi, x_lbl, y + 4, 130, h, L"全局快捷键：", font);
    edit_hotkey_ = MakeEdit(parent, hi, IDC_HOTKEY, x_edit, y, w_edit, h, font, ES_READONLY);
    SetWindowSubclass(edit_hotkey_, &HotkeyEditProc, 1, (DWORD_PTR)this);
    MakeLabel(parent, hi, x_edit + w_edit + 8, y + 4, 200, h, L"（在此框内按下快捷键）", font);
    y += gap;

    MakeLabel(parent, hi, x_lbl, y + 4, 130, h, L"保留天数 (0=永久)：", font);
    edit_retention_ = MakeEdit(parent, hi, IDC_RETENTION, x_edit, y, 100, h, font, ES_NUMBER);
    y += gap;

    MakeLabel(parent, hi, x_lbl, y + 4, 130, h, L"最大条目数 (0=无限)：", font);
    edit_max_ = MakeEdit(parent, hi, IDC_MAX, x_edit, y, 100, h, font, ES_NUMBER);
    y += gap;

    MakeLabel(parent, hi, x_lbl, y + 4, 130, h, L"窗口宽度：", font);
    edit_w_ = MakeEdit(parent, hi, IDC_W, x_edit, y, 100, h, font, ES_NUMBER);
    y += gap;

    MakeLabel(parent, hi, x_lbl, y + 4, 130, h, L"窗口高度：", font);
    edit_h_ = MakeEdit(parent, hi, IDC_H, x_edit, y, 100, h, font, ES_NUMBER);
    y += gap;

    chk_autostart_ = CreateWindowExW(0, L"BUTTON", L"开机自动启动",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        x_edit, y, 200, h, parent, (HMENU)(intptr_t)IDC_AUTOSTART, hi, nullptr);
    SendMessageW(chk_autostart_, WM_SETFONT, (WPARAM)font, TRUE);
    y += gap + 8;

    btn_save_   = MakeButton(parent, hi, IDC_SAVE,   x_edit,        y, 100, 30, L"保存", font, BS_DEFPUSHBUTTON);
    btn_cancel_ = MakeButton(parent, hi, IDC_CANCEL, x_edit + 110,  y, 100, 30, L"取消", font);
}

void SettingsWindow::LoadFromSettings() {
    if (!target_) return;
    cap_mods_ = target_->hotkey_mods;
    cap_vk_   = target_->hotkey_vk;
    RenderHotkey();
    SetWindowTextW(edit_retention_, std::to_wstring(target_->retention_days).c_str());
    SetWindowTextW(edit_max_,       std::to_wstring(target_->max_history).c_str());
    SetWindowTextW(edit_w_,         std::to_wstring(target_->window_width).c_str());
    SetWindowTextW(edit_h_,         std::to_wstring(target_->window_height).c_str());
    SendMessageW(chk_autostart_, BM_SETCHECK,
                 target_->autostart ? BST_CHECKED : BST_UNCHECKED, 0);
}

void SettingsWindow::CommitToSettings() {
    if (!target_) return;
    if (cap_vk_ != 0) {
        target_->hotkey_mods = cap_mods_;
        target_->hotkey_vk   = cap_vk_;
    }
    target_->retention_days = ReadU32(edit_retention_, target_->retention_days);
    target_->max_history    = ReadU32(edit_max_,       target_->max_history);
    uint32_t w = ReadU32(edit_w_, target_->window_width);
    uint32_t hh = ReadU32(edit_h_, target_->window_height);
    if (w  < 420) w  = 420;
    if (hh < 320) hh = 320;
    target_->window_width  = w;
    target_->window_height = hh;
    target_->autostart =
        (SendMessageW(chk_autostart_, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
}

LRESULT CALLBACK SettingsWindow::WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return DefWindowProcW(h, m, wp, lp);
    }
    if (!self) return DefWindowProcW(h, m, wp, lp);

    switch (m) {
        case WM_CREATE:
            self->hwnd_ = h;
            self->BuildControls(h);
            self->LoadFromSettings();
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            SetBkMode((HDC)wp, TRANSPARENT);
            return (LRESULT)GetSysColorBrush(COLOR_3DFACE);
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_SAVE) {
                self->CommitToSettings();
                if (self->on_apply_) self->on_apply_(*self->target_);
                DestroyWindow(h);
                return 0;
            }
            if (LOWORD(wp) == IDC_CANCEL) {
                DestroyWindow(h);
                return 0;
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(h);
            return 0;
        case WM_DESTROY:
            self->hwnd_ = nullptr;
            return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void SettingsWindow::Open(HWND owner, Settings* s, ApplyCallback on_apply) {
    if (hwnd_) {
        SetForegroundWindow(hwnd_);
        return;
    }
    target_   = s;
    on_apply_ = std::move(on_apply);

    HINSTANCE hi = (HINSTANCE)GetWindowLongPtrW(owner, GWLP_HINSTANCE);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = &WndProc;
        wc.hInstance     = hi;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_3DFACE + 1);
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);
        registered = true;
    }

    int W = 540, H = 330;
    int sx = GetSystemMetrics(SM_CXSCREEN);
    int sy = GetSystemMetrics(SM_CYSCREEN);
    HWND wnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME, kClassName, L"CopyP 设置",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        (sx - W) / 2, (sy - H) / 2, W, H,
        owner, nullptr, hi, this);
    if (wnd) {
        SetForegroundWindow(wnd);
    }
}

}  // namespace copyp
