// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include <cstdint>

namespace pw::platform {

// Thin wrapper over Android Dynamic Performance Framework (ADPF)
// APerformanceHintManager (API 33+), resolved dynamically via dlopen("libandroid.so")
// so the binary runs cleanly on API 26+ devices.
class AndroidPerformanceSession {
public:
    AndroidPerformanceSession() = default;
    ~AndroidPerformanceSession();

    AndroidPerformanceSession(const AndroidPerformanceSession &) = delete;
    AndroidPerformanceSession &operator=(const AndroidPerformanceSession &) = delete;

    bool start(std::int64_t target_duration_ns);
    void update_target_work_duration(std::int64_t target_duration_ns);
    void report_actual_work_duration(std::int64_t actual_duration_ns);
    void stop();

    [[nodiscard]] bool active() const noexcept { return session_ != nullptr; }

private:
    void *session_{};
};

} // namespace pw::platform
