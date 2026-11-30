#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "broker_client.h"
#include "patch_manager.h"

namespace {

const UINT WM_APP_POLL_DONE = WM_APP + 1;

enum ControlId {
    IDC_STATUS_LABEL = 1001,
    IDC_ADDR_LABEL = 1002,
    IDC_ADDR_COMBO = 1018,
    IDC_BTN_COPY_ADDR = 1003,
    IDC_EDIT_NAME = 1004,
    IDC_EDIT_PORT = 1005,
    IDC_BTN_SAVE_CFG = 1006,
    IDC_EDIT_DIRECT_IP = 1007,
    IDC_BTN_DIRECT_CONNECT = 1008,
    IDC_ROOM_LIST = 1009,
    IDC_BTN_REFRESH = 1010,
    IDC_BTN_JOIN_ROOM = 1011,
    IDC_EDIT_GAMEDIR = 1012,
    IDC_BTN_BROWSE = 1013,
    IDC_BTN_INSTALL = 1014,
    IDC_BTN_RESTORE = 1015,
    IDC_BTN_LAUNCH = 1016,
    IDC_LOG_LABEL = 1017,
    IDT_POLL_TIMER = 2001
};

struct poll_snapshot {
    ron_lan::game_status status;
    std::vector<ron_lan::room_info> rooms;
    std::vector<ron_lan::local_addr_info> addrs;
};

struct app_state {
    HWND hwnd = 0;
    HFONT font = 0;
    HFONT bold_font = 0;
    ron_lan::lan_settings cfg;
    ron_lan::game_status status;
    std::vector<ron_lan::room_info> rooms;
    std::vector<std::wstring> addr_values;
    std::wstring my_connect_addr;
    std::string last_addr_sig;
    std::string last_rooms_sig;

