#include "broker_client.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <cstdlib>
#include <cstring>

namespace ron_lan {

namespace {

const uint16_t kBrokerPortFirst = 55850;
const uint16_t kBrokerPortLast = 55859;

// Non-blocking connect with a strict timeout so closed loopback ports never stall for 1-2s each.
SOCKET connect_loopback_fast(uint16_t port, int timeout_ms) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);

    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);

    int rc = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    if (rc != 0) {
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
            closesocket(s);
            return INVALID_SOCKET;
        }
        fd_set wfds, efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
        FD_SET(s, &wfds);
        FD_SET(s, &efds);
        timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        int sel = select(0, 0, &wfds, &efds, &tv);
        if (sel <= 0 || FD_ISSET(s, &efds) || !FD_ISSET(s, &wfds)) {
            closesocket(s);
            return INVALID_SOCKET;
        }
        int so_err = 0;
        int optlen = sizeof(so_err);
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &optlen) != 0 ||
            so_err != 0) {
            closesocket(s);
            return INVALID_SOCKET;
        }
    }

    nonblock = 0;
    ioctlsocket(s, FIONBIO, &nonblock);
    DWORD io_timeout = 250;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&io_timeout),
               sizeof(io_timeout));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&io_timeout),
               sizeof(io_timeout));
    return s;
}

// Probe all 10 broker ports in parallel in a single select() call (<= 40ms total even when closed).
std::vector<uint16_t> find_listening_broker_ports() {
    std::vector<uint16_t> open_ports;
    const int count = static_cast<int>(kBrokerPortLast - kBrokerPortFirst + 1);
    std::vector<SOCKET> socks(static_cast<std::size_t>(count), INVALID_SOCKET);
    std::vector<uint16_t> ports(static_cast<std::size_t>(count), 0);

    fd_set wfds;
    FD_ZERO(&wfds);
    int pending = 0;

    for (int i = 0; i < count; i++) {
        uint16_t port = static_cast<uint16_t>(kBrokerPortFirst + i);
        ports[static_cast<std::size_t>(i)] = port;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) continue;
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        int rc = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (rc == 0) {
            open_ports.push_back(port);
            closesocket(s);
        } else {
            int err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS) {
                socks[static_cast<std::size_t>(i)] = s;
                FD_SET(s, &wfds);
                pending++;
            } else {
                closesocket(s);
            }
        }
    }

    if (pending > 0) {
        timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 40000; // 40ms total for all 10 loopback ports in parallel
        int sel = select(0, 0, &wfds, 0, &tv);
        if (sel > 0) {
            for (int i = 0; i < count; i++) {
                SOCKET s = socks[static_cast<std::size_t>(i)];
                if (s != INVALID_SOCKET && FD_ISSET(s, &wfds)) {
                    int so_err = 0;
                    int optlen = sizeof(so_err);
                    if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err),
                                   &optlen) == 0 &&
                        so_err == 0) {
                        open_ports.push_back(ports[static_cast<std::size_t>(i)]);
                    }
                }
            }
        }
        for (int i = 0; i < count; i++) {
            if (socks[static_cast<std::size_t>(i)] != INVALID_SOCKET) {
                closesocket(socks[static_cast<std::size_t>(i)]);
            }
        }
    }
    return open_ports;
}

bool exchange_line(uint16_t port, const std::string& command, std::string& out_response) {
    SOCKET s = connect_loopback_fast(port, 60);
    if (s == INVALID_SOCKET) return false;

    const std::string wire = "EOSRCTL1 " + command + "\n";
    if (send(s, wire.data(), static_cast<int>(wire.size()), 0) != static_cast<int>(wire.size())) {
        closesocket(s);
        return false;
    }

    out_response.clear();
    char buf[2048];
    while (true) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        out_response.append(buf, static_cast<std::size_t>(n));
        std::size_t nl = out_response.find('\n');
        if (nl != std::string::npos) {
            out_response.resize(nl);
            break;
        }
        if (out_response.size() > 256 * 1024) break;
    }
    closesocket(s);
    return !out_response.empty();
}

