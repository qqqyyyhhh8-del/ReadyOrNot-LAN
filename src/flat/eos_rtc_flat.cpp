// Flat C ABI trampolines for EOS_RTC, EOS_RTCAdmin, and EOS_RTCAudio.
#include "eos_rtc.h"
#include "eos_rtc_admin.h"
#include "eos_rtc_audio.h"

#include "common/types.h"
#include "core/platform.h"
#include "core/runtime.h"
#include "core/stub_completion.h"
#include "core/trace_event.h"
#include "core/tracer.h"
#include "interfaces/rtc.h"

namespace {

eosr::sdk_rtc* checked_rtc(EOS_HRTC handle) {
    eosr::sdk_platform* platform = eosr::platform_current();
    if (platform == 0 || !platform->is_created()) return 0;
    if (handle != reinterpret_cast<EOS_HRTC>(platform->interface_handle(eosr::if_rtc))) return 0;
    return reinterpret_cast<eosr::sdk_rtc*>(handle);
}

eosr::sdk_rtc* checked_rtc_admin(EOS_HRTCAdmin handle) {
    eosr::sdk_platform* platform = eosr::platform_current();
    if (platform == 0 || !platform->is_created()) return 0;
    if (handle != reinterpret_cast<EOS_HRTCAdmin>(platform->interface_handle(eosr::if_rtc_admin)))
        return 0;
    return &platform->rtc();
}

eosr::sdk_rtc* checked_rtc_audio(EOS_HRTCAudio handle) {
    eosr::sdk_platform* platform = eosr::platform_current();
    if (platform == 0 || !platform->is_created()) return 0;
    if (handle != reinterpret_cast<EOS_HRTCAudio>(&platform->rtc())) return 0;
    return &platform->rtc();
}

} // namespace

