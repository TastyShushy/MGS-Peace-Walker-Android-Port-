#pragma once

#include <atomic>
#include <cstdint>

namespace pw::platform {

// Low-latency Android AAudio output driver (API 26+) resolved dynamically via
// dlopen("libaaudio.so") so minSdk 24 devices never fail to load libpw_native.so.
// Drains 44.1 kHz stereo PCM16 frames from pw::audio::AudioSink::instance().
class AndroidAudioOutput {
public:
    AndroidAudioOutput() = default;
    ~AndroidAudioOutput();

    AndroidAudioOutput(const AndroidAudioOutput &) = delete;
    AndroidAudioOutput &operator=(const AndroidAudioOutput &) = delete;

    bool start();
    void stop();
    void setPaused(bool paused);
    void setVolume(float gain);

    [[nodiscard]] bool isRunning() const noexcept { return running_.load(); }

private:
    void *stream_{nullptr};
    std::atomic<bool> running_{false};
};

} // namespace pw::platform