// Lightweight JSON value extractors for our own deterministic broker output.
std::string json_unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char c = s[++i];
            if (c == '"' || c == '\\' || c == '/') out += c;
            else if (c == 'n') out += '\n';
            else if (c == 'r') out += '\r';
            else if (c == 't') out += '\t';
            else out += c;
        } else {
            out += s[i];
        }
    }
    return out;
}

bool find_json_string(const std::string& json, const std::string& key, std::string& out) {
    const std::string needle = "\"" + key + "\":\"";
    std::size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    std::string raw;
    while (pos < json.size()) {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            raw += json[pos++];
            raw += json[pos++];
        } else if (json[pos] == '"') {
            out = json_unescape(raw);
            return true;
        } else {
            raw += json[pos++];
        }
    }
    return false;
}

bool find_json_int(const std::string& json, const std::string& key, int& out) {
    const std::string needle = "\"" + key + "\":";
    std::size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    if (pos >= json.size()) return false;
    char* endptr = 0;
    long v = std::strtol(json.c_str() + pos, &endptr, 10);
    if (endptr == json.c_str() + pos) return false;
    out = static_cast<int>(v);
    return true;
}

bool find_json_bool(const std::string& json, const std::string& key, bool& out) {
    const std::string needle = "\"" + key + "\":";
    std::size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    if (json.compare(pos, 4, "true") == 0) {
        out = true;
        return true;
    }
    if (json.compare(pos, 5, "false") == 0) {
        out = false;
        return true;
    }
    return false;
}

std::vector<std::string> split_json_objects_in_array(const std::string& json,
                                                     const std::string& key) {
    std::vector<std::string> out;
    const std::string needle = "\"" + key + "\":[";
    std::size_t pos = json.find(needle);
    if (pos == std::string::npos) return out;
    pos += needle.size();

    bool in_str = false;
    int depth = 0;
    std::size_t obj_start = std::string::npos;
    for (std::size_t i = pos; i < json.size(); i++) {
        char c = json[i];
        if (in_str) {
            if (c == '\\' && i + 1 < json.size()) {
                i++;
            } else if (c == '"') {
                in_str = false;
            }
            continue;
        }
        if (c == '"') {
            in_str = true;
        } else if (c == '{') {
            if (depth == 0) obj_start = i;
            depth++;
        } else if (c == '}') {
            depth--;
            if (depth == 0 && obj_start != std::string::npos) {
                out.push_back(json.substr(obj_start, i - obj_start + 1));
                obj_start = std::string::npos;
            }
        } else if (c == ']' && depth == 0) {
            break;
        }
    }
    return out;
}

std::vector<std::string> parse_json_string_array(const std::string& json, const std::string& key) {
    std::vector<std::string> out;
    const std::string needle = "\"" + key + "\":[";
    std::size_t pos = json.find(needle);
    if (pos == std::string::npos) return out;
    pos += needle.size();
    while (pos < json.size() && json[pos] != ']') {
        if (json[pos] == '"') {
            pos++;
            std::string raw;
            while (pos < json.size()) {
                if (json[pos] == '\\' && pos + 1 < json.size()) {
                    raw += json[pos++];
                    raw += json[pos++];
                } else if (json[pos] == '"') {
                    pos++;
                    out.push_back(json_unescape(raw));
                    break;
                } else {
                    raw += json[pos++];
                }
            }
        } else {
            pos++;
        }
    }
    return out;
}

} // namespace

namespace {

std::string wcs_to_utf8_local(const wchar_t* ws) {
    if (ws == 0 || ws[0] == L'\0') return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, 0, 0, 0, 0);
    if (n <= 1) return std::string();
    std::string out(static_cast<std::size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, &out[0], n, 0, 0);
    return out;
}

