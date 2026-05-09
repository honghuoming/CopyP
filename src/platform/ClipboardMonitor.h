#pragma once

#include <windows.h>
#include <functional>
#include <string>

namespace copyp {

// Listens for clipboard changes via AddClipboardFormatListener and forwards
// the new content to the supplied callback. Owns no UI state.
class ClipboardMonitor {
public:
    struct Snapshot {
        enum class Kind { None, Text, Image };
        Kind         kind = Kind::None;
        bool         valid = false;
        std::string  text_utf8;     // valid when kind == Text
        std::string  image_dib;     // raw CF_DIB bytes (BITMAPINFO + pixels) when kind == Image
        int          image_w = 0;
        int          image_h = 0;
        std::wstring source_app;    // exe name of the foreground process when copied
    };

    using Callback = std::function<void(const Snapshot&)>;

    ClipboardMonitor() = default;
    ~ClipboardMonitor();

    bool Attach(HWND hwnd, Callback cb);
    void Detach();

    // Called from the host window's WM_CLIPBOARDUPDATE handler.
    void OnClipboardUpdate();

    // Set true around our own SetClipboardData calls so we don't loop.
    void SetSuppressed(bool s) { suppressed_ = s; }

private:
    HWND     host_       = nullptr;
    Callback cb_;
    bool     suppressed_ = false;
};

}  // namespace copyp
