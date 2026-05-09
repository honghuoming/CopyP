#pragma once

#include "../core/Settings.h"

#include <windows.h>

#include <functional>

namespace copyp {

// Modal-ish settings window: hotkey, retention, max items, window size.
// Notifies the host via on_apply when the user clicks "保存".
class SettingsWindow {
public:
    using ApplyCallback = std::function<void(const Settings&)>;

    SettingsWindow() = default;
    void Open(HWND owner, Settings* s, ApplyCallback on_apply);

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK HotkeyEditProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

    void BuildControls(HWND parent);
    void LoadFromSettings();
    void CommitToSettings();
    void RenderHotkey();
    static std::wstring DescribeHotkey(UINT mods, UINT vk);

    HWND          hwnd_         = nullptr;
    HWND          edit_hotkey_  = nullptr;
    HWND          edit_retention_ = nullptr;
    HWND          edit_max_     = nullptr;
    HWND          edit_w_       = nullptr;
    HWND          edit_h_       = nullptr;
    HWND          chk_autostart_ = nullptr;
    HWND          btn_save_     = nullptr;
    HWND          btn_cancel_   = nullptr;

    Settings*     target_       = nullptr;
    ApplyCallback on_apply_;

    // Captured hotkey state, applied on save.
    UINT          cap_mods_     = 0;
    UINT          cap_vk_       = 0;
};

}  // namespace copyp
