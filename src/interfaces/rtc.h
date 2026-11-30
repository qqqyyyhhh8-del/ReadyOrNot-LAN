#ifndef EOSR_INTERFACES_RTC_H
#define EOSR_INTERFACES_RTC_H

#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "eos_common.h"
#include "eos_rtc_admin_types.h"
#include "eos_rtc_audio_types.h"
#include "eos_rtc_types.h"

#include "common/types.h"
#include "core/frame_result.h"
#include "core/i_run_callback.h"
#include "core/i_run_network.h"
#include "net/messages.h"

struct OpusEncoder;
struct OpusDecoder;

namespace eosr {

class sdk_settings;
class callback_manager;
class message_router;
class sdk_connect;

// Native LAN EOS_RTC + EOS_RTCAudio + EOS_RTCAdmin implementation.
//
// Carries real-time voice between peers in the same RTC room using Opus-encoded 48kHz mono 10ms
// frames over the authenticated UDP datagram path (`datagram_rtc`). Hardware audio capture and
// playback run through miniaudio (WASAPI on Windows). Games that register AudioBeforeSend /
// AudioBeforeRender (such as UE5 / RedpointEOS proximity & radio voice) receive 10ms int16 PCM
// frames directly and can inspect, process, or silence them.
class sdk_rtc : public i_run_callback, public i_run_network {
public:
    static constexpr u32 kSampleRate = 48000;
    static constexpr u32 kChannels = 1;
    static constexpr u32 kFrameSamples = 480; // 10 ms at 48 kHz

    sdk_rtc(sdk_settings& settings, callback_manager& callbacks, message_router& network,
            sdk_connect& connect);
    ~sdk_rtc();

    sdk_rtc(const sdk_rtc&) = delete;
    sdk_rtc& operator=(const sdk_rtc&) = delete;

    void emu_init();
    void emu_deinit();

    // --- EOS_RTC ---
    void join_room(const EOS_RTC_JoinRoomOptions* options, void* client_data,
                   EOS_RTC_OnJoinRoomCallback delegate);
    void leave_room(const EOS_RTC_LeaveRoomOptions* options, void* client_data,
                    EOS_RTC_OnLeaveRoomCallback delegate);
    void block_participant(const EOS_RTC_BlockParticipantOptions* options, void* client_data,
                           EOS_RTC_OnBlockParticipantCallback delegate);
    EOS_NotificationId add_notify_disconnected(const EOS_RTC_AddNotifyDisconnectedOptions* options,
                                               void* client_data,
                                               EOS_RTC_OnDisconnectedCallback delegate);
    void remove_notify_disconnected(EOS_NotificationId id);
    EOS_NotificationId add_notify_participant_status_changed(
        const EOS_RTC_AddNotifyParticipantStatusChangedOptions* options, void* client_data,
        EOS_RTC_OnParticipantStatusChangedCallback delegate);
    void remove_notify_participant_status_changed(EOS_NotificationId id);
    EOS_NotificationId add_notify_room_before_join(
        const EOS_RTC_AddNotifyRoomBeforeJoinOptions* options, void* client_data,
        EOS_RTC_OnRoomBeforeJoinCallback delegate);
    void remove_notify_room_before_join(EOS_NotificationId id);
    EOS_EResult set_setting(const EOS_RTC_SetSettingOptions* options);
    EOS_EResult set_room_setting(const EOS_RTC_SetRoomSettingOptions* options);

    // Called by sdk_lobby when a lobby with bEnableRTCRoom is created/joined/left.
    void lobby_join_room(const std::string& room_name);
    void lobby_leave_room(const std::string& room_name);
    bool is_in_room(const std::string& room_name) const;

    // --- EOS_RTCAdmin ---
    void admin_query_join_room_token(const EOS_RTCAdmin_QueryJoinRoomTokenOptions* options,
                                     void* client_data,
                                     EOS_RTCAdmin_OnQueryJoinRoomTokenCompleteCallback delegate);
    EOS_EResult admin_copy_user_token_by_index(
        const EOS_RTCAdmin_CopyUserTokenByIndexOptions* options,
        EOS_RTCAdmin_UserToken** out_token) const;
    EOS_EResult admin_copy_user_token_by_user_id(
        const EOS_RTCAdmin_CopyUserTokenByUserIdOptions* options,
        EOS_RTCAdmin_UserToken** out_token) const;
    static void admin_release_user_token(EOS_RTCAdmin_UserToken* token);
    void admin_kick(const EOS_RTCAdmin_KickOptions* options, void* client_data,
                    EOS_RTCAdmin_OnKickCompleteCallback delegate);
    void admin_set_participant_hard_mute(
        const EOS_RTCAdmin_SetParticipantHardMuteOptions* options, void* client_data,
        EOS_RTCAdmin_OnSetParticipantHardMuteCompleteCallback delegate);

