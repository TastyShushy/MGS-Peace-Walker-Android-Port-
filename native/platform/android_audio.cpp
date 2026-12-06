#include "platform/android_audio.hpp"

#include "psp_runtime/audio/audio_sink.hpp"

#if defined(__ANDROID__)
#include <android/log.h>
#include <dlfcn.h>
#endif

#include <cstddef>
#include <cstdint>

namespace pw::platform {
namespace {

#if defined(__ANDROID__)
#define PW_AUD_TAG "PW_Audio"
#define PW_AUD_LOGI(...) __android_log_print(ANDROID_LOG_INFO, PW_AUD_TAG, __VA_ARGS__)
#define PW_AUD_LOGW(...) __android_log_print(ANDROID_LOG_WARN, PW_AUD_TAG, __VA_ARGS__)

// Minimal AAudio C ABI constants (stable since Android API 26 / NDK aaudio/AAudio.h).
using AAudioStreamBuilder = struct AAudioStreamBuilder;
using AAudioStream = struct AAudioStream;
using aaudio_result_t = std::int32_t;
using aaudio_direction_t = std::int32_t;
using aaudio_format_t = std::int32_t;
using aaudio_sharing_mode_t = std::int32_t;
using aaudio_performance_mode_t = std::int32_t;
using aaudio_data_callback_result_t = std::int32_t;

constexpr aaudio_result_t kAAudioOk = 0;
constexpr aaudio_direction_t kAAudioDirectionOutput = 0;
constexpr aaudio_format_t kAAudioFormatPcmI16 = 1;
constexpr aaudio_sharing_mode_t kAAudioSharingModeShared = 1;
constexpr aaudio_performance_mode_t kAAudioPerformanceModeLowLatency = 12;
constexpr aaudio_data_callback_result_t kAAudioCallbackResultContinue = 0;

using AAudioDataCallbackFn = aaudio_data_callback_result_t (*)(
    AAudioStream *stream, void *user_data, void *audio_data, std::int32_t num_frames);

struct AAudioApi {
    using CreateBuilderFn = aaudio_result_t (*)(AAudioStreamBuilder **);
    using DeleteBuilderFn = aaudio_result_t (*)(AAudioStreamBuilder *);
    using SetDirectionFn = void (*)(AAudioStreamBuilder *, aaudio_direction_t);
    using SetSampleRateFn = void (*)(AAudioStreamBuilder *, std::int32_t);
    using SetChannelCountFn = void (*)(AAudioStreamBuilder *, std::int32_t);
    using SetFormatFn = void (*)(AAudioStreamBuilder *, aaudio_format_t);
    using SetSharingModeFn = void (*)(AAudioStreamBuilder *, aaudio_sharing_mode_t);
    using SetPerfModeFn = void (*)(AAudioStreamBuilder *, aaudio_performance_mode_t);
    using SetDataCallbackFn = void (*)(AAudioStreamBuilder *, AAudioDataCallbackFn, void *);
    using OpenStreamFn = aaudio_result_t (*)(AAudioStreamBuilder *, AAudioStream **);
    using RequestStartFn = aaudio_result_t (*)(AAudioStream *);
    using RequestStopFn = aaudio_result_t (*)(AAudioStream *);
    using CloseStreamFn = aaudio_result_t (*)(AAudioStream *);

    CreateBuilderFn create_builder{};
    DeleteBuilderFn delete_builder{};
    SetDirectionFn set_direction{};
    SetSampleRateFn set_sample_rate{};
    SetChannelCountFn set_channel_count{};
    SetFormatFn set_format{};
    SetSharingModeFn set_sharing_mode{};
    SetPerfModeFn set_perf_mode{};
    SetDataCallbackFn set_data_callback{};
    OpenStreamFn open_stream{};
    RequestStartFn request_start{};
    RequestStopFn request_stop{};
    CloseStreamFn close_stream{};