// --- EOS_RTC ---

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTC_AddNotifyDisconnected(
    EOS_HRTC Handle, const EOS_RTC_AddNotifyDisconnectedOptions* Options, void* ClientData,
    const EOS_RTC_OnDisconnectedCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_AddNotifyDisconnected",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    const EOS_NotificationId id =
        rtc != 0 ? rtc->add_notify_disconnected(Options, ClientData, CompletionDelegate) : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTC_AddNotifyParticipantStatusChanged(
    EOS_HRTC Handle, const EOS_RTC_AddNotifyParticipantStatusChangedOptions* Options,
    void* ClientData, const EOS_RTC_OnParticipantStatusChangedCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_AddNotifyParticipantStatusChanged",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    const EOS_NotificationId id =
        rtc != 0
            ? rtc->add_notify_participant_status_changed(Options, ClientData, CompletionDelegate)
            : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTC_AddNotifyRoomBeforeJoin(
    EOS_HRTC Handle, const EOS_RTC_AddNotifyRoomBeforeJoinOptions* Options, void* ClientData,
    const EOS_RTC_OnRoomBeforeJoinCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_AddNotifyRoomBeforeJoin",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    const EOS_NotificationId id =
        rtc != 0 ? rtc->add_notify_room_before_join(Options, ClientData, CompletionDelegate) : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTC_AddNotifyRoomStatisticsUpdated(
    EOS_HRTC Handle, const EOS_RTC_AddNotifyRoomStatisticsUpdatedOptions* Options, void* ClientData,
    const EOS_RTC_OnRoomStatisticsUpdatedCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_AddNotifyRoomStatisticsUpdated",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    (void)Handle;
    const EOS_NotificationId id = eosr::stub_add_notification(
        ClientData, reinterpret_cast<eosr::completion_delegate>(CompletionDelegate),
        sizeof(EOS_RTC_RoomStatisticsUpdatedInfo), "RTCRoomStatisticsUpdated");
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(void) EOS_RTC_BlockParticipant(
    EOS_HRTC Handle, const EOS_RTC_BlockParticipantOptions* Options, void* ClientData,
    const EOS_RTC_OnBlockParticipantCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_BlockParticipant",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    if (rtc != 0) rtc->block_participant(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(EOS_HRTCAudio) EOS_RTC_GetAudioInterface(EOS_HRTC Handle) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_GetAudioInterface", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    EOS_HRTCAudio audio = reinterpret_cast<EOS_HRTCAudio>(rtc);
    return eosr::traced_handle(eosr_trace, audio, eosr::label_kind::handle);
}

EOS_DECLARE_FUNC(EOS_HRTCData) EOS_RTC_GetDataInterface(EOS_HRTC Handle) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_GetDataInterface", 0,
                                 eosr::call_mode::sync);
    (void)Handle;
    eosr_trace.returns(eosr::return_null_handle());
    return 0;
}

EOS_DECLARE_FUNC(void) EOS_RTC_JoinRoom(EOS_HRTC Handle, const EOS_RTC_JoinRoomOptions* Options,
                                        void* ClientData,
                                        const EOS_RTC_OnJoinRoomCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_JoinRoom",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    if (rtc != 0) rtc->join_room(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTC_LeaveRoom(EOS_HRTC Handle, const EOS_RTC_LeaveRoomOptions* Options,
                                         void* ClientData,
                                         const EOS_RTC_OnLeaveRoomCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_LeaveRoom",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    if (rtc != 0) rtc->leave_room(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTC_RemoveNotifyDisconnected(EOS_HRTC Handle,
                                                        EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_RemoveNotifyDisconnected", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    if (rtc != 0) rtc->remove_notify_disconnected(NotificationId);
}

EOS_DECLARE_FUNC(void) EOS_RTC_RemoveNotifyParticipantStatusChanged(
    EOS_HRTC Handle, EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTC_RemoveNotifyParticipantStatusChanged", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    if (rtc != 0) rtc->remove_notify_participant_status_changed(NotificationId);
}

EOS_DECLARE_FUNC(void) EOS_RTC_RemoveNotifyRoomBeforeJoin(EOS_HRTC Handle,
                                                          EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_RemoveNotifyRoomBeforeJoin", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    if (rtc != 0) rtc->remove_notify_room_before_join(NotificationId);
}

EOS_DECLARE_FUNC(void) EOS_RTC_RemoveNotifyRoomStatisticsUpdated(
    EOS_HRTC Handle, EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_RemoveNotifyRoomStatisticsUpdated",
                                 0, eosr::call_mode::sync);
    (void)Handle;
    eosr::stub_remove_notification(NotificationId);
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTC_SetRoomSetting(EOS_HRTC Handle,
                                                     const EOS_RTC_SetRoomSettingOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_SetRoomSetting",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    return eosr::traced_result(
        eosr_trace, rtc != 0 ? rtc->set_room_setting(Options) : EOS_EResult::EOS_InvalidParameters);
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTC_SetSetting(EOS_HRTC Handle,
                                                 const EOS_RTC_SetSettingOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTC_SetSetting",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc(Handle);
    return eosr::traced_result(
        eosr_trace, rtc != 0 ? rtc->set_setting(Options) : EOS_EResult::EOS_InvalidParameters);
}

// --- EOS_RTCAdmin ---

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAdmin_CopyUserTokenByIndex(
    EOS_HRTCAdmin Handle, const EOS_RTCAdmin_CopyUserTokenByIndexOptions* Options,
    EOS_RTCAdmin_UserToken** OutUserToken) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAdmin_CopyUserTokenByIndex",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_admin(Handle);
    if (rtc == 0) {
        if (OutUserToken != 0) *OutUserToken = 0;
        return eosr::traced_result(eosr_trace, EOS_EResult::EOS_InvalidParameters);
    }
    return eosr::traced_result(eosr_trace,
                               rtc->admin_copy_user_token_by_index(Options, OutUserToken));
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAdmin_CopyUserTokenByUserId(
    EOS_HRTCAdmin Handle, const EOS_RTCAdmin_CopyUserTokenByUserIdOptions* Options,
    EOS_RTCAdmin_UserToken** OutUserToken) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAdmin_CopyUserTokenByUserId",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_admin(Handle);
    if (rtc == 0) {
        if (OutUserToken != 0) *OutUserToken = 0;
        return eosr::traced_result(eosr_trace, EOS_EResult::EOS_InvalidParameters);
    }
    return eosr::traced_result(eosr_trace,
                               rtc->admin_copy_user_token_by_user_id(Options, OutUserToken));
}

EOS_DECLARE_FUNC(void) EOS_RTCAdmin_Kick(EOS_HRTCAdmin Handle,
                                         const EOS_RTCAdmin_KickOptions* Options, void* ClientData,
                                         const EOS_RTCAdmin_OnKickCompleteCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAdmin_Kick",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_admin(Handle);
    if (rtc != 0) rtc->admin_kick(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAdmin_QueryJoinRoomToken(
    EOS_HRTCAdmin Handle, const EOS_RTCAdmin_QueryJoinRoomTokenOptions* Options, void* ClientData,
    const EOS_RTCAdmin_OnQueryJoinRoomTokenCompleteCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAdmin_QueryJoinRoomToken",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_admin(Handle);
    if (rtc != 0) rtc->admin_query_join_room_token(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAdmin_SetParticipantHardMute(
    EOS_HRTCAdmin Handle, const EOS_RTCAdmin_SetParticipantHardMuteOptions* Options,
    void* ClientData, const EOS_RTCAdmin_OnSetParticipantHardMuteCompleteCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAdmin_SetParticipantHardMute",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_admin(Handle);
    if (rtc != 0) rtc->admin_set_participant_hard_mute(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAdmin_UserToken_Release(EOS_RTCAdmin_UserToken* UserToken) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAdmin_UserToken_Release", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc::admin_release_user_token(UserToken);
}

// --- EOS_RTCAudio ---

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTCAudio_AddNotifyAudioBeforeRender(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_AddNotifyAudioBeforeRenderOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnAudioBeforeRenderCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_AddNotifyAudioBeforeRender",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    const EOS_NotificationId id =
        rtc != 0 ? rtc->add_notify_audio_before_render(Options, ClientData, CompletionDelegate) : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTCAudio_AddNotifyAudioBeforeSend(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_AddNotifyAudioBeforeSendOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnAudioBeforeSendCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_AddNotifyAudioBeforeSend",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    const EOS_NotificationId id =
        rtc != 0 ? rtc->add_notify_audio_before_send(Options, ClientData, CompletionDelegate) : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTCAudio_AddNotifyAudioDevicesChanged(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_AddNotifyAudioDevicesChangedOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnAudioDevicesChangedCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_AddNotifyAudioDevicesChanged",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    const EOS_NotificationId id =
        rtc != 0 ? rtc->add_notify_audio_devices_changed(Options, ClientData, CompletionDelegate)
                 : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTCAudio_AddNotifyAudioInputState(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_AddNotifyAudioInputStateOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnAudioInputStateCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_AddNotifyAudioInputState",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    const EOS_NotificationId id =
        rtc != 0 ? rtc->add_notify_audio_input_state(Options, ClientData, CompletionDelegate) : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTCAudio_AddNotifyAudioOutputState(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_AddNotifyAudioOutputStateOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnAudioOutputStateCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_AddNotifyAudioOutputState",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    const EOS_NotificationId id =
        rtc != 0 ? rtc->add_notify_audio_output_state(Options, ClientData, CompletionDelegate) : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_NotificationId) EOS_RTCAudio_AddNotifyParticipantUpdated(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_AddNotifyParticipantUpdatedOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnParticipantUpdatedCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_AddNotifyParticipantUpdated",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    const EOS_NotificationId id =
        rtc != 0 ? rtc->add_notify_participant_updated(Options, ClientData, CompletionDelegate) : 0;
    return eosr::traced_notification(eosr_trace, id);
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAudio_CopyInputDeviceInformationByIndex(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_CopyInputDeviceInformationByIndexOptions* Options,
    EOS_RTCAudio_InputDeviceInformation** OutInputDeviceInformation) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_CopyInputDeviceInformationByIndex",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc == 0 || Options == 0) {
        if (OutInputDeviceInformation != 0) *OutInputDeviceInformation = 0;
        return eosr::traced_result(eosr_trace, EOS_EResult::EOS_InvalidParameters);
    }
    return eosr::traced_result(
        eosr_trace, rtc->copy_input_device_by_index(Options->DeviceIndex, OutInputDeviceInformation));
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAudio_CopyOutputDeviceInformationByIndex(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_CopyOutputDeviceInformationByIndexOptions* Options,
    EOS_RTCAudio_OutputDeviceInformation** OutOutputDeviceInformation) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_CopyOutputDeviceInformationByIndex",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc == 0 || Options == 0) {
        if (OutOutputDeviceInformation != 0) *OutOutputDeviceInformation = 0;
        return eosr::traced_result(eosr_trace, EOS_EResult::EOS_InvalidParameters);
    }
    return eosr::traced_result(
        eosr_trace,
        rtc->copy_output_device_by_index(Options->DeviceIndex, OutOutputDeviceInformation));
}

EOS_DECLARE_FUNC(const EOS_RTCAudio_AudioInputDeviceInfo*) EOS_RTCAudio_GetAudioInputDeviceByIndex(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_GetAudioInputDeviceByIndexOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_GetAudioInputDeviceByIndex",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    (void)Handle;
    (void)Options;
    eosr_trace.returns(eosr::return_null_handle());
    return 0;
}

EOS_DECLARE_FUNC(uint32_t) EOS_RTCAudio_GetAudioInputDevicesCount(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_GetAudioInputDevicesCountOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_GetAudioInputDevicesCount",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    return eosr::traced_count(eosr_trace, rtc != 0 ? rtc->get_input_devices_count() : 0u);
}

EOS_DECLARE_FUNC(const EOS_RTCAudio_AudioOutputDeviceInfo*) EOS_RTCAudio_GetAudioOutputDeviceByIndex(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_GetAudioOutputDeviceByIndexOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_GetAudioOutputDeviceByIndex",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    (void)Handle;
    (void)Options;
    eosr_trace.returns(eosr::return_null_handle());
    return 0;
}

EOS_DECLARE_FUNC(uint32_t) EOS_RTCAudio_GetAudioOutputDevicesCount(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_GetAudioOutputDevicesCountOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_GetAudioOutputDevicesCount",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    return eosr::traced_count(eosr_trace, rtc != 0 ? rtc->get_output_devices_count() : 0u);
}

EOS_DECLARE_FUNC(uint32_t) EOS_RTCAudio_GetInputDevicesCount(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_GetInputDevicesCountOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_GetInputDevicesCount",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    return eosr::traced_count(eosr_trace, rtc != 0 ? rtc->get_input_devices_count() : 0u);
}

EOS_DECLARE_FUNC(uint32_t) EOS_RTCAudio_GetOutputDevicesCount(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_GetOutputDevicesCountOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_GetOutputDevicesCount",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    return eosr::traced_count(eosr_trace, rtc != 0 ? rtc->get_output_devices_count() : 0u);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_QueryInputDevicesInformation(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_QueryInputDevicesInformationOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnQueryInputDevicesInformationCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_QueryInputDevicesInformation",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->query_input_devices(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_QueryOutputDevicesInformation(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_QueryOutputDevicesInformationOptions* Options,
    void* ClientData,
    const EOS_RTCAudio_OnQueryOutputDevicesInformationCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_QueryOutputDevicesInformation",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->query_output_devices(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAudio_RegisterPlatformAudioUser(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_RegisterPlatformAudioUserOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_RegisterPlatformAudioUser",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    (void)Handle;
    (void)Options;
    return eosr::traced_result(eosr_trace, EOS_EResult::EOS_Success);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_RegisterPlatformUser(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_RegisterPlatformUserOptions* Options, void* ClientData,
    const EOS_RTCAudio_OnRegisterPlatformUserCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_RegisterPlatformUser",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->register_platform_user(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_RemoveNotifyAudioBeforeRender(
    EOS_HRTCAudio Handle, EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_RemoveNotifyAudioBeforeRender", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->remove_notify_audio_before_render(NotificationId);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_RemoveNotifyAudioBeforeSend(
    EOS_HRTCAudio Handle, EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_RemoveNotifyAudioBeforeSend",
                                 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->remove_notify_audio_before_send(NotificationId);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_RemoveNotifyAudioDevicesChanged(
    EOS_HRTCAudio Handle, EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_RemoveNotifyAudioDevicesChanged", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->remove_notify_audio_devices_changed(NotificationId);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_RemoveNotifyAudioInputState(
    EOS_HRTCAudio Handle, EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_RemoveNotifyAudioInputState",
                                 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->remove_notify_audio_input_state(NotificationId);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_RemoveNotifyAudioOutputState(
    EOS_HRTCAudio Handle, EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_RemoveNotifyAudioOutputState",
                                 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->remove_notify_audio_output_state(NotificationId);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_RemoveNotifyParticipantUpdated(
    EOS_HRTCAudio Handle, EOS_NotificationId NotificationId) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_RemoveNotifyParticipantUpdated", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->remove_notify_participant_updated(NotificationId);
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAudio_SendAudio(EOS_HRTCAudio Handle,
                                                     const EOS_RTCAudio_SendAudioOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_SendAudio",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    return eosr::traced_result(
        eosr_trace, rtc != 0 ? rtc->send_audio(Options) : EOS_EResult::EOS_InvalidParameters);
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAudio_SetAudioInputSettings(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_SetAudioInputSettingsOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_SetAudioInputSettings",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    (void)Handle;
    (void)Options;
    return eosr::traced_result(eosr_trace, EOS_EResult::EOS_Success);
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAudio_SetAudioOutputSettings(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_SetAudioOutputSettingsOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_SetAudioOutputSettings",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    (void)Handle;
    (void)Options;
    return eosr::traced_result(eosr_trace, EOS_EResult::EOS_Success);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_SetInputDeviceSettings(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_SetInputDeviceSettingsOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnSetInputDeviceSettingsCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_SetInputDeviceSettings",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->set_input_device_settings(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_SetOutputDeviceSettings(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_SetOutputDeviceSettingsOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnSetOutputDeviceSettingsCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_SetOutputDeviceSettings",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->set_output_device_settings(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(EOS_EResult) EOS_RTCAudio_UnregisterPlatformAudioUser(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_UnregisterPlatformAudioUserOptions* Options) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_UnregisterPlatformAudioUser",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::sync);
    (void)Handle;
    (void)Options;
    return eosr::traced_result(eosr_trace, EOS_EResult::EOS_Success);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_UnregisterPlatformUser(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_UnregisterPlatformUserOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnUnregisterPlatformUserCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_UnregisterPlatformUser",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->unregister_platform_user(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_UpdateParticipantVolume(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_UpdateParticipantVolumeOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnUpdateParticipantVolumeCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_UpdateParticipantVolume",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->update_participant_volume(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_UpdateReceiving(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_UpdateReceivingOptions* Options, void* ClientData,
    const EOS_RTCAudio_OnUpdateReceivingCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_UpdateReceiving",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->update_receiving(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_UpdateReceivingVolume(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_UpdateReceivingVolumeOptions* Options,
    void* ClientData, const EOS_RTCAudio_OnUpdateReceivingVolumeCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_UpdateReceivingVolume",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->update_receiving_volume(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_UpdateSending(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_UpdateSendingOptions* Options, void* ClientData,
    const EOS_RTCAudio_OnUpdateSendingCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_UpdateSending",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->update_sending(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_UpdateSendingVolume(
    EOS_HRTCAudio Handle, const EOS_RTCAudio_UpdateSendingVolumeOptions* Options, void* ClientData,
    const EOS_RTCAudio_OnUpdateSendingVolumeCallback CompletionDelegate) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(), "EOS_RTCAudio_UpdateSendingVolume",
                                 Options != 0 ? Options->ApiVersion : 0, eosr::call_mode::async);
    eosr::sdk_rtc* rtc = checked_rtc_audio(Handle);
    if (rtc != 0) rtc->update_sending_volume(Options, ClientData, CompletionDelegate);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_InputDeviceInformation_Release(
    EOS_RTCAudio_InputDeviceInformation* DeviceInformation) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_InputDeviceInformation_Release", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc::release_input_device_info(DeviceInformation);
}

EOS_DECLARE_FUNC(void) EOS_RTCAudio_OutputDeviceInformation_Release(
    EOS_RTCAudio_OutputDeviceInformation* DeviceInformation) {
    eosr::trace_scope eosr_trace(eosr::global_tracer(),
                                 "EOS_RTCAudio_OutputDeviceInformation_Release", 0,
                                 eosr::call_mode::sync);
    eosr::sdk_rtc::release_output_device_info(DeviceInformation);
}
