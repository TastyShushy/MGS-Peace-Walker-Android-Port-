#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace pw::audio {

inline constexpr std::uint32_t kSampleRate = 44'100u;
inline constexpr std::uint32_t kChannels = 2u;

// Portable 44100 Hz stereo circular mixer buffer for PSP sceAudio / SAS
// producers. Designed for Android AAudio/AudioTrack pull callbacks as well as
// deterministic host unit testing (zero desktop/SDL3 dependencies).
class AudioSink {
public:
    static AudioSink &instance();

    AudioSink();
    ~AudioSink();
    AudioSink(const AudioSink &) = delete;
    AudioSink &operator=(const AudioSink &) = delete;

    // Initializes tracing and optional PW_AUDIO_DUMP WAV capture. Safe to call
    // more than once; honours PW_NO_AUDIO.
    void initialize();
    void shutdown();

    // Mixes `count` stereo frames at `cursor` (a monotonic frame index), with
    // volumes in 0..0x8000, and advances `cursor` past them.
    void mix(std::uint64_t &cursor, const std::int16_t *frames, std::size_t count, std::uint32_t left_volume,
        std::uint32_t right_volume);

    // Pulls `count` mixed interleaved stereo frames into `out` (applying
    // output_gain() and returning silence when paused or underrun). Called by
    // the Android audio output callback or host tests.
    void pull_frames(std::int16_t *out, std::size_t count);

    // Number of queued stereo frames currently ahead of the read cursor.
    [[nodiscard]] std::size_t buffered_frames() const;

    // Marks whether an external playback consumer (e.g. Android AAudio) is
    // actively draining the ring via pull_frames().
    void set_external_drainer(bool active);

    // Output gain in 0..1. Only playback output is scaled; WAV dumps preserve
    // raw guest levels.
    void set_volume(float gain);
    void set_background_mute(bool mute_unfocused);
    void set_window_focused(bool focused);
    [[nodiscard]] float output_gain() const;
    void set_paused(bool paused);
    [[nodiscard]] bool is_paused() const;
    [[nodiscard]] bool has_device() const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace pw::audio
