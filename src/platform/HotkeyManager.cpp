#include "HotkeyManager.h"

namespace copyp {

bool HotkeyManager::Register(HWND hwnd, UINT mods, UINT vk) {
    Unregister();
    host_ = hwnd;
    registered_ = RegisterHotKey(hwnd, kHotkeyId, mods, vk) != 0;
    return registered_;
}

void HotkeyManager::Unregister() {
    if (registered_ && host_) {
        UnregisterHotKey(host_, kHotkeyId);
    }
    registered_ = false;
    host_       = nullptr;
}

}  // namespace copyp