    std::mutex snap_mu;
    poll_snapshot latest_snap;
    std::atomic<bool> stop_worker{false};
    std::atomic<bool> refresh_requested{false};
    std::atomic<bool> poll_now{false};
    std::thread worker;
};

app_state g_app;

void set_log(const std::wstring& msg) {
    SetWindowTextW(GetDlgItem(g_app.hwnd, IDC_LOG_LABEL), msg.c_str());
}

std::wstring get_edit_text(int id) {
    HWND h = GetDlgItem(g_app.hwnd, id);
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return std::wstring();
    std::wstring buf(static_cast<std::size_t>(len + 1), L'\0');
    GetWindowTextW(h, &buf[0], len + 1);
    buf.resize(static_cast<std::size_t>(len));
    return buf;
}

void copy_text_to_clipboard(const std::wstring& text) {
    if (!OpenClipboard(g_app.hwnd)) return;
    EmptyClipboard();
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem != 0) {
        void* dst = GlobalLock(mem);
        if (dst != 0) {
            std::memcpy(dst, text.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        }
    }
    CloseClipboard();
}

void refresh_room_listview() {
    std::string sig;
    for (std::size_t i = 0; i < g_app.rooms.size(); i++) {
        const ron_lan::room_info& r = g_app.rooms[i];
        sig += r.candidate_id + "|" + r.owner_name + "|" + r.map + "|" + r.bucket_id + "|" +
               std::to_string(r.players) + "/" + std::to_string(r.max_players) + "|" +
               (r.rtc_enabled ? "1" : "0") + "|" + r.kind + ";";
    }
    if (sig == g_app.last_rooms_sig) {
        return;
    }
    g_app.last_rooms_sig = sig;

    HWND lv = GetDlgItem(g_app.hwnd, IDC_ROOM_LIST);
    int prev_sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
    std::string prev_cid;
    SendMessageW(lv, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(lv);

    for (std::size_t i = 0; i < g_app.rooms.size(); i++) {
        const ron_lan::room_info& r = g_app.rooms[i];
        std::wstring host = ron_lan::utf8_to_wide(r.owner_name);
        if (r.is_local) host += L" (本机)";
        std::wstring map = r.map.empty() ? ron_lan::utf8_to_wide(r.bucket_id) : ron_lan::utf8_to_wide(r.map);
        if (map.empty()) map = L"战术大厅";
        wchar_t players_buf[32];
        std::swprintf(players_buf, 32, L"%d / %d", r.players, r.max_players);
        std::wstring voice = r.rtc_enabled ? L"原生语音开启" : L"标准";
        std::wstring kind = (r.kind == "lobby") ? L"大厅(Lobby)" : L"会话(Session)";

        LVITEMW item;
        ZeroMemory(&item, sizeof(item));
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.iSubItem = 0;
        item.pszText = const_cast<LPWSTR>(host.c_str());
        int row = ListView_InsertItem(lv, &item);

        ListView_SetItemText(lv, row, 1, const_cast<LPWSTR>(map.c_str()));
        ListView_SetItemText(lv, row, 2, players_buf);
        ListView_SetItemText(lv, row, 3, const_cast<LPWSTR>(voice.c_str()));
        ListView_SetItemText(lv, row, 4, const_cast<LPWSTR>(kind.c_str()));
    }
    if (prev_sel >= 0 && prev_sel < static_cast<int>(g_app.rooms.size())) {
        ListView_SetItemState(lv, prev_sel, LVIS_SELECTED | LVIS_FOCUSED,
                              LVIS_SELECTED | LVIS_FOCUSED);
    }
    SendMessageW(lv, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lv, 0, FALSE);
}

void update_patch_buttons() {
    std::wstring gdir = get_edit_text(IDC_EDIT_GAMEDIR);
    bool installed = ron_lan::is_patch_installed(gdir);
    SetWindowTextW(GetDlgItem(g_app.hwnd, IDC_BTN_INSTALL),
                   installed ? L"重新应用补丁" : L"一键安装离线联机补丁");
    EnableWindow(GetDlgItem(g_app.hwnd, IDC_BTN_RESTORE), installed ? TRUE : FALSE);
}

void update_addr_combo(const std::vector<ron_lan::local_addr_info>& addrs, uint16_t port) {
    std::string sig = std::to_string(static_cast<unsigned>(port));
    for (std::size_t i = 0; i < addrs.size(); i++) {
        sig += "|" + addrs[i].ip + ":" + addrs[i].label;
    }
    HWND cb = GetDlgItem(g_app.hwnd, IDC_ADDR_COMBO);
    if (sig != g_app.last_addr_sig) {
        g_app.last_addr_sig = sig;
        int prev_sel = static_cast<int>(SendMessageW(cb, CB_GETCURSEL, 0, 0));
        std::wstring prev_val;
        if (prev_sel >= 0 && prev_sel < static_cast<int>(g_app.addr_values.size())) {
            prev_val = g_app.addr_values[static_cast<std::size_t>(prev_sel)];
        }
        SendMessageW(cb, CB_RESETCONTENT, 0, 0);
        g_app.addr_values.clear();

        int chosen = 0;
        if (addrs.empty()) {
            char abuf[64];
            std::snprintf(abuf, sizeof(abuf), "127.0.0.1:%u", static_cast<unsigned>(port));
            std::wstring val = ron_lan::utf8_to_wide(abuf);
            g_app.addr_values.push_back(val);
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(val.c_str()));
        } else {
            for (std::size_t i = 0; i < addrs.size(); i++) {
                char abuf[96];
                std::snprintf(abuf, sizeof(abuf), "%s:%u", addrs[i].ip.c_str(),
                              static_cast<unsigned>(port));
                std::wstring val = ron_lan::utf8_to_wide(abuf);
                g_app.addr_values.push_back(val);
                std::wstring disp = val + L"  (" + ron_lan::utf8_to_wide(addrs[i].label) + L")";
                SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(disp.c_str()));
                if (!prev_val.empty() && val == prev_val) {
                    chosen = static_cast<int>(i);
                }
            }
        }
        SendMessageW(cb, CB_SETCURSEL, static_cast<WPARAM>(chosen), 0);
    }
    int cur = static_cast<int>(SendMessageW(cb, CB_GETCURSEL, 0, 0));
    if (cur >= 0 && cur < static_cast<int>(g_app.addr_values.size())) {
        g_app.my_connect_addr = g_app.addr_values[static_cast<std::size_t>(cur)];
    }
}

