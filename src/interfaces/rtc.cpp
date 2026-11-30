#include "interfaces/rtc.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include "miniaudio.h"
#include "opus.h"

#include "common/byte_buffer.h"
#include "common/ids.h"
#include "common/log.h"
#include "core/callback_manager.h"
#include "core/runtime.h"
#include "core/settings.h"
#include "core/tracer.h"
#include "interfaces/connect.h"
#include "net/message_router.h"
#include "platform/audio_thread.h"

namespace eosr {

namespace {

const i32 kOpusBitrate = 28000;

struct ma_audio_backend {
    platform::audio_thread owner;
    ma_context context;
    bool context_inited;
    ma_device capture_device;
    bool capture_running;
    ma_device playback_device;
    bool playback_running;

    ma_audio_backend()
        : context_inited(false), capture_running(false), playback_running(false) {}
};

void report_audio_result(const char* operation, ma_result result) {
    global_tracer().record_audio(operation, result);
    if (result != MA_SUCCESS) {
        log_error(std::string("rtc: ") + operation + " failed (" + std::to_string(result) +
                  "): " + ma_result_description(result));
    }
}

void ma_capture_callback(ma_device* device, void* /*output*/, const void* input,
                         ma_uint32 frame_count) {
    sdk_rtc* self = static_cast<sdk_rtc*>(device->pUserData);
    if (self != 0 && input != 0 && frame_count > 0) {
        self->on_capture_pcm(static_cast<const i16*>(input), static_cast<u32>(frame_count));
    }
}

void ma_playback_callback(ma_device* device, void* output, const void* /*input*/,
                          ma_uint32 frame_count) {
    sdk_rtc* self = static_cast<sdk_rtc*>(device->pUserData);
    if (output == 0 || frame_count == 0) {
        return;
    }
    if (self != 0) {
        self->on_playback_pcm(static_cast<i16*>(output), static_cast<u32>(frame_count));
    } else {
        std::memset(output, 0, static_cast<std::size_t>(frame_count) * sizeof(i16));
    }
}

std::string make_device_id_hex(const u8* bytes, std::size_t len, const char* prefix, u32 idx) {
    static const char hex[] = "0123456789abcdef";
    std::string out(prefix);
    out += '_';
    const std::size_t take = len < 16 ? len : 16;
    for (std::size_t i = 0; i < take; i++) {
        out += hex[(bytes[i] >> 4) & 0x0f];
        out += hex[bytes[i] & 0x0f];
    }
    out += '_';
    out += std::to_string(idx);
    return out;
}

} // namespace

sdk_rtc::sdk_rtc(sdk_settings& settings, callback_manager& callbacks, message_router& network,
                 sdk_connect& connect)
    : settings_(settings),
      callbacks_(callbacks),
      network_(network),
      connect_(connect),
      next_query_id_(1),
      next_audio_cb_id_(100000),
      encoder_(0),
      ma_impl_(0),
      hardware_audio_enabled_(true),
      registered_(false) {
}

sdk_rtc::~sdk_rtc() {
    emu_deinit();
}

void sdk_rtc::emu_init() {
    if (registered_) {
        return;
    }
    int err = 0;
    encoder_ = opus_encoder_create(static_cast<opus_int32>(kSampleRate),
                                   static_cast<int>(kChannels), OPUS_APPLICATION_VOIP, &err);
    if (encoder_ != 0) {
        opus_encoder_ctl(encoder_, OPUS_SET_BITRATE(kOpusBitrate));
        opus_encoder_ctl(encoder_, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
        opus_encoder_ctl(encoder_, OPUS_SET_INBAND_FEC(1));
        opus_encoder_ctl(encoder_, OPUS_SET_COMPLEXITY(5));
    }

    ma_audio_backend* ma = new ma_audio_backend();
    // Keep context creation, enumeration, device control and context cleanup on one owner thread.
    // Temporary helpers lose the COM apartment between calls; the game's UI must remain STA.
    ma_impl_ = ma;
    refresh_device_lists();

    callbacks_.register_frame(this);
    callbacks_.register_callbacks(this);
    network_.register_listener(message_type::rtc_room_join, this);
    network_.register_listener(message_type::rtc_room_leave, this);
    network_.register_listener(message_type::rtc_speaking_state, this);
    network_.register_listener(message_type::rtc_audio_frame, this);
    network_.register_listener(message_type::peer_connected, this);
    network_.register_listener(message_type::peer_disconnected, this);
    registered_ = true;
}

void sdk_rtc::emu_deinit() {
    if (!registered_) {
        return;
    }
    stop_audio_devices();

    network_.unregister_listener(message_type::rtc_room_join, this);
    network_.unregister_listener(message_type::rtc_room_leave, this);
    network_.unregister_listener(message_type::rtc_speaking_state, this);
    network_.unregister_listener(message_type::rtc_audio_frame, this);
    network_.unregister_listener(message_type::peer_connected, this);
    network_.unregister_listener(message_type::peer_disconnected, this);
    callbacks_.unregister_callbacks(this);
    callbacks_.unregister_frame(this);

    {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        for (std::map<std::string, room_state>::iterator it = rooms_.begin(); it != rooms_.end();
             ++it) {
            free_room_decoders(it->second);
        }
        rooms_.clear();
        before_send_subs_.clear();
        before_render_subs_.clear();
        outgoing_voice_.clear();
        pending_status_events_.clear();
        pending_speaking_events_.clear();
        capture_accum_.clear();
    }

    if (encoder_ != 0) {
        opus_encoder_destroy(encoder_);
        encoder_ = 0;
    }
    if (ma_impl_ != 0) {
        ma_audio_backend* ma = static_cast<ma_audio_backend*>(ma_impl_);
        ma->owner.run([ma]() {
            if (ma->context_inited) {
                ma_context_uninit(&ma->context);
                ma->context_inited = false;
            }
        });
        delete ma;
        ma_impl_ = 0;
    }
    admin_queries_.clear();
    registered_ = false;
}

void sdk_rtc::free_room_decoders(room_state& room) {
    for (std::map<std::string, peer_audio_stream>::iterator it = room.streams.begin();
         it != room.streams.end(); ++it) {
        if (it->second.decoder != 0) {
            opus_decoder_destroy(it->second.decoder);
            it->second.decoder = 0;
        }
    }
    room.streams.clear();
}

void sdk_rtc::refresh_device_lists() {
    ma_audio_backend* ma = static_cast<ma_audio_backend*>(ma_impl_);
    std::vector<device_entry> found_in;
    std::vector<device_entry> found_out;

    if (hardware_audio_enabled_ && ma != 0) {
        ma->owner.run([ma, &found_in, &found_out]() {
            if (!ma->context_inited) {
                const ma_result result = ma_context_init(0, 0, 0, &ma->context);
                report_audio_result("context_init", result);
                ma->context_inited = (result == MA_SUCCESS);
            }
            if (!ma->context_inited) {
                return;
            }
            ma_device_info* play_infos = 0;
            ma_uint32 play_count = 0;
            ma_device_info* cap_infos = 0;
            ma_uint32 cap_count = 0;
            const ma_result result = ma_context_get_devices(
                &ma->context, &play_infos, &play_count, &cap_infos, &cap_count);
            report_audio_result("enumerate_devices", result);
            if (result == MA_SUCCESS) {
                for (ma_uint32 i = 0; i < cap_count; i++) {
                    device_entry dev;
                    dev.native_id_bytes.assign(
                        reinterpret_cast<const u8*>(&cap_infos[i].id),
                        reinterpret_cast<const u8*>(&cap_infos[i].id) + sizeof(ma_device_id));
                    dev.id = make_device_id_hex(dev.native_id_bytes.data(),
                                                dev.native_id_bytes.size(), "in", i);
                    dev.name = cap_infos[i].name;
                    dev.is_default = (cap_infos[i].isDefault != 0);
                    found_in.push_back(dev);
                }
                for (ma_uint32 i = 0; i < play_count; i++) {
                    device_entry dev;
                    dev.native_id_bytes.assign(
                        reinterpret_cast<const u8*>(&play_infos[i].id),
                        reinterpret_cast<const u8*>(&play_infos[i].id) + sizeof(ma_device_id));
                    dev.id = make_device_id_hex(dev.native_id_bytes.data(),
                                                dev.native_id_bytes.size(), "out", i);
                    dev.name = play_infos[i].name;
                    dev.is_default = (play_infos[i].isDefault != 0);
                    found_out.push_back(dev);
                }
            }
        });
    }

    std::lock_guard<std::mutex> lock(audio_mutex_);
    input_devices_.swap(found_in);
    output_devices_.swap(found_out);

    // Always provide a fallback virtual device entry when running headless or in tests.
    if (input_devices_.empty()) {
        device_entry def;
        def.id = "default_input";
        def.name = "Default Microphone";
        def.is_default = true;
        input_devices_.push_back(def);
    }
    if (output_devices_.empty()) {
        device_entry def;
        def.id = "default_output";
        def.name = "Default Speakers";
        def.is_default = true;
        output_devices_.push_back(def);
    }
}

void sdk_rtc::ensure_audio_devices_running() {
    if (!hardware_audio_enabled_) {
        return;
    }
    ma_audio_backend* ma = static_cast<ma_audio_backend*>(ma_impl_);
    if (ma == 0) {
        return;
    }
    bool need_capture = false;
    bool need_playback = false;
    ma_device_id cap_id = {};
    bool have_cap_id = false;
    ma_device_id play_id = {};
    bool have_play_id = false;
    {
        std::lock_guard<std::mutex> lock(audio_mutex_);
        for (std::map<std::string, room_state>::const_iterator it = rooms_.begin();
             it != rooms_.end(); ++it) {
            if (!it->second.manual_input) {
                need_capture = true;
            }
            if (!it->second.manual_output) {
                need_playback = true;
            }
        }
        if (!selected_input_id_.empty()) {
            for (std::size_t i = 0; i < input_devices_.size(); i++) {
                if (input_devices_[i].id == selected_input_id_ &&
                    input_devices_[i].native_id_bytes.size() == sizeof(ma_device_id)) {
                    std::memcpy(&cap_id, input_devices_[i].native_id_bytes.data(),
                                sizeof(ma_device_id));
                    have_cap_id = true;
                    break;
                }
            }
        }
        if (!selected_output_id_.empty()) {
            for (std::size_t i = 0; i < output_devices_.size(); i++) {
                if (output_devices_[i].id == selected_output_id_ &&
                    output_devices_[i].native_id_bytes.size() == sizeof(ma_device_id)) {
                    std::memcpy(&play_id, output_devices_[i].native_id_bytes.data(),
                                sizeof(ma_device_id));
                    have_play_id = true;
                    break;
                }
            }
        }
    }

    if (!need_capture && !need_playback) {
        return;
    }

    sdk_rtc* self = this;
    ma->owner.run([ma, self, need_capture, need_playback, cap_id, have_cap_id, play_id,
                   have_play_id]() {
        if (!ma->context_inited) {
            const ma_result result = ma_context_init(0, 0, 0, &ma->context);
            report_audio_result("context_init", result);
            ma->context_inited = (result == MA_SUCCESS);
        }
        if (!ma->context_inited) {
            return;
        }
        if (need_capture && !ma->capture_running) {
            ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
            cfg.capture.format = ma_format_s16;
            cfg.capture.channels = kChannels;
            cfg.sampleRate = kSampleRate;
            cfg.periodSizeInFrames = kFrameSamples;
            cfg.dataCallback = ma_capture_callback;
            cfg.pUserData = self;
            if (have_cap_id) {
                cfg.capture.pDeviceID = &cap_id;
            }
            const ma_result init_result = ma_device_init(&ma->context, &cfg, &ma->capture_device);
            report_audio_result("capture_init", init_result);
            if (init_result == MA_SUCCESS) {
                const ma_result start_result = ma_device_start(&ma->capture_device);
                report_audio_result("capture_start", start_result);
                if (start_result == MA_SUCCESS) {
                    ma->capture_running = true;
                    log_info("rtc: audio capture device started (48kHz mono 10ms)");
                } else {
                    ma_device_uninit(&ma->capture_device);
                }
            }
        }
        if (need_playback && !ma->playback_running) {
            ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
            cfg.playback.format = ma_format_s16;
            cfg.playback.channels = kChannels;
            cfg.sampleRate = kSampleRate;
            cfg.periodSizeInFrames = kFrameSamples;
            cfg.dataCallback = ma_playback_callback;
            cfg.pUserData = self;
            if (have_play_id) {
                cfg.playback.pDeviceID = &play_id;
            }
            const ma_result init_result = ma_device_init(&ma->context, &cfg, &ma->playback_device);
            report_audio_result("playback_init", init_result);
            if (init_result == MA_SUCCESS) {
                const ma_result start_result = ma_device_start(&ma->playback_device);
                report_audio_result("playback_start", start_result);
                if (start_result == MA_SUCCESS) {
                    ma->playback_running = true;
                    log_info("rtc: audio playback device started (48kHz mono 10ms)");
                } else {
                    ma_device_uninit(&ma->playback_device);
                }
            }
        }
    });
}

void sdk_rtc::stop_audio_devices() {
    ma_audio_backend* ma = static_cast<ma_audio_backend*>(ma_impl_);
    if (ma == 0) {
        return;
    }
    ma->owner.run([ma]() {
        if (ma->capture_running) {
            ma_device_uninit(&ma->capture_device);
            ma->capture_running = false;
        }
        if (ma->playback_running) {
            ma_device_uninit(&ma->playback_device);
            ma->playback_running = false;
        }
    });
}

} // namespace eosr
