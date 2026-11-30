#include "core/control_broker.h"

#include <cstring>

#include "common/json_writer.h"
#include "common/log.h"
#include "core/settings.h"
#include "interfaces/connect.h"
#include "interfaces/lobby.h"
#include "interfaces/rtc.h"
#include "interfaces/sessions.h"
#include "net/message_router.h"

namespace eosr {

namespace {

const char* const kProtocolPrefix = "EOSRCTL1 ";
const std::size_t kMaxLineLen = 4096;
const std::chrono::milliseconds kAutoSearchInterval(2500);

std::string trim_cr(const std::string& s) {
    std::size_t end = s.size();
    while (end > 0 && (s[end - 1] == '\r' || s[end - 1] == '\n' || s[end - 1] == ' ' ||
                       s[end - 1] == '\t')) {
        end--;
    }
    return s.substr(0, end);
}

std::string lobby_attr_string(const std::vector<session_attribute>& attrs, const char* key) {
    for (std::size_t i = 0; i < attrs.size(); i++) {
        if (attrs[i].key == key && attrs[i].value_type == 3) {
            return attrs[i].as_string;
        }
    }
    return std::string();
}

} // namespace

control_broker::control_broker(sdk_settings& settings, message_router& network,
                               sdk_connect& connect, sdk_lobby& lobby, sdk_sessions& sessions,
                               sdk_rtc& rtc)
    : settings_(settings),
      network_(network),
      connect_(connect),
      lobby_(lobby),
      sessions_(sessions),
      rtc_(rtc),
      bound_port_(0),
      running_(false) {
}

control_broker::~control_broker() {
    stop();
}

bool control_broker::start() {
    if (running_) {
        return true;
    }
    if (!listener_.open_tcp()) {
        return false;
    }
    bool bound = false;
    for (u16 port = kPortFirst; port <= kPortLast; port++) {
        if (listener_.bind(platform::endpoint(platform::ip_loopback, port))) {
            bound_port_ = port;
            bound = true;
            break;
        }
    }
    if (!bound) {
        listener_.close();
        return false;
    }
    if (!listener_.listen(8) || !listener_.set_nonblocking(true)) {
        listener_.close();
        bound_port_ = 0;
        return false;
    }
    running_ = true;
    log_info("control_broker: listening on 127.0.0.1:" +
             std::to_string(static_cast<unsigned>(bound_port_)));
    return true;
}

void control_broker::stop() {
    clients_.clear();
    candidates_.clear();
    listener_.close();
    bound_port_ = 0;
    running_ = false;
}

void control_broker::tick() {
    if (!running_) {
        return;
    }
    accept_clients();
    poll_clients();
}

void control_broker::accept_clients() {
    while (true) {
        platform::socket incoming;
        platform::endpoint peer;
        if (!listener_.accept(incoming, peer)) {
            break;
        }
        if (!incoming.set_nonblocking(true)) {
            continue;
        }
        if (clients_.size() >= 8) {
            continue;
        }
        client_conn c;
        c.sock = std::move(incoming);
        clients_.push_back(std::move(c));
    }
}

void control_broker::poll_clients() {
    std::size_t i = 0;
    while (i < clients_.size()) {
        client_conn& conn = clients_[i];
        bool closed = false;

        u8 buf[1024];
        while (true) {
            const int n = conn.sock.recv(buf, sizeof(buf));
            if (n > 0) {
                conn.recv_buf.append(reinterpret_cast<const char*>(buf),
                                     static_cast<std::size_t>(n));
                if (conn.recv_buf.size() > kMaxLineLen * 2) {
                    closed = true;
                    break;
                }
            } else if (n == 0 || conn.sock.last_error() != platform::sock_error::would_block) {
                closed = true;
                break;
            } else {
                break;
            }
        }

        while (!closed) {
            const std::size_t nl = conn.recv_buf.find('\n');
            if (nl == std::string::npos) {
                break;
            }
            const std::string line = trim_cr(conn.recv_buf.substr(0, nl));
            conn.recv_buf.erase(0, nl + 1);
            if (!line.empty()) {
                // Reject non-protocol traffic (e.g. HTTP from a browser).
                const std::size_t pfx = std::strlen(kProtocolPrefix);
                if (line.size() < pfx || line.compare(0, pfx, kProtocolPrefix) != 0) {
                    closed = true;
                    break;
                }
                handle_command(conn, line.substr(pfx));
            }
        }

        while (!closed && !conn.send_buf.empty()) {
            const int sent = conn.sock.send(reinterpret_cast<const u8*>(conn.send_buf.data()),
                                            conn.send_buf.size());
            if (sent > 0) {
                conn.send_buf.erase(0, static_cast<std::size_t>(sent));
            } else if (sent < 0 && conn.sock.last_error() == platform::sock_error::would_block) {
                break;
            } else {
                closed = true;
                break;
            }
        }

        if (closed) {
            clients_.erase(clients_.begin() + i);
            continue;
        }
        i++;
    }
}

void control_broker::handle_command(client_conn& conn, const std::string& cmd) {
    if (cmd == "STATUS") {
        conn.send_buf += build_status_json();
        conn.send_buf += "\n";
        return;
    }
    if (cmd == "REFRESH") {
        lobby_.trigger_companion_search();
        sessions_.trigger_companion_search();
        last_auto_search_ = std::chrono::steady_clock::now();
        conn.send_buf += "{\"ok\":true}\n";
        return;
    }
    if (cmd == "LIST_ROOMS") {
        // Build the JSON from the currently cached rooms FIRST, then trigger an async
        // refresh if due -- otherwise clearing the cache right before serializing causes
        // rooms to flicker empty every 2.5 seconds in the companion UI!
        conn.send_buf += build_rooms_json();
        conn.send_buf += "\n";
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        if (last_auto_search_ == std::chrono::steady_clock::time_point() ||
            now - last_auto_search_ >= kAutoSearchInterval) {
            lobby_.trigger_companion_search();
            sessions_.trigger_companion_search();
            last_auto_search_ = now;
        }
        return;
    }
    if (cmd.compare(0, 9, "ADD_PEER ") == 0) {
        const std::string spec = cmd.substr(9);
        const bool ok = network_.add_direct_peer(spec);
        if (ok) {
            lobby_.trigger_companion_search();
            sessions_.trigger_companion_search();
        }
        conn.send_buf += ok ? "{\"ok\":true}\n" : "{\"ok\":false,\"error\":\"invalid_peer\"}\n";
        return;
    }
    if (cmd.compare(0, 12, "REMOVE_PEER ") == 0) {
        const std::string spec = cmd.substr(12);
        const bool ok = network_.remove_direct_peer(spec);
        conn.send_buf += ok ? "{\"ok\":true}\n" : "{\"ok\":false,\"error\":\"not_found\"}\n";
        return;
    }
    if (cmd.compare(0, 5, "JOIN ") == 0) {
        const std::string cid = cmd.substr(5);
        std::map<std::string, candidate_entry>::const_iterator it = candidates_.find(cid);
        if (it == candidates_.end()) {
            conn.send_buf += "{\"ok\":false,\"error\":\"unknown_candidate\"}\n";
            return;
        }
        const bool fired = it->second.is_lobby
                               ? lobby_.trigger_join_lobby_accepted(it->second.lobby_data)
                               : sessions_.trigger_join_session_accepted(it->second.session_data);
        conn.send_buf +=
            fired ? "{\"ok\":true}\n" : "{\"ok\":false,\"error\":\"join_callback_unavailable\"}\n";
        return;
    }
    conn.send_buf += "{\"ok\":false,\"error\":\"unknown_command\"}\n";
}

std::string control_broker::build_status_json() const {
    json_writer j;
    j.begin_object();
    j.key("ok");
    j.value_bool(true);
    j.key("product_id");
    j.value_string(settings_.product_id());
    j.key("display_name");
    j.value_string(settings_.username());
    j.key("puid");
    j.value_string(settings_.product_user_id());
    j.key("mesh_port");
    j.value_uint(network_.mesh_port());
    j.key("discovery_port");
    j.value_uint(network_.discovery_port());
    j.key("control_port");
    j.value_uint(bound_port_);
    const std::vector<std::string> peers = network_.peer_ids();
    j.key("peer_count");
    j.value_uint(peers.size());
    j.key("peers");
    j.begin_array();
    for (std::size_t i = 0; i < peers.size(); i++) {
        j.begin_object();
        j.key("puid");
        j.value_string(peers[i]);
        j.key("display_name");
        j.value_string(connect_.peer_display_name(peers[i]));
        j.end_object();
    }
    j.end_array();
    const std::vector<std::string> dp = network_.direct_peers();
    j.key("direct_peers");
    j.begin_array();
    for (std::size_t i = 0; i < dp.size(); i++) {
        j.value_string(dp[i]);
    }
    j.end_array();
    const std::vector<std::string> voice_rooms = rtc_.joined_rooms();
    j.key("rtc_rooms");
    j.begin_array();
    for (std::size_t i = 0; i < voice_rooms.size(); i++) {
        j.value_string(voice_rooms[i]);
    }
    j.end_array();
    j.key("rtc_sending");
    j.value_bool(rtc_.is_sending_enabled());
    j.end_object();
    return j.str();
}

std::string control_broker::build_rooms_json() {
    candidates_.clear();
    json_writer j;
    j.begin_object();
    j.key("ok");
    j.value_bool(true);
    j.key("rooms");
    j.begin_array();

    // Put Sessions first because UE5 / Ready or Not joins multiplayer matches through
    // EOS_Sessions (e.g. "Lobby:<None>:RoN_Station_..."), while Lobbies carry party/voice.
    const std::vector<session_infos> sessions = sessions_.companion_discovered_sessions();
    for (std::size_t i = 0; i < sessions.size(); i++) {
        const session_infos& s = sessions[i];
        const std::string cid = "S:" + s.session_id;
        candidate_entry c;
        c.id = cid;
        c.is_lobby = false;
        c.session_data = s;
        candidates_[cid] = c;

        const bool is_local = (s.owner_id == settings_.product_user_id());
        const std::string host_name =
            is_local ? settings_.username() : connect_.peer_display_name(s.owner_id);

        j.begin_object();
        j.key("candidate_id");
        j.value_string(cid);
        j.key("kind");
        j.value_string("session");
        j.key("room_id");
        j.value_string(s.session_id);
        j.key("owner_puid");
        j.value_string(s.owner_id);
        j.key("owner_name");
        j.value_string(host_name.empty() ? s.owner_id.substr(0, 8) : host_name);
        j.key("bucket_id");
        j.value_string(s.bucket_id);
        j.key("map");
        j.value_string(lobby_attr_string(s.attributes, "MAPNAME"));
        j.key("players");
        j.value_uint(s.registered_players.size());
        j.key("max_players");
        j.value_uint(s.max_players);
        j.key("rtc_enabled");
        j.value_bool(true);
        j.key("is_local");
        j.value_bool(is_local);
        j.end_object();
    }

    const std::vector<lobby_infos> lobbies = lobby_.companion_discovered_lobbies();
    for (std::size_t i = 0; i < lobbies.size(); i++) {
        const lobby_infos& l = lobbies[i];
        // Filter out RedpointEOS internal cross-platform presence lobbies (not joinable games).
        if (l.bucket_id == "CrossPlatformPresence") {
            continue;
        }
        const std::string cid = "L:" + l.lobby_id;
        candidate_entry c;
        c.id = cid;
        c.is_lobby = true;
        c.lobby_data = l;
        candidates_[cid] = c;

        const bool is_local = (l.owner_id == settings_.product_user_id());
        const std::string host_name =
            is_local ? settings_.username() : connect_.peer_display_name(l.owner_id);
        std::string map_name = lobby_attr_string(l.attributes, "MAPNAME");
        if (map_name.empty()) {
            map_name = lobby_attr_string(l.attributes, "MAP");
        }

        j.begin_object();
        j.key("candidate_id");
        j.value_string(cid);
        j.key("kind");
        j.value_string("lobby");
        j.key("room_id");
        j.value_string(l.lobby_id);
        j.key("owner_puid");
        j.value_string(l.owner_id);
        j.key("owner_name");
        j.value_string(host_name.empty() ? l.owner_id.substr(0, 8) : host_name);
        j.key("bucket_id");
        j.value_string(l.bucket_id);
        j.key("map");
        j.value_string(map_name);
        j.key("players");
        j.value_uint(l.members.size());
        j.key("max_players");
        j.value_uint(l.max_members);
        j.key("rtc_enabled");
        j.value_bool(l.rtc_enabled);
        j.key("is_local");
        j.value_bool(is_local);
        j.end_object();
    }

    j.end_array();
    j.end_object();
    return j.str();
}

} // namespace eosr
