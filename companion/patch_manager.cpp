#include "patch_manager.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>

#include <cstdio>
#include <fstream>
#include <sstream>

namespace ron_lan {

namespace {

const wchar_t* const kEosRelPath = L"\\ReadyOrNot\\Binaries\\Win64\\RedpointEOS\\EOSSDK-Win64-Shipping.dll";
const wchar_t* const kSteamRelPath = L"\\Engine\\Binaries\\ThirdParty\\Steamworks\\Steamv153\\Win64\\steam_api64.dll";
const wchar_t* const kSteamDirRel = L"\\Engine\\Binaries\\ThirdParty\\Steamworks\\Steamv153\\Win64";
const wchar_t* const kGameExeRel = L"\\ReadyOrNot\\Binaries\\Win64\\ReadyOrNotSteam-Win64-Shipping.exe";

bool file_exists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool dir_exists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

void ensure_dir(const std::wstring& path) {
    CreateDirectoryW(path.c_str(), 0);
}

bool write_utf8_file(const std::wstring& path, const std::string& content) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, 0, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &written, 0);
    CloseHandle(h);
    return ok && written == static_cast<DWORD>(content.size());
}

bool read_utf8_file(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize(static_cast<std::size_t>(sz.QuadPart));
    DWORD got = 0;
    BOOL ok = ReadFile(h, &out[0], static_cast<DWORD>(out.size()), &got, 0);
    CloseHandle(h);
    if (!ok) return false;
    out.resize(got);
    return true;
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (std::size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else {
            out += c;
        }
    }
    return out;
}

std::string derive_steam_id64(const std::string& seed) {
    // Deterministic 64-bit FNV-1a mapped into valid SteamID64 individual range.
    uint64_t h = 14695981039346656037ULL;
    for (std::size_t i = 0; i < seed.size(); i++) {
        h ^= static_cast<unsigned char>(seed[i]);
        h *= 1099511628211ULL;
    }
    uint64_t steam_id = 76561197960265728ULL + (h % 900000000ULL) + 100000ULL;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(steam_id));
    return std::string(buf);
}

bool extract_json_str(const std::string& text, const std::string& key, std::string& out) {
    std::string needle = "\"" + key + "\"";
    std::size_t p = text.find(needle);
    if (p == std::string::npos) return false;
    p = text.find(':', p + needle.size());
    if (p == std::string::npos) return false;
    p = text.find('"', p + 1);
    if (p == std::string::npos) return false;
    p++;
    std::string val;
    while (p < text.size() && text[p] != '"') {
        if (text[p] == '\\' && p + 1 < text.size()) {
            p++;
        }
        val += text[p++];
    }
    out = val;
    return true;
}

bool extract_json_int(const std::string& text, const std::string& key, int& out) {
    std::string needle = "\"" + key + "\"";
    std::size_t p = text.find(needle);
    if (p == std::string::npos) return false;
    p = text.find(':', p + needle.size());
    if (p == std::string::npos) return false;
    p++;
    while (p < text.size() && (text[p] == ' ' || text[p] == '\t')) p++;
    char* endp = 0;
    long v = std::strtol(text.c_str() + p, &endp, 10);
    if (endp == text.c_str() + p) return false;
    out = static_cast<int>(v);
    return true;
}

std::vector<std::string> extract_json_str_array(const std::string& text, const std::string& key) {
    std::vector<std::string> out;
    std::string needle = "\"" + key + "\"";
    std::size_t p = text.find(needle);
    if (p == std::string::npos) return out;
    p = text.find('[', p + needle.size());
    if (p == std::string::npos) return out;
    p++;
    while (p < text.size() && text[p] != ']') {
        if (text[p] == '"') {
            p++;
            std::string item;
            while (p < text.size() && text[p] != '"') {
                if (text[p] == '\\' && p + 1 < text.size()) p++;
                item += text[p++];
            }
            if (p < text.size()) p++;
            if (!item.empty()) out.push_back(item);
        } else {
            p++;
        }
    }
    return out;
}

} // namespace

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), 0, 0, 0, 0);
    if (needed <= 0) return std::string();
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &out[0], needed, 0, 0);
    return out;
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), 0, 0);
    if (needed <= 0) return std::wstring();
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], needed);
    return out;
}

std::wstring get_exe_dir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(0, buf, MAX_PATH);
    std::wstring path(buf, len);
    std::size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) path.resize(slash);
    return path;
}

std::wstring get_eosr_data_dir() {
    wchar_t env_buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"EOSR_DATA_DIR", env_buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        return std::wstring(env_buf, n);
    }
    wchar_t local_appdata[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(0, CSIDL_LOCAL_APPDATA, 0, 0, local_appdata))) {
        std::wstring dir = std::wstring(local_appdata) + L"\\eos-reimagined";
        ensure_dir(dir);
        return dir;
    }
    return get_exe_dir();
}

