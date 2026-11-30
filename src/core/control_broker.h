#ifndef EOSR_CORE_CONTROL_BROKER_H
#define EOSR_CORE_CONTROL_BROKER_H

#include <chrono>
#include <map>
#include <string>
#include <vector>

#include "common/types.h"
#include "net/messages.h"
#include "platform/socket.h"

namespace eosr {

class sdk_settings;
class message_router;
class sdk_connect;
class sdk_lobby;
class sdk_sessions;
class sdk_rtc;

// Local loopback-only control server (127.0.0.1:55850..55859) for the RoN LAN Companion.
//
// Polled synchronously on EOS_Platform_Tick so every action (direct-peer dial, room discovery,
// JoinLobbyAccepted / JoinSessionAccepted trigger) runs on the game's callback thread without
// cross-thread races or injection. Speaks newline-delimited JSON commands framed by a magic
// prefix ("EOSRCTL1 ") so browser-originated HTTP requests are immediately rejected.
class control_broker {
public:
    static constexpr u16 kPortFirst = 55850;
    static constexpr u16 kPortLast = 55859;

    control_broker(sdk_settings& settings, message_router& network, sdk_connect& connect,
                   sdk_lobby& lobby, sdk_sessions& sessions, sdk_rtc& rtc);
    ~control_broker();

    control_broker(const control_broker&) = delete;
    control_broker& operator=(const control_broker&) = delete;

    bool start();
    void stop();
    void tick();

    bool is_running() const { return running_; }
    u16 bound_port() const { return bound_port_; }

private:
    struct client_conn {
        platform::socket sock;
        std::string recv_buf;
        std::string send_buf;
    };

    struct candidate_entry {
        std::string id;
        bool is_lobby; // true = lobby, false = session
        lobby_infos lobby_data;
        session_infos session_data;
    };

    void accept_clients();
    void poll_clients();
    void handle_command(client_conn& conn, const std::string& line);
    std::string build_status_json() const;
    std::string build_rooms_json();

    sdk_settings& settings_;
    message_router& network_;
    sdk_connect& connect_;
    sdk_lobby& lobby_;
    sdk_sessions& sessions_;
    sdk_rtc& rtc_;

    platform::socket listener_;
    u16 bound_port_;
    bool running_;
    std::vector<client_conn> clients_;
    std::map<std::string, candidate_entry> candidates_;
    std::chrono::steady_clock::time_point last_auto_search_;
};

} // namespace eosr

#endif
