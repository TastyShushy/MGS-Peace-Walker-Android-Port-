#include "psp_runtime/audio/audio_sink.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

namespace pw::audio {
namespace {

// ~186 ms at 44.1 kHz. Long enough that a slow guest frame does not underrun,
// short enough that audio stays tightly synced to video.
constexpr std::size_t kRingFrames = 8192u;
constexpr std::size_t kPrebufferFrames = 2048u;

[[nodiscard]] std::int16_t saturate(std::int32_t value) noexcept {
    return static_cast<std::int16_t>(std::clamp(value, -32768, 32767));
}

class WavWriter {
public:
    bool open(const std::filesystem::path &path) {
        stream_.open(path, std::ios::binary | std::ios::trunc);
        if (!stream_) return false;
        static const char header[44] = {};
        stream_.write(header, sizeof(header));
        return true;
    }
    [[nodiscard]] bool active() const { return stream_.is_open(); }
    void write(const std::int16_t *samples, std::size_t count) {
        stream_.write(reinterpret_cast<const char *>(samples), static_cast<std::streamsize>(count * 2u));
        written_ += count;
    }
    void close() {
        if (!stream_.is_open()) return;
        flush();
        stream_.close();
    }
    void flush() {
        if (!stream_.is_open()) return;
        const auto data_bytes = static_cast<std::uint32_t>(written_ * 2u);
        const std::uint32_t byte_rate = kSampleRate * kChannels * 2u;
        stream_.seekp(0);
        put("RIFF", 4);
        put32(36u + data_bytes);
        put("WAVEfmt ", 8);
        put32(16u);
        put16(1u);
        put16(static_cast<std::uint16_t>(kChannels));
        put32(kSampleRate);
        put32(byte_rate);
        put16(static_cast<std::uint16_t>(kChannels * 2u));
        put16(16u);
        put("data", 4);
        put32(data_bytes);
        stream_.seekp(0, std::ios::end);
        stream_.flush();
    }

private:
    void put(const char *text, std::size_t size) { stream_.write(text, static_cast<std::streamsize>(size)); }
    void put16(std::uint16_t value) {
        const std::uint8_t bytes[2] = {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8u)};
        stream_.write(reinterpret_cast<const char *>(bytes), 2);
    }
    void put32(std::uint32_t value) {
        const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8u),
            static_cast<std::uint8_t>(value >> 16u), static_cast<std::uint8_t>(value >> 24u)};
        stream_.write(reinterpret_cast<const char *>(bytes), 4);
    }
    std::ofstream stream_;
    std::size_t written_{};
};

} // namespace

struct AudioSink::Impl {
    mutable std::mutex lock;
    std::vector<std::int16_t> ring = std::vector<std::int16_t>(kRingFrames * kChannels, 0);
    std::uint64_t read_position{};
    std::uint64_t write_end{};
    bool started{};
    bool closed{};
    bool enabled{true};
    bool trace{};
    bool external_drainer{};
    bool paused{};

    WavWriter dump;
    std::vector<std::int16_t> scratch;

    std::uint64_t window_frames{};
    std::uint64_t window_silent{};
    std::uint64_t window_dropped{};
    std::int32_t window_peak{};
    double window_energy{};
    std::uint64_t total_frames{};
    std::uint64_t total_silent{};
    std::uint64_t total_dropped{};
    std::uint64_t seconds{};

    float user_gain{1.0f};
    bool background_mute{true};
    bool window_focused{true};

    [[nodiscard]] float effective_gain_locked() const noexcept {
        if (!enabled || (!window_focused && background_mute)) return 0.0f;
        return user_gain;
    }

    void retire(std::size_t count, std::int16_t *out, bool played) {
        const std::uint64_t available = write_end > read_position ? write_end - read_position : 0u;
        const std::uint64_t silent = count > available ? count - available : 0u;
        for (std::size_t frame = 0; frame < count; ++frame) {
            const std::size_t slot = static_cast<std::size_t>((read_position + frame) % kRingFrames) * kChannels;
            const std::int16_t left = ring[slot];
            const std::int16_t right = ring[slot + 1u];
            ring[slot] = 0;
            ring[slot + 1u] = 0;
            if (out != nullptr) {
                out[frame * kChannels] = left;
                out[frame * kChannels + 1u] = right;
            }
            const std::int32_t magnitude =
                std::max(std::abs(static_cast<std::int32_t>(left)), std::abs(static_cast<std::int32_t>(right)));
            window_peak = std::max(window_peak, magnitude);
            window_energy += static_cast<double>(left) * left + static_cast<double>(right) * right;
        }
        read_position += count;
        window_frames += count;
        window_silent += silent;
        total_frames += count;
        total_silent += silent;
        if (!played) {
            window_dropped += count;
            total_dropped += count;
        }
        if (dump.active() && out != nullptr) dump.write(out, count * kChannels);
        if (window_frames >= kSampleRate) report();
    }

    void report() {
        const double rms = std::sqrt(window_energy / static_cast<double>(window_frames * kChannels));
        ++seconds;
        if (dump.active()) dump.flush();
        if (trace) {
            std::printf("[audio] %llus frames=%llu peak=%d rms=%.1f silent=%llu dropped=%llu\n",
                static_cast<unsigned long long>(seconds), static_cast<unsigned long long>(window_frames), window_peak,
                rms, static_cast<unsigned long long>(window_silent), static_cast<unsigned long long>(window_dropped));
            std::fflush(stdout);
        }
        window_frames = 0u;
        window_silent = 0u;
        window_dropped = 0u;
        window_peak = 0;
        window_energy = 0.0;
    }
};