    // --- EOS_RTCAudio ---
    EOS_EResult send_audio(const EOS_RTCAudio_SendAudioOptions* options);
    void update_sending(const EOS_RTCAudio_UpdateSendingOptions* options, void* client_data,
                        EOS_RTCAudio_OnUpdateSendingCallback delegate);
    void update_receiving(const EOS_RTCAudio_UpdateReceivingOptions* options, void* client_data,
                          EOS_RTCAudio_OnUpdateReceivingCallback delegate);
    void update_sending_volume(const EOS_RTCAudio_UpdateSendingVolumeOptions* options,
                               void* client_data,
                               EOS_RTCAudio_OnUpdateSendingVolumeCallback delegate);
    void update_receiving_volume(const EOS_RTCAudio_UpdateReceivingVolumeOptions* options,
                                 void* client_data,
                                 EOS_RTCAudio_OnUpdateReceivingVolumeCallback delegate);
    void update_participant_volume(const EOS_RTCAudio_UpdateParticipantVolumeOptions* options,
                                   void* client_data,
                                   EOS_RTCAudio_OnUpdateParticipantVolumeCallback delegate);

    EOS_NotificationId add_notify_participant_updated(
        const EOS_RTCAudio_AddNotifyParticipantUpdatedOptions* options, void* client_data,
        EOS_RTCAudio_OnParticipantUpdatedCallback delegate);
    void remove_notify_participant_updated(EOS_NotificationId id);
    EOS_NotificationId add_notify_audio_devices_changed(
        const EOS_RTCAudio_AddNotifyAudioDevicesChangedOptions* options, void* client_data,
        EOS_RTCAudio_OnAudioDevicesChangedCallback delegate);
    void remove_notify_audio_devices_changed(EOS_NotificationId id);
    EOS_NotificationId add_notify_audio_input_state(
        const EOS_RTCAudio_AddNotifyAudioInputStateOptions* options, void* client_data,
        EOS_RTCAudio_OnAudioInputStateCallback delegate);
    void remove_notify_audio_input_state(EOS_NotificationId id);
    EOS_NotificationId add_notify_audio_output_state(
        const EOS_RTCAudio_AddNotifyAudioOutputStateOptions* options, void* client_data,
        EOS_RTCAudio_OnAudioOutputStateCallback delegate);
    void remove_notify_audio_output_state(EOS_NotificationId id);

    EOS_NotificationId add_notify_audio_before_send(
        const EOS_RTCAudio_AddNotifyAudioBeforeSendOptions* options, void* client_data,
        EOS_RTCAudio_OnAudioBeforeSendCallback delegate);
    void remove_notify_audio_before_send(EOS_NotificationId id);
    EOS_NotificationId add_notify_audio_before_render(
        const EOS_RTCAudio_AddNotifyAudioBeforeRenderOptions* options, void* client_data,
        EOS_RTCAudio_OnAudioBeforeRenderCallback delegate);
    void remove_notify_audio_before_render(EOS_NotificationId id);

    void register_platform_user(const EOS_RTCAudio_RegisterPlatformUserOptions* options,
                                void* client_data,
                                EOS_RTCAudio_OnRegisterPlatformUserCallback delegate);
    void unregister_platform_user(const EOS_RTCAudio_UnregisterPlatformUserOptions* options,
                                  void* client_data,
                                  EOS_RTCAudio_OnUnregisterPlatformUserCallback delegate);

    void query_input_devices(const EOS_RTCAudio_QueryInputDevicesInformationOptions* options,
                             void* client_data,
                             EOS_RTCAudio_OnQueryInputDevicesInformationCallback delegate);
    u32 get_input_devices_count() const;
    EOS_EResult copy_input_device_by_index(u32 index,
                                           EOS_RTCAudio_InputDeviceInformation** out_info) const;
    static void release_input_device_info(EOS_RTCAudio_InputDeviceInformation* info);

    void query_output_devices(const EOS_RTCAudio_QueryOutputDevicesInformationOptions* options,
                              void* client_data,
                              EOS_RTCAudio_OnQueryOutputDevicesInformationCallback delegate);
    u32 get_output_devices_count() const;
    EOS_EResult copy_output_device_by_index(u32 index,
                                            EOS_RTCAudio_OutputDeviceInformation** out_info) const;
    static void release_output_device_info(EOS_RTCAudio_OutputDeviceInformation* info);

    void set_input_device_settings(const EOS_RTCAudio_SetInputDeviceSettingsOptions* options,
                                   void* client_data,
                                   EOS_RTCAudio_OnSetInputDeviceSettingsCallback delegate);
    void set_output_device_settings(const EOS_RTCAudio_SetOutputDeviceSettingsOptions* options,
                                    void* client_data,
                                    EOS_RTCAudio_OnSetOutputDeviceSettingsCallback delegate);

