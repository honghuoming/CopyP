#include "Settings.h"

#include <windows.h>
#include <shlobj.h>

#include <fstream>
#include <sstream>
#include <string>

namespace copyp {

namespace {

std::filesystem::path AppDataDir() {
    PWSTR p = nullptr;
    std::filesystem::path base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p)) && p) {
        base = p;
        CoTaskMemFree(p);
    } else {
        base = L".";
    }
    auto dir = base / L"CopyP";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

// Tiny hand-rolled key=value parser. We only persist a handful of scalars,
// so a real JSON dependency would be overkill.
std::string Read(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss; ss << f.rdbuf(); return ss.str();
}

uint32_t ParseU32(const std::string& body, const char* key, uint32_t def) {
    auto pos = body.find(key);
    if (pos == std::string::npos) return def;
    pos = body.find('=', pos);
    if (pos == std::string::npos) return def;
    try { return (uint32_t)std::stoul(body.substr(pos + 1)); }
    catch (...) { return def; }
}

}  // namespace

void ResolvePaths(Settings& s) {
    auto dir       = AppDataDir();
    s.config_path  = dir / L"config.ini";
    s.history_path = dir / L"history.log";
    s.tags_path    = dir / L"tags.ini";
}

void LoadSettings(Settings& s) {
    if (s.config_path.empty()) ResolvePaths(s);
    auto body = Read(s.config_path);
    if (body.empty()) return;
    s.max_history    = ParseU32(body, "max_history",    s.max_history);
    s.retention_days = ParseU32(body, "retention_days", s.retention_days);
    s.paste_mode     = (PasteMode)ParseU32(body, "paste_mode", (uint32_t)s.paste_mode);
    s.paste_fmt      = (PasteFmt) ParseU32(body, "paste_fmt",  (uint32_t)s.paste_fmt);
    s.hotkey_mods    = ParseU32(body, "hotkey_mods",    s.hotkey_mods);
    s.hotkey_vk      = ParseU32(body, "hotkey_vk",      s.hotkey_vk);
    s.tab_prev_mods  = ParseU32(body, "tab_prev_mods",  s.tab_prev_mods);
    s.tab_prev_vk    = ParseU32(body, "tab_prev_vk",    s.tab_prev_vk);
    s.tab_next_mods  = ParseU32(body, "tab_next_mods",  s.tab_next_mods);
    s.tab_next_vk    = ParseU32(body, "tab_next_vk",    s.tab_next_vk);
    s.window_width   = ParseU32(body, "window_width",   s.window_width);
    s.window_height  = ParseU32(body, "window_height",  s.window_height);
    s.autostart      = ParseU32(body, "autostart",      s.autostart);
}

void SaveSettings(const Settings& s) {
    std::ofstream f(s.config_path, std::ios::binary | std::ios::trunc);
    if (!f) return;
    f << "max_history="    << s.max_history    << "\n"
      << "retention_days=" << s.retention_days << "\n"
      << "paste_mode="     << (uint32_t)s.paste_mode << "\n"
      << "paste_fmt="      << (uint32_t)s.paste_fmt  << "\n"
      << "hotkey_mods="    << s.hotkey_mods    << "\n"
      << "hotkey_vk="      << s.hotkey_vk      << "\n"
      << "tab_prev_mods="  << s.tab_prev_mods  << "\n"
      << "tab_prev_vk="    << s.tab_prev_vk    << "\n"
      << "tab_next_mods="  << s.tab_next_mods  << "\n"
      << "tab_next_vk="    << s.tab_next_vk    << "\n"
      << "window_width="   << s.window_width   << "\n"
      << "window_height="  << s.window_height  << "\n"
      << "autostart="      << s.autostart      << "\n";
}

namespace {
constexpr wchar_t kRunKey[]   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"CopyP";

std::wstring ExePath() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if (n == 0) return {};
    return std::wstring(buf, n);
}
}  // namespace

bool ApplyAutostart(bool enable) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS) {
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0,
                            KEY_SET_VALUE, nullptr, &hk, nullptr) != ERROR_SUCCESS) {
            return false;
        }
    }
    LONG rc;
    if (enable) {
        auto path = ExePath();
        if (path.empty()) { RegCloseKey(hk); return false; }
        // Quote the path so spaces in it don't confuse the shell parser.
        std::wstring quoted = L"\"" + path + L"\"";
        rc = RegSetValueExW(hk, kRunValue, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(quoted.c_str()),
                            (DWORD)((quoted.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(hk, kRunValue);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(hk);
    return rc == ERROR_SUCCESS;
}

bool IsAutostartEnabled() {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, cb = 0;
    LONG rc = RegQueryValueExW(hk, kRunValue, nullptr, &type, nullptr, &cb);
    RegCloseKey(hk);
    return rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ);
}

}  // namespace copyp
