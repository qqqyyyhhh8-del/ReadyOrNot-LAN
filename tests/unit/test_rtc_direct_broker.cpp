#include "doctest.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "eos_connect_types.h"
#include "eos_lobby_types.h"
#include "eos_rtc_audio_types.h"
#include "eos_rtc_types.h"

#include "common/ids.h"
#include "core/callback_manager.h"
#include "core/control_broker.h"
#include "core/identity.h"
#include "core/settings.h"
#include "interfaces/connect.h"
#include "interfaces/lobby.h"
#include "interfaces/rtc.h"
#include "interfaces/sessions.h"
#include "net/message_router.h"
#include "platform/socket.h"

using namespace eosr;

namespace {

struct test_node {
    sdk_settings settings;
    callback_manager callbacks;
    message_router network;
    sdk_connect connect;
    sdk_lobby lobby;
    sdk_sessions sessions;
    sdk_rtc rtc;
    control_broker broker;

    test_node()
        : connect(settings, callbacks, network),
          lobby(settings, callbacks, network, connect),
          sessions(settings, callbacks, network, connect),
          rtc(settings, callbacks, network, connect),
          broker(settings, network, connect, lobby, sessions, rtc) {
        rtc.set_hardware_audio_enabled(false);
    }

    ~test_node() {
        broker.stop();
        rtc.emu_deinit();
        lobby.set_rtc(0);
        lobby.emu_deinit();
        sessions.emu_deinit();
        connect.emu_deinit();
        network.stop();
    }

    void init(const std::string& name, u16 disc_first, u16 disc_last, u16 fixed_mesh_port,
              bool disable_bcast, const std::vector<std::string>& direct) {
        EOS_Platform_Options opts = {};
        opts.ApiVersion = EOS_PLATFORM_OPTIONS_API_LATEST;
        opts.ProductId = "ron_lan_test_product";
        opts.SandboxId = "ron_lan_test_sandbox";
        opts.DeploymentId = "ron_lan_test_deploy";
        settings.apply_platform_options(&opts);
        settings.set_username(name);

        network.set_identity(settings.profile(), settings.product_id(), settings.sandbox_id(),
                             settings.deployment_id());
        net_config cfg;
        cfg.discovery_port_first = disc_first;
        cfg.discovery_port_last = disc_last;
        cfg.mesh_port = fixed_mesh_port;
        cfg.disable_broadcast = disable_bcast;
        cfg.direct_peers = direct;
        network.set_config(cfg);
        REQUIRE(network.start());

        connect.emu_init();
        lobby.set_rtc(&rtc);
        lobby.emu_init();
        sessions.emu_init();
        rtc.emu_init();

        EOS_Connect_Credentials creds = {};
        creds.ApiVersion = EOS_CONNECT_CREDENTIALS_API_LATEST;
        creds.Token = "offline";
        creds.Type = EOS_EExternalCredentialType::EOS_ECT_DEVICEID_ACCESS_TOKEN;
        EOS_Connect_LoginOptions login = {};
        login.ApiVersion = EOS_CONNECT_LOGIN_API_LATEST;
        login.Credentials = &creds;
        connect.login(&login, 0, [](const EOS_Connect_LoginCallbackInfo*) {});
    }

