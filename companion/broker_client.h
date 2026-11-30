#ifndef RON_COMPANION_BROKER_CLIENT_H
#define RON_COMPANION_BROKER_CLIENT_H

#include <cstdint>
#include <string>
#include <vector>

namespace ron_lan {

struct peer_info {
    std::string puid;
    std::string display_name;
};

struct room_info {
    std::string candidate_id;
    std::string kind; // "lobby" or "session"
    std::string room_id;
    std::string owner_puid;
    std::string owner_name;
    std::string bucket_id;
    std::string map;
    int players = 0;
    int max_players = 0;
    bool rtc_enabled = false;
    bool is_local = false;
};

struct game_status {
    bool connected = false;
    uint16_t control_port = 0;
    std::string product_id;
    std::string display_name;
    std::string puid;
    uint16_t mesh_port = 0;
    uint16_t discovery_port = 0;
    int peer_count = 0;
    std::vector<peer_info> peers;
    std::vector<std::string> direct_peers;
    std::vector<std::string> rtc_rooms;
    bool rtc_sending = false;
};

struct local_addr_info {
    std::string ip;
    std::string label; // e.g. "TAP-Windows Adapter V9"
    bool is_virtual_lan = false;
};

// Enumerate non-loopback IPv4 addresses on local adapters so the host can pick LAN or VPN (n2n/ZeroTier/Tailscale).
std::vector<local_addr_info> get_local_ipv4_addresses();

// Discover an active EOS-Reimagined game instance on 127.0.0.1:55850..55859.
bool query_game_status(game_status& out_status);
bool query_rooms(uint16_t control_port, std::vector<room_info>& out_rooms);
bool send_refresh(uint16_t control_port);
bool send_add_peer(uint16_t control_port, const std::string& spec, std::string& out_error);
bool send_remove_peer(uint16_t control_port, const std::string& spec);
bool send_join_room(uint16_t control_port, const std::string& candidate_id, std::string& out_error);

} // namespace ron_lan

#endif