void apply_poll_snapshot() {
    poll_snapshot snap;
    {
        std::lock_guard<std::mutex> lock(g_app.snap_mu);
        snap = g_app.latest_snap;
    }
    g_app.status = snap.status;

    if (snap.status.connected) {
        wchar_t sbuf[256];
        std::wstring voice_state = snap.status.rtc_rooms.empty() ? L"待机" : L"语音房已连接";
        std::swprintf(sbuf, 256, L"状态：已连接游戏 (%ls) | 局域网节点: %d | 语音: %ls",
                      ron_lan::utf8_to_wide(snap.status.display_name).c_str(),
                      snap.status.peer_count, voice_state.c_str());
        SetWindowTextW(GetDlgItem(g_app.hwnd, IDC_STATUS_LABEL), sbuf);
        SetWindowTextW(GetDlgItem(g_app.hwnd, IDC_ADDR_LABEL), L"我的直连地址:");
        update_addr_combo(snap.addrs, snap.status.mesh_port);

        g_app.rooms = snap.rooms;
        refresh_room_listview();
    } else {
        SetWindowTextW(GetDlgItem(g_app.hwnd, IDC_STATUS_LABEL),
                       L"状态：等待游戏启动（请安装补丁后点击下方「脱离 Steam 启动游戏」）");
        SetWindowTextW(GetDlgItem(g_app.hwnd, IDC_ADDR_LABEL), L"预计直连地址:");
        update_addr_combo(snap.addrs, g_app.cfg.mesh_port);
        if (!g_app.rooms.empty()) {
            g_app.rooms.clear();
            refresh_room_listview();
        }
    }
}

void start_poll_worker() {
    g_app.stop_worker.store(false);
    g_app.worker = std::thread([]() {
        std::vector<ron_lan::local_addr_info> cached_addrs = ron_lan::get_local_ipv4_addresses();
        int ip_refresh_counter = 0;

        while (!g_app.stop_worker.load()) {
            if (++ip_refresh_counter >= 5) {
                ip_refresh_counter = 0;
                cached_addrs = ron_lan::get_local_ipv4_addresses();
            }

            const bool force_refresh = g_app.refresh_requested.exchange(false);
            g_app.poll_now.store(false);

            poll_snapshot snap;
            snap.addrs = cached_addrs;
            if (ron_lan::query_game_status(snap.status)) {
                if (force_refresh) {
                    ron_lan::send_refresh(snap.status.control_port);
                }
                ron_lan::query_rooms(snap.status.control_port, snap.rooms);
            }

            {
                std::lock_guard<std::mutex> lock(g_app.snap_mu);
                g_app.latest_snap = snap;
            }
            if (!g_app.stop_worker.load() && g_app.hwnd != 0) {
                PostMessageW(g_app.hwnd, WM_APP_POLL_DONE, 0, 0);
            }

            // Sleep up to 1.5s in 50ms slices so manual refresh/exit reacts immediately.
            for (int i = 0; i < 30 && !g_app.stop_worker.load() && !g_app.poll_now.load(); i++) {
                Sleep(50);
            }
        }
    });
}

void trigger_async_poll(bool force_refresh) {
    if (force_refresh) {
        g_app.refresh_requested.store(true);
    }
    g_app.poll_now.store(true);
}

