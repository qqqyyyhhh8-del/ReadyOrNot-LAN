#ifndef RON_COMPANION_PATCH_MANAGER_H
#define RON_COMPANION_PATCH_MANAGER_H

#include <cstdint>
#include <string>
#include <vector>

namespace ron_lan {

struct lan_settings {
    std::string display_name = "SWAT_Player";
    uint16_t mesh_port = 55800;
    std::vector<std::string> direct_peers;
    std::string trace_level = "errors";
    std::string game_dir;
};

// Locate Ready or Not installation directory automatically (common Steam library paths).
std::wstring detect_game_dir();

// Directory containing the companion exe (and sibling patch payload DLLs).
std::wstring get_exe_dir();

// EOS-Reimagined user data dir (%APPDATA%\EOSReimagined or EOSR_DATA_DIR).
std::wstring get_eosr_data_dir();

// Load/save companion + EOS-Reimagined configuration (eosr.json + Goldberg force_account_name.txt).
lan_settings load_settings();
bool save_settings(const lan_settings& cfg, std::wstring& out_msg);

// Check whether the LAN patch is currently installed in `game_dir`.
bool is_patch_installed(const std::wstring& game_dir);

// Backup original EOSSDK-Win64-Shipping.dll and steam_api64.dll (.orig), deploy our LAN DLLs,
// and write offline steam_settings (AppID 1144200, offline mode, nickname).
bool install_patch(const std::wstring& game_dir, const lan_settings& cfg, std::wstring& out_msg);

// Restore original .orig DLLs back into place and remove offline steam_settings.
bool restore_original(const std::wstring& game_dir, std::wstring& out_msg);

// Launch ReadyOrNotSteam-Win64-Shipping.exe directly without Steam.
bool launch_game_offline(const std::wstring& game_dir, std::wstring& out_msg);

std::string wide_to_utf8(const std::wstring& w);
std::wstring utf8_to_wide(const std::string& s);

} // namespace ron_lan

#endif