std::wstring detect_game_dir() {
    const DWORD drives = GetLogicalDrives();
    const wchar_t* candidates[] = {
        L"D:\\Games\\Steam\\steamapps\\common\\Ready Or Not",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Ready Or Not",
        L"D:\\Steam\\steamapps\\common\\Ready Or Not",
        L"D:\\SteamLibrary\\steamapps\\common\\Ready Or Not",
        L"C:\\SteamLibrary\\steamapps\\common\\Ready Or Not",
        L"E:\\SteamLibrary\\steamapps\\common\\Ready Or Not"
    };
    for (std::size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        wchar_t letter = candidates[i][0];
        if (letter >= L'A' && letter <= L'Z') {
            if ((drives & (1u << (letter - L'A'))) == 0) {
                continue;
            }
        }
        std::wstring d(candidates[i]);
        if (file_exists(d + kGameExeRel)) {
            return d;
        }
    }
    return std::wstring();
}

lan_settings load_settings() {
    lan_settings cfg;
    std::string raw;
    if (read_utf8_file(get_eosr_data_dir() + L"\\eosr.json", raw)) {
        extract_json_str(raw, "display_name", cfg.display_name);
        int port = 55800;
        if (extract_json_int(raw, "mesh_port", port) && port >= 0 && port <= 65535) {
            cfg.mesh_port = static_cast<uint16_t>(port);
        }
        extract_json_str(raw, "trace_level", cfg.trace_level);
        cfg.direct_peers = extract_json_str_array(raw, "direct_peers");
    }
    std::string meta;
    if (read_utf8_file(get_exe_dir() + L"\\companion_state.txt", meta)) {
        if (!meta.empty()) cfg.game_dir = meta;
    }
    if (cfg.game_dir.empty()) {
        cfg.game_dir = wide_to_utf8(detect_game_dir());
    }
    return cfg;
}

bool save_settings(const lan_settings& cfg, std::wstring& out_msg) {
    std::wstring data_dir = get_eosr_data_dir();
    ensure_dir(data_dir);

    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"display_name\": \"" << json_escape(cfg.display_name) << "\",\n";
    oss << "  \"mesh_port\": " << static_cast<unsigned>(cfg.mesh_port) << ",\n";
    oss << "  \"enable_lan\": true,\n";
    oss << "  \"enable_control_broker\": true,\n";
    oss << "  \"trace_level\": \"" << json_escape(cfg.trace_level.empty() ? "errors" : cfg.trace_level)
        << "\",\n";
    oss << "  \"direct_peers\": [";
    for (std::size_t i = 0; i < cfg.direct_peers.size(); i++) {
        if (i > 0) oss << ", ";
        oss << "\"" << json_escape(cfg.direct_peers[i]) << "\"";
    }
    oss << "]\n";
    oss << "}\n";

    if (!write_utf8_file(data_dir + L"\\eosr.json", oss.str())) {
        out_msg = L"写入 eosr.json 失败";
        return false;
    }
    if (!cfg.game_dir.empty()) {
        write_utf8_file(get_exe_dir() + L"\\companion_state.txt", cfg.game_dir);
        std::wstring gdir = utf8_to_wide(cfg.game_dir);
        std::wstring settings_dir = gdir + kSteamDirRel + L"\\steam_settings";
        if (dir_exists(settings_dir)) {
            write_utf8_file(settings_dir + L"\\force_account_name.txt", cfg.display_name);
        }
    }
    out_msg = L"配置已保存（重启游戏后生效）";
    return true;
}

bool is_patch_installed(const std::wstring& game_dir) {
    if (game_dir.empty()) return false;
    return file_exists(game_dir + kEosRelPath + L".orig");
}

