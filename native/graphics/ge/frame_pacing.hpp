// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

// When frame interpolation presents, what each present shows, and how many
// presents a second the machine can afford. Independent of the renderer and
// of the clock, so it can be verified deterministically in unit tests.
namespace pw::gpu::pacing {

enum class FrameRate {
    Fps30,
    Fps45,
    Fps60,
    Fps90,
    Fps120,
    Display,
};

// Two vblanks of the PSP's 59.94 Hz display, in microseconds.
inline constexpr std::int64_t kGameFrameUs = 2 * 16'683;

// The rates the frame rate governor steps between, slowest first.
inline constexpr double kRates[] = {30.0, 45.0, 60.0, 90.0, 120.0};

[[nodiscard]] double requested_rate(FrameRate rate, double display_hz) noexcept;
[[nodiscard]] double presents_per_frame(double rate) noexcept;
[[nodiscard]] double plain_presents_per_frame(double rate) noexcept;

class PresentClock {
public:
    void set_presents_per_frame(double presents) noexcept;
    [[nodiscard]] double presents_per_frame() const noexcept { return per_frame_; }
    bool flip(std::int64_t time_us, std::int64_t now_us) noexcept;
    void reset() noexcept;

    [[nodiscard]] std::optional<std::int64_t> next_due() const noexcept;
    struct Present {
        std::int64_t time_us{};
        float t{};
        std::uint32_t skipped{};
    };
    [[nodiscard]] std::optional<Present> take(std::int64_t now_us) noexcept;
    [[nodiscard]] float blend_at(std::int64_t time_us) const noexcept;

    [[nodiscard]] std::int64_t frame_us() const noexcept { return frame_us_; }
    [[nodiscard]] std::int64_t delay_us() const noexcept;
    [[nodiscard]] std::int64_t work_us() const noexcept { return work_us_; }

    static constexpr std::int64_t kWorkMarginUs = 1000;
    static constexpr std::size_t kWorkWindowFrames = 60;
    static constexpr std::size_t kWorkRank = 8;

private:
    [[nodiscard]] std::int64_t moment(std::int64_t index) const noexcept;
    [[nodiscard]] std::int64_t due(std::int64_t index) const noexcept { return moment(index) + delay_us(); }

    double per_frame_{1.0};
    std::int64_t first_step_us_{kGameFrameUs};
    std::int64_t work_us_{kWorkMarginUs};
    std::vector<std::int64_t> work_window_;
    std::size_t work_cursor_{};
    std::int64_t frame_us_{kGameFrameUs};
    bool has_newer_{};
    bool has_older_{};
    std::int64_t newer_us_{};
    std::int64_t older_us_{};
    bool anchored_{};
    std::int64_t anchor_us_{};
    std::int64_t next_index_{};
};

// What one second of play measured, for the governor.
struct Second {
    double speed{1.0};
    double idle_ms{};
    double blend_ms{};
    double plain_ms{};
    double blend_work_ms{-1.0};
    double plain_work_ms{-1.0};
    double interpolation_ms{};
    std::uint32_t presents{};
    std::uint32_t skipped{};
    std::uint32_t blocked{};
};

class RateGovernor {
public:
    void set_requested(double rate);
    void restart();
    void set_automatic(bool automatic);
    [[nodiscard]] bool automatic() const noexcept { return automatic_; }
    [[nodiscard]] double rate() const noexcept;
    [[nodiscard]] double requested() const noexcept { return requested_; }
    bool update(const Second &second);
    [[nodiscard]] const char *reason() const noexcept { return reason_; }
    [[nodiscard]] static double cost_ms(double rate, const Second &second, bool work = false) noexcept;

    static constexpr double kSlowSpeed = 0.97;
    static constexpr double kFarBehindSpeed = 0.9;
    static constexpr double kSteadySpeed = 0.99;
    static constexpr double kFastSpeed = 1.03;
    static constexpr double kMinCostMs = 0.5;
    static constexpr double kMinIdleMs = 1.0;
    static constexpr double kMarginMs = 3.0;
    static constexpr int kSecondsBeforeUp = 3;
    static constexpr int kSecondsAfterDown = 10;
    static constexpr int kSettleSeconds = 2;
    static constexpr int kBlockSeconds = 30;
    static constexpr int kMaxBlockSeconds = 300;
    static constexpr double kMaxSkippedShare = 0.1;
    static constexpr int kLateWindow = 5;
    static constexpr int kLateSeconds = 4;

private:
    void step_to(std::size_t index, const char *why, bool late = false);

    double requested_{30.0};
    bool automatic_{true};
    std::vector<double> ladder_{30.0};
    std::size_t index_{};
    int slow_seconds_{};
    std::uint32_t late_seconds_{};
    bool trial_{};
    int spare_seconds_{};
    int wait_up_{};
    int settle_{};
    std::vector<int> blocked_;
    std::vector<int> block_length_;
    std::vector<bool> late_block_;
    std::vector<int> late_steps_;
    const char *reason_{""};
};

} // namespace pw::gpu::pacing