void handle_direct_connect() {
    std::string target = ron_lan::wide_to_utf8(get_edit_text(IDC_EDIT_DIRECT_IP));
    // Trim whitespace
    while (!target.empty() && (target.front() == ' ' || target.front() == '\t')) target.erase(0, 1);
    while (!target.empty() && (target.back() == ' ' || target.back() == '\t')) target.pop_back();
    if (target.empty()) {
        set_log(L"请输入房主的 IP 或 IP:端口，例如 192.168.1.50:55800");
        return;
    }

    // Persist in direct_peers if not already present.
    bool exists = false;
    for (std::size_t i = 0; i < g_app.cfg.direct_peers.size(); i++) {
        if (g_app.cfg.direct_peers[i] == target) exists = true;
    }
    if (!exists) {
        g_app.cfg.direct_peers.push_back(target);
        std::wstring smsg;
        ron_lan::save_settings(g_app.cfg, smsg);
    }

    if (!g_app.status.connected) {
        set_log(L"已将直连地址写入配置，启动游戏后会自动发起直连握手。");
        return;
    }
    std::string err;
    if (ron_lan::send_add_peer(g_app.status.control_port, target, err)) {
        set_log(L"已向 " + ron_lan::utf8_to_wide(target) + L" 发起加密握手，正在搜寻房间...");
        trigger_async_poll(true);
    } else {
        set_log(L"直连失败：" + ron_lan::utf8_to_wide(err));
    }
}

void handle_join_selected() {
    if (!g_app.status.connected) {
        set_log(L"请先启动《严阵以待》进入主菜单后再点击加入房间。");
        return;
    }
    HWND lv = GetDlgItem(g_app.hwnd, IDC_ROOM_LIST);
    int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
    if (sel < 0 || sel >= static_cast<int>(g_app.rooms.size())) {
        set_log(L"请先在上方列表中选中一个房间。");
        return;
    }
    const ron_lan::room_info& r = g_app.rooms[static_cast<std::size_t>(sel)];
    if (r.is_local) {
        set_log(L"这是你本机创建的房间喵，让队友加入即可。");
        return;
    }
    std::string err;
    if (ron_lan::send_join_room(g_app.status.control_port, r.candidate_id, err)) {
        set_log(L"已向游戏发送加入指令，请切回游戏窗口等待载入大厅！");
    } else {
        set_log(L"加入房间失败：" + ron_lan::utf8_to_wide(err));
    }
}

void handle_save_config() {
    std::string name = ron_lan::wide_to_utf8(get_edit_text(IDC_EDIT_NAME));
    if (name.empty()) name = "SWAT_Player";
    std::string port_s = ron_lan::wide_to_utf8(get_edit_text(IDC_EDIT_PORT));
    int port = std::atoi(port_s.c_str());
    if (port < 0 || port > 65535) port = 55800;

    g_app.cfg.display_name = name;
    g_app.cfg.mesh_port = static_cast<uint16_t>(port);
    g_app.cfg.game_dir = ron_lan::wide_to_utf8(get_edit_text(IDC_EDIT_GAMEDIR));

    std::wstring msg;
    ron_lan::save_settings(g_app.cfg, msg);
    set_log(msg);
    trigger_async_poll(false);
}

void handle_browse_game_dir() {
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = g_app.hwnd;
    bi.lpszTitle = L"请选择《严阵以待》(Ready Or Not) 游戏根目录";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl != 0) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(pidl, path)) {
            SetWindowTextW(GetDlgItem(g_app.hwnd, IDC_EDIT_GAMEDIR), path);
            g_app.cfg.game_dir = ron_lan::wide_to_utf8(path);
            update_patch_buttons();
        }
        CoTaskMemFree(pidl);
    }
}

