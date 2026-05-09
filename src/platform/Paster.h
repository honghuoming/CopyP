#pragma once

#include <windows.h>
#include <string_view>

namespace copyp {

class ClipboardMonitor;

// Writes text to the system clipboard and (optionally) issues Ctrl+V to the
// previously-active window. Suppresses the monitor while writing so we don't
// re-record our own paste payload.
class Paster {
public:
    explicit Paster(ClipboardMonitor* mon) : mon_(mon) {}

    bool SetClipboardText(std::wstring_view text);
    bool SetClipboardImage(const std::string& dib_bytes);

    // Activates `target` then sends Ctrl+V via SendInput. `target` is the
    // top-level window that had focus before our popup stole it. `focus_child`
    // is the actual focused descendant (e.g. the Explorer address-bar Edit);
    // if non-null, Ctrl+V is delivered there instead of the top-level window.
    void PasteInto(HWND target, HWND focus_child = nullptr);

private:
    ClipboardMonitor* mon_ = nullptr;
};

}  // namespace copyp
