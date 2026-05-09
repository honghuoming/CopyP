#include "MainWindow.h"

#include "Theme.h"
#include "../core/HistoryStore.h"
#include "../core/Settings.h"
#include "../core/TagStore.h"
#include "../util/Time.h"
#include "../util/Utf.h"
#include "../../res/resource.h"

#include <algorithm>
#include <cstdlib>
#include <commctrl.h>
#include <commdlg.h>
#include <windowsx.h>

namespace copyp {

namespace {

constexpr wchar_t kClassName[]   = L"CopyP_MainWindow";
constexpr wchar_t kPromptClass[] = L"CopyP_PromptWindow";
constexpr int     kSearchId      = 1001;
constexpr int     kThumbCacheMax = 32;

// Row context menu commands.
constexpr UINT IDM_CTX_PASTE   = 5001;
constexpr UINT IDM_CTX_DELETE  = 5002;
constexpr UINT IDM_CTX_NEW_TAG = 5003;
// Tab context menu commands (when right-clicking a user tag).
constexpr UINT IDM_TAB_RENAME    = 5101;
constexpr UINT IDM_TAB_DELETE    = 5102;
constexpr UINT IDM_TAB_COLOR     = 5103;
constexpr UINT IDM_TAB_COLOR_OFF = 5104;
// Tag-toggle entries in the row submenu live at IDM_CTX_TAG_BASE + tag_id.
// Tag ids are 1-based and monotonic; the +6000 offset keeps the namespace
// disjoint from the static command ids above.
constexpr UINT IDM_CTX_TAG_BASE = 6000;

// Encoded tab ids returned by HitTestTab.
constexpr int  kTabIdAll  = 0;
constexpr int  kTabIdPlus = -2;

void DrawTextSimple(HDC dc, RECT r, const std::wstring& s, COLORREF c, UINT flags) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, flags);
}

void FillRect(HDC dc, RECT r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    ::FillRect(dc, &r, b);
    DeleteObject(b);
}

void StrokeRect(HDC dc, RECT r, COLORREF c) {
    HPEN pen = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ old_pen = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
    DeleteObject(pen);
}

// Filled rounded rectangle. When stroke_c is non-zero an outline is added.
void FillRoundRect(HDC dc, RECT r, int radius, COLORREF fill,
                   COLORREF stroke_c = 0, bool stroke = false) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN   pn = stroke ? CreatePen(PS_SOLID, 1, stroke_c)
                       : (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pn);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    if (stroke) DeleteObject(pn);
}

HFONT MakeFont(int px, int weight, UINT dpi) {
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(px, (int)dpi, 96);
    lf.lfWeight = weight;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
    return CreateFontIndirectW(&lf);
}

// ---- Modal text-input prompt ------------------------------------------------
// Tiny self-contained popup: an Edit + OK/Cancel. Runs its own message loop
// while the owner is disabled, then returns the text. Used for "新建标签" and
// "重命名标签".

struct PromptCtx {
    std::wstring  text;
    HWND          edit = nullptr;
    bool          ok   = false;
};

LRESULT CALLBACK PromptProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto* ctx = reinterpret_cast<PromptCtx*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return DefWindowProcW(h, m, wp, lp);
    }
    if (!ctx) return DefWindowProcW(h, m, wp, lp);

    switch (m) {
        case WM_CREATE: {
            HINSTANCE hi = ((CREATESTRUCTW*)lp)->hInstance;
            ctx->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", ctx->text.c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                12, 12, 296, 26, h, (HMENU)100, hi, nullptr);
            CreateWindowW(L"BUTTON", L"确定",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                148, 50, 78, 28, h, (HMENU)IDOK, hi, nullptr);
            CreateWindowW(L"BUTTON", L"取消",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                232, 50, 78, 28, h, (HMENU)IDCANCEL, hi, nullptr);
            SetFocus(ctx->edit);
            SendMessageW(ctx->edit, EM_SETSEL, 0, -1);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDOK) {
                int n = GetWindowTextLengthW(ctx->edit);
                ctx->text.resize(n);
                if (n) GetWindowTextW(ctx->edit, ctx->text.data(), n + 1);
                ctx->ok = true;
                DestroyWindow(h);
            } else if (LOWORD(wp) == IDCANCEL) {
                DestroyWindow(h);
            }
            return 0;
        case WM_CLOSE:   DestroyWindow(h); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

bool PromptText(HWND owner, HINSTANCE hi, const wchar_t* title, std::wstring& text) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = &PromptProc;
        wc.hInstance     = hi;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_3DFACE + 1);
        wc.lpszClassName = kPromptClass;
        RegisterClassExW(&wc);
        registered = true;
    }
    PromptCtx ctx;
    ctx.text = text;

    int W = 332, H = 120;
    RECT pr; GetWindowRect(owner, &pr);
    int x = (pr.left + pr.right - W) / 2;
    int y = (pr.top  + pr.bottom - H) / 2;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        kPromptClass, title,
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, W, H, owner, nullptr, hi, &ctx);
    if (!h) return false;

    EnableWindow(owner, FALSE);
    SetForegroundWindow(h);
    // Modal pump: stop when the prompt window is destroyed. We deliberately
    // do not call PostQuitMessage in PromptProc so the host's outer loop is
    // unaffected.
    MSG msg;
    while (IsWindow(h)) {
        BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) break;
        if (!IsDialogMessageW(h, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    if (ctx.ok) text = std::move(ctx.text);
    return ctx.ok;
}

std::wstring TrimWs(std::wstring s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t')) --b;
    return s.substr(a, b - a);
}

// Tag::color encodes 0x01000000 | 0xRRGGBB when set, 0 when unset.
constexpr uint32_t kTagColorSet = 0x01000000u;

bool        TagHasColor(uint32_t c)   { return (c & kTagColorSet) != 0; }
COLORREF    TagColorRef(uint32_t c)   { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

// Linear blend toward `target` by t∈[0,1]. Used for soft chip backgrounds.
COLORREF Blend(COLORREF c, COLORREF target, double t) {
    auto mix = [&](int a, int b) { return (int)(a + (b - a) * t + 0.5); };
    return RGB(mix(GetRValue(c), GetRValue(target)),
               mix(GetGValue(c), GetGValue(target)),
               mix(GetBValue(c), GetBValue(target)));
}

// Pick black or white for text on top of `bg` based on luminance.
COLORREF ContrastText(COLORREF bg) {
    double y = 0.299 * GetRValue(bg) + 0.587 * GetGValue(bg) + 0.114 * GetBValue(bg);
    return y < 140.0 ? RGB(255, 255, 255) : RGB(0x1F, 0x29, 0x37);
}

}  // namespace

MainWindow::MainWindow() = default;

MainWindow::~MainWindow() {
    if (font_text_) DeleteObject(font_text_);
    if (font_dim_)  DeleteObject(font_dim_);
    if (font_tab_)  DeleteObject(font_tab_);
    for (auto& kv : thumb_cache_) if (kv.second) DeleteObject(kv.second);
}

LRESULT CALLBACK MainWindow::WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
    }
    if (!self) return DefWindowProcW(h, m, wp, lp);
    return self->Handle(m, wp, lp);
}

