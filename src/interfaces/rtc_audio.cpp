#include "interfaces/rtc.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include "opus.h"

#include "common/byte_buffer.h"
#include "common/ids.h"
#include "common/log.h"
#include "core/callback_manager.h"
#include "core/settings.h"
#include "interfaces/connect.h"
#include "net/message_router.h"

namespace eosr {

namespace {

const callback_type_id cb_join_room = 1;
const callback_type_id cb_leave_room = 2;
const callback_type_id cb_block_participant = 3;
const callback_type_id cb_notify_disconnected = 4;
const callback_type_id cb_notify_participant_status = 5;
const callback_type_id cb_notify_room_before_join = 6;
const callback_type_id cb_update_sending = 10;
const callback_type_id cb_update_receiving = 11;
const callback_type_id cb_update_sending_vol = 12;
const callback_type_id cb_update_receiving_vol = 13;
const callback_type_id cb_update_participant_vol = 14;
const callback_type_id cb_notify_participant_updated = 15;
const callback_type_id cb_notify_devices_changed = 16;
const callback_type_id cb_notify_input_state = 17;
const callback_type_id cb_notify_output_state = 18;
const callback_type_id cb_register_platform_user = 19;
const callback_type_id cb_unregister_platform_user = 20;
const callback_type_id cb_query_input_devices = 21;
const callback_type_id cb_query_output_devices = 22;
const callback_type_id cb_set_input_device = 23;
const callback_type_id cb_set_output_device = 24;
const callback_type_id cb_admin_query_token = 30;
const callback_type_id cb_admin_kick = 31;
const callback_type_id cb_admin_hard_mute = 32;

const std::size_t kMaxJitterFrames = 12;
const std::size_t kMaxOutgoingQueue = 32;
const float kVadRmsThreshold = 180.0f;

struct owned_input_device_info {
    EOS_RTCAudio_InputDeviceInformation info;
    std::string id;
    std::string name;
};

struct owned_output_device_info {
    EOS_RTCAudio_OutputDeviceInformation info;
    std::string id;
    std::string name;
};

struct owned_admin_user_token {
    EOS_RTCAdmin_UserToken info;
    std::string token;
};

float gain_from_eos_volume(float vol_0_to_100) {
    if (vol_0_to_100 <= 0.0f) return 0.0f;
    if (vol_0_to_100 > 100.0f) vol_0_to_100 = 100.0f;
    return vol_0_to_100 / 50.0f;
}

i16 saturate_i16(i32 v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return static_cast<i16>(v);
}

float frame_rms(const i16* pcm, std::size_t count) {
    if (count == 0) return 0.0f;
    double sum_sq = 0.0;
    for (std::size_t i = 0; i < count; i++) {
        const double s = static_cast<double>(pcm[i]);
        sum_sq += s * s;
    }
    return static_cast<float>(std::sqrt(sum_sq / static_cast<double>(count)));
}

const char* intern_rtc_cstr(const std::string& value) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<std::string>> pool;
    std::lock_guard<std::mutex> lock(mu);
    std::map<std::string, std::unique_ptr<std::string>>::iterator it = pool.find(value);
    if (it != pool.end()) {
        return it->second->c_str();
    }
    std::unique_ptr<std::string> copy(new std::string(value));
    const char* ptr = copy->c_str();
    pool[value] = std::move(copy);
    return ptr;
}

} // namespace

// --- EOS_RTC ---

