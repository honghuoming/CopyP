#include "ClipboardMonitor.h"

#include "../util/Utf.h"

#include <cstdint>
#include <cstdlib>
#include <psapi.h>
#include <shlwapi.h>

namespace copyp {

namespace {

std::wstring ForegroundExeName() {
    HWND fg = GetForegroundWindow();
    if (!fg) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid) return {};
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return {};
    wchar_t buf[MAX_PATH] = {};
    DWORD len = MAX_PATH;
    std::wstring out;
    if (QueryFullProcessImageNameW(h, 0, buf, &len)) {
        out = PathFindFileNameW(buf);
    }
    CloseHandle(h);
    return out;
}

std::string ReadClipboardText() {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return {};
    if (!OpenClipboard(nullptr)) return {};
    std::string out;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        auto* p = (const wchar_t*)GlobalLock(h);
        if (p) {
            out = utf::ToUtf8(p);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

// Reads CF_DIB. CF_DIB on the clipboard is BITMAPINFOHEADER + (color table) + pixel bytes
// (no BITMAPFILEHEADER). We store those bytes verbatim and report W/H from the header.
bool ReadClipboardDib(std::string& out, int& w, int& h) {
    if (!IsClipboardFormatAvailable(CF_DIB)) return false;
    if (!OpenClipboard(nullptr)) return false;
    bool ok = false;
    if (HANDLE hg = GetClipboardData(CF_DIB)) {
        auto* p = (const uint8_t*)GlobalLock(hg);
        SIZE_T sz = p ? GlobalSize(hg) : 0;
        if (p && sz >= sizeof(BITMAPINFOHEADER)) {
            const auto* bih = reinterpret_cast<const BITMAPINFOHEADER*>(p);
            w = (int)bih->biWidth;
            h = (int)std::abs(bih->biHeight);
            out.assign(reinterpret_cast<const char*>(p), sz);
            ok = true;
        }
        if (p) GlobalUnlock(hg);
    }
    CloseClipboard();
    return ok;
}

}  // namespace

ClipboardMonitor::~ClipboardMonitor() { Detach(); }

bool ClipboardMonitor::Attach(HWND hwnd, Callback cb) {
    host_ = hwnd;
    cb_   = std::move(cb);
    return AddClipboardFormatListener(hwnd) != 0;
}

void ClipboardMonitor::Detach() {
    if (host_) {
        RemoveClipboardFormatListener(host_);
        host_ = nullptr;
    }
}

void ClipboardMonitor::OnClipboardUpdate() {
    if (suppressed_ || !cb_) return;
    Snapshot s;
    s.text_utf8 = ReadClipboardText();
    if (!s.text_utf8.empty()) {
        s.kind = Snapshot::Kind::Text;
        s.valid = true;
    } else if (ReadClipboardDib(s.image_dib, s.image_w, s.image_h)) {
        s.kind = Snapshot::Kind::Image;
        s.valid = true;
    } else {
        return;
    }
    s.source_app = ForegroundExeName();
    cb_(s);
}

}  // namespace copyp