LRESULT CALLBACK MainWindow::SearchProc(HWND h, UINT m, WPARAM wp, LPARAM lp,
                                        UINT_PTR id, DWORD_PTR ref) {
    auto* self = reinterpret_cast<MainWindow*>(ref);
    if ((m == WM_SYSKEYDOWN || m == WM_KEYDOWN) && self->settings_) {
        if (self->MatchesShortcut(wp, self->settings_->tab_prev_mods, self->settings_->tab_prev_vk) ||
            self->MatchesShortcut(wp, self->settings_->tab_next_mods, self->settings_->tab_next_vk)) {
            SendMessageW(self->hwnd_, m, wp, lp);
            return 0;
        }
    }
    if (m == WM_SYSKEYDOWN && (wp == VK_LEFT || wp == VK_RIGHT)) {
        // Fallback when settings haven't been wired yet — preserves Alt+←/→.
        SendMessageW(self->hwnd_, m, wp, lp);
        return 0;
    }
    if (m == WM_KEYDOWN) {
        switch (wp) {
            case VK_DOWN: case VK_UP:
            case VK_RETURN: case VK_ESCAPE:
            case VK_DELETE:
                SendMessageW(self->hwnd_, m, wp, lp);
                return 0;
        }
    }
    if (m == WM_CHAR && wp == VK_RETURN) return 0;
    return DefSubclassProc(h, m, wp, lp);
}

bool MainWindow::Create(HINSTANCE hi, HistoryStore* store, TagStore* tags,
                        int width, int height) {
    hinst_ = hi;
    store_ = store;
    tags_  = tags;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &WndProc;
    wc.hInstance     = hi;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = kClassName;
    wc.hIcon         = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APP));
    wc.hIconSm       = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APP));
    RegisterClassExW(&wc);

    int W = std::max(420, width);
    int H = std::max(320, height);
    int sx = GetSystemMetrics(SM_CXSCREEN);
    int sy = GetSystemMetrics(SM_CYSCREEN);

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kClassName, L"CopyP",
        WS_POPUP | WS_BORDER,
        (sx - W) / 2, (sy - H) / 2, W, H,
        nullptr, nullptr, hi, this);
    if (!hwnd_) return false;

    {
        HDC sdc = GetDC(hwnd_);
        dpi_ = (UINT)GetDeviceCaps(sdc, LOGPIXELSY);
        ReleaseDC(hwnd_, sdc);
        if (!dpi_) dpi_ = 96;
    }

    font_text_ = MakeFont(15, FW_NORMAL, dpi_);
    font_dim_  = MakeFont(13, FW_NORMAL, dpi_);
    font_tab_  = MakeFont(14, FW_SEMIBOLD, dpi_);

    search_ = CreateWindowExW(
        0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        0, 0, 0, 0, hwnd_, (HMENU)(intptr_t)kSearchId, hi, nullptr);
    SendMessageW(search_, WM_SETFONT, (WPARAM)font_text_, TRUE);
    SetWindowSubclass(search_, &SearchProc, 1, (DWORD_PTR)this);
    SendMessageW(search_, EM_SETCUEBANNER, TRUE, (LPARAM)L"搜索剪贴板历史…");

    Layout();
    return true;
}

