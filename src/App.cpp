#include "App.h"

#include "util/Utf.h"
#include "../res/resource.h"

#include <commctrl.h>
#include <shellapi.h>

namespace copyp {

namespace {

constexpr UINT WM_APP_TRAY    = WM_APP + 2;
constexpr UINT TRAY_UID       = 0x4350;
constexpr UINT IDM_TRAY_SHOW  = 4001;
constexpr UINT IDM_TRAY_SETTINGS = 4002;
constexpr UINT IDM_TRAY_EXIT  = 4003;

std::wstring MakePreview(std::string_view text_utf8) {
    auto w = utf::ToUtf16(text_utf8);
    // Collapse whitespace runs to a single space for a tidy single-line preview.
    std::wstring out; out.reserve(std::min<size_t>(w.size(), 220));
    bool in_ws = false;
    for (wchar_t c : w) {
        if (c == L'\r' || c == L'\n' || c == L'\t' || c == L' ') {
            if (!in_ws && !out.empty()) out.push_back(L' ');
            in_ws = true;
        } else {
            out.push_back(c);
            in_ws = false;
        }
        if (out.size() >= 200) break;
    }
    while (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

}  // namespace

App::App(HINSTANCE hi)
    : hinst_(hi),
      store_(&settings_),
      paster_(&monitor_) {
    ResolvePaths(settings_);
    LoadSettings(settings_);
    // Reconcile autostart-bit with actual registry state in case the user
    // manually toggled it via Task Manager / msconfig between sessions.
    settings_.autostart = IsAutostartEnabled() ? 1 : 0;
    tags_.Load(settings_.tags_path);
    store_.Load();
}

App::~App() {
    RemoveTrayIcon();
}

bool App::Run() {
    if (!window_.Create(hinst_, &store_, &tags_,
                        (int)settings_.window_width,
                        (int)settings_.window_height)) return false;
    window_.SetSettings(&settings_);

    MainWindow::Callbacks cb;
    cb.on_paste        = [this](const ClipItem& it) { OnPaste(it); };
    cb.on_remove       = [this](uint64_t id) { store_.Remove(id); };
    cb.on_open_settings = [this] {
        settings_ui_.Open(window_.Hwnd(), &settings_,
            [this](const Settings& s) { OnSettingsApplied(s); });
    };
    cb.on_create_tag = [this](const std::wstring& name) -> uint32_t {
        return tags_.Add(name);
    };
    cb.on_rename_tag = [this](uint32_t id, const std::wstring& name) {
        tags_.Rename(id, name);
    };
    cb.on_delete_tag = [this](uint32_t id) {
        tags_.Remove(id);
        store_.RemoveTagFromAll(id);
    };
    cb.on_assign_tag   = [this](uint64_t item_id, uint32_t tag_id) {
        store_.AssignTag(item_id, tag_id);
    };
    cb.on_unassign_tag = [this](uint64_t item_id, uint32_t tag_id) {
        store_.UnassignTag(item_id, tag_id);
    };
    cb.on_set_tag_color = [this](uint32_t tag_id, uint32_t color) {
        tags_.SetColor(tag_id, color);
    };
    window_.SetCallbacks(std::move(cb));

    store_.SetOnChange([this] {
        // Marshal back to the UI thread by posting a refresh request.
        PostMessageW(window_.Hwnd(), WM_APP + 1, 0, 0);
    });

    monitor_.Attach(window_.Hwnd(),
        [this](const ClipboardMonitor::Snapshot& s) { OnClipboardChange(s); });
    if (!hotkey_.Register(window_.Hwnd(), settings_.hotkey_mods, settings_.hotkey_vk)) {
        // Primary combo is taken by another app — try Alt+Shift+V as fallback,
        // then surface whichever ended up live so the user isn't left guessing.
        UINT fallback_mods = MOD_ALT | MOD_SHIFT;
        UINT fallback_vk   = 0x56;  // 'V'
        bool ok = hotkey_.Register(window_.Hwnd(), fallback_mods, fallback_vk);
        if (ok) {
            settings_.hotkey_mods = fallback_mods;
            settings_.hotkey_vk   = fallback_vk;
        }
        wchar_t msg[256];
        swprintf_s(msg,
            ok ? L"热键 Alt+V 被占用，已改为 Alt+Shift+V。可在 config.ini 修改。"
               : L"热键注册失败：Alt+V 与 Alt+Shift+V 都被占用。请通过托盘菜单打开。",
            0);
        MessageBoxW(window_.Hwnd(), msg, L"CopyP", MB_OK | MB_ICONWARNING);
    }

    InstallTrayIcon();

    // Custom subclass-like hooks: we rely on the MainWindow's WndProc handling
    // WM_HOTKEY/WM_CLIPBOARDUPDATE/WM_APP. Wire them via SetWindowLongPtr.
    SetWindowLongPtrW(window_.Hwnd(), GWLP_USERDATA, (LONG_PTR)&window_);

    // Subclass the main window so we can intercept these system messages
    // without bloating MainWindow with app-orchestration concerns.
    SetWindowSubclass(window_.Hwnd(),
        [](HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) -> LRESULT {
            auto* self = reinterpret_cast<App*>(ref);
            if (m == WM_CLIPBOARDUPDATE) {
                self->monitor_.OnClipboardUpdate();
                return 0;
            }
            if (m == WM_HOTKEY && (int)wp == HotkeyManager::kHotkeyId) {
                self->OnHotkey();
                return 0;
            }
            if (m == WM_APP + 1) {
                self->window_.Refresh();
                return 0;
            }
            if (m == WM_APP_TRAY) {
                if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK) {
                    self->OnHotkey();
                } else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) {
                    self->ShowTrayMenu();
                }
                return 0;
            }
            if (m == WM_COMMAND) {
                switch (LOWORD(wp)) {
                    case IDM_TRAY_SHOW:
                        self->OnHotkey();
                        return 0;
                    case IDM_TRAY_SETTINGS:
                        self->settings_ui_.Open(self->window_.Hwnd(), &self->settings_,
                            [self](const Settings& s) { self->OnSettingsApplied(s); });
                        return 0;
                    case IDM_TRAY_EXIT:
                        PostQuitMessage(0);
                        return 0;
                }
            }
            if (m == WM_CLOSE) {
                // Background-resident app: closing the window only hides it.
                self->window_.Hide();
                return 0;
            }
            return DefSubclassProc(h, m, wp, lp);
        }, 42, (DWORD_PTR)this);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    SaveSettings(settings_);
    return true;
}

void App::OnClipboardChange(const ClipboardMonitor::Snapshot& s) {
    if (!s.valid) return;
    if (s.kind == ClipboardMonitor::Snapshot::Kind::Text) {
        auto preview = MakePreview(s.text_utf8);
        if (preview.empty()) return;
        store_.Add(ClipKind::Text, s.text_utf8, std::move(preview), s.source_app);
    } else if (s.kind == ClipboardMonitor::Snapshot::Kind::Image) {
        wchar_t buf[64];
        swprintf_s(buf, L"[图片 %d×%d]", s.image_w, s.image_h);
        store_.Add(ClipKind::Image, s.image_dib, buf, s.source_app);
    }
}

void App::OnHotkey() {
    prev_foreground_ = GetForegroundWindow();
    prev_focus_      = nullptr;
    if (prev_foreground_ == window_.Hwnd()) prev_foreground_ = nullptr;
    if (prev_foreground_) {
        // Capture the actual focused descendant (e.g. Explorer's address-bar
        // Edit), not just the top-level. GetGUIThreadInfo's hwndFocus is only
        // reliable when our thread is attached to the target's input queue —
        // without the attach it commonly returns NULL across processes.
        DWORD me  = GetCurrentThreadId();
        DWORD tid = GetWindowThreadProcessId(prev_foreground_, nullptr);
        bool attached = (tid && tid != me) && AttachThreadInput(me, tid, TRUE) != 0;
        GUITHREADINFO gti{ sizeof(gti) };
        if (tid && GetGUIThreadInfo(tid, &gti)) {
            prev_focus_ = gti.hwndFocus ? gti.hwndFocus : gti.hwndCaret;
        }
        if (!prev_focus_) prev_focus_ = GetFocus();  // last-resort fallback
        if (attached) AttachThreadInput(me, tid, FALSE);
    }
    if (IsWindowVisible(window_.Hwnd())) {
        window_.Hide();
    } else {
        window_.Show(prev_foreground_);
    }
}

void App::OnPaste(const ClipItem& it) {
    if (it.kind == ClipKind::Text) {
        auto wtext = utf::ToUtf16(it.payload);
        paster_.SetClipboardText(wtext);
    } else if (it.kind == ClipKind::Image) {
        paster_.SetClipboardImage(it.payload);
    } else {
        return;
    }
    if (settings_.paste_mode == PasteMode::AutoPaste && prev_foreground_) {
        paster_.PasteInto(prev_foreground_, prev_focus_);
    }
}

void App::OnSettingsApplied(const Settings& /*s*/) {
    // Settings struct is the live one; just react to the changes.
    hotkey_.Unregister();
    hotkey_.Register(window_.Hwnd(), settings_.hotkey_mods, settings_.hotkey_vk);
    window_.Resize((int)settings_.window_width, (int)settings_.window_height);
    ApplyAutostart(settings_.autostart != 0);
    SaveSettings(settings_);
}

void App::InstallTrayIcon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize           = sizeof(nid);
    nid.hWnd             = window_.Hwnd();
    nid.uID              = TRAY_UID;
    nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon            = LoadIconW(hinst_, MAKEINTRESOURCEW(IDI_APP));
    if (!nid.hIcon) {
        nid.hIcon = (HICON)LoadImageW(nullptr, IDI_APPLICATION,
                                      IMAGE_ICON, 0, 0, LR_SHARED | LR_DEFAULTSIZE);
    }
    wcscpy_s(nid.szTip, L"CopyP — 剪贴板历史");
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        tray_installed_ = true;
    }
}

void App::RemoveTrayIcon() {
    if (!tray_installed_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd   = window_.Hwnd();
    nid.uID    = TRAY_UID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    tray_installed_ = false;
}

void App::ShowTrayMenu() {
    POINT pt; GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_TRAY_SHOW,     L"显示历史 (热键)");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_SETTINGS, L"设置…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT,     L"退出");
    SetForegroundWindow(window_.Hwnd());  // required so the menu dismisses correctly
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN,
                   pt.x, pt.y, 0, window_.Hwnd(), nullptr);
    DestroyMenu(menu);
}

}  // namespace copyp
