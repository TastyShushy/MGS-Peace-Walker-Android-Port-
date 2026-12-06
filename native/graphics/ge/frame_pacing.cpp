// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#include "graphics/ge/frame_pacing.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <functional>

namespace pw::gpu::pacing {
namespace {

constexpr std::int64_t kRealignUs = 2000;
constexpr std::int64_t kGapFrames = 10;

} // namespace

double requested_rate(FrameRate rate, double display_hz) noexcept {
    switch (rate) {
    case FrameRate::Fps30:
        return 30.0;
    case FrameRate::Fps45:
        return 45.0;
    case FrameRate::Fps60:
        return 60.0;
    case FrameRate::Fps90:
        return 90.0;
    case FrameRate::Fps120:
        return 120.0;
    case FrameRate::Display:
        return std::isfinite(display_hz) && display_hz >= 1.0 ? std::max(30.0, display_hz) : 60.0;
    }
    return 30.0;
}

double presents_per_frame(double rate) noexcept {
    const double presents = rate / 30.0;
    const double whole = std::round(presents);
    return std::fabs(presents - whole) < 0.03 ? whole : presents;
}

double plain_presents_per_frame(double rate) noexcept {
    const double presents = presents_per_frame(rate);
    if (presents <= 1.0) return 1.0;
    for (int q = 1; q <= 10; ++q) {
        const double over_q = presents * q;
        if (std::fabs(over_q - std::round(over_q)) < 1e-3) return 1.0 / q;
    }
    return 0.0;
}

void PresentClock::set_presents_per_frame(double presents) noexcept {
    if (presents == per_frame_) return;
    per_frame_ = presents;
    first_step_us_ = frame_us_;
    if (presents > 1.0) {
        const double step = static_cast<double>(frame_us_) / presents;
        for (int index = 1; index <= 64; ++index) {
            const auto offset = static_cast<std::int64_t>(std::llround(index * step)) % frame_us_;
            if (offset > 0) first_step_us_ = std::min(first_step_us_, offset);
        }
    }
    anchored_ = false;
    if (has_newer_) {
        anchored_ = true;
        anchor_us_ = newer_us_;
        next_index_ = 0;
    }
}

void PresentClock::reset() noexcept {
    has_newer_ = has_older_ = anchored_ = false;
    next_index_ = 0;
}

std::int64_t PresentClock::delay_us() const noexcept {
    return frame_us_ - first_step_us_ + work_us_;
}

bool PresentClock::flip(std::int64_t time_us, std::int64_t now_us) noexcept {
    const bool started_over = has_newer_ && (time_us <= newer_us_ || time_us - newer_us_ > kGapFrames * frame_us_);
    if (started_over) reset();
    const std::int64_t work = std::clamp<std::int64_t>(now_us - time_us, 0, frame_us_) + kWorkMarginUs;
    if (work_window_.size() < kWorkWindowFrames) {
        work_window_.push_back(work);
    } else {
        work_window_[work_cursor_] = work;
        work_cursor_ = (work_cursor_ + 1u) % kWorkWindowFrames;
    }
    std::array<std::int64_t, kWorkWindowFrames> sorted{};
    std::copy(work_window_.begin(), work_window_.end(), sorted.begin());
    const std::size_t count = work_window_.size();
    const std::size_t rank = std::min(count - 1u, count * kWorkRank / kWorkWindowFrames);
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(rank),
        sorted.begin() + static_cast<std::ptrdiff_t>(count), std::greater<>{});
    work_us_ = sorted[rank];
    if (has_newer_) {
        older_us_ = newer_us_;
        has_older_ = true;
    }
    newer_us_ = time_us;
    has_newer_ = true;
    if (anchored_) {
        const std::int64_t offset = ((time_us - anchor_us_) % frame_us_ + frame_us_) % frame_us_;
        if (std::min(offset, frame_us_ - offset) <= kRealignUs) return started_over;
    }
    anchored_ = true;
    anchor_us_ = time_us;
    next_index_ = 0;
    return started_over;
}

std::int64_t PresentClock::moment(std::int64_t index) const noexcept {
    return anchor_us_ + std::llround(static_cast<double>(index) * static_cast<double>(frame_us_) / per_frame_);
}

std::optional<std::int64_t> PresentClock::next_due() const noexcept {
    if (!has_newer_ || per_frame_ <= 1.0) return std::nullopt;
    return due(next_index_);
}

float PresentClock::blend_at(std::int64_t time_us) const noexcept {
    if (!has_older_ || newer_us_ <= older_us_) return 1.0f;
    const double t = static_cast<double>(time_us - older_us_) / static_cast<double>(newer_us_ - older_us_);
    return static_cast<float>(std::clamp(t, 0.0, 1.0));
}

std::optional<PresentClock::Present> PresentClock::take(std::int64_t now_us) noexcept {
    if (!has_newer_ || per_frame_ <= 1.0 || due(next_index_) > now_us) return std::nullopt;
    const double step = static_cast<double>(frame_us_) / per_frame_;
    std::int64_t index =
        next_index_ + static_cast<std::int64_t>(std::floor(static_cast<double>(now_us - due(next_index_)) / step));
    while (due(index + 1) <= now_us) ++index;
    while (index > next_index_ && due(index) > now_us) --index;
    Present present{};
    present.time_us = moment(index);
    present.t = blend_at(present.time_us);
    present.skipped = static_cast<std::uint32_t>(index - next_index_);
    next_index_ = index + 1;
    return present;
}