void create_ui(HWND hwnd) {
    g_app.hwnd = hwnd;
    g_app.font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    g_app.bold_font = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");

    auto make_ctrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w,
                         int h, int id, bool bold = false) -> HWND {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), 0, 0);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? g_app.bold_font : g_app.font),
                     TRUE);
        return c;
    };

    // Row 1: Connection & voice status
    make_ctrl(L"STATIC", L"状态：正在扫描运行中的游戏...", 0, 16, 14, 650, 22, IDC_STATUS_LABEL,
              true);

    // Row 2: Host direct-IP address selector (n2n / LAN) + copy
    make_ctrl(L"STATIC", L"我的直连地址:", 0, 16, 44, 102, 22, IDC_ADDR_LABEL);
    make_ctrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 122, 39, 406, 180, IDC_ADDR_COMBO);
    make_ctrl(L"BUTTON", L"复制直连地址", BS_PUSHBUTTON, 540, 38, 124, 28, IDC_BTN_COPY_ADDR);

    // Row 3: Player nickname & fixed Mesh port
    make_ctrl(L"STATIC", L"玩家昵称:", 0, 16, 78, 72, 22, 0);
    make_ctrl(L"EDIT", ron_lan::utf8_to_wide(g_app.cfg.display_name).c_str(),
              WS_BORDER | ES_AUTOHSCROLL, 92, 74, 170, 26, IDC_EDIT_NAME);
    make_ctrl(L"STATIC", L"固定端口:", 0, 278, 78, 72, 22, 0);
    wchar_t pbuf[16];
    std::swprintf(pbuf, 16, L"%u", static_cast<unsigned>(g_app.cfg.mesh_port));
    make_ctrl(L"EDIT", pbuf, WS_BORDER | ES_NUMBER, 354, 74, 90, 26, IDC_EDIT_PORT);
    make_ctrl(L"BUTTON", L"保存设置", BS_PUSHBUTTON, 460, 73, 100, 28, IDC_BTN_SAVE_CFG);

    // Row 4: Direct IP bar
    make_ctrl(L"STATIC", L"IP 直连 (IP:端口):", 0, 16, 114, 120, 22, 0);
    std::wstring init_ip =
        g_app.cfg.direct_peers.empty() ? L"" : ron_lan::utf8_to_wide(g_app.cfg.direct_peers.back());
    make_ctrl(L"EDIT", init_ip.c_str(), WS_BORDER | ES_AUTOHSCROLL, 140, 110, 290, 26,
              IDC_EDIT_DIRECT_IP);
    make_ctrl(L"BUTTON", L"直连并搜房", BS_PUSHBUTTON, 444, 109, 116, 28, IDC_BTN_DIRECT_CONNECT);
    make_ctrl(L"BUTTON", L"刷新房间", BS_PUSHBUTTON, 570, 109, 94, 28, IDC_BTN_REFRESH);

    // Row 5: Room browser ListView
    HWND lv = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                              WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                              16, 148, 648, 200, hwnd,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ROOM_LIST)), 0, 0);
    SendMessageW(lv, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font), TRUE);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

    const wchar_t* cols[] = {L"房主", L"地图 / 队列", L"人数", L"原生语音", L"类型"};
    const int widths[] = {170, 160, 80, 120, 110};
    for (int i = 0; i < 5; i++) {
        LVCOLUMNW col;
        ZeroMemory(&col, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = const_cast<LPWSTR>(cols[i]);
        col.cx = widths[i];
        ListView_InsertColumn(lv, i, &col);
    }

    // Row 6: Join button
    make_ctrl(L"BUTTON", L"一键加入选中房间", BS_DEFPUSHBUTTON, 484, 356, 180, 32,
              IDC_BTN_JOIN_ROOM, true);
    make_ctrl(L"STATIC", L"提示：同一局域网自动发现，跨网段/虚拟局域网输入房主 IP:端口 直连。", 0, 16,
              363, 460, 22, 0);

    // Row 7: Game directory & patch management
    make_ctrl(L"STATIC", L"游戏目录:", 0, 16, 404, 70, 22, 0);
    make_ctrl(L"EDIT", ron_lan::utf8_to_wide(g_app.cfg.game_dir).c_str(),
              WS_BORDER | ES_AUTOHSCROLL, 90, 400, 480, 26, IDC_EDIT_GAMEDIR);
    make_ctrl(L"BUTTON", L"浏览...", BS_PUSHBUTTON, 580, 399, 84, 28, IDC_BTN_BROWSE);

    make_ctrl(L"BUTTON", L"一键安装离线联机补丁", BS_PUSHBUTTON, 16, 438, 200, 34, IDC_BTN_INSTALL,
              true);
    make_ctrl(L"BUTTON", L"还原正版 DLL", BS_PUSHBUTTON, 228, 438, 160, 34, IDC_BTN_RESTORE);
    make_ctrl(L"BUTTON", L"脱离 Steam 启动游戏", BS_PUSHBUTTON, 400, 438, 264, 34, IDC_BTN_LAUNCH,
              true);

    // Row 8: Status log
    make_ctrl(L"STATIC", L"就绪：首次使用请先点击「一键安装离线联机补丁」。", 0, 16, 484, 648, 24,
              IDC_LOG_LABEL);

    update_patch_buttons();
    start_poll_worker();
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            create_ui(hwnd);
            return 0;
        case WM_APP_POLL_DONE:
            apply_poll_snapshot();
            return 0;
        case WM_COMMAND: {
            const int id = LOWORD(wp);
            const int code = HIWORD(wp);
            if (id == IDC_ADDR_COMBO && code == CBN_SELCHANGE) {
                HWND cb = GetDlgItem(g_app.hwnd, IDC_ADDR_COMBO);
                int cur = static_cast<int>(SendMessageW(cb, CB_GETCURSEL, 0, 0));
                if (cur >= 0 && cur < static_cast<int>(g_app.addr_values.size())) {
                    g_app.my_connect_addr = g_app.addr_values[static_cast<std::size_t>(cur)];
                }
            } else if (id == IDC_BTN_COPY_ADDR) {
                copy_text_to_clipboard(g_app.my_connect_addr);
                set_log(L"已复制直连地址：" + g_app.my_connect_addr);
            } else if (id == IDC_BTN_SAVE_CFG) {
                handle_save_config();
            } else if (id == IDC_BTN_DIRECT_CONNECT) {
                handle_direct_connect();
            } else if (id == IDC_BTN_REFRESH) {
                trigger_async_poll(true);
                set_log(L"已向局域网与直连节点发送房间搜索请求。");
            } else if (id == IDC_BTN_JOIN_ROOM) {
                handle_join_selected();
            } else if (id == IDC_BTN_BROWSE) {
                handle_browse_game_dir();
            } else if (id == IDC_BTN_INSTALL) {
                handle_save_config();
                std::wstring out;
                ron_lan::install_patch(get_edit_text(IDC_EDIT_GAMEDIR), g_app.cfg, out);
                set_log(out);
                update_patch_buttons();
            } else if (id == IDC_BTN_RESTORE) {
                std::wstring out;
                ron_lan::restore_original(get_edit_text(IDC_EDIT_GAMEDIR), out);
                set_log(out);
                update_patch_buttons();
            } else if (id == IDC_BTN_LAUNCH) {
                std::wstring out;
                ron_lan::launch_game_offline(get_edit_text(IDC_EDIT_GAMEDIR), out);
                set_log(out);
            }
            return 0;
        }
        case WM_NOTIFY: {
            NMHDR* hdr = reinterpret_cast<NMHDR*>(lp);
            if (hdr != 0 && hdr->idFrom == IDC_ROOM_LIST && hdr->code == NM_DBLCLK) {
                handle_join_selected();
            }
            return 0;
        }
        case WM_DESTROY:
            g_app.stop_worker.store(true);
            g_app.poll_now.store(true);
            if (g_app.worker.joinable()) {
                g_app.worker.join();
            }
            if (g_app.font != 0) DeleteObject(g_app.font);
            if (g_app.bold_font != 0) DeleteObject(g_app.bold_font);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show_cmd) {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    g_app.cfg = ron_lan::load_settings();

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(0, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"RoNLanCompanionWnd";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"严阵以待 (Ready or Not) 局域网联机伴侣",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT,
        700, 560, 0, 0, inst, 0);
    if (hwnd == 0) {
        WSACleanup();
        return 1;
    }

    ShowWindow(hwnd, show_cmd);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, 0, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    WSACleanup();
    return 0;
}