bool install_patch(const std::wstring& game_dir, const lan_settings& cfg, std::wstring& out_msg) {
    if (game_dir.empty() || !file_exists(game_dir + kGameExeRel)) {
        out_msg = L"无效的游戏目录：未找到 ReadyOrNotSteam-Win64-Shipping.exe";
        return false;
    }
    const std::wstring payload_dir = get_exe_dir() + L"\\payload";
    const std::wstring src_eos = payload_dir + L"\\EOSSDK-Win64-Shipping.dll";
    const std::wstring src_steam = payload_dir + L"\\steam_api64.dll";
    if (!file_exists(src_eos)) {
        out_msg = L"缺少补丁文件：payload\\EOSSDK-Win64-Shipping.dll";
        return false;
    }
    if (!file_exists(src_steam)) {
        out_msg = L"缺少补丁文件：payload\\steam_api64.dll";
        return false;
    }

    const std::wstring dst_eos = game_dir + kEosRelPath;
    const std::wstring dst_eos_bak = dst_eos + L".orig";
    const std::wstring dst_steam = game_dir + kSteamRelPath;
    const std::wstring dst_steam_bak = dst_steam + L".orig";

    if (!file_exists(dst_eos_bak) && file_exists(dst_eos)) {
        if (!CopyFileW(dst_eos.c_str(), dst_eos_bak.c_str(), TRUE)) {
            out_msg = L"备份原版 EOSSDK-Win64-Shipping.dll 失败（请确认游戏未运行）";
            return false;
        }
    }
    if (!file_exists(dst_steam_bak) && file_exists(dst_steam)) {
        if (!CopyFileW(dst_steam.c_str(), dst_steam_bak.c_str(), TRUE)) {
            out_msg = L"备份原版 steam_api64.dll 失败（请确认游戏未运行）";
            return false;
        }
    }

    if (!CopyFileW(src_eos.c_str(), dst_eos.c_str(), FALSE)) {
        out_msg = L"写入局域网版 EOSSDK-Win64-Shipping.dll 失败（游戏正在运行？）";
        return false;
    }
    if (!CopyFileW(src_steam.c_str(), dst_steam.c_str(), FALSE)) {
        out_msg = L"写入脱离 Steam 版 steam_api64.dll 失败（游戏正在运行？）";
        return false;
    }

    // Create steam_settings for Goldberg offline execution (AppID 1144200).
    // IMPORTANT: Do NOT write offline.txt! Goldberg already runs completely without Steam;
    // putting offline.txt makes Goldberg tell UE5/RedpointEOS that Steam is offline, which
    // prevents Ready or Not from running EOS_Auth_Login / EOS_Connect_Login.
    std::wstring steam_dir = game_dir + kSteamDirRel;
    std::wstring settings_dir = steam_dir + L"\\steam_settings";
    ensure_dir(settings_dir);
    DeleteFileW((settings_dir + L"\\offline.txt").c_str());
    write_utf8_file(steam_dir + L"\\steam_appid.txt", "1144200\n");
    write_utf8_file(settings_dir + L"\\steam_appid.txt", "1144200\n");
    write_utf8_file(settings_dir + L"\\disable_overlay.txt", "1\n");
    write_utf8_file(settings_dir + L"\\force_account_name.txt", cfg.display_name);

    // Generate a stable per-machine SteamID64 if not already created.
    if (!file_exists(settings_dir + L"\\force_steamid.txt")) {
        wchar_t comp[128] = {};
        DWORD clen = 128;
        GetComputerNameW(comp, &clen);
        std::string seed = wide_to_utf8(std::wstring(comp, clen)) + ":" + cfg.display_name;
        write_utf8_file(settings_dir + L"\\force_steamid.txt", derive_steam_id64(seed) + "\n");
    }

    std::wstring save_msg;
    save_settings(cfg, save_msg);
    out_msg = L"局域网离线补丁安装成功！原版 DLL 已备份为 .orig，现在可直接脱离 Steam 启动游戏。";
    return true;
}

bool restore_original(const std::wstring& game_dir, std::wstring& out_msg) {
    if (game_dir.empty()) {
        out_msg = L"请先选择游戏目录";
        return false;
    }
    const std::wstring dst_eos = game_dir + kEosRelPath;
    const std::wstring dst_eos_bak = dst_eos + L".orig";
    const std::wstring dst_steam = game_dir + kSteamRelPath;
    const std::wstring dst_steam_bak = dst_steam + L".orig";

    bool restored_any = false;
    if (file_exists(dst_eos_bak)) {
        if (!MoveFileExW(dst_eos_bak.c_str(), dst_eos.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            out_msg = L"还原 EOSSDK-Win64-Shipping.dll 失败（请先关闭游戏）";
            return false;
        }
        restored_any = true;
    }
    if (file_exists(dst_steam_bak)) {
        if (!MoveFileExW(dst_steam_bak.c_str(), dst_steam.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            out_msg = L"还原 steam_api64.dll 失败（请先关闭游戏）";
            return false;
        }
        restored_any = true;
    }
    if (!restored_any) {
        out_msg = L"未发现 .orig 备份文件，当前可能已是原版状态。";
        return false;
    }
    out_msg = L"已完整还原正版 EOSSDK 与 Steamworks DLL！";
    return true;
}

bool launch_game_offline(const std::wstring& game_dir, std::wstring& out_msg) {
    std::wstring exe = game_dir + kGameExeRel;
    if (!file_exists(exe)) {
        out_msg = L"未找到游戏主程序 ReadyOrNotSteam-Win64-Shipping.exe";
        return false;
    }
    std::wstring work_dir = game_dir + L"\\ReadyOrNot\\Binaries\\Win64";
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    // Launch directly without -NoSteam so RedpointEOS obtains a local Goldberg Steam ticket
    // and completes EOS_Auth_Login + EOS_Connect_Login automatically without needing Steam client.
    std::wstring cmd = L"\"" + exe + L"\"";
    if (!CreateProcessW(exe.c_str(), &cmd[0], 0, 0, FALSE, 0, 0, work_dir.c_str(), &si, &pi)) {
        out_msg = L"启动游戏失败";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    out_msg = L"已脱离 Steam 启动《严阵以待》！稍候几秒伴侣端会自动连上游戏。";
    return true;
}

} // namespace ron_lan