void sdk_rtc::join_room(const EOS_RTC_JoinRoomOptions* options, void* client_data,
                        EOS_RTC_OnJoinRoomCallback delegate) {
    EOS_EResult rc = EOS_EResult::EOS_Success;
    std::string room_name;
    EOS_ProductUserId local_user = 0;
    if (options == 0 || options->RoomName == 0 || options->RoomName[0] == '\0') {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        local_user = options->LocalUserId != 0
                         ? options->LocalUserId
                         : id_registry::instance().get_product_user_id(settings_.product_user_id());
        {
            std::lock_guard<std::mutex> lock(audio_mutex_);
            room_state& room = rooms_[room_name];
            room.name = room_name;
            room.manual_input = (options->bManualAudioInputEnabled == EOS_TRUE);
            room.manual_output = (options->bManualAudioOutputEnabled == EOS_TRUE);
            room.echo_enabled = ((options->Flags & EOS_RTC_JOINROOMFLAGS_ENABLE_ECHO) != 0);
            room.participants.insert(settings_.product_user_id());
        }
        ensure_audio_devices_running();
        broadcast_room_control(message_type::rtc_room_join, room_name);
        enqueue_participant_status(room_name, settings_.product_user_id(),
                                   EOS_ERTCParticipantStatus::EOS_RTCPS_Joined);
        log_info("rtc: joined room '" + room_name + "'");
    }

    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTC_JoinRoomCallbackInfo* info = static_cast<EOS_RTC_JoinRoomCallbackInfo*>(
            result->create_callback(cb_join_room, sizeof(EOS_RTC_JoinRoomCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = rc;
        info->ClientData = client_data;
        info->LocalUserId = local_user;
        info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
        info->RoomOptionsCount = 0;
        info->RoomOptions = 0;
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

void sdk_rtc::leave_room(const EOS_RTC_LeaveRoomOptions* options, void* client_data,
                         EOS_RTC_OnLeaveRoomCallback delegate) {
    EOS_EResult rc = EOS_EResult::EOS_Success;
    std::string room_name;
    EOS_ProductUserId local_user = 0;
    if (options == 0 || options->RoomName == 0 || options->RoomName[0] == '\0') {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        local_user = options->LocalUserId != 0
                         ? options->LocalUserId
                         : id_registry::instance().get_product_user_id(settings_.product_user_id());
        bool should_stop_audio = false;
        {
            std::lock_guard<std::mutex> lock(audio_mutex_);
            std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
            if (it == rooms_.end()) {
                rc = EOS_EResult::EOS_NotFound;
            } else {
                free_room_decoders(it->second);
                rooms_.erase(it);
                should_stop_audio = rooms_.empty();
            }
        }
        if (rc == EOS_EResult::EOS_Success) {
            broadcast_room_control(message_type::rtc_room_leave, room_name);
            if (should_stop_audio) {
                stop_audio_devices();
            }
            log_info("rtc: left room '" + room_name + "'");
        }
    }

    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTC_LeaveRoomCallbackInfo* info = static_cast<EOS_RTC_LeaveRoomCallbackInfo*>(
            result->create_callback(cb_leave_room, sizeof(EOS_RTC_LeaveRoomCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = rc;
        info->ClientData = client_data;
        info->LocalUserId = local_user;
        info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

void sdk_rtc::lobby_join_room(const std::string& room_name) {
    if (room_name.empty()) {
        return;
    }
    bool already = false;
    {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        if (rooms_.find(room_name) != rooms_.end()) {
            already = true;
        } else {
            room_state& room = rooms_[room_name];
            room.name = room_name;
            room.participants.insert(settings_.product_user_id());
        }
    }
    if (!already) {
        ensure_audio_devices_running();
        broadcast_room_control(message_type::rtc_room_join, room_name);
        enqueue_participant_status(room_name, settings_.product_user_id(),
                                   EOS_ERTCParticipantStatus::EOS_RTCPS_Joined);
        log_info("rtc: auto-joined lobby voice room '" + room_name + "'");
    }
}

void sdk_rtc::lobby_leave_room(const std::string& room_name) {
    if (room_name.empty()) {
        return;
    }
    bool removed = false;
    bool should_stop = false;
    {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it != rooms_.end()) {
            free_room_decoders(it->second);
            rooms_.erase(it);
            removed = true;
            should_stop = rooms_.empty();
        }
    }
    if (removed) {
        broadcast_room_control(message_type::rtc_room_leave, room_name);
        if (should_stop) {
            stop_audio_devices();
        }
    }
}

bool sdk_rtc::is_in_room(const std::string& room_name) const {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    return rooms_.find(room_name) != rooms_.end();
}

void sdk_rtc::block_participant(const EOS_RTC_BlockParticipantOptions* options, void* client_data,
                                EOS_RTC_OnBlockParticipantCallback delegate) {
    EOS_EResult rc = EOS_EResult::EOS_Success;
    std::string room_name;
    EOS_ProductUserId local_user = 0;
    EOS_ProductUserId target = 0;
    EOS_Bool blocked = EOS_FALSE;
    if (options == 0 || options->RoomName == 0 || options->ParticipantId == 0 ||
        !options->ParticipantId->valid) {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        local_user = options->LocalUserId;
        target = options->ParticipantId;
        blocked = options->bBlocked;
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it == rooms_.end()) {
            rc = EOS_EResult::EOS_NotFound;
        } else {
            if (blocked == EOS_TRUE) {
                it->second.blocked.insert(target->id_str);
            } else {
                it->second.blocked.erase(target->id_str);
            }
        }
    }
    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTC_BlockParticipantCallbackInfo* info =
            static_cast<EOS_RTC_BlockParticipantCallbackInfo*>(
                result->create_callback(cb_block_participant,
                                        sizeof(EOS_RTC_BlockParticipantCallbackInfo),
                                        reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = rc;
        info->ClientData = client_data;
        info->LocalUserId = local_user;
        info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
        info->ParticipantId = target;
        info->bBlocked = blocked;
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

EOS_NotificationId sdk_rtc::add_notify_disconnected(
    const EOS_RTC_AddNotifyDisconnectedOptions* options, void* client_data,
    EOS_RTC_OnDisconnectedCallback delegate) {
    if (delegate == 0) return 0;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTC_DisconnectedCallbackInfo* info = static_cast<EOS_RTC_DisconnectedCallbackInfo*>(
        result->create_callback(cb_notify_disconnected, sizeof(EOS_RTC_DisconnectedCallbackInfo),
                                reinterpret_cast<completion_delegate>(delegate)));
    info->ResultCode = EOS_EResult::EOS_Success;
    info->ClientData = client_data;
    info->LocalUserId = options != 0 ? options->LocalUserId : 0;
    info->RoomName = (options != 0 && options->RoomName != 0) ? intern_rtc_cstr(options->RoomName) : "";
    return callbacks_.add_notification(this, std::move(result), "RTCDisconnected");
}

void sdk_rtc::remove_notify_disconnected(EOS_NotificationId id) {
    callbacks_.remove_notification(this, id);
}

EOS_NotificationId sdk_rtc::add_notify_participant_status_changed(
    const EOS_RTC_AddNotifyParticipantStatusChangedOptions* options, void* client_data,
    EOS_RTC_OnParticipantStatusChangedCallback delegate) {
    if (delegate == 0) return 0;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTC_ParticipantStatusChangedCallbackInfo* info =
        static_cast<EOS_RTC_ParticipantStatusChangedCallbackInfo*>(
            result->create_callback(cb_notify_participant_status,
                                    sizeof(EOS_RTC_ParticipantStatusChangedCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ClientData = client_data;
    info->LocalUserId = options != 0 ? options->LocalUserId : 0;
    info->RoomName = (options != 0 && options->RoomName != 0) ? intern_rtc_cstr(options->RoomName) : "";
    info->ParticipantId = 0;
    info->ParticipantStatus = EOS_ERTCParticipantStatus::EOS_RTCPS_Joined;
    info->ParticipantMetadataCount = 0;
    info->ParticipantMetadata = 0;
    info->bParticipantInBlocklist = EOS_FALSE;
    return callbacks_.add_notification(this, std::move(result), "RTCParticipantStatusChanged");
}

void sdk_rtc::remove_notify_participant_status_changed(EOS_NotificationId id) {
    callbacks_.remove_notification(this, id);
}

EOS_NotificationId sdk_rtc::add_notify_room_before_join(
    const EOS_RTC_AddNotifyRoomBeforeJoinOptions* options, void* client_data,
    EOS_RTC_OnRoomBeforeJoinCallback delegate) {
    if (delegate == 0) return 0;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTC_RoomBeforeJoinCallbackInfo* info = static_cast<EOS_RTC_RoomBeforeJoinCallbackInfo*>(
        result->create_callback(cb_notify_room_before_join,
                                sizeof(EOS_RTC_RoomBeforeJoinCallbackInfo),
                                reinterpret_cast<completion_delegate>(delegate)));
    info->ClientData = client_data;
    info->LocalUserId = options != 0 ? options->LocalUserId : 0;
    info->RoomName = "";
    return callbacks_.add_notification(this, std::move(result), "RTCRoomBeforeJoin");
}

void sdk_rtc::remove_notify_room_before_join(EOS_NotificationId id) {
    callbacks_.remove_notification(this, id);
}

EOS_EResult sdk_rtc::set_setting(const EOS_RTC_SetSettingOptions* options) {
    if (options == 0 || options->SettingName == 0 || options->SettingValue == 0) {
        return EOS_EResult::EOS_InvalidParameters;
    }
    global_settings_[options->SettingName] = options->SettingValue;
    return EOS_EResult::EOS_Success;
}

EOS_EResult sdk_rtc::set_room_setting(const EOS_RTC_SetRoomSettingOptions* options) {
    if (options == 0 || options->RoomName == 0 || options->SettingName == 0 ||
        options->SettingValue == 0) {
        return EOS_EResult::EOS_InvalidParameters;
    }
    global_settings_[std::string(options->RoomName) + ":" + options->SettingName] =
        options->SettingValue;
    return EOS_EResult::EOS_Success;
}

// --- EOS_RTCAdmin ---

void sdk_rtc::admin_query_join_room_token(
    const EOS_RTCAdmin_QueryJoinRoomTokenOptions* options, void* client_data,
    EOS_RTCAdmin_OnQueryJoinRoomTokenCompleteCallback delegate) {
    if (delegate == 0) return;
    EOS_EResult rc = EOS_EResult::EOS_Success;
    u32 qid = 0;
    u32 token_count = 0;
    std::string room_name;
    if (options == 0 || options->RoomName == 0 || options->RoomName[0] == '\0') {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        admin_token_query q;
        q.query_id = next_query_id_++;
        q.room_name = room_name;
        if (options->TargetUserIds != 0 && options->TargetUserIdsCount > 0) {
            for (u32 i = 0; i < options->TargetUserIdsCount; i++) {
                if (options->TargetUserIds[i] != 0 && options->TargetUserIds[i]->valid) {
                    const std::string puid = options->TargetUserIds[i]->id_str;
                    q.tokens.push_back(std::make_pair(puid, "lan-token:" + room_name + ":" + puid));
                }
            }
        } else {
            const std::string puid = settings_.product_user_id();
            q.tokens.push_back(std::make_pair(puid, "lan-token:" + room_name + ":" + puid));
        }
        qid = q.query_id;
        token_count = static_cast<u32>(q.tokens.size());
        if (admin_queries_.size() > 32) {
            admin_queries_.erase(admin_queries_.begin());
        }
        admin_queries_.push_back(q);
    }
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAdmin_QueryJoinRoomTokenCompleteCallbackInfo* info =
        static_cast<EOS_RTCAdmin_QueryJoinRoomTokenCompleteCallbackInfo*>(
            result->create_callback(cb_admin_query_token,
                                    sizeof(EOS_RTCAdmin_QueryJoinRoomTokenCompleteCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ResultCode = rc;
    info->ClientData = client_data;
    info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
    info->ClientBaseUrl = "wss://127.0.0.1/eosr-rtc";
    info->QueryId = qid;
    info->TokenCount = token_count;
    result->set_done(true);
    callbacks_.add_callback(this, std::move(result));
}

EOS_EResult sdk_rtc::admin_copy_user_token_by_index(
    const EOS_RTCAdmin_CopyUserTokenByIndexOptions* options,
    EOS_RTCAdmin_UserToken** out_token) const {
    if (out_token == 0) return EOS_EResult::EOS_InvalidParameters;
    *out_token = 0;
    if (options == 0) return EOS_EResult::EOS_InvalidParameters;
    for (std::size_t i = 0; i < admin_queries_.size(); i++) {
        if (admin_queries_[i].query_id == options->QueryId) {
            if (options->UserTokenIndex >= admin_queries_[i].tokens.size()) {
                return EOS_EResult::EOS_NotFound;
            }
            const std::pair<std::string, std::string>& tok =
                admin_queries_[i].tokens[options->UserTokenIndex];
            owned_admin_user_token* holder = new owned_admin_user_token();
            holder->token = tok.second;
            holder->info.ApiVersion = EOS_RTCADMIN_USERTOKEN_API_LATEST;
            holder->info.ProductUserId = id_registry::instance().get_product_user_id(tok.first);
            holder->info.Token = holder->token.c_str();
            *out_token = &holder->info;
            return EOS_EResult::EOS_Success;
        }
    }
    return EOS_EResult::EOS_NotFound;
}

EOS_EResult sdk_rtc::admin_copy_user_token_by_user_id(
    const EOS_RTCAdmin_CopyUserTokenByUserIdOptions* options,
    EOS_RTCAdmin_UserToken** out_token) const {
    if (out_token == 0) return EOS_EResult::EOS_InvalidParameters;
    *out_token = 0;
    if (options == 0 || options->TargetUserId == 0 || !options->TargetUserId->valid) {
        return EOS_EResult::EOS_InvalidParameters;
    }
    const std::string wanted = options->TargetUserId->id_str;
    for (std::size_t i = 0; i < admin_queries_.size(); i++) {
        if (admin_queries_[i].query_id == options->QueryId) {
            for (std::size_t j = 0; j < admin_queries_[i].tokens.size(); j++) {
                if (admin_queries_[i].tokens[j].first == wanted) {
                    owned_admin_user_token* holder = new owned_admin_user_token();
                    holder->token = admin_queries_[i].tokens[j].second;
                    holder->info.ApiVersion = EOS_RTCADMIN_USERTOKEN_API_LATEST;
                    holder->info.ProductUserId = options->TargetUserId;
                    holder->info.Token = holder->token.c_str();
                    *out_token = &holder->info;
                    return EOS_EResult::EOS_Success;
                }
            }
        }
    }
    return EOS_EResult::EOS_NotFound;
}

void sdk_rtc::admin_release_user_token(EOS_RTCAdmin_UserToken* token) {
    if (token != 0) {
        delete reinterpret_cast<owned_admin_user_token*>(token);
    }
}

void sdk_rtc::admin_kick(const EOS_RTCAdmin_KickOptions* options, void* client_data,
                         EOS_RTCAdmin_OnKickCompleteCallback delegate) {
    if (delegate == 0) return;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAdmin_KickCompleteCallbackInfo* info = static_cast<EOS_RTCAdmin_KickCompleteCallbackInfo*>(
        result->create_callback(cb_admin_kick, sizeof(EOS_RTCAdmin_KickCompleteCallbackInfo),
                                reinterpret_cast<completion_delegate>(delegate)));
    info->ResultCode = (options == 0) ? EOS_EResult::EOS_InvalidParameters : EOS_EResult::EOS_Success;
    info->ClientData = client_data;
    result->set_done(true);
    callbacks_.add_callback(this, std::move(result));
}

void sdk_rtc::admin_set_participant_hard_mute(
    const EOS_RTCAdmin_SetParticipantHardMuteOptions* options, void* client_data,
    EOS_RTCAdmin_OnSetParticipantHardMuteCompleteCallback delegate) {
    if (delegate == 0) return;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAdmin_SetParticipantHardMuteCompleteCallbackInfo* info =
        static_cast<EOS_RTCAdmin_SetParticipantHardMuteCompleteCallbackInfo*>(
            result->create_callback(cb_admin_hard_mute,
                                    sizeof(EOS_RTCAdmin_SetParticipantHardMuteCompleteCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ResultCode = (options == 0) ? EOS_EResult::EOS_InvalidParameters : EOS_EResult::EOS_Success;
    info->ClientData = client_data;
    result->set_done(true);
    callbacks_.add_callback(this, std::move(result));
}

// --- EOS_RTCAudio ---

EOS_EResult sdk_rtc::send_audio(const EOS_RTCAudio_SendAudioOptions* options) {
    if (options == 0 || options->RoomName == 0 || options->Buffer == 0 ||
        options->Buffer->Frames == 0 || options->Buffer->FramesCount == 0) {
        return EOS_EResult::EOS_InvalidParameters;
    }
    const EOS_RTCAudio_AudioBuffer* buf = options->Buffer;
    std::vector<i16> mono(kFrameSamples, 0);
    const u32 ch = buf->Channels > 0 ? buf->Channels : 1;
    // Simple downmix / resample to 48kHz mono 10ms (480 samples).
    for (u32 i = 0; i < kFrameSamples; i++) {
        const u32 src_idx = static_cast<u32>(
            (static_cast<u64>(i) * static_cast<u64>(buf->FramesCount)) / kFrameSamples);
        const u32 clamped = src_idx < buf->FramesCount ? src_idx : (buf->FramesCount - 1);
        i32 sum = 0;
        for (u32 c = 0; c < ch; c++) {
            sum += buf->Frames[clamped * ch + c];
        }
        mono[i] = static_cast<i16>(sum / static_cast<i32>(ch));
    }

    std::lock_guard<std::mutex> lock(audio_mutex_);
    if (rooms_.find(options->RoomName) == rooms_.end()) {
        return EOS_EResult::EOS_NotFound;
    }
    process_input_frame_locked(options->RoomName, mono);
    return EOS_EResult::EOS_Success;
}

void sdk_rtc::update_sending(const EOS_RTCAudio_UpdateSendingOptions* options, void* client_data,
                             EOS_RTCAudio_OnUpdateSendingCallback delegate) {
    EOS_EResult rc = EOS_EResult::EOS_Success;
    std::string room_name;
    EOS_ProductUserId local_user = 0;
    EOS_ERTCAudioStatus status = EOS_ERTCAudioStatus::EOS_RTCAS_Disabled;
    if (options == 0 || options->RoomName == 0) {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        local_user = options->LocalUserId;
        status = options->AudioStatus;
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it != rooms_.end()) {
            it->second.sending_status = status;
            if (status != EOS_ERTCAudioStatus::EOS_RTCAS_Enabled && it->second.local_speaking) {
                it->second.local_speaking = false;
                speaking_event ev;
                ev.room_name = room_name;
                ev.participant_id = settings_.product_user_id();
                ev.speaking = false;
                ev.audio_status = status;
                pending_speaking_events_.push_back(ev);
            }
        } else {
            rc = EOS_EResult::EOS_NotFound;
        }
    }
    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTCAudio_UpdateSendingCallbackInfo* info =
            static_cast<EOS_RTCAudio_UpdateSendingCallbackInfo*>(
                result->create_callback(cb_update_sending,
                                        sizeof(EOS_RTCAudio_UpdateSendingCallbackInfo),
                                        reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = rc;
        info->ClientData = client_data;
        info->LocalUserId = local_user;
        info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
        info->AudioStatus = status;
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

void sdk_rtc::update_receiving(const EOS_RTCAudio_UpdateReceivingOptions* options,
                               void* client_data,
                               EOS_RTCAudio_OnUpdateReceivingCallback delegate) {
    EOS_EResult rc = EOS_EResult::EOS_Success;
    std::string room_name;
    EOS_ProductUserId local_user = 0;
    EOS_ProductUserId participant = 0;
    EOS_Bool enabled = EOS_TRUE;
    if (options == 0 || options->RoomName == 0) {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        local_user = options->LocalUserId;
        participant = options->ParticipantId;
        enabled = options->bAudioEnabled;
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it == rooms_.end()) {
            rc = EOS_EResult::EOS_NotFound;
        } else if (participant == 0 || !participant->valid) {
            it->second.global_receiving_enabled = (enabled == EOS_TRUE);
        } else {
            it->second.streams[participant->id_str].muted_by_local = (enabled != EOS_TRUE);
        }
    }
    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTCAudio_UpdateReceivingCallbackInfo* info =
            static_cast<EOS_RTCAudio_UpdateReceivingCallbackInfo*>(
                result->create_callback(cb_update_receiving,
                                        sizeof(EOS_RTCAudio_UpdateReceivingCallbackInfo),
                                        reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = rc;
        info->ClientData = client_data;
        info->LocalUserId = local_user;
        info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
        info->ParticipantId = participant;
        info->bAudioEnabled = enabled;
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

void sdk_rtc::update_sending_volume(const EOS_RTCAudio_UpdateSendingVolumeOptions* options,
                                    void* client_data,
                                    EOS_RTCAudio_OnUpdateSendingVolumeCallback delegate) {
    EOS_EResult rc = EOS_EResult::EOS_Success;
    std::string room_name;
    EOS_ProductUserId local_user = 0;
    float vol = 50.0f;
    if (options == 0 || options->RoomName == 0) {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        local_user = options->LocalUserId;
        vol = options->Volume;
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it != rooms_.end()) {
            it->second.sending_volume = vol;
        }
    }
    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTCAudio_UpdateSendingVolumeCallbackInfo* info =
            static_cast<EOS_RTCAudio_UpdateSendingVolumeCallbackInfo*>(
                result->create_callback(cb_update_sending_vol,
                                        sizeof(EOS_RTCAudio_UpdateSendingVolumeCallbackInfo),
                                        reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = rc;
        info->ClientData = client_data;
        info->LocalUserId = local_user;
        info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
        info->Volume = vol;
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

void sdk_rtc::update_receiving_volume(const EOS_RTCAudio_UpdateReceivingVolumeOptions* options,
                                      void* client_data,
                                      EOS_RTCAudio_OnUpdateReceivingVolumeCallback delegate) {
    EOS_EResult rc = EOS_EResult::EOS_Success;
    std::string room_name;
    EOS_ProductUserId local_user = 0;
    float vol = 50.0f;
    if (options == 0 || options->RoomName == 0) {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        local_user = options->LocalUserId;
        vol = options->Volume;
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it != rooms_.end()) {
            it->second.receiving_volume = vol;
        }
    }
    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTCAudio_UpdateReceivingVolumeCallbackInfo* info =
            static_cast<EOS_RTCAudio_UpdateReceivingVolumeCallbackInfo*>(
                result->create_callback(cb_update_receiving_vol,
                                        sizeof(EOS_RTCAudio_UpdateReceivingVolumeCallbackInfo),
                                        reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = rc;
        info->ClientData = client_data;
        info->LocalUserId = local_user;
        info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
        info->Volume = vol;
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

void sdk_rtc::update_participant_volume(
    const EOS_RTCAudio_UpdateParticipantVolumeOptions* options, void* client_data,
    EOS_RTCAudio_OnUpdateParticipantVolumeCallback delegate) {
    EOS_EResult rc = EOS_EResult::EOS_Success;
    std::string room_name;
    EOS_ProductUserId local_user = 0;
    EOS_ProductUserId participant = 0;
    float vol = 50.0f;
    if (options == 0 || options->RoomName == 0) {
        rc = EOS_EResult::EOS_InvalidParameters;
    } else {
        room_name = options->RoomName;
        local_user = options->LocalUserId;
        participant = options->ParticipantId;
        vol = options->Volume;
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it != rooms_.end()) {
            if (participant != 0 && participant->valid) {
                it->second.streams[participant->id_str].volume = vol;
            } else {
                it->second.receiving_volume = vol;
            }
        }
    }
    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTCAudio_UpdateParticipantVolumeCallbackInfo* info =
            static_cast<EOS_RTCAudio_UpdateParticipantVolumeCallbackInfo*>(
                result->create_callback(cb_update_participant_vol,
                                        sizeof(EOS_RTCAudio_UpdateParticipantVolumeCallbackInfo),
                                        reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = rc;
        info->ClientData = client_data;
        info->LocalUserId = local_user;
        info->RoomName = room_name.empty() ? "" : intern_rtc_cstr(room_name);
        info->ParticipantId = participant;
        info->Volume = vol;
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

EOS_NotificationId sdk_rtc::add_notify_participant_updated(
    const EOS_RTCAudio_AddNotifyParticipantUpdatedOptions* options, void* client_data,
    EOS_RTCAudio_OnParticipantUpdatedCallback delegate) {
    if (delegate == 0) return 0;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAudio_ParticipantUpdatedCallbackInfo* info =
        static_cast<EOS_RTCAudio_ParticipantUpdatedCallbackInfo*>(
            result->create_callback(cb_notify_participant_updated,
                                    sizeof(EOS_RTCAudio_ParticipantUpdatedCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ClientData = client_data;
    info->LocalUserId = options != 0 ? options->LocalUserId : 0;
    info->RoomName = (options != 0 && options->RoomName != 0) ? intern_rtc_cstr(options->RoomName) : "";
    info->ParticipantId = 0;
    info->bSpeaking = EOS_FALSE;
    info->AudioStatus = EOS_ERTCAudioStatus::EOS_RTCAS_Enabled;
    return callbacks_.add_notification(this, std::move(result), "RTCAudioParticipantUpdated");
}

void sdk_rtc::remove_notify_participant_updated(EOS_NotificationId id) {
    callbacks_.remove_notification(this, id);
}

EOS_NotificationId sdk_rtc::add_notify_audio_devices_changed(
    const EOS_RTCAudio_AddNotifyAudioDevicesChangedOptions* /*options*/, void* client_data,
    EOS_RTCAudio_OnAudioDevicesChangedCallback delegate) {
    if (delegate == 0) return 0;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAudio_AudioDevicesChangedCallbackInfo* info =
        static_cast<EOS_RTCAudio_AudioDevicesChangedCallbackInfo*>(
            result->create_callback(cb_notify_devices_changed,
                                    sizeof(EOS_RTCAudio_AudioDevicesChangedCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ClientData = client_data;
    return callbacks_.add_notification(this, std::move(result), "RTCAudioDevicesChanged");
}

void sdk_rtc::remove_notify_audio_devices_changed(EOS_NotificationId id) {
    callbacks_.remove_notification(this, id);
}

EOS_NotificationId sdk_rtc::add_notify_audio_input_state(
    const EOS_RTCAudio_AddNotifyAudioInputStateOptions* options, void* client_data,
    EOS_RTCAudio_OnAudioInputStateCallback delegate) {
    if (delegate == 0) return 0;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAudio_AudioInputStateCallbackInfo* info =
        static_cast<EOS_RTCAudio_AudioInputStateCallbackInfo*>(
            result->create_callback(cb_notify_input_state,
                                    sizeof(EOS_RTCAudio_AudioInputStateCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ClientData = client_data;
    info->LocalUserId = options != 0 ? options->LocalUserId : 0;
    info->RoomName = (options != 0 && options->RoomName != 0) ? intern_rtc_cstr(options->RoomName) : "";
    info->Status = EOS_ERTCAudioInputStatus::EOS_RTCAIS_Idle;
    return callbacks_.add_notification(this, std::move(result), "RTCAudioInputState");
}

void sdk_rtc::remove_notify_audio_input_state(EOS_NotificationId id) {
    callbacks_.remove_notification(this, id);
}

EOS_NotificationId sdk_rtc::add_notify_audio_output_state(
    const EOS_RTCAudio_AddNotifyAudioOutputStateOptions* options, void* client_data,
    EOS_RTCAudio_OnAudioOutputStateCallback delegate) {
    if (delegate == 0) return 0;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAudio_AudioOutputStateCallbackInfo* info =
        static_cast<EOS_RTCAudio_AudioOutputStateCallbackInfo*>(
            result->create_callback(cb_notify_output_state,
                                    sizeof(EOS_RTCAudio_AudioOutputStateCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ClientData = client_data;
    info->LocalUserId = options != 0 ? options->LocalUserId : 0;
    info->RoomName = (options != 0 && options->RoomName != 0) ? intern_rtc_cstr(options->RoomName) : "";
    info->Status = EOS_ERTCAudioOutputStatus::EOS_RTCAOS_Idle;
    return callbacks_.add_notification(this, std::move(result), "RTCAudioOutputState");
}

void sdk_rtc::remove_notify_audio_output_state(EOS_NotificationId id) {
    callbacks_.remove_notification(this, id);
}

EOS_NotificationId sdk_rtc::add_notify_audio_before_send(
    const EOS_RTCAudio_AddNotifyAudioBeforeSendOptions* options, void* client_data,
    EOS_RTCAudio_OnAudioBeforeSendCallback delegate) {
    if (delegate == 0 || options == 0 || options->RoomName == 0) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(audio_mutex_);
    audio_before_send_sub sub;
    sub.id = next_audio_cb_id_++;
    sub.room_name = options->RoomName;
    sub.local_user = options->LocalUserId;
    sub.client_data = client_data;
    sub.delegate = delegate;
    before_send_subs_.push_back(sub);
    return sub.id;
}

void sdk_rtc::remove_notify_audio_before_send(EOS_NotificationId id) {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    for (std::size_t i = 0; i < before_send_subs_.size(); i++) {
        if (before_send_subs_[i].id == id) {
            before_send_subs_.erase(before_send_subs_.begin() + i);
            return;
        }
    }
}

EOS_NotificationId sdk_rtc::add_notify_audio_before_render(
    const EOS_RTCAudio_AddNotifyAudioBeforeRenderOptions* options, void* client_data,
    EOS_RTCAudio_OnAudioBeforeRenderCallback delegate) {
    if (delegate == 0 || options == 0 || options->RoomName == 0) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(audio_mutex_);
    audio_before_render_sub sub;
    sub.id = next_audio_cb_id_++;
    sub.room_name = options->RoomName;
    sub.local_user = options->LocalUserId;
    sub.unmixed = (options->bUnmixedAudio == EOS_TRUE);
    sub.client_data = client_data;
    sub.delegate = delegate;
    before_render_subs_.push_back(sub);
    return sub.id;
}

void sdk_rtc::remove_notify_audio_before_render(EOS_NotificationId id) {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    for (std::size_t i = 0; i < before_render_subs_.size(); i++) {
        if (before_render_subs_[i].id == id) {
            before_render_subs_.erase(before_render_subs_.begin() + i);
            return;
        }
    }
}

void sdk_rtc::register_platform_user(const EOS_RTCAudio_RegisterPlatformUserOptions* options,
                                     void* client_data,
                                     EOS_RTCAudio_OnRegisterPlatformUserCallback delegate) {
    if (delegate == 0) return;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAudio_OnRegisterPlatformUserCallbackInfo* info =
        static_cast<EOS_RTCAudio_OnRegisterPlatformUserCallbackInfo*>(
            result->create_callback(cb_register_platform_user,
                                    sizeof(EOS_RTCAudio_OnRegisterPlatformUserCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ResultCode = EOS_EResult::EOS_Success;
    info->ClientData = client_data;
    info->PlatformUserId =
        (options != 0 && options->PlatformUserId != 0) ? intern_rtc_cstr(options->PlatformUserId) : "";
    result->set_done(true);
    callbacks_.add_callback(this, std::move(result));
}

void sdk_rtc::unregister_platform_user(const EOS_RTCAudio_UnregisterPlatformUserOptions* options,
                                       void* client_data,
                                       EOS_RTCAudio_OnUnregisterPlatformUserCallback delegate) {
    if (delegate == 0) return;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAudio_OnUnregisterPlatformUserCallbackInfo* info =
        static_cast<EOS_RTCAudio_OnUnregisterPlatformUserCallbackInfo*>(
            result->create_callback(cb_unregister_platform_user,
                                    sizeof(EOS_RTCAudio_OnUnregisterPlatformUserCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ResultCode = EOS_EResult::EOS_Success;
    info->ClientData = client_data;
    info->PlatformUserId =
        (options != 0 && options->PlatformUserId != 0) ? intern_rtc_cstr(options->PlatformUserId) : "";
    result->set_done(true);
    callbacks_.add_callback(this, std::move(result));
}

void sdk_rtc::query_input_devices(
    const EOS_RTCAudio_QueryInputDevicesInformationOptions* /*options*/, void* client_data,
    EOS_RTCAudio_OnQueryInputDevicesInformationCallback delegate) {
    refresh_device_lists();
    if (delegate == 0) return;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAudio_OnQueryInputDevicesInformationCallbackInfo* info =
        static_cast<EOS_RTCAudio_OnQueryInputDevicesInformationCallbackInfo*>(
            result->create_callback(cb_query_input_devices,
                                    sizeof(EOS_RTCAudio_OnQueryInputDevicesInformationCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ResultCode = EOS_EResult::EOS_Success;
    info->ClientData = client_data;
    result->set_done(true);
    callbacks_.add_callback(this, std::move(result));
}

u32 sdk_rtc::get_input_devices_count() const {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    return static_cast<u32>(input_devices_.size());
}

EOS_EResult sdk_rtc::copy_input_device_by_index(
    u32 index, EOS_RTCAudio_InputDeviceInformation** out_info) const {
    if (out_info == 0) return EOS_EResult::EOS_InvalidParameters;
    *out_info = 0;
    std::lock_guard<std::mutex> lock(audio_mutex_);
    if (index >= input_devices_.size()) {
        return EOS_EResult::EOS_NotFound;
    }
    owned_input_device_info* holder = new owned_input_device_info();
    holder->id = input_devices_[index].id;
    holder->name = input_devices_[index].name;
    holder->info.ApiVersion = EOS_RTCAUDIO_INPUTDEVICEINFORMATION_API_LATEST;
    holder->info.bDefaultDevice = input_devices_[index].is_default ? EOS_TRUE : EOS_FALSE;
    holder->info.DeviceId = holder->id.c_str();
    holder->info.DeviceName = holder->name.c_str();
    *out_info = &holder->info;
    return EOS_EResult::EOS_Success;
}

void sdk_rtc::release_input_device_info(EOS_RTCAudio_InputDeviceInformation* info) {
    if (info != 0) {
        delete reinterpret_cast<owned_input_device_info*>(info);
    }
}

void sdk_rtc::query_output_devices(
    const EOS_RTCAudio_QueryOutputDevicesInformationOptions* /*options*/, void* client_data,
    EOS_RTCAudio_OnQueryOutputDevicesInformationCallback delegate) {
    refresh_device_lists();
    if (delegate == 0) return;
    std::unique_ptr<frame_result> result(new frame_result());
    EOS_RTCAudio_OnQueryOutputDevicesInformationCallbackInfo* info =
        static_cast<EOS_RTCAudio_OnQueryOutputDevicesInformationCallbackInfo*>(
            result->create_callback(cb_query_output_devices,
                                    sizeof(EOS_RTCAudio_OnQueryOutputDevicesInformationCallbackInfo),
                                    reinterpret_cast<completion_delegate>(delegate)));
    info->ResultCode = EOS_EResult::EOS_Success;
    info->ClientData = client_data;
    result->set_done(true);
    callbacks_.add_callback(this, std::move(result));
}

u32 sdk_rtc::get_output_devices_count() const {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    return static_cast<u32>(output_devices_.size());
}

EOS_EResult sdk_rtc::copy_output_device_by_index(
    u32 index, EOS_RTCAudio_OutputDeviceInformation** out_info) const {
    if (out_info == 0) return EOS_EResult::EOS_InvalidParameters;
    *out_info = 0;
    std::lock_guard<std::mutex> lock(audio_mutex_);
    if (index >= output_devices_.size()) {
        return EOS_EResult::EOS_NotFound;
    }
    owned_output_device_info* holder = new owned_output_device_info();
    holder->id = output_devices_[index].id;
    holder->name = output_devices_[index].name;
    holder->info.ApiVersion = EOS_RTCAUDIO_OUTPUTDEVICEINFORMATION_API_LATEST;
    holder->info.bDefaultDevice = output_devices_[index].is_default ? EOS_TRUE : EOS_FALSE;
    holder->info.DeviceId = holder->id.c_str();
    holder->info.DeviceName = holder->name.c_str();
    *out_info = &holder->info;
    return EOS_EResult::EOS_Success;
}

void sdk_rtc::release_output_device_info(EOS_RTCAudio_OutputDeviceInformation* info) {
    if (info != 0) {
        delete reinterpret_cast<owned_output_device_info*>(info);
    }
}

void sdk_rtc::set_input_device_settings(
    const EOS_RTCAudio_SetInputDeviceSettingsOptions* options, void* client_data,
    EOS_RTCAudio_OnSetInputDeviceSettingsCallback delegate) {
    std::string chosen;
    if (options != 0 && options->RealDeviceId != 0) {
        chosen = options->RealDeviceId;
    }
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        if (selected_input_id_ != chosen) {
            selected_input_id_ = chosen;
            changed = !rooms_.empty();
        }
    }
    if (changed) {
        stop_audio_devices();
        ensure_audio_devices_running();
    }
    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTCAudio_OnSetInputDeviceSettingsCallbackInfo* info =
            static_cast<EOS_RTCAudio_OnSetInputDeviceSettingsCallbackInfo*>(
                result->create_callback(cb_set_input_device,
                                        sizeof(EOS_RTCAudio_OnSetInputDeviceSettingsCallbackInfo),
                                        reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = EOS_EResult::EOS_Success;
        info->ClientData = client_data;
        info->RealDeviceId = chosen.empty() ? "" : intern_rtc_cstr(chosen);
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

void sdk_rtc::set_output_device_settings(
    const EOS_RTCAudio_SetOutputDeviceSettingsOptions* options, void* client_data,
    EOS_RTCAudio_OnSetOutputDeviceSettingsCallback delegate) {
    std::string chosen;
    if (options != 0 && options->RealDeviceId != 0) {
        chosen = options->RealDeviceId;
    }
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        if (selected_output_id_ != chosen) {
            selected_output_id_ = chosen;
            changed = !rooms_.empty();
        }
    }
    if (changed) {
        stop_audio_devices();
        ensure_audio_devices_running();
    }
    if (delegate != 0) {
        std::unique_ptr<frame_result> result(new frame_result());
        EOS_RTCAudio_OnSetOutputDeviceSettingsCallbackInfo* info =
            static_cast<EOS_RTCAudio_OnSetOutputDeviceSettingsCallbackInfo*>(
                result->create_callback(cb_set_output_device,
                                        sizeof(EOS_RTCAudio_OnSetOutputDeviceSettingsCallbackInfo),
                                        reinterpret_cast<completion_delegate>(delegate)));
        info->ResultCode = EOS_EResult::EOS_Success;
        info->ClientData = client_data;
        info->RealDeviceId = chosen.empty() ? "" : intern_rtc_cstr(chosen);
        result->set_done(true);
        callbacks_.add_callback(this, std::move(result));
    }
}

// --- Audio I/O & Codec Pipeline ---

void sdk_rtc::process_input_frame_locked(const std::string& room_name, std::vector<i16>& pcm) {
    std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
    if (it == rooms_.end() || it->second.sending_status != EOS_ERTCAudioStatus::EOS_RTCAS_Enabled) {
        return;
    }
    room_state& room = it->second;

    // 1. Invoke AudioBeforeSend callbacks so the game can inspect or filter local mic audio.
    if (!before_send_subs_.empty()) {
        EOS_RTCAudio_AudioBuffer abuf = {};
        abuf.ApiVersion = EOS_RTCAUDIO_AUDIOBUFFER_API_LATEST;
        abuf.Frames = pcm.data();
        abuf.FramesCount = static_cast<u32>(pcm.size());
        abuf.SampleRate = kSampleRate;
        abuf.Channels = kChannels;
        for (std::size_t i = 0; i < before_send_subs_.size(); i++) {
            if (before_send_subs_[i].room_name == room_name) {
                EOS_RTCAudio_AudioBeforeSendCallbackInfo info = {};
                info.ClientData = before_send_subs_[i].client_data;
                info.LocalUserId = before_send_subs_[i].local_user;
                info.RoomName = room_name.c_str();
                info.Buffer = &abuf;
                before_send_subs_[i].delegate(&info);
            }
        }
    }

    // 2. Apply sending volume gain.
    const float gain = gain_from_eos_volume(room.sending_volume);
    if (gain != 1.0f) {
        for (std::size_t i = 0; i < pcm.size(); i++) {
            pcm[i] = saturate_i16(static_cast<i32>(pcm[i] * gain));
        }
    }

    // 3. Simple RMS voice-activity detection to drive speaking icons.
    const bool speaking = frame_rms(pcm.data(), pcm.size()) >= kVadRmsThreshold;
    if (speaking != room.local_speaking) {
        room.local_speaking = speaking;
        speaking_event ev;
        ev.room_name = room_name;
        ev.participant_id = settings_.product_user_id();
        ev.speaking = speaking;
        ev.audio_status = room.sending_status;
        pending_speaking_events_.push_back(ev);
    }

    // 4. Encode 10ms mono 48kHz frame with Opus and enqueue for encrypted UDP transmission.
    if (encoder_ == 0 || pcm.size() != kFrameSamples) {
        return;
    }
    u8 opus_buf[1024];
    const opus_int32 encoded = opus_encode(encoder_, pcm.data(), static_cast<int>(kFrameSamples),
                                           opus_buf, static_cast<opus_int32>(sizeof(opus_buf)));
    if (encoded <= 0) {
        return;
    }
    if (outgoing_voice_.size() >= kMaxOutgoingQueue) {
        outgoing_voice_.pop_front();
    }
    outgoing_voice_packet pkt;
    pkt.room_name = room_name;
    pkt.opus_bytes.assign(opus_buf, opus_buf + encoded);
    outgoing_voice_.push_back(std::move(pkt));
}

void sdk_rtc::on_capture_pcm(const i16* frames, u32 frame_count) {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    if (rooms_.empty()) {
        return;
    }
    capture_accum_.insert(capture_accum_.end(), frames, frames + frame_count);
    while (capture_accum_.size() >= kFrameSamples) {
        std::vector<i16> chunk(capture_accum_.begin(), capture_accum_.begin() + kFrameSamples);
        capture_accum_.erase(capture_accum_.begin(), capture_accum_.begin() + kFrameSamples);

        for (std::map<std::string, room_state>::iterator it = rooms_.begin(); it != rooms_.end();
             ++it) {
            if (!it->second.manual_input &&
                it->second.sending_status == EOS_ERTCAudioStatus::EOS_RTCAS_Enabled) {
                std::vector<i16> copy = chunk;
                process_input_frame_locked(it->first, copy);
            }
        }
    }
}

void sdk_rtc::on_playback_pcm(i16* out_frames, u32 frame_count) {
    std::memset(out_frames, 0, static_cast<std::size_t>(frame_count) * sizeof(i16));
    std::lock_guard<std::mutex> lock(audio_mutex_);
    if (rooms_.empty()) {
        return;
    }
    std::vector<i32> mix(frame_count, 0);
    for (std::map<std::string, room_state>::iterator rit = rooms_.begin(); rit != rooms_.end();
         ++rit) {
        room_state& room = rit->second;
        if (room.manual_output || !room.global_receiving_enabled) {
            continue;
        }
        const float room_gain = gain_from_eos_volume(room.receiving_volume);
        std::vector<i32> room_mix(frame_count, 0);
        bool room_has_audio = false;

        for (std::map<std::string, peer_audio_stream>::iterator sit = room.streams.begin();
             sit != room.streams.end(); ++sit) {
            if (sit->second.muted_by_local || room.blocked.count(sit->first) != 0 ||
                sit->second.jitter_queue.empty()) {
                continue;
            }
            std::vector<i16> pcm = std::move(sit->second.jitter_queue.front());
            sit->second.jitter_queue.pop_front();
            const float peer_gain = gain_from_eos_volume(sit->second.volume) * room_gain;
            if (peer_gain != 1.0f) {
                for (std::size_t i = 0; i < pcm.size(); i++) {
                    pcm[i] = saturate_i16(static_cast<i32>(pcm[i] * peer_gain));
                }
            }
            // Invoke unmixed AudioBeforeRender callbacks (used by UE5 / Ready or Not 3D proximity).
            EOS_RTCAudio_AudioBuffer abuf = {};
            abuf.ApiVersion = EOS_RTCAUDIO_AUDIOBUFFER_API_LATEST;
            abuf.Frames = pcm.data();
            abuf.FramesCount = static_cast<u32>(pcm.size());
            abuf.SampleRate = kSampleRate;
            abuf.Channels = kChannels;
            EOS_ProductUserId peer_handle = id_registry::instance().get_product_user_id(sit->first);
            for (std::size_t c = 0; c < before_render_subs_.size(); c++) {
                if (before_render_subs_[c].unmixed &&
                    before_render_subs_[c].room_name == room.name) {
                    EOS_RTCAudio_AudioBeforeRenderCallbackInfo info = {};
                    info.ClientData = before_render_subs_[c].client_data;
                    info.LocalUserId = before_render_subs_[c].local_user;
                    info.RoomName = room.name.c_str();
                    info.Buffer = &abuf;
                    info.ParticipantId = peer_handle;
                    before_render_subs_[c].delegate(&info);
                }
            }
            const std::size_t n = std::min<std::size_t>(pcm.size(), frame_count);
            for (std::size_t i = 0; i < n; i++) {
                room_mix[i] += pcm[i];
            }
            room_has_audio = true;
        }

        if (room_has_audio) {
            std::vector<i16> mixed_room(frame_count, 0);
            for (u32 i = 0; i < frame_count; i++) {
                mixed_room[i] = saturate_i16(room_mix[i]);
            }
            // Invoke mixed AudioBeforeRender callbacks.
            EOS_RTCAudio_AudioBuffer mbuf = {};
            mbuf.ApiVersion = EOS_RTCAUDIO_AUDIOBUFFER_API_LATEST;
            mbuf.Frames = mixed_room.data();
            mbuf.FramesCount = frame_count;
            mbuf.SampleRate = kSampleRate;
            mbuf.Channels = kChannels;
            for (std::size_t c = 0; c < before_render_subs_.size(); c++) {
                if (!before_render_subs_[c].unmixed &&
                    before_render_subs_[c].room_name == room.name) {
                    EOS_RTCAudio_AudioBeforeRenderCallbackInfo info = {};
                    info.ClientData = before_render_subs_[c].client_data;
                    info.LocalUserId = before_render_subs_[c].local_user;
                    info.RoomName = room.name.c_str();
                    info.Buffer = &mbuf;
                    info.ParticipantId = 0;
                    before_render_subs_[c].delegate(&info);
                }
            }
            for (u32 i = 0; i < frame_count; i++) {
                mix[i] += mixed_room[i];
            }
        }
    }
    for (u32 i = 0; i < frame_count; i++) {
        out_frames[i] = saturate_i16(mix[i]);
    }
}

void sdk_rtc::pump_manual_output_callbacks() {
    // When manual_output is enabled (or hardware audio is disabled in tests), drain decoded frames
    // directly into registered AudioBeforeRender callbacks on tick.
    std::lock_guard<std::mutex> lock(audio_mutex_);
    for (std::map<std::string, room_state>::iterator rit = rooms_.begin(); rit != rooms_.end();
         ++rit) {
        room_state& room = rit->second;
        if (!room.manual_output && hardware_audio_enabled_) {
            continue;
        }
        if (!room.global_receiving_enabled) {
            continue;
        }
        for (std::map<std::string, peer_audio_stream>::iterator sit = room.streams.begin();
             sit != room.streams.end(); ++sit) {
            if (sit->second.muted_by_local || room.blocked.count(sit->first) != 0) {
                sit->second.jitter_queue.clear();
                continue;
            }
            while (!sit->second.jitter_queue.empty()) {
                std::vector<i16> pcm = std::move(sit->second.jitter_queue.front());
                sit->second.jitter_queue.pop_front();
                EOS_RTCAudio_AudioBuffer abuf = {};
                abuf.ApiVersion = EOS_RTCAUDIO_AUDIOBUFFER_API_LATEST;
                abuf.Frames = pcm.data();
                abuf.FramesCount = static_cast<u32>(pcm.size());
                abuf.SampleRate = kSampleRate;
                abuf.Channels = kChannels;
                EOS_ProductUserId peer_handle =
                    id_registry::instance().get_product_user_id(sit->first);
                for (std::size_t c = 0; c < before_render_subs_.size(); c++) {
                    if (before_render_subs_[c].room_name == room.name) {
                        EOS_RTCAudio_AudioBeforeRenderCallbackInfo info = {};
                        info.ClientData = before_render_subs_[c].client_data;
                        info.LocalUserId = before_render_subs_[c].local_user;
                        info.RoomName = room.name.c_str();
                        info.Buffer = &abuf;
                        info.ParticipantId = before_render_subs_[c].unmixed ? peer_handle : 0;
                        before_render_subs_[c].delegate(&info);
                    }
                }
            }
        }
    }
}

void sdk_rtc::broadcast_room_control(message_type type, const std::string& room_name,
                                     const std::string& dest_peer) {
    byte_writer w;
    w.put_string(room_name);
    net_envelope env;
    env.type_tag = static_cast<u16>(type);
    env.source_id = settings_.product_user_id();
    env.dest_id = dest_peer;
    env.game_id = settings_.product_id();
    env.payload = w.data();
    network_.send(env);
}

void sdk_rtc::enqueue_participant_status(const std::string& room_name, const std::string& puid,
                                         EOS_ERTCParticipantStatus status) {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    status_event ev;
    ev.room_name = room_name;
    ev.participant_id = puid;
    ev.status = status;
    pending_status_events_.push_back(ev);
}

void sdk_rtc::enqueue_participant_updated(const std::string& room_name, const std::string& puid,
                                          bool speaking, EOS_ERTCAudioStatus audio_status) {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    speaking_event ev;
    ev.room_name = room_name;
    ev.participant_id = puid;
    ev.speaking = speaking;
    ev.audio_status = audio_status;
    pending_speaking_events_.push_back(ev);
}

void sdk_rtc::flush_outgoing_voice() {
    std::deque<outgoing_voice_packet> batch;
    std::map<std::string, std::vector<std::string>> targets_by_room;
    std::map<std::string, bool> echo_by_room;
    {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        if (outgoing_voice_.empty()) {
            return;
        }
        batch.swap(outgoing_voice_);
        for (std::map<std::string, room_state>::const_iterator it = rooms_.begin();
             it != rooms_.end(); ++it) {
            std::vector<std::string>& peers = targets_by_room[it->first];
            for (std::set<std::string>::const_iterator pit = it->second.participants.begin();
                 pit != it->second.participants.end(); ++pit) {
                if (*pit != settings_.product_user_id()) {
                    peers.push_back(*pit);
                }
            }
            echo_by_room[it->first] = it->second.echo_enabled;
        }
    }

    for (std::size_t i = 0; i < batch.size(); i++) {
        byte_writer w;
        w.put_string(batch[i].room_name);
        w.put_bytes(batch[i].opus_bytes.data(), batch[i].opus_bytes.size());
        const std::vector<u8>& payload = w.data();

        const std::vector<std::string>& peers = targets_by_room[batch[i].room_name];
        for (std::size_t p = 0; p < peers.size(); p++) {
            if (!network_.send_rtc_datagram(peers[p], payload)) {
                // Fallback to sealed TCP mesh while UDP datagram port is being learned.
                net_envelope env;
                env.type_tag = static_cast<u16>(message_type::rtc_audio_frame);
                env.source_id = settings_.product_user_id();
                env.dest_id = peers[p];
                env.game_id = settings_.product_id();
                env.payload = payload;
                network_.send(env);
            }
        }
        if (echo_by_room[batch[i].room_name]) {
            net_envelope self_env;
            self_env.type_tag = static_cast<u16>(message_type::rtc_audio_frame);
            self_env.source_id = settings_.product_user_id();
            self_env.dest_id = settings_.product_user_id();
            self_env.game_id = settings_.product_id();
            self_env.payload = payload;
            on_network_message(self_env);
        }
    }
}

void sdk_rtc::flush_pending_events() {
    std::vector<status_event> statuses;
    std::vector<speaking_event> speakings;
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        statuses.swap(pending_status_events_);
        speakings.swap(pending_speaking_events_);

        // Timeout remote speaking indicators after 350ms of silence.
        for (std::map<std::string, room_state>::iterator rit = rooms_.begin(); rit != rooms_.end();
             ++rit) {
            for (std::map<std::string, peer_audio_stream>::iterator sit =
                     rit->second.streams.begin();
                 sit != rit->second.streams.end(); ++sit) {
                if (sit->second.speaking &&
                    now - sit->second.last_voice_time > std::chrono::milliseconds(350)) {
                    sit->second.speaking = false;
                    speaking_event ev;
                    ev.room_name = rit->first;
                    ev.participant_id = sit->first;
                    ev.speaking = false;
                    ev.audio_status = EOS_ERTCAudioStatus::EOS_RTCAS_Enabled;
                    speakings.push_back(ev);
                }
            }
        }
    }

    for (std::size_t i = 0; i < statuses.size(); i++) {
        std::vector<EOS_NotificationId> ids =
            callbacks_.notification_ids(this, cb_notify_participant_status);
        for (std::size_t n = 0; n < ids.size(); n++) {
            frame_result* note = callbacks_.find_notification(this, ids[n]);
            if (note == 0) continue;
            EOS_RTC_ParticipantStatusChangedCallbackInfo* info =
                note->get_callback<EOS_RTC_ParticipantStatusChangedCallbackInfo>();
            if (info->RoomName != 0 && info->RoomName[0] != '\0' &&
                statuses[i].room_name != info->RoomName) {
                continue;
            }
            info->ParticipantId =
                id_registry::instance().get_product_user_id(statuses[i].participant_id);
            info->ParticipantStatus = statuses[i].status;
            info->bParticipantInBlocklist = EOS_FALSE;
            note->fire();
        }
    }

    for (std::size_t i = 0; i < speakings.size(); i++) {
        std::vector<EOS_NotificationId> ids =
            callbacks_.notification_ids(this, cb_notify_participant_updated);
        for (std::size_t n = 0; n < ids.size(); n++) {
            frame_result* note = callbacks_.find_notification(this, ids[n]);
            if (note == 0) continue;
            EOS_RTCAudio_ParticipantUpdatedCallbackInfo* info =
                note->get_callback<EOS_RTCAudio_ParticipantUpdatedCallbackInfo>();
            if (info->RoomName != 0 && info->RoomName[0] != '\0' &&
                speakings[i].room_name != info->RoomName) {
                continue;
            }
            info->ParticipantId =
                id_registry::instance().get_product_user_id(speakings[i].participant_id);
            info->bSpeaking = speakings[i].speaking ? EOS_TRUE : EOS_FALSE;
            info->AudioStatus = speakings[i].audio_status;
            note->fire();
        }
    }
}

std::vector<std::string> sdk_rtc::joined_rooms() const {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    std::vector<std::string> out;
    for (std::map<std::string, room_state>::const_iterator it = rooms_.begin(); it != rooms_.end();
         ++it) {
        out.push_back(it->first);
    }
    return out;
}

bool sdk_rtc::is_sending_enabled() const {
    std::lock_guard<std::mutex> lock(audio_mutex_);
    for (std::map<std::string, room_state>::const_iterator it = rooms_.begin(); it != rooms_.end();
         ++it) {
        if (it->second.sending_status == EOS_ERTCAudioStatus::EOS_RTCAS_Enabled) {
            return true;
        }
    }
    return false;
}

bool sdk_rtc::cb_run_frame() {
    flush_outgoing_voice();
    pump_manual_output_callbacks();
    flush_pending_events();
    return false;
}

bool sdk_rtc::run_callbacks(frame_result&) {
    return false;
}

void sdk_rtc::free_callback(frame_result&) {
}

bool sdk_rtc::on_network_message(const net_envelope& message) {
    if (message.type_tag == static_cast<u16>(message_type::peer_connected)) {
        // Re-announce our joined RTC rooms to the newly arrived peer.
        const std::vector<std::string> active = joined_rooms();
        for (std::size_t i = 0; i < active.size(); i++) {
            broadcast_room_control(message_type::rtc_room_join, active[i], message.source_id);
        }
        return true;
    }
    if (message.type_tag == static_cast<u16>(message_type::peer_disconnected)) {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        for (std::map<std::string, room_state>::iterator it = rooms_.begin(); it != rooms_.end();
             ++it) {
            if (it->second.participants.erase(message.source_id) > 0) {
                std::map<std::string, peer_audio_stream>::iterator sit =
                    it->second.streams.find(message.source_id);
                if (sit != it->second.streams.end()) {
                    if (sit->second.decoder != 0) {
                        opus_decoder_destroy(sit->second.decoder);
                    }
                    it->second.streams.erase(sit);
                }
                status_event ev;
                ev.room_name = it->first;
                ev.participant_id = message.source_id;
                ev.status = EOS_ERTCParticipantStatus::EOS_RTCPS_Left;
                pending_status_events_.push_back(ev);
            }
        }
        return true;
    }

    if (message.type_tag == static_cast<u16>(message_type::rtc_room_join)) {
        byte_reader r(message.payload.data(), message.payload.size());
        std::string room_name;
        if (!r.get_string(room_name) || room_name.empty()) {
            return true;
        }
        bool should_reply = false;
        {
            std::lock_guard<std::mutex> lock(audio_mutex_);
            std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
            if (it != rooms_.end()) {
                if (it->second.participants.insert(message.source_id).second) {
                    status_event ev;
                    ev.room_name = room_name;
                    ev.participant_id = message.source_id;
                    ev.status = EOS_ERTCParticipantStatus::EOS_RTCPS_Joined;
                    pending_status_events_.push_back(ev);
                    should_reply = true;
                }
            }
        }
        if (should_reply) {
            broadcast_room_control(message_type::rtc_room_join, room_name, message.source_id);
        }
        return true;
    }

    if (message.type_tag == static_cast<u16>(message_type::rtc_room_leave)) {
        byte_reader r(message.payload.data(), message.payload.size());
        std::string room_name;
        if (!r.get_string(room_name) || room_name.empty()) {
            return true;
        }
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it != rooms_.end() && it->second.participants.erase(message.source_id) > 0) {
            std::map<std::string, peer_audio_stream>::iterator sit =
                it->second.streams.find(message.source_id);
            if (sit != it->second.streams.end()) {
                if (sit->second.decoder != 0) {
                    opus_decoder_destroy(sit->second.decoder);
                }
                it->second.streams.erase(sit);
            }
            status_event ev;
            ev.room_name = room_name;
            ev.participant_id = message.source_id;
            ev.status = EOS_ERTCParticipantStatus::EOS_RTCPS_Left;
            pending_status_events_.push_back(ev);
        }
        return true;
    }

    if (message.type_tag == static_cast<u16>(message_type::rtc_audio_frame)) {
        byte_reader r(message.payload.data(), message.payload.size());
        std::string room_name;
        std::vector<u8> opus_bytes;
        if (!r.get_string(room_name) || !r.get_bytes(opus_bytes) || opus_bytes.empty()) {
            return true;
        }
        std::lock_guard<std::mutex> lock(audio_mutex_);
        std::map<std::string, room_state>::iterator it = rooms_.find(room_name);
        if (it == rooms_.end()) {
            return true;
        }
        room_state& room = it->second;
        if (room.blocked.count(message.source_id) != 0) {
            return true;
        }
        if (room.participants.insert(message.source_id).second) {
            status_event ev;
            ev.room_name = room_name;
            ev.participant_id = message.source_id;
            ev.status = EOS_ERTCParticipantStatus::EOS_RTCPS_Joined;
            pending_status_events_.push_back(ev);
        }
        peer_audio_stream& stream = room.streams[message.source_id];
        if (stream.decoder == 0) {
            int err = 0;
            stream.decoder = opus_decoder_create(static_cast<opus_int32>(kSampleRate),
                                                 static_cast<int>(kChannels), &err);
        }
        if (stream.decoder == 0) {
            return true;
        }
        std::vector<i16> pcm(kFrameSamples, 0);
        const int decoded = opus_decode(stream.decoder, opus_bytes.data(),
                                        static_cast<opus_int32>(opus_bytes.size()), pcm.data(),
                                        static_cast<int>(kFrameSamples), 0);
        if (decoded <= 0) {
            return true;
        }
        pcm.resize(static_cast<std::size_t>(decoded));
        if (stream.jitter_queue.size() >= kMaxJitterFrames) {
            stream.jitter_queue.pop_front();
        }
        const bool is_voice = frame_rms(pcm.data(), pcm.size()) >= kVadRmsThreshold;
        stream.jitter_queue.push_back(std::move(pcm));
        if (is_voice) {
            stream.last_voice_time = std::chrono::steady_clock::now();
            if (!stream.speaking) {
                stream.speaking = true;
                speaking_event ev;
                ev.room_name = room_name;
                ev.participant_id = message.source_id;
                ev.speaking = true;
                ev.audio_status = EOS_ERTCAudioStatus::EOS_RTCAS_Enabled;
                pending_speaking_events_.push_back(ev);
            }
        }
        return true;
    }

    return false;
}

} // namespace eosr
