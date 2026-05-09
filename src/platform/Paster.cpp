#include "Paster.h"
#include "ClipboardMonitor.h"

#include <cstdio>
#include <string>

namespace copyp {

bool Paster::SetClipboardText(std::wstring_view text) {
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!h) { CloseClipboard(); return false; }
    auto* p = (wchar_t*)GlobalLock(h);
    if (!p) { GlobalFree(h); CloseClipboard(); return false; }
    memcpy(p, text.data(), text.size() * sizeof(wchar_t));
    p[text.size()] = L'\0';
    GlobalUnlock(h);

    if (mon_) mon_->SetSuppressed(true);
    SetClipboardData(CF_UNICODETEXT, h);
    CloseClipboard();
    if (mon_) mon_->SetSuppressed(false);
    return true;
}

bool Paster::SetClipboardImage(const std::string& dib_bytes) {
    if (dib_bytes.size() < sizeof(BITMAPINFOHEADER)) return false;
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, dib_bytes.size());
    if (!h) { CloseClipboard(); return false; }
    void* p = GlobalLock(h);
    if (!p) { GlobalFree(h); CloseClipboard(); return false; }
    memcpy(p, dib_bytes.data(), dib_bytes.size());
    GlobalUnlock(h);

    if (mon_) mon_->SetSuppressed(true);
    SetClipboardData(CF_DIB, h);
    CloseClipboard();
    if (mon_) mon_->SetSuppressed(false);
    return true;
}

void Paster::PasteInto(HWND target, HWND focus_child) {
    if (!target || !IsWindow(target)) return;

    HWND fc = (focus_child && IsWindow(focus_child)) ? focus_child : target;

    // Explorer's address bar is a ComboBoxEx32 wrapping an inner Edit; depending
    // on how Windows reports focus we may have caught the wrapper rather than
    // the leaf. WM_PASTE only works on the leaf Edit, so descend if needed.
    auto class_of = [](HWND h) {
        wchar_t buf[64] = {};
        GetClassNameW(h, buf, 64);
        return std::wstring(buf);
    };
    auto title_of = [](HWND h) {
        wchar_t buf[128] = {};
        GetWindowTextW(h, buf, 128);
        return std::wstring(buf);
    };
    {
        std::wstring cls = class_of(fc);
        if (cls == L"ComboBoxEx32" || cls == L"ComboBox") {
            if (HWND edit = FindWindowExW(fc, nullptr, L"Edit", nullptr)) {
                fc = edit;
            }
        }
    }
    std::wstring fc_cls = class_of(fc);
    bool is_edit = (fc_cls == L"Edit") ||
                   (fc_cls.find(L"RichEdit") != std::wstring::npos) ||
                   (fc_cls.find(L"RICHEDIT") != std::wstring::npos);

    // One-shot debug trace so we can diagnose paste failures without rebuilds.
    // Writes copyp_paste.log next to the running .exe; safe to leave on while
    // iterating, easy to grep.
    auto log_open = []() -> FILE* {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (wchar_t* slash = wcsrchr(exe, L'\\')) slash[1] = 0;
        wcscat_s(exe, L"copyp_paste.log");
        return _wfopen(exe, L"a, ccs=UTF-8");
    };
    if (FILE* lf = log_open()) {
        std::wstring t_cls = class_of(target), t_title = title_of(target);
        std::wstring f_title = title_of(fc);
        fwprintf(lf, L"--- PasteInto ---\n"
                     L"target=%p cls=[%ls] title=[%ls]\n"
                     L"focus =%p cls=[%ls] title=[%ls] is_edit=%d\n",
                 (void*)target, t_cls.c_str(), t_title.c_str(),
                 (void*)fc, fc_cls.c_str(), f_title.c_str(), is_edit ? 1 : 0);
        fclose(lf);
    }

    // Step 1: restore foreground and focus to the target. AttachThreadInput
    // bypasses the foreground-lock and lets cross-thread SetFocus take effect.
    DWORD me  = GetCurrentThreadId();
    DWORD his = GetWindowThreadProcessId(target, nullptr);
    bool attached = (his && his != me) && AttachThreadInput(me, his, TRUE) != 0;
    AllowSetForegroundWindow(ASFW_ANY);
    SetForegroundWindow(target);
    BringWindowToTop(target);
    SetFocus(fc);
    if (attached) AttachThreadInput(me, his, FALSE);

    // Step 2 (Edit controls): WM_PASTE is synchronous, doesn't race against
    // activation, and lands precisely in the resolved Edit. This is the path
    // for File Explorer's address bar, regular Edits, and RichEdit.
    if (is_edit) {
        LRESULT pr = SendMessageW(fc, WM_PASTE, 0, 0);
        if (FILE* lf = log_open()) {
            fwprintf(lf, L"WM_PASTE result=%lld\n\n", (long long)pr);
            fclose(lf);
        }
        return;
    }

    // Step 2 (everything else): wait until the target really is foreground, then
    // synthesize Ctrl+V at the OS level. Polling here is cheaper than guessing
    // a fixed Sleep that's either too short (paste lost) or too long (laggy).
    int waited = 0;
    for (int i = 0; i < 30; ++i) {
        if (GetForegroundWindow() == target) break;
        Sleep(10);
        waited += 10;
    }
    Sleep(20);
    if (FILE* lf = log_open()) {
        HWND fg = GetForegroundWindow();
        fwprintf(lf, L"SendInput Ctrl+V; waited=%dms fg=%p (==target=%d)\n\n",
                 waited, (void*)fg, fg == target ? 1 : 0);
        fclose(lf);
    }

    INPUT in[4] = {};
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_CONTROL;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = 'V';
    in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = 'V';        in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = VK_CONTROL; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, in, sizeof(INPUT));
}

}  // namespace copyp
