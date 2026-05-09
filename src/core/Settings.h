#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace copyp {

enum class PasteMode  : uint8_t { AutoPaste = 0, CopyOnly = 1 };
enum class PasteFmt   : uint8_t { PlainText = 0, KeepFormat = 1 };

struct Settings {
    uint32_t   max_history    = 0;             // 0 means unlimited
    uint32_t   retention_days = 0;             // 0 means keep forever
    PasteMode  paste_mode     = PasteMode::AutoPaste;
    PasteFmt   paste_fmt      = PasteFmt::PlainText;
    uint32_t   hotkey_mods    = 0x0001;        // MOD_ALT
    uint32_t   hotkey_vk      = 0x56;          // 'V'
    // In-window shortcuts for cycling the tag tab to the previous/next entry.
    // Encoded as MOD_* bits | virtual-key. Defaults: Alt+Left / Alt+Right.
    uint32_t   tab_prev_mods  = 0x0001;        // MOD_ALT
    uint32_t   tab_prev_vk    = 0x25;          // VK_LEFT
    uint32_t   tab_next_mods  = 0x0001;        // MOD_ALT
    uint32_t   tab_next_vk    = 0x27;          // VK_RIGHT
    uint32_t   window_width   = 720;
    uint32_t   window_height  = 520;
    uint32_t   autostart      = 0;             // 1 = register HKCU\...\Run

    // Resolved at runtime, not persisted in JSON body.
    std::filesystem::path config_path;
    std::filesystem::path history_path;
    std::filesystem::path tags_path;
};

// Find %APPDATA%/CopyP and create it; populate config/history paths.
void ResolvePaths(Settings& s);

// Load from %APPDATA%/CopyP/config.json (silently keeps defaults on miss).
void LoadSettings(Settings& s);

// Persist to disk.
void SaveSettings(const Settings& s);

// Toggle the HKCU\...\Run entry so Windows launches CopyP at logon.
// Returns true on success. Reads the running executable's path internally.
bool ApplyAutostart(bool enable);
bool IsAutostartEnabled();

}  // namespace copyp