    void tick() {
        network.cb_run_frame();
        broker.tick();
        callbacks.tick();
    }
};

void pump_both(test_node& a, test_node& b, int steps) {
    for (int i = 0; i < steps; i++) {
        a.tick();
        b.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

struct render_capture {
    int callbacks = 0;
    double max_rms = 0.0;
    std::string last_peer;
};

void EOS_CALL on_before_render(const EOS_RTCAudio_AudioBeforeRenderCallbackInfo* info) {
    render_capture* cap = static_cast<render_capture*>(info->ClientData);
    cap->callbacks++;
    if (info->ParticipantId != 0 && info->ParticipantId->valid) {
        cap->last_peer = info->ParticipantId->id_str;
    }
    if (info->Buffer != 0 && info->Buffer->Frames != 0 && info->Buffer->FramesCount > 0) {
        double sum = 0.0;
        for (u32 i = 0; i < info->Buffer->FramesCount; i++) {
            double s = static_cast<double>(info->Buffer->Frames[i]);
            sum += s * s;
        }
        double rms = std::sqrt(sum / static_cast<double>(info->Buffer->FramesCount));
        if (rms > cap->max_rms) cap->max_rms = rms;
    }
}

struct speaking_capture {
    bool saw_speaking = false;
};

void EOS_CALL on_participant_updated(const EOS_RTCAudio_ParticipantUpdatedCallbackInfo* info) {
    speaking_capture* cap = static_cast<speaking_capture*>(info->ClientData);
    if (info->bSpeaking == EOS_TRUE) {
        cap->saw_speaking = true;
    }
}

struct join_accepted_capture {
    bool fired = false;
    EOS_UI_EventId event_id = 0;
};

void EOS_CALL on_join_lobby_accepted(const EOS_Lobby_JoinLobbyAcceptedCallbackInfo* info) {
    join_accepted_capture* cap = static_cast<join_accepted_capture*>(info->ClientData);
    cap->fired = true;
    cap->event_id = info->UiEventId;
}

std::string broker_exchange(u16 port, const std::string& command) {
    platform::socket s;
    REQUIRE(s.open_tcp());
    REQUIRE(s.connect(platform::endpoint(platform::ip_loopback, port)));
    const std::string wire = "EOSRCTL1 " + command + "\n";
    REQUIRE(s.send(reinterpret_cast<const u8*>(wire.data()), wire.size()) ==
            static_cast<int>(wire.size()));
    return std::string();
}

} // namespace

TEST_CASE("direct IP peer connects without broadcast, carries Opus voice, and serves control broker") {
    REQUIRE(platform::net_init());

    test_node host;
    host.init("HostSWAT", 56100, 56105, 56200, true, std::vector<std::string>());
    REQUIRE(host.network.mesh_port() >= 56200);

    std::vector<std::string> direct;
    direct.push_back("127.0.0.1:" + std::to_string(host.network.mesh_port()));

    test_node client;
    client.init("ClientSWAT", 56110, 56115, 0, true, direct);
    REQUIRE(client.broker.start());

    // Wait for Direct IP Noise XX handshake and Connect roster exchange with broadcast disabled.
    pump_both(host, client, 40);
    REQUIRE(host.connect.known_peer_count() == 1);
    REQUIRE(client.connect.known_peer_count() == 1);
    CHECK(client.connect.peer_display_name(host.settings.product_user_id()) == "HostSWAT");

    // Host creates an RTC-enabled lobby.
    std::string created_lobby_id;
    EOS_Lobby_CreateLobbyOptions create_opts = {};
    create_opts.ApiVersion = EOS_LOBBY_CREATELOBBY_API_LATEST;
    create_opts.LocalUserId =
        id_registry::instance().get_product_user_id(host.settings.product_user_id());
    create_opts.MaxLobbyMembers = 5;
    create_opts.PermissionLevel = EOS_ELobbyPermissionLevel::EOS_LPL_PUBLICADVERTISED;
    create_opts.BucketId = "RoN_LAN";
    create_opts.bEnableRTCRoom = EOS_TRUE;
    host.lobby.create_lobby(
        &create_opts, &created_lobby_id, [](const EOS_Lobby_CreateLobbyCallbackInfo* info) {
            if (info->ResultCode == EOS_EResult::EOS_Success && info->LobbyId != 0) {
                *static_cast<std::string*>(info->ClientData) = info->LobbyId;
            }
        });
    pump_both(host, client, 10);
    REQUIRE_FALSE(created_lobby_id.empty());

    // Verify lobby auto-joined its RTC voice room.
    EOS_Lobby_IsRTCRoomConnectedOptions rtc_check = {};
    rtc_check.ApiVersion = EOS_LOBBY_ISRTCROOMCONNECTED_API_LATEST;
    rtc_check.LobbyId = created_lobby_id.c_str();
    rtc_check.LocalUserId = create_opts.LocalUserId;
    CHECK(host.lobby.is_rtc_room_connected(&rtc_check) == EOS_TRUE);

    // Client registers JoinLobbyAccepted and queries rooms via local control broker.
    join_accepted_capture join_cap;
    REQUIRE(client.lobby.add_notify_join_lobby_accepted(&join_cap, on_join_lobby_accepted) != 0);

    // Open a non-blocking control client to client.broker and run STATUS + LIST_ROOMS + JOIN.
    platform::socket ctl;
    REQUIRE(ctl.open_tcp());
    REQUIRE(ctl.connect(platform::endpoint(platform::ip_loopback, client.broker.bound_port())));
    REQUIRE(ctl.set_nonblocking(true));

    auto send_cmd = [&](const std::string& cmd) -> std::string {
        const std::string line = "EOSRCTL1 " + cmd + "\n";
        ctl.send(reinterpret_cast<const u8*>(line.data()), line.size());
        std::string resp;
        for (int i = 0; i < 40; i++) {
            host.tick();
            client.tick();
            u8 buf[1024];
            int n = ctl.recv(buf, sizeof(buf));
            if (n > 0) {
                resp.append(reinterpret_cast<const char*>(buf), static_cast<std::size_t>(n));
                if (resp.find('\n') != std::string::npos) break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return resp;
    };

    const std::string status_resp = send_cmd("STATUS");
    CHECK(status_resp.find("\"peer_count\":1") != std::string::npos);

    // Trigger companion search then fetch discovered rooms.
    send_cmd("REFRESH");
    pump_both(host, client, 15);
    const std::string rooms_resp = send_cmd("LIST_ROOMS");
    CHECK(rooms_resp.find(created_lobby_id) != std::string::npos);
    CHECK(rooms_resp.find("\"owner_name\":\"HostSWAT\"") != std::string::npos);

    // Extract candidate_id ("L1" etc.) and trigger JOIN.
    const std::size_t cid_pos = rooms_resp.find("\"candidate_id\":\"");
    REQUIRE(cid_pos != std::string::npos);
    const std::size_t cid_start = cid_pos + 16;
    const std::size_t cid_end = rooms_resp.find('"', cid_start);
    const std::string cid = rooms_resp.substr(cid_start, cid_end - cid_start);

    const std::string join_resp = send_cmd("JOIN " + cid);
    CHECK(join_resp.find("\"ok\":true") != std::string::npos);
    pump_both(host, client, 5);
    REQUIRE(join_cap.fired);
    REQUIRE(join_cap.event_id != 0);

    // Resolve the UiEventId into a LobbyDetails handle, exactly as UE5/RedpointEOS does.
    EOS_Lobby_CopyLobbyDetailsHandleByUiEventIdOptions copy_opts = {};
    copy_opts.ApiVersion = EOS_LOBBY_COPYLOBBYDETAILSHANDLEBYUIEVENTID_API_LATEST;
    copy_opts.UiEventId = join_cap.event_id;
    EOS_HLobbyDetails details = 0;
    CHECK(client.lobby.copy_lobby_details_handle_by_ui_event_id(&copy_opts, &details) ==
          EOS_EResult::EOS_Success);
    REQUIRE(details != 0);
    client.lobby.details_release(details);

    // Now test end-to-end Opus voice over encrypted UDP between host and client.
    const std::string voice_room = "rtc:" + created_lobby_id;
    EOS_RTC_JoinRoomOptions c_join = {};
    c_join.ApiVersion = EOS_RTC_JOINROOM_API_LATEST;
    c_join.LocalUserId =
        id_registry::instance().get_product_user_id(client.settings.product_user_id());
    c_join.RoomName = voice_room.c_str();
    c_join.bManualAudioInputEnabled = EOS_TRUE;
    c_join.bManualAudioOutputEnabled = EOS_TRUE;
    client.rtc.join_room(&c_join, 0, [](const EOS_RTC_JoinRoomCallbackInfo*) {});

    render_capture rcap;
    EOS_RTCAudio_AddNotifyAudioBeforeRenderOptions br_opts = {};
    br_opts.ApiVersion = EOS_RTCAUDIO_ADDNOTIFYAUDIOBEFORERENDER_API_LATEST;
    br_opts.LocalUserId = c_join.LocalUserId;
    br_opts.RoomName = voice_room.c_str();
    br_opts.bUnmixedAudio = EOS_TRUE;
    REQUIRE(client.rtc.add_notify_audio_before_render(&br_opts, &rcap, on_before_render) != 0);

    speaking_capture scap;
    EOS_RTCAudio_AddNotifyParticipantUpdatedOptions pu_opts = {};
    pu_opts.ApiVersion = EOS_RTCAUDIO_ADDNOTIFYPARTICIPANTUPDATED_API_LATEST;
    pu_opts.LocalUserId = c_join.LocalUserId;
    pu_opts.RoomName = voice_room.c_str();
    REQUIRE(client.rtc.add_notify_participant_updated(&pu_opts, &scap, on_participant_updated) != 0);

    pump_both(host, client, 10);

    // Feed 5 frames (50ms) of a 440Hz sine wave into host's RTC voice channel.
    std::vector<i16> sine(sdk_rtc::kFrameSamples, 0);
    for (u32 f = 0; f < 5; f++) {
        for (u32 i = 0; i < sdk_rtc::kFrameSamples; i++) {
            const double t = static_cast<double>(f * sdk_rtc::kFrameSamples + i) / 48000.0;
            sine[i] = static_cast<i16>(12000.0 * std::sin(2.0 * 3.14159265 * 440.0 * t));
        }
        EOS_RTCAudio_AudioBuffer abuf = {};
        abuf.ApiVersion = EOS_RTCAUDIO_AUDIOBUFFER_API_LATEST;
        abuf.Frames = sine.data();
        abuf.FramesCount = sdk_rtc::kFrameSamples;
        abuf.SampleRate = sdk_rtc::kSampleRate;
        abuf.Channels = sdk_rtc::kChannels;

        EOS_RTCAudio_SendAudioOptions send_opts = {};
        send_opts.ApiVersion = EOS_RTCAUDIO_SENDAUDIO_API_LATEST;
        send_opts.LocalUserId = create_opts.LocalUserId;
        send_opts.RoomName = voice_room.c_str();
        send_opts.Buffer = &abuf;
        REQUIRE(host.rtc.send_audio(&send_opts) == EOS_EResult::EOS_Success);
        pump_both(host, client, 4);
    }

    CHECK(rcap.callbacks >= 3);
    CHECK(rcap.max_rms > 1000.0);
    CHECK(rcap.last_peer == host.settings.product_user_id());
    CHECK(scap.saw_speaking);

    // Verify Connect DeviceID & IdToken helpers for RedpointEOS.
    EOS_Connect_CopyIdTokenOptions tok_opts = {};
    tok_opts.ApiVersion = EOS_CONNECT_COPYIDTOKEN_API_LATEST;
    tok_opts.LocalUserId = create_opts.LocalUserId;
    EOS_Connect_IdToken* tok = 0;
    CHECK(host.connect.copy_id_token(&tok_opts, &tok) == EOS_EResult::EOS_Success);
    REQUIRE(tok != 0);
    CHECK(tok->JsonWebToken != 0);
    sdk_connect::release_id_token(tok);
}