void MainWindow::Show(HWND prev_foreground) {
    prev_fg_ = prev_foreground;
    UpdateSnapshot();
    selected_ = 0;
    scroll_y_ = 0;
    SetWindowTextW(search_, L"");
    query_.clear();

    // Re-center on whichever monitor the cursor is currently on, so the popup
    // appears under the user's eyes on multi-monitor setups instead of always
    // landing on the primary display.
    POINT cursor;
    if (GetCursorPos(&cursor)) {
        HMONITOR mon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{ sizeof(mi) };
        if (mon && GetMonitorInfoW(mon, &mi)) {
            RECT cur; GetWindowRect(hwnd_, &cur);
            int W = cur.right - cur.left;
            int H = cur.bottom - cur.top;
            const RECT& wa = mi.rcWork;
            int x = wa.left + ((wa.right - wa.left) - W) / 2;
            int y = wa.top  + ((wa.bottom - wa.top) - H) / 2;
            SetWindowPos(hwnd_, nullptr, x, y, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(search_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::Hide() {
    ShowWindow(hwnd_, SW_HIDE);
}

void MainWindow::Resize(int width, int height) {
    if (!hwnd_) return;
    int W = std::max(420, width);
    int H = std::max(320, height);
    int sx = GetSystemMetrics(SM_CXSCREEN);
    int sy = GetSystemMetrics(SM_CYSCREEN);
    SetWindowPos(hwnd_, nullptr, (sx - W) / 2, (sy - H) / 2, W, H,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::Refresh() {
    if (!IsWindowVisible(hwnd_)) return;
    UpdateSnapshot();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::Layout() {
    RECT rc; GetClientRect(hwnd_, &rc);
    using namespace theme;
    rc_search_ = { rc.left, rc.top, rc.right, rc.top + kSearchHeight };
    rc_tabs_   = { rc.left, rc_search_.bottom, rc.right, rc_search_.bottom + kTabsHeight };
    rc_footer_ = { rc.left, rc.bottom - kFooterHeight, rc.right, rc.bottom };
    rc_list_   = { rc.left, rc_tabs_.bottom, rc.right, rc_footer_.top };

    int pad_y = (kSearchHeight - 26) / 2;
    MoveWindow(search_,
        rc_search_.left + 44, rc_search_.top + pad_y,
        rc_search_.right - rc_search_.left - 44 - 64,
        26,
        TRUE);
}

LRESULT MainWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
    using namespace theme;
    switch (msg) {
        case WM_SIZE:
            Layout();
            return 0;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            if (!dpi_) dpi_ = 96;
            if (font_text_) DeleteObject(font_text_);
            if (font_dim_)  DeleteObject(font_dim_);
            if (font_tab_)  DeleteObject(font_tab_);
            font_text_ = MakeFont(15, FW_NORMAL, dpi_);
            font_dim_  = MakeFont(13, FW_NORMAL, dpi_);
            font_tab_  = MakeFont(14, FW_SEMIBOLD, dpi_);
            SendMessageW(search_, WM_SETFONT, (WPARAM)font_text_, TRUE);
            const RECT* sr = (const RECT*)lp;
            SetWindowPos(hwnd_, nullptr, sr->left, sr->top,
                         sr->right - sr->left, sr->bottom - sr->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            Layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;  // we paint the whole client area

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);

            RECT rc; GetClientRect(hwnd_, &rc);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);

            Paint(mem);
            BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);

            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)wp;
            SetBkColor(dc, kBg);
            SetTextColor(dc, kText);
            static HBRUSH bg = nullptr;
            if (!bg) bg = CreateSolidBrush(kBg);
            return (LRESULT)bg;
        }

        case WM_COMMAND:
            if (LOWORD(wp) == kSearchId && HIWORD(wp) == EN_CHANGE) {
                int n = GetWindowTextLengthW(search_);
                std::wstring buf(n, L'\0');
                if (n) GetWindowTextW(search_, buf.data(), n + 1);
                query_ = buf;
                UpdateSnapshot();
                selected_ = 0;
                scroll_y_ = 0;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            switch (LOWORD(wp)) {
                case IDM_CTX_PASTE:
                    CommitSelected();
                    return 0;
                case IDM_CTX_DELETE:
                    if (!view_.empty() && cb_.on_remove)
                        cb_.on_remove(view_[selected_].id);
                    return 0;
                case IDM_CTX_NEW_TAG: {
                    // Create a new tag and immediately attach it to the row.
                    if (view_.empty() || !cb_.on_create_tag) return 0;
                    std::wstring name;
                    if (PromptText(hwnd_, hinst_, L"新建标签", name)) {
                        name = TrimWs(std::move(name));
                        if (!name.empty()) {
                            uint32_t id = cb_.on_create_tag(name);
                            if (id && cb_.on_assign_tag)
                                cb_.on_assign_tag(view_[selected_].id, id);
                        }
                    }
                    return 0;
                }
            }
            // Tag-toggle entries from the row context menu.
            if (LOWORD(wp) >= IDM_CTX_TAG_BASE && !view_.empty()) {
                uint32_t tag_id = (uint32_t)(LOWORD(wp) - IDM_CTX_TAG_BASE);
                const auto& it = view_[selected_];
                bool has = false;
                for (uint32_t t : it.tags) if (t == tag_id) { has = true; break; }
                if (has) {
                    if (cb_.on_unassign_tag) cb_.on_unassign_tag(it.id, tag_id);
                } else {
                    if (cb_.on_assign_tag)   cb_.on_assign_tag(it.id, tag_id);
                }
                return 0;
            }
            return 0;

        case WM_SYSKEYDOWN:
        case WM_KEYDOWN: {
            if (settings_) {
                if (MatchesShortcut(wp, settings_->tab_prev_mods, settings_->tab_prev_vk)) {
                    CycleFilter(-1); return 0;
                }
                if (MatchesShortcut(wp, settings_->tab_next_mods, settings_->tab_next_vk)) {
                    CycleFilter(+1); return 0;
                }
            } else if (msg == WM_SYSKEYDOWN) {
                if (wp == VK_LEFT)  { CycleFilter(-1); return 0; }
                if (wp == VK_RIGHT) { CycleFilter(+1); return 0; }
            }
            if (msg == WM_SYSKEYDOWN) break;
            if (wp == VK_ESCAPE) {
                Hide();
                return 0;
            }
            if (wp == VK_DOWN) {
                if (!view_.empty()) {
                    selected_ = std::min<int>(selected_ + 1, (int)view_.size() - 1);
                    EnsureSelectionVisible();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (wp == VK_UP) {
                if (!view_.empty()) {
                    selected_ = std::max(0, selected_ - 1);
                    EnsureSelectionVisible();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (wp == VK_RETURN) {
                CommitSelected();
                return 0;
            }
            if (wp == VK_DELETE && !view_.empty()) {
                if (cb_.on_remove) cb_.on_remove(view_[selected_].id);
                return 0;
            }
            break;
        }

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            ScrollBy(-delta / 120 * kRowHeight);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEMOVE: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            int row = HitTestRow(pt);
            if (row != hover_row_) { hover_row_ = row; InvalidateRect(hwnd_, nullptr, FALSE); }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            int tab = HitTestTab(pt);
            if (tab == kTabIdPlus) {
                PromptCreateTag();
                return 0;
            }
            if (tab >= 0) {
                active_tag_ = (uint32_t)tab;
                UpdateSnapshot();
                selected_ = 0; scroll_y_ = 0;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            int row = HitTestRow(pt);
            if (row >= 0) {
                selected_ = row;
                CommitSelected();
            }
            return 0;
        }

        case WM_RBUTTONDOWN: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            POINT screen = pt;
            ClientToScreen(hwnd_, &screen);

            int tab = HitTestTab(pt);
            if (tab > 0) {                       // user-tag tab → manage menu
                ShowTabContextMenu((uint32_t)tab, screen);
                return 0;
            }
            if (tab == kTabIdAll || tab == kTabIdPlus) return 0;

            int row = HitTestRow(pt);
            if (row < 0) return 0;
            selected_ = row;
            InvalidateRect(hwnd_, nullptr, FALSE);
            ShowRowContextMenu(row, screen);
            return 0;
        }

        case WM_ACTIVATEAPP:
            if (!wp) Hide();
            return 0;

        case WM_DESTROY:
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void MainWindow::Paint(HDC dc) {
    using namespace theme;
    RECT rc; GetClientRect(hwnd_, &rc);
    FillRect(dc, rc, kBg);

    // ---- Search bar ----------------------------------------------------------
    FillRect(dc, rc_search_, kBg);
    HFONT old = (HFONT)SelectObject(dc, font_text_);

    // Magnifier glyph on the left.
    RECT r_glyph{ rc_search_.left + 12, rc_search_.top, rc_search_.left + 40, rc_search_.bottom };
    DrawTextSimple(dc, r_glyph, L"⌕", kTextDim,
                   DT_SINGLELINE | DT_VCENTER | DT_CENTER);

    // Rounded ".*" regex toggle on the right.
    int btn_w = 44, btn_h = 28;
    RECT r_re{
        rc_search_.right - btn_w - 12,
        rc_search_.top + (rc_search_.bottom - rc_search_.top - btn_h) / 2,
        rc_search_.right - 12,
        rc_search_.top + (rc_search_.bottom - rc_search_.top - btn_h) / 2 + btn_h,
    };
    FillRoundRect(dc, r_re, 14, kBgAlt, kBorderSoft, true);
    DrawTextSimple(dc, r_re, L".*", kTextDim,
                   DT_SINGLELINE | DT_VCENTER | DT_CENTER);

    // Subtle separator under the search bar.
    StrokeRect(dc, { rc_search_.left, rc_search_.bottom - 1,
                     rc_search_.right, rc_search_.bottom }, kBorderSoft);

    PaintTabs(dc, rc_tabs_);
    PaintList(dc, rc_list_);
    PaintFooter(dc, rc_footer_);
    SelectObject(dc, old);
}

void MainWindow::PaintTabs(HDC dc, RECT area) {
    using namespace theme;
    FillRect(dc, area, kBg);
    HFONT old = (HFONT)SelectObject(dc, font_tab_);

    int pill_h = 30;
    int x = area.left + kPaddingX;
    int y = area.top + (area.bottom - area.top - pill_h) / 2;

    tab_hits_.clear();

    auto draw_pill = [&](const std::wstring& label, int id, bool selected,
                         COLORREF bg, COLORREF fg) {
        SIZE sz; GetTextExtentPoint32W(dc, label.c_str(), (int)label.size(), &sz);
        int pad = 14;
        int w = sz.cx + 2 * pad;
        RECT r{ x, y, x + w, y + pill_h };
        FillRoundRect(dc, r, kPillRadius, selected ? kAccent : bg);
        DrawTextSimple(dc, r, label, selected ? kAccentText : fg,
                       DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        tab_hits_.push_back({ r, id });
        x += w + 8;
    };

    draw_pill(L"全部", kTabIdAll, active_tag_ == 0, kAccentSoft, kAccent);

    if (tags_) {
        for (const auto& t : tags_->All()) {
            COLORREF bg = kAccentSoft;
            COLORREF fg = kAccent;
            COLORREF sel_bg = kAccent;
            COLORREF sel_fg = kAccentText;
            if (TagHasColor(t.color)) {
                COLORREF c = TagColorRef(t.color);
                sel_bg = c;
                sel_fg = ContrastText(c);
                bg     = Blend(c, RGB(255, 255, 255), 0.78);
                // Darken the tag color for foreground use so light hues stay
                // legible against the pale tinted background.
                fg     = Blend(c, RGB(0, 0, 0), 0.45);
            }
            bool on = active_tag_ == t.id;
            draw_pill(t.name, (int)t.id, on,
                      on ? sel_bg : bg,
                      on ? sel_fg : fg);
            // draw_pill picks selected vs unselected colors itself, so when a
            // user color is set we must override after the fact.
            if (on && TagHasColor(t.color)) {
                RECT& r = tab_hits_.back().r;
                FillRoundRect(dc, r, kPillRadius, sel_bg);
                DrawTextSimple(dc, r, t.name, sel_fg,
                               DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            }
        }
    }

    // "+" pill — keep the affordance for creating tags, styled to match.
    draw_pill(L"+", kTabIdPlus, false, kBgAlt, kTextDim);

    SelectObject(dc, old);
}

void MainWindow::RebuildLines() const {
    using namespace theme;
    lines_.clear();
    int y = 0;
    std::wstring last_label;
    uint64_t now = tm::NowMs();
    for (int i = 0; i < (int)view_.size(); ++i) {
        std::wstring label = tm::DayBucket(view_[i].timestamp, now);
        if (label != last_label) {
            lines_.push_back({ 0, y, kHeaderHeight, -1 });
            y += kHeaderHeight;
            last_label = label;
        }
        lines_.push_back({ 1, y, kRowHeight, i });
        y += kRowHeight;
    }
    lines_total_h_ = y;
}

void MainWindow::PaintList(HDC dc, RECT area) {
    using namespace theme;
    FillRect(dc, area, kBg);

    if (view_.empty()) {
        lines_.clear();
        lines_total_h_ = 0;
        HFONT old = (HFONT)SelectObject(dc, font_dim_);
        DrawTextSimple(dc, area, L"暂无内容", kTextDim,
                       DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        SelectObject(dc, old);
        return;
    }

    RebuildLines();

    HRGN clip = CreateRectRgn(area.left, area.top, area.right, area.bottom);
    SelectClipRgn(dc, clip);

    int view_h = area.bottom - area.top;
    uint64_t now = tm::NowMs();

    for (const auto& ln : lines_) {
        int y = area.top + ln.y - scroll_y_;
        if (y + ln.h <= area.top || y >= area.bottom) continue;

        if (ln.kind == 0) {
            // Date-group header.
            std::wstring label = tm::DayBucket(view_[ln.row_index >= 0 ? ln.row_index : 0].timestamp, now);
            // The header label corresponds to the first row that follows it.
            for (size_t k = 0; k < lines_.size(); ++k) {
                if (&lines_[k] == &ln) {
                    if (k + 1 < lines_.size() && lines_[k + 1].kind == 1) {
                        label = tm::DayBucket(view_[lines_[k + 1].row_index].timestamp, now);
                    }
                    break;
                }
            }
            RECT r{ area.left + kPaddingX, y, area.right - kPaddingX, y + ln.h };
            HFONT prev = (HFONT)SelectObject(dc, font_dim_);
            DrawTextSimple(dc, r, label, kTextMuted,
                           DT_SINGLELINE | DT_VCENTER | DT_LEFT);
            SelectObject(dc, prev);
            continue;
        }

        int i = ln.row_index;
        const auto& it = view_[i];
        RECT r{ area.left, y, area.right, y + ln.h };

        bool is_sel   = (i == selected_);
        bool is_hover = (i == hover_row_);
        if (is_sel || is_hover) {
            RECT r_pill{ r.left + 8, r.top + 4, r.right - 8, r.bottom - 4 };
            FillRoundRect(dc, r_pill, 12,
                          is_sel ? kSelection : kHover);
        }

        // App "icon" placeholder (colored square with first letter).
        int icon_sz = 28;
        RECT ricon{
            r.left + kPaddingX,
            r.top + (ln.h - icon_sz) / 2,
            r.left + kPaddingX + icon_sz,
            r.top + (ln.h - icon_sz) / 2 + icon_sz,
        };
        FillRoundRect(dc, ricon, 6, kAccentSoft);
        if (!it.source_app.empty()) {
            HFONT prev = (HFONT)SelectObject(dc, font_dim_);
            std::wstring l(1, (wchar_t)towupper(it.source_app[0]));
            DrawTextSimple(dc, ricon, l, kAccent,
                           DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            SelectObject(dc, prev);
        }

        // Image rows: thumbnail next to the icon.
        RECT rthumb{};
        bool has_thumb = false;
        if (it.kind == ClipKind::Image) {
            const int tw = 64, th = ln.h - 12;
            rthumb = { ricon.right + 10, r.top + 6, ricon.right + 10 + tw, r.top + 6 + th };
            FillRoundRect(dc, rthumb, 4, kBgAlt, kBorderSoft, true);
            if (HBITMAP hbm = GetThumbnail(it, tw - 2, th - 2)) {
                BITMAP bm{}; GetObject(hbm, sizeof(bm), &bm);
                int dw = bm.bmWidth, dh = bm.bmHeight;
                int dx = rthumb.left + (tw - dw) / 2;
                int dy = rthumb.top  + (th - dh) / 2;
                HDC mdc = CreateCompatibleDC(dc);
                HGDIOBJ oldb = SelectObject(mdc, hbm);
                BitBlt(dc, dx, dy, dw, dh, mdc, 0, 0, SRCCOPY);
                SelectObject(mdc, oldb);
                DeleteDC(mdc);
            }
            has_thumb = true;
        }

        // Tag chips measurement.
        struct ChipInfo { std::wstring text; COLORREF color; int w; };
        std::vector<ChipInfo> chips;
        if (!it.tags.empty() && tags_) {
            auto all = tags_->All();
            for (uint32_t tid : it.tags) {
                for (const auto& t : all) {
                    if (t.id == tid) {
                        COLORREF c = TagHasColor(t.color) ? TagColorRef(t.color) : kAccent;
                        chips.push_back({ t.name, c, 0 });
                        break;
                    }
                }
            }
        }
        const int kChipPadX = 8, kChipGap = 6, kChipInset = 14, kChipMargin = 16;
        int chips_total_w = 0;
        if (!chips.empty()) {
            HFONT prev = (HFONT)SelectObject(dc, font_dim_);
            for (auto& ch : chips) {
                SIZE sz{};
                GetTextExtentPoint32W(dc, ch.text.c_str(), (int)ch.text.size(), &sz);
                ch.w = sz.cx + 2 * kChipPadX;
                chips_total_w += ch.w;
            }
            chips_total_w += (int)(chips.size() - 1) * kChipGap;
            SelectObject(dc, prev);
        }

        // Right-edge reserved for time, plus action glyphs when row is active.
        bool show_actions = (is_sel || is_hover);
        int  actions_w    = show_actions ? 64 : 0;
        int  time_w       = 56;
        int  right_pad    = 16;
        int  time_left    = r.right - right_pad - actions_w - time_w;

        int text_left   = (has_thumb ? rthumb.right : ricon.right) + 14;
        int chips_right = time_left - 8;
        int chips_left  = chips_right - chips_total_w;
        int min_text_w  = std::max(80, (chips_right - text_left) / 2);
        if (chips_total_w > 0 && chips_left < text_left + min_text_w) {
            chips_left = text_left + min_text_w;
        }
        int text_right = chips_total_w > 0 ? chips_left - kChipMargin : chips_right;

        // Preview text.
        RECT rtext{ text_left, r.top, text_right, r.bottom };
        HFONT oldf = (HFONT)SelectObject(dc, font_text_);
        std::wstring shown = it.preview;
        if (shown.size() > 200) shown.resize(200);
        DrawTextSimple(dc, rtext, shown, kText,
                       DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);

        // Tag chips.
        if (!chips.empty()) {
            SelectObject(dc, font_dim_);
            int cx = chips_left;
            for (const auto& ch : chips) {
                if (cx >= chips_right) break;
                int cw = std::min<int>(ch.w, chips_right - cx);
                RECT rch{ cx, r.top + kChipInset, cx + cw, r.bottom - kChipInset };
                COLORREF bg_chip = Blend(ch.color, RGB(255, 255, 255), 0.82);
                FillRoundRect(dc, rch, (rch.bottom - rch.top) / 2, bg_chip);
                COLORREF fg_chip = Blend(ch.color, RGB(0, 0, 0), 0.45);
                DrawTextSimple(dc, rch, ch.text, fg_chip,
                               DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
                cx += cw + kChipGap;
            }
            SelectObject(dc, font_text_);
        }

        // Time at right.
        SelectObject(dc, font_dim_);
        RECT rtime{ time_left, r.top, time_left + time_w, r.bottom };
        DrawTextSimple(dc, rtime, tm::Relative(it.timestamp, now), kTextDim,
                       DT_SINGLELINE | DT_VCENTER | DT_RIGHT);

        // Hover/selected: star + delete glyphs as visual affordance.
        if (show_actions) {
            int gx = r.right - right_pad - actions_w;
            RECT r_star{ gx, r.top, gx + 28, r.bottom };
            DrawTextSimple(dc, r_star, L"☆", kTextMuted,
                           DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            RECT r_x{ gx + 32, r.top, gx + 60, r.bottom };
            DrawTextSimple(dc, r_x, L"✕", kDanger,
                           DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        }
        SelectObject(dc, oldf);
    }
    SelectClipRgn(dc, nullptr);
    DeleteObject(clip);
}

void MainWindow::PaintFooter(HDC dc, RECT area) {
    using namespace theme;
    FillRect(dc, area, kBg);
    StrokeRect(dc, { area.left, area.top, area.right, area.top + 1 }, kBorderSoft);

    HFONT old = (HFONT)SelectObject(dc, font_dim_);

    // Right-side icon glyphs (decorative — match the design from the mockup).
    const wchar_t* icons[] = { L"?", L"⏸", L"⌗", L"⛶", L"⚙" };
    int icon_w = 28;
    int gx = area.right - kPaddingX - (int)(sizeof(icons) / sizeof(icons[0])) * icon_w;
    for (const wchar_t* g : icons) {
        RECT ri{ gx, area.top, gx + icon_w, area.bottom };
        DrawTextSimple(dc, ri, g, kTextDim,
                       DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        gx += icon_w;
    }

    RECT r{ area.left + kPaddingX, area.top,
            area.right - kPaddingX - (int)(sizeof(icons) / sizeof(icons[0])) * icon_w - 8,
            area.bottom };
    DrawTextSimple(dc, r,
        L"Enter 粘贴 · ↑↓ 选择 · Alt+←→ 切换标签 · 右键菜单 · Del 删除 · Esc 关闭",
        kTextDim, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
    SelectObject(dc, old);
}

void MainWindow::UpdateSnapshot() {
    if (!store_) { view_.clear(); return; }
    view_ = store_->Snapshot(active_tag_, query_);
}

int MainWindow::HitTestRow(POINT pt) const {
    if (!PtInRect(&rc_list_, pt)) return -1;
    int local_y = pt.y - rc_list_.top + scroll_y_;
    for (const auto& ln : lines_) {
        if (ln.kind != 1) continue;
        if (local_y >= ln.y && local_y < ln.y + ln.h) return ln.row_index;
    }
    return -1;
}

int MainWindow::HitTestTab(POINT pt) const {
    if (!PtInRect(&rc_tabs_, pt)) return -1;
    for (const auto& t : tab_hits_) {
        if (PtInRect(&t.r, pt)) return t.id;
    }
    return -1;
}

void MainWindow::ScrollBy(int delta) {
    int total = lines_total_h_;
    int max_scroll = std::max(0, total - (int)(rc_list_.bottom - rc_list_.top));
    scroll_y_ = std::clamp(scroll_y_ + delta, 0, max_scroll);
}

void MainWindow::EnsureSelectionVisible() {
    int top = -1, h = theme::kRowHeight;
    for (const auto& ln : lines_) {
        if (ln.kind == 1 && ln.row_index == selected_) {
            top = ln.y;
            h   = ln.h;
            break;
        }
    }
    if (top < 0) return;
    int view_h = rc_list_.bottom - rc_list_.top;
    if (top < scroll_y_)                    scroll_y_ = top;
    else if (top + h > scroll_y_ + view_h)  scroll_y_ = top + h - view_h;
}

void MainWindow::CommitSelected() {
    if (view_.empty()) return;
    if (selected_ < 0 || selected_ >= (int)view_.size()) return;
    auto item = view_[selected_];
    ShowWindow(hwnd_, SW_HIDE);
    if (cb_.on_paste) cb_.on_paste(item);
}

void MainWindow::CycleFilter(int dir) {
    // Cycle order: 0 (All) → tag1 → tag2 → … → wrap.
    std::vector<uint32_t> ids = { 0 };
    if (tags_) for (const auto& t : tags_->All()) ids.push_back(t.id);
    int n = (int)ids.size();
    int cur = 0;
    for (int i = 0; i < n; ++i) if (ids[i] == active_tag_) { cur = i; break; }
    cur = (cur + dir + n) % n;
    active_tag_ = ids[cur];
    UpdateSnapshot();
    selected_ = 0; scroll_y_ = 0;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::ShowRowContextMenu(int row, POINT screen_pt) {
    if (row < 0 || row >= (int)view_.size()) return;
    const auto& it = view_[row];

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_CTX_PASTE, L"粘贴");

    HMENU tag_menu = CreatePopupMenu();
    if (tags_) {
        for (const auto& t : tags_->All()) {
            bool on = false;
            for (uint32_t tid : it.tags) if (tid == t.id) { on = true; break; }
            AppendMenuW(tag_menu, MF_STRING | (on ? MF_CHECKED : 0),
                        IDM_CTX_TAG_BASE + t.id, t.name.c_str());
        }
        if (!tags_->All().empty()) AppendMenuW(tag_menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(tag_menu, MF_STRING, IDM_CTX_NEW_TAG, L"新建标签…");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)tag_menu, L"标签");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_CTX_DELETE, L"删除");

    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, screen_pt.x, screen_pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    SetFocus(search_);
}

void MainWindow::ShowTabContextMenu(uint32_t tag_id, POINT screen_pt) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_TAB_RENAME,    L"重命名…");
    AppendMenuW(menu, MF_STRING, IDM_TAB_COLOR,     L"设置颜色…");
    bool has_color = false;
    if (tags_) {
        Tag t{};
        if (tags_->Get(tag_id, t)) has_color = TagHasColor(t.color);
    }
    AppendMenuW(menu, MF_STRING | (has_color ? 0 : MF_GRAYED),
                IDM_TAB_COLOR_OFF, L"清除颜色");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TAB_DELETE, L"删除标签");
    SetForegroundWindow(hwnd_);
    UINT cmd = (UINT)TrackPopupMenu(menu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
        screen_pt.x, screen_pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (cmd == IDM_TAB_RENAME)         PromptRenameTag(tag_id);
    else if (cmd == IDM_TAB_DELETE)    ConfirmDeleteTag(tag_id);
    else if (cmd == IDM_TAB_COLOR)     PromptTagColor(tag_id);
    else if (cmd == IDM_TAB_COLOR_OFF) {
        if (cb_.on_set_tag_color) cb_.on_set_tag_color(tag_id, 0);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    SetFocus(search_);
}

void MainWindow::PromptCreateTag() {
    if (!cb_.on_create_tag) return;
    std::wstring name;
    if (!PromptText(hwnd_, hinst_, L"新建标签", name)) return;
    name = TrimWs(std::move(name));
    if (name.empty()) return;
    uint32_t id = cb_.on_create_tag(name);
    if (id) {
        active_tag_ = id;
        UpdateSnapshot();
        selected_ = 0; scroll_y_ = 0;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::PromptRenameTag(uint32_t tag_id) {
    if (!cb_.on_rename_tag || !tags_) return;
    Tag t{};
    if (!tags_->Get(tag_id, t)) return;
    std::wstring name = t.name;
    if (!PromptText(hwnd_, hinst_, L"重命名标签", name)) return;
    name = TrimWs(std::move(name));
    if (name.empty()) return;
    cb_.on_rename_tag(tag_id, name);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::ConfirmDeleteTag(uint32_t tag_id) {
    if (!cb_.on_delete_tag || !tags_) return;
    Tag t{};
    if (!tags_->Get(tag_id, t)) return;
    std::wstring msg = L"确定删除标签「" + t.name + L"」？\n（条目本身不会被删除）";
    if (MessageBoxW(hwnd_, msg.c_str(), L"CopyP",
                    MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    cb_.on_delete_tag(tag_id);
    if (active_tag_ == tag_id) active_tag_ = 0;
    UpdateSnapshot();
    selected_ = 0; scroll_y_ = 0;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::PromptTagColor(uint32_t tag_id) {
    if (!cb_.on_set_tag_color || !tags_) return;
    Tag t{};
    if (!tags_->Get(tag_id, t)) return;

    // Persist a per-window custom color palette so repeated picks remember
    // the user's recent choices for the duration of the process.
    static COLORREF custom[16] = {
        RGB(0xE0, 0x55, 0x55), RGB(0xE0, 0x8E, 0x55), RGB(0xC7, 0x9A, 0x2B),
        RGB(0x6F, 0xB0, 0x4E), RGB(0x4F, 0x6B, 0xAA), RGB(0x7A, 0x5C, 0xC0),
        RGB(0xC9, 0x59, 0x9F), RGB(0x4D, 0xA1, 0xA9),
        RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF),
        RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF),
        RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF),
    };

    CHOOSECOLORW cc{};
    cc.lStructSize  = sizeof(cc);
    cc.hwndOwner    = hwnd_;
    cc.lpCustColors = custom;
    cc.rgbResult    = TagHasColor(t.color) ? TagColorRef(t.color) : theme::kAccent;
    cc.Flags        = CC_FULLOPEN | CC_RGBINIT | CC_ANYCOLOR;
    if (!ChooseColorW(&cc)) return;

    uint32_t encoded = kTagColorSet
                     | ((uint32_t)GetRValue(cc.rgbResult) << 16)
                     | ((uint32_t)GetGValue(cc.rgbResult) << 8)
                     | ((uint32_t)GetBValue(cc.rgbResult));
    cb_.on_set_tag_color(tag_id, encoded);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool MainWindow::MatchesShortcut(WPARAM vk, UINT mods, UINT target_vk) const {
    if ((UINT)vk != target_vk) return false;
    bool alt   = (GetKeyState(VK_MENU)    & 0x8000) != 0;
    bool ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;
    bool win   = ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) != 0;
    bool need_alt   = (mods & MOD_ALT)     != 0;
    bool need_ctrl  = (mods & MOD_CONTROL) != 0;
    bool need_shift = (mods & MOD_SHIFT)   != 0;
    bool need_win   = (mods & MOD_WIN)     != 0;
    return alt == need_alt && ctrl == need_ctrl
        && shift == need_shift && win == need_win;
}

HBITMAP MainWindow::GetThumbnail(const ClipItem& it, int max_w, int max_h) {
    if (it.payload.size() < sizeof(BITMAPINFOHEADER)) return nullptr;
    for (auto& kv : thumb_cache_) if (kv.first == it.id) return kv.second;

    const auto* bih = reinterpret_cast<const BITMAPINFOHEADER*>(it.payload.data());
    int sw = (int)bih->biWidth;
    int sh = (int)std::abs(bih->biHeight);
    if (sw <= 0 || sh <= 0) return nullptr;

    size_t off = bih->biSize;
    if (bih->biCompression == BI_BITFIELDS) off += 3 * sizeof(DWORD);
    if (bih->biBitCount <= 8) {
        DWORD nclr = bih->biClrUsed ? bih->biClrUsed : (1u << bih->biBitCount);
        off += nclr * sizeof(RGBQUAD);
    }
    if (off >= it.payload.size()) return nullptr;
    const void* bits = it.payload.data() + off;

    double scale = std::min((double)max_w / sw, (double)max_h / sh);
    if (scale > 1.0) scale = 1.0;
    int dw = std::max(1, (int)(sw * scale));
    int dh = std::max(1, (int)(sh * scale));

    HDC screen = GetDC(nullptr);
    HBITMAP hbm = CreateCompatibleBitmap(screen, dw, dh);
    HDC mdc = CreateCompatibleDC(screen);
    HGDIOBJ oldb = SelectObject(mdc, hbm);
    SetStretchBltMode(mdc, HALFTONE);
    SetBrushOrgEx(mdc, 0, 0, nullptr);
    StretchDIBits(mdc, 0, 0, dw, dh, 0, 0, sw, sh,
                  bits, reinterpret_cast<const BITMAPINFO*>(bih),
                  DIB_RGB_COLORS, SRCCOPY);
    SelectObject(mdc, oldb);
    DeleteDC(mdc);
    ReleaseDC(nullptr, screen);

    thumb_cache_.emplace_back(it.id, hbm);
    EvictThumbnails();
    return hbm;
}

void MainWindow::EvictThumbnails() {
    while ((int)thumb_cache_.size() > kThumbCacheMax) {
        if (thumb_cache_.front().second) DeleteObject(thumb_cache_.front().second);
        thumb_cache_.erase(thumb_cache_.begin());
    }
}

}  // namespace copyp