AudioSink::AudioSink() : impl_(std::make_unique<Impl>()) {}
AudioSink::~AudioSink() {
    shutdown();
}

AudioSink &AudioSink::instance() {
    static AudioSink sink;
    return sink;
}

void AudioSink::initialize() {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    if (impl.started) return;
    impl.started = true;
    impl.closed = false;
    impl.trace = std::getenv("PW_TRACE_AUDIO") != nullptr;
    impl.enabled = std::getenv("PW_NO_AUDIO") == nullptr;

    if (const char *dump_path = std::getenv("PW_AUDIO_DUMP"); dump_path != nullptr && dump_path[0] != '\0') {
        const std::filesystem::path path(dump_path);
        if (impl.dump.open(path))
            std::cout << "Audio: writing mix to " << path.string() << "\n";
        else
            std::cerr << "Audio: cannot write " << path.string() << "\n";
    }
}

void AudioSink::shutdown() {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    if (impl.closed) return;
    impl.closed = true;
    impl.external_drainer = false;
    if (impl.dump.active()) impl.dump.close();
    if (impl.trace) {
        std::printf("[audio] total frames=%llu silent=%llu dropped=%llu\n",
            static_cast<unsigned long long>(impl.total_frames), static_cast<unsigned long long>(impl.total_silent),
            static_cast<unsigned long long>(impl.total_dropped));
        std::fflush(stdout);
    }
}

void AudioSink::set_volume(float gain) {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    impl.user_gain = std::clamp(gain, 0.0f, 1.0f);
}

void AudioSink::set_background_mute(bool mute_unfocused) {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    impl.background_mute = mute_unfocused;
}

void AudioSink::set_window_focused(bool focused) {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    impl.window_focused = focused;
}

float AudioSink::output_gain() const {
    const Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    return impl.effective_gain_locked();
}

void AudioSink::set_paused(bool paused) {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    impl.paused = paused;
}

bool AudioSink::is_paused() const {
    const Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    return impl.paused;
}

void AudioSink::set_external_drainer(bool active) {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    impl.external_drainer = active;
}

bool AudioSink::has_device() const {
    const Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    return impl.enabled && impl.external_drainer;
}

std::size_t AudioSink::buffered_frames() const {
    const Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    return impl.write_end > impl.read_position ? static_cast<std::size_t>(impl.write_end - impl.read_position) : 0u;
}

void AudioSink::pull_frames(std::int16_t *out, std::size_t count) {
    if (count == 0u || out == nullptr) return;
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);
    if (impl.paused) {
        std::fill_n(out, count * kChannels, static_cast<std::int16_t>(0));
        return;
    }
    impl.retire(count, out, true);
    const float gain = impl.effective_gain_locked();
    if (gain <= 0.0f) {
        std::fill_n(out, count * kChannels, static_cast<std::int16_t>(0));
    } else if (gain < 1.0f) {
        for (std::size_t i = 0; i < count * kChannels; ++i) {
            const auto scaled = static_cast<std::int32_t>(std::lrint(static_cast<float>(out[i]) * gain));
            out[i] = saturate(scaled);
        }
    }
}

void AudioSink::mix(std::uint64_t &cursor, const std::int16_t *frames, std::size_t count, std::uint32_t left_volume,
    std::uint32_t right_volume) {
    if (count == 0u || frames == nullptr) return;
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);

    if (count > kRingFrames) {
        const std::size_t skipped = count - kRingFrames;
        frames += skipped * kChannels;
        cursor += skipped;
        count = kRingFrames;
    }

    if (cursor < impl.read_position + kPrebufferFrames / 4u) cursor = impl.read_position + kPrebufferFrames;

    const std::uint64_t end = cursor + count;
    if (end > impl.read_position + kRingFrames) {
        const auto excess = static_cast<std::size_t>(end - (impl.read_position + kRingFrames));
        impl.scratch.resize(excess * kChannels);
        impl.retire(excess, impl.scratch.data(), false);
    }

    const std::int32_t left_gain = static_cast<std::int32_t>(std::min<std::uint32_t>(left_volume, 0x8000u));
    const std::int32_t right_gain = static_cast<std::int32_t>(std::min<std::uint32_t>(right_volume, 0x8000u));
    for (std::size_t frame = 0; frame < count; ++frame) {
        const std::size_t slot = static_cast<std::size_t>((cursor + frame) % kRingFrames) * kChannels;
        const std::int32_t left = (static_cast<std::int32_t>(frames[frame * kChannels]) * left_gain) >> 15;
        const std::int32_t right = (static_cast<std::int32_t>(frames[frame * kChannels + 1u]) * right_gain) >> 15;
        impl.ring[slot] = saturate(impl.ring[slot] + left);
        impl.ring[slot + 1u] = saturate(impl.ring[slot + 1u] + right);
    }
    cursor += count;
    impl.write_end = std::max(impl.write_end, cursor);

    if (!impl.external_drainer && impl.write_end > impl.read_position + kPrebufferFrames) {
        const auto ready = static_cast<std::size_t>(impl.write_end - impl.read_position - kPrebufferFrames);
        impl.scratch.resize(ready * kChannels);
        impl.retire(ready, impl.scratch.data(), true);
    }
}

} // namespace pw::audio
