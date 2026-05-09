#pragma once

#include <windows.h>

namespace copyp {

class HotkeyManager {
public:
    HotkeyManager() = default;
    ~HotkeyManager() { Unregister(); }

    // mods is a combination of MOD_ALT/MOD_CONTROL/MOD_SHIFT/MOD_WIN.
    // The hotkey fires WM_HOTKEY with id = kHotkeyId on `hwnd`.
    bool Register(HWND hwnd, UINT mods, UINT vk);
    void Unregister();

    static constexpr int kHotkeyId = 0x4350;  // 'CP'

private:
    HWND host_ = nullptr;
    bool registered_ = false;
};

}  // namespace copyp