bool looks_like_virtual_lan(const std::string& desc_lower, const std::string& alias_lower) {
    const char* keywords[] = {
        "tap-windows", "n2n", "zerotier", "tailscale", "radmin",
        "wireguard", "wintun", "hamachi", "easytier", "clash", "tun"
    };
    for (std::size_t i = 0; i < sizeof(keywords) / sizeof(keywords[0]); i++) {
        if (desc_lower.find(keywords[i]) != std::string::npos ||
            alias_lower.find(keywords[i]) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string to_lower_ascii(const std::string& s) {
    std::string out = s;
    for (std::size_t i = 0; i < out.size(); i++) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] - 'A' + 'a');
    }
    return out;
}

} // namespace

std::vector<local_addr_info> get_local_ipv4_addresses() {
    std::vector<local_addr_info> result;
    ULONG buf_len = 16384;
    std::vector<char> buffer(buf_len);
    PIP_ADAPTER_ADDRESSES addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
    ULONG rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                                 GAA_FLAG_SKIP_DNS_SERVER,
                                    0, addrs, &buf_len);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(buf_len);
        addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                               GAA_FLAG_SKIP_DNS_SERVER,
                                  0, addrs, &buf_len);
    }
    if (rc != NO_ERROR) {
        return result;
    }
    std::vector<local_addr_info> vlan_list;
    std::vector<local_addr_info> phys_list;
    for (PIP_ADAPTER_ADDRESSES cur = addrs; cur != 0; cur = cur->Next) {
        if (cur->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
            continue;
        }
        const std::string alias = wcs_to_utf8_local(cur->FriendlyName);
        const std::string desc = wcs_to_utf8_local(cur->Description);
        const bool is_vlan = looks_like_virtual_lan(to_lower_ascii(desc), to_lower_ascii(alias));
        // Physical adapters must be Up; virtual LAN adapters (like n2n TAP-Windows Adapter V9)
        // sometimes report Disconnected/NotPresent while still routing their 10.x.x.x IP.
        if (!is_vlan && cur->OperStatus != IfOperStatusUp) {
            continue;
        }
        for (PIP_ADAPTER_UNICAST_ADDRESS ua = cur->FirstUnicastAddress; ua != 0; ua = ua->Next) {
            if (ua->Address.lpSockaddr == 0 || ua->Address.lpSockaddr->sa_family != AF_INET) {
                continue;
            }
            const sockaddr_in* sin = reinterpret_cast<const sockaddr_in*>(ua->Address.lpSockaddr);
            char ip[INET_ADDRSTRLEN] = {};
            if (inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip)) != 0) {
                std::string ip_s(ip);
                if (ip_s.compare(0, 8, "169.254.") != 0 && ip_s != "0.0.0.0") {
                    local_addr_info info;
                    info.ip = ip_s;
                    info.is_virtual_lan = is_vlan;
                    if (is_vlan) {
                        std::string suffix =
                            (cur->OperStatus == IfOperStatusUp) ? "" : " (未连或待机)";
                        info.label = "虚拟局域网 - " + (alias.empty() ? desc : alias) + suffix;
                        vlan_list.push_back(info);
                    } else {
                        info.label = alias.empty() ? desc : alias;
                        phys_list.push_back(info);
                    }
                }
            }
        }
    }
    // Put virtual LAN (n2n / ZeroTier / Tailscale / Radmin) first so it is selected by default.
    result.insert(result.end(), vlan_list.begin(), vlan_list.end());
    result.insert(result.end(), phys_list.begin(), phys_list.end());
    return result;
}

