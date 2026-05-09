#pragma once

#include "core/HistoryStore.h"
#include "core/Settings.h"
#include "core/TagStore.h"
#include "platform/ClipboardMonitor.h"
#include "platform/HotkeyManager.h"
#include "platform/Paster.h"
#include "ui/MainWindow.h"
#include "ui/SettingsWindow.h"

namespace copyp {

class App {
public:
    explicit App(HINSTANCE hi);
    ~App();
    bool Run();

private:
    void OnClipboardChange(const ClipboardMonitor::Snapshot& s);
    void OnHotkey();
    void OnPaste(const ClipItem& it);
    void OnSettingsApplied(const Settings& s);

    void InstallTrayIcon();
    void RemoveTrayIcon();
    void ShowTrayMenu();

    HINSTANCE        hinst_;
    Settings         settings_;
    HistoryStore     store_;
    TagStore         tags_;
    ClipboardMonitor monitor_;
    HotkeyManager    hotkey_;
    Paster           paster_;
    MainWindow       window_;
    SettingsWindow   settings_ui_;

    HWND prev_foreground_ = nullptr;
    HWND prev_focus_      = nullptr;  // actual focused child within prev_foreground_
    bool tray_installed_  = false;
};

}  // namespace copyp