    // Status introspection for control broker / companion UI.
    std::vector<std::string> joined_rooms() const;
    bool is_sending_enabled() const;
    void set_hardware_audio_enabled(bool enabled) { hardware_audio_enabled_ = enabled; }

    // --- i_run_callback ---
    bool cb_run_frame();
    bool run_callbacks(frame_result& result);
    void free_callback(frame_result& result);

    // --- i_run_network ---
    bool on_network_message(const net_envelope& message);

    // Called from miniaudio capture/playback threads (public for C callback trampoline).
    void on_capture_pcm(const i16* frames, u32 frame_count);
    void on_playback_pcm(i16* out_frames, u32 frame_count);

private:
    struct device_entry {
        std::string id;
        std::string name;
        bool is_default;
        std::vector<u8> native_id_bytes;
    };

    struct audio_before_send_sub {
        EOS_NotificationId id;
        std::string room_name;
        EOS_ProductUserId local_user;
        void* client_data;
        EOS_RTCAudio_OnAudioBeforeSendCallback delegate;
    };

    struct audio_before_render_sub {
        EOS_NotificationId id;
        std::string room_name;
        EOS_ProductUserId local_user;
        bool unmixed;
        void* client_data;
        EOS_RTCAudio_OnAudioBeforeRenderCallback delegate;
    };

    struct peer_audio_stream {
        OpusDecoder* decoder;
        std::deque<std::vector<i16>> jitter_queue; // each element = kFrameSamples mono int16
        bool speaking;
        bool muted_by_local;
        float volume; // 0..100, 50 = unity
        std::chrono::steady_clock::time_point last_voice_time;

        peer_audio_stream()
            : decoder(0), speaking(false), muted_by_local(false), volume(50.0f) {}
    };

    struct room_state {
        std::string name;
        bool manual_input;
        bool manual_output;
        bool echo_enabled;
        EOS_ERTCAudioStatus sending_status;
        bool global_receiving_enabled;
        float sending_volume;   // 0..100, 50 = unity
        float receiving_volume; // 0..100, 50 = unity
        bool local_speaking;
        std::set<std::string> participants;
        std::set<std::string> blocked;
        std::map<std::string, peer_audio_stream> streams;

        room_state()
            : manual_input(false), manual_output(false), echo_enabled(false),
              sending_status(EOS_ERTCAudioStatus::EOS_RTCAS_Enabled),
              global_receiving_enabled(true), sending_volume(50.0f), receiving_volume(50.0f),
              local_speaking(false) {}
    };

    struct outgoing_voice_packet {
        std::string room_name;
        std::vector<u8> opus_bytes;
    };

    struct status_event {
        std::string room_name;
        std::string participant_id;
        EOS_ERTCParticipantStatus status;
    };

    struct speaking_event {
        std::string room_name;
        std::string participant_id;
        bool speaking;
        EOS_ERTCAudioStatus audio_status;
    };

    struct admin_token_query {
        u32 query_id;
        std::string room_name;
        std::vector<std::pair<std::string, std::string>> tokens; // puid -> token
    };

    void ensure_audio_devices_running();
    void stop_audio_devices();
    void refresh_device_lists();
    void process_input_frame_locked(const std::string& room_name, std::vector<i16>& pcm);
    void broadcast_room_control(message_type type, const std::string& room_name,
                                const std::string& dest_peer = std::string());
    void enqueue_participant_status(const std::string& room_name, const std::string& puid,
                                    EOS_ERTCParticipantStatus status);
    void enqueue_participant_updated(const std::string& room_name, const std::string& puid,
                                     bool speaking, EOS_ERTCAudioStatus audio_status);
    void flush_outgoing_voice();
    void flush_pending_events();
    void pump_manual_output_callbacks();
    void free_room_decoders(room_state& room);

    sdk_settings& settings_;
    callback_manager& callbacks_;
    message_router& network_;
    sdk_connect& connect_;

    mutable std::mutex audio_mutex_;
    std::map<std::string, room_state> rooms_;
    std::vector<audio_before_send_sub> before_send_subs_;
    std::vector<audio_before_render_sub> before_render_subs_;
    std::deque<outgoing_voice_packet> outgoing_voice_;
    std::vector<status_event> pending_status_events_;
    std::vector<speaking_event> pending_speaking_events_;

    std::vector<device_entry> input_devices_;
    std::vector<device_entry> output_devices_;
    std::string selected_input_id_;
    std::string selected_output_id_;

    std::vector<admin_token_query> admin_queries_;
    u32 next_query_id_;
    EOS_NotificationId next_audio_cb_id_;

    OpusEncoder* encoder_;
    std::vector<i16> capture_accum_;
    std::map<std::string, std::string> global_settings_;

    // Opaque pointers to miniaudio context & devices (defined in rtc.cpp so miniaudio.h stays private).
    void* ma_impl_;
    bool hardware_audio_enabled_;
    bool registered_;
};

} // namespace eosr

#endif