bool query_game_status(game_status& out_status) {
    out_status = game_status();
    std::vector<uint16_t> open_ports = find_listening_broker_ports();
    for (std::size_t idx = 0; idx < open_ports.size(); idx++) {
        uint16_t port = open_ports[idx];
        std::string resp;
        if (!exchange_line(port, "STATUS", resp)) {
            continue;
        }
        bool ok = false;
        if (!find_json_bool(resp, "ok", ok) || !ok) {
            continue;
        }
        out_status.connected = true;
        out_status.control_port = port;
        find_json_string(resp, "product_id", out_status.product_id);
        find_json_string(resp, "display_name", out_status.display_name);
        find_json_string(resp, "puid", out_status.puid);
        int tmp = 0;
        if (find_json_int(resp, "mesh_port", tmp)) out_status.mesh_port = static_cast<uint16_t>(tmp);
        if (find_json_int(resp, "discovery_port", tmp))
            out_status.discovery_port = static_cast<uint16_t>(tmp);
        find_json_int(resp, "peer_count", out_status.peer_count);
        find_json_bool(resp, "rtc_sending", out_status.rtc_sending);
        out_status.direct_peers = parse_json_string_array(resp, "direct_peers");
        out_status.rtc_rooms = parse_json_string_array(resp, "rtc_rooms");

        std::vector<std::string> objs = split_json_objects_in_array(resp, "peers");
        for (std::size_t i = 0; i < objs.size(); i++) {
            peer_info p;
            find_json_string(objs[i], "puid", p.puid);
            find_json_string(objs[i], "display_name", p.display_name);
            out_status.peers.push_back(p);
        }
        return true;
    }
    return false;
}

bool query_rooms(uint16_t control_port, std::vector<room_info>& out_rooms) {
    out_rooms.clear();
    std::string resp;
    if (!exchange_line(control_port, "LIST_ROOMS", resp)) {
        return false;
    }
    std::vector<std::string> objs = split_json_objects_in_array(resp, "rooms");
    for (std::size_t i = 0; i < objs.size(); i++) {
        room_info r;
        find_json_string(objs[i], "candidate_id", r.candidate_id);
        find_json_string(objs[i], "kind", r.kind);
        find_json_string(objs[i], "room_id", r.room_id);
        find_json_string(objs[i], "owner_puid", r.owner_puid);
        find_json_string(objs[i], "owner_name", r.owner_name);
        find_json_string(objs[i], "bucket_id", r.bucket_id);
        find_json_string(objs[i], "map", r.map);
        find_json_int(objs[i], "players", r.players);
        find_json_int(objs[i], "max_players", r.max_players);
        find_json_bool(objs[i], "rtc_enabled", r.rtc_enabled);
        find_json_bool(objs[i], "is_local", r.is_local);
        out_rooms.push_back(r);
    }
    return true;
}

bool send_refresh(uint16_t control_port) {
    std::string resp;
    return exchange_line(control_port, "REFRESH", resp);
}

bool send_add_peer(uint16_t control_port, const std::string& spec, std::string& out_error) {
    std::string resp;
    if (!exchange_line(control_port, "ADD_PEER " + spec, resp)) {
        out_error = "无法连接到运行中的游戏实例";
        return false;
    }
    bool ok = false;
    if (find_json_bool(resp, "ok", ok) && ok) {
        return true;
    }
    find_json_string(resp, "error", out_error);
    if (out_error.empty()) out_error = "添加直连节点失败";
    return false;
}

bool send_remove_peer(uint16_t control_port, const std::string& spec) {
    std::string resp;
    return exchange_line(control_port, "REMOVE_PEER " + spec, resp);
}

bool send_join_room(uint16_t control_port, const std::string& candidate_id,
                    std::string& out_error) {
    std::string resp;
    if (!exchange_line(control_port, "JOIN " + candidate_id, resp)) {
        out_error = "无法连接到运行中的游戏实例";
        return false;
    }
    bool ok = false;
    if (find_json_bool(resp, "ok", ok) && ok) {
        return true;
    }
    find_json_string(resp, "error", out_error);
    if (out_error == "join_callback_unavailable") {
        out_error = "游戏当前尚未注册加入回调（请确保已进入游戏主菜单）";
    } else if (out_error.empty()) {
        out_error = "触发加入房间失败";
    }
    return false;
}

} // namespace ron_lan