    [[nodiscard]] bool ready() const noexcept {
        return create_builder && delete_builder && set_direction && set_sample_rate && set_channel_count &&
            set_format && set_data_callback && open_stream && request_start && request_stop && close_stream;
    }
};

const AAudioApi &aaudio_api() {
    static const AAudioApi api = []() {
        AAudioApi loaded{};
        void *lib = dlopen("libaaudio.so", RTLD_LAZY | RTLD_LOCAL);
        if (!lib) return loaded;
        loaded.create_builder = reinterpret_cast<AAudioApi::CreateBuilderFn>(dlsym(lib, "AAudio_createStreamBuilder"));
        loaded.delete_builder =
            reinterpret_cast<AAudioApi::DeleteBuilderFn>(dlsym(lib, "AAudioStreamBuilder_delete"));
        loaded.set_direction =
            reinterpret_cast<AAudioApi::SetDirectionFn>(dlsym(lib, "AAudioStreamBuilder_setDirection"));
        loaded.set_sample_rate =
            reinterpret_cast<AAudioApi::SetSampleRateFn>(dlsym(lib, "AAudioStreamBuilder_setSampleRate"));
        loaded.set_channel_count =
            reinterpret_cast<AAudioApi::SetChannelCountFn>(dlsym(lib, "AAudioStreamBuilder_setChannelCount"));
        loaded.set_format = reinterpret_cast<AAudioApi::SetFormatFn>(dlsym(lib, "AAudioStreamBuilder_setFormat"));
        loaded.set_sharing_mode =
            reinterpret_cast<AAudioApi::SetSharingModeFn>(dlsym(lib, "AAudioStreamBuilder_setSharingMode"));
        loaded.set_perf_mode =
            reinterpret_cast<AAudioApi::SetPerfModeFn>(dlsym(lib, "AAudioStreamBuilder_setPerformanceMode"));
        loaded.set_data_callback =
            reinterpret_cast<AAudioApi::SetDataCallbackFn>(dlsym(lib, "AAudioStreamBuilder_setDataCallback"));
        loaded.open_stream =
            reinterpret_cast<AAudioApi::OpenStreamFn>(dlsym(lib, "AAudioStreamBuilder_openStream"));
        loaded.request_start = reinterpret_cast<AAudioApi::RequestStartFn>(dlsym(lib, "AAudioStream_requestStart"));
        loaded.request_stop = reinterpret_cast<AAudioApi::RequestStopFn>(dlsym(lib, "AAudioStream_requestStop"));
        loaded.close_stream = reinterpret_cast<AAudioApi::CloseStreamFn>(dlsym(lib, "AAudioStream_close"));
        return loaded;
    }();
    return api;
}

aaudio_data_callback_result_t audio_pull_callback(
    AAudioStream * /*stream*/, void * /*user_data*/, void *audio_data, std::int32_t num_frames) {
    if (audio_data != nullptr && num_frames > 0) {
        pw::audio::AudioSink::instance().pull_frames(
            static_cast<std::int16_t *>(audio_data), static_cast<std::size_t>(num_frames));
    }
    return kAAudioCallbackResultContinue;
}
#endif

} // namespace

AndroidAudioOutput::~AndroidAudioOutput() {
    stop();
}

bool AndroidAudioOutput::start() {
#if defined(__ANDROID__)
    if (running_.load()) return true;
    const auto &api = aaudio_api();
    if (!api.ready()) {
        PW_AUD_LOGW("libaaudio.so unavailable on this device (API < 26); audio sink stays silent");
        return false;
    }

    pw::audio::AudioSink::instance().initialize();

    AAudioStreamBuilder *builder = nullptr;
    if (api.create_builder(&builder) != kAAudioOk || !builder) {
        PW_AUD_LOGW("AAudio_createStreamBuilder failed");
        return false;
    }

    api.set_direction(builder, kAAudioDirectionOutput);
    api.set_sample_rate(builder, static_cast<std::int32_t>(pw::audio::kSampleRate));
    api.set_channel_count(builder, static_cast<std::int32_t>(pw::audio::kChannels));
    api.set_format(builder, kAAudioFormatPcmI16);
    if (api.set_sharing_mode) api.set_sharing_mode(builder, kAAudioSharingModeShared);
    if (api.set_perf_mode) api.set_perf_mode(builder, kAAudioPerformanceModeLowLatency);
    api.set_data_callback(builder, &audio_pull_callback, nullptr);

    AAudioStream *stream = nullptr;
    const aaudio_result_t open_res = api.open_stream(builder, &stream);
    api.delete_builder(builder);
    if (open_res != kAAudioOk || !stream) {
        PW_AUD_LOGW("AAudioStreamBuilder_openStream failed: %d", open_res);
        return false;
    }

    pw::audio::AudioSink::instance().set_external_drainer(true);
    const aaudio_result_t start_res = api.request_start(stream);
    if (start_res != kAAudioOk) {
        pw::audio::AudioSink::instance().set_external_drainer(false);
        api.close_stream(stream);
        PW_AUD_LOGW("AAudioStream_requestStart failed: %d", start_res);
        return false;
    }

    stream_ = stream;
    running_.store(true);
    PW_AUD_LOGI("AAudio output stream started (%u Hz, %u ch, PCM16)", pw::audio::kSampleRate, pw::audio::kChannels);
    return true;
#else
    return false;
#endif
}

void AndroidAudioOutput::stop() {
#if defined(__ANDROID__)
    if (!stream_) {
        running_.store(false);
        return;
    }
    const auto &api = aaudio_api();
    auto *stream = static_cast<AAudioStream *>(stream_);
    stream_ = nullptr;
    running_.store(false);
    pw::audio::AudioSink::instance().set_external_drainer(false);
    if (api.request_stop) api.request_stop(stream);
    if (api.close_stream) api.close_stream(stream);
    PW_AUD_LOGI("AAudio output stream stopped");
#else
    running_.store(false);
#endif
}

void AndroidAudioOutput::setPaused(bool paused) {
    pw::audio::AudioSink::instance().set_paused(paused);
}

void AndroidAudioOutput::setVolume(float gain) {
    pw::audio::AudioSink::instance().set_volume(gain);
}

} // namespace pw::platform