void RateGovernor::set_requested(double rate) {
    requested_ = std::max(rate, 30.0);
    ladder_.clear();
    for (const double known : kRates)
        if (known < requested_ - 0.5) ladder_.push_back(known);
    ladder_.push_back(requested_);
    index_ = ladder_.size() - 1u;
    blocked_.assign(ladder_.size(), 0);
    block_length_.assign(ladder_.size(), kBlockSeconds);
    late_block_.assign(ladder_.size(), false);
    late_steps_.assign(ladder_.size(), 0);
    slow_seconds_ = spare_seconds_ = wait_up_ = settle_ = 0;
    late_seconds_ = 0u;
    trial_ = false;
    reason_ = "";
}

void RateGovernor::restart() {
    bool forgiven = false;
    for (std::size_t index = 0; index < late_block_.size(); ++index) {
        if (late_block_[index] && late_steps_[index] <= 1) {
            blocked_[index] = 0;
            forgiven = true;
        }
        late_block_[index] = false;
    }
    if (forgiven) {
        wait_up_ = 0;
        trial_ = true;
    }
    spare_seconds_ = 0;
    late_seconds_ = 0u;
    settle_ = kSettleSeconds;
}

void RateGovernor::set_automatic(bool automatic) {
    if (automatic_ == automatic) return;
    automatic_ = automatic;
    set_requested(requested_);
}

double RateGovernor::rate() const noexcept {
    return ladder_[index_];
}

double RateGovernor::cost_ms(double rate, const Second &second, bool work) noexcept {
    const double presents = presents_per_frame(rate);
    if (presents <= 1.0) return 0.0;
    const double plain = plain_presents_per_frame(rate);
    const double blend = work && second.blend_work_ms >= 0.0 ? second.blend_work_ms : second.blend_ms;
    const double one = work && second.plain_work_ms >= 0.0 ? second.plain_work_ms : second.plain_ms;
    return (presents - plain) * blend + plain * one;
}

void RateGovernor::step_to(std::size_t index, const char *why, bool late) {
    if (index < index_) {
        blocked_[index_] = block_length_[index_];
        block_length_[index_] = std::min(block_length_[index_] * 2, kMaxBlockSeconds);
        late_block_[index_] = late;
        if (late) ++late_steps_[index_];
        wait_up_ = kSecondsAfterDown;
    } else if (index > index_) {
        late_block_[index] = false;
    }
    index_ = index;
    slow_seconds_ = spare_seconds_ = 0;
    late_seconds_ = 0u;
    settle_ = kSettleSeconds;
    trial_ = false;
    reason_ = why;
}

bool RateGovernor::update(const Second &second) {
    for (int &seconds : blocked_) seconds = std::max(0, seconds - 1);
    wait_up_ = std::max(0, wait_up_ - 1);
    const bool settling = settle_ > 0;
    settle_ = std::max(0, settle_ - 1);
    if (!automatic_ || (index_ == 0u && ladder_.size() == 1u)) return false;
    const double current_cost = cost_ms(rate(), second);

    const bool slow = second.speed < kSlowSpeed;
    const bool no_spare = second.idle_ms < kMinIdleMs;
    const double missing_ms = std::max(0.0, 1.0 - second.speed) * static_cast<double>(kGameFrameUs) / 1000.0 +
        std::max(0.0, kMinIdleMs - second.idle_ms);
    if (index_ > 0u && (slow || no_spare) && second.interpolation_ms >= std::max(kMinCostMs, 0.5 * missing_ms) &&
        second.idle_ms < second.interpolation_ms) {
        if (++slow_seconds_ >= 2) {
            std::size_t index = index_ - 1u;
            if (second.speed < kFarBehindSpeed)
                while (index > 0u && cost_ms(ladder_[index], second) > current_cost - missing_ms - kMarginMs) --index;
            step_to(index, slow ? "the game fell behind real time" : "the game had no time to spare");
            return true;
        }
    } else {
        slow_seconds_ = 0;
    }

    const std::uint32_t due = second.presents + second.skipped + second.blocked;
    const bool steady = second.speed >= kSlowSpeed && second.speed <= kFastSpeed;
    const bool late = index_ > 0u && steady && !settling && due != 0u &&
        static_cast<double>(second.skipped + second.blocked) > kMaxSkippedShare * due;
    late_seconds_ = ((late_seconds_ << 1u) | (late ? 1u : 0u)) & ((1u << kLateWindow) - 1u);
    if (std::popcount(late_seconds_) >= kLateSeconds) {
        const bool display = second.blocked > second.skipped;
        step_to(index_ - 1u, display ? "the display had no image free" : "presents were late", !display);
        return true;
    }

    std::size_t faster = index_;
    if (wait_up_ == 0 && second.speed >= kSteadySpeed) {
        const double current = cost_ms(rate(), second, trial_);
        for (std::size_t index = index_ + 1u; index < ladder_.size(); ++index) {
            if (blocked_[index] != 0) break;
            if (second.idle_ms < cost_ms(ladder_[index], second, trial_) - current + kMarginMs) break;
            faster = index;
        }
    }
    if (faster != index_) {
        if (++spare_seconds_ >= kSecondsBeforeUp) {
            step_to(faster, "there was time to spare");
            return true;
        }
    } else {
        spare_seconds_ = 0;
    }
    return false;
}

} // namespace pw::gpu::pacing
