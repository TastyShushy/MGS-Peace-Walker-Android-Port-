// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#include "platform/android_performance.hpp"

#include <cstdlib>

#if defined(__ANDROID__)
#include <cstddef>
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace pw::platform {
namespace {

#if defined(__ANDROID__)
struct AdpfApi {
    using GetManagerFn = void *(*)();
    using CreateSessionFn = void *(*)(void *, const std::int32_t *, std::size_t, std::int64_t);
    using UpdateTargetFn = int (*)(void *, std::int64_t);
    using ReportActualFn = int (*)(void *, std::int64_t);
    using CloseSessionFn = void (*)(void *);

    GetManagerFn get_manager{};
    CreateSessionFn create_session{};
    UpdateTargetFn update_target{};
    ReportActualFn report_actual{};
    CloseSessionFn close_session{};

    [[nodiscard]] bool ready() const noexcept {
        return get_manager && create_session && update_target && report_actual && close_session;
    }
};

const AdpfApi &adpf_api() {
    static const AdpfApi api = []() {
        AdpfApi loaded{};
        void *lib = dlopen("libandroid.so", RTLD_LAZY | RTLD_LOCAL);
        if (!lib) return loaded;
        loaded.get_manager = reinterpret_cast<AdpfApi::GetManagerFn>(dlsym(lib, "APerformanceHint_getManager"));
        loaded.create_session = reinterpret_cast<AdpfApi::CreateSessionFn>(dlsym(lib, "APerformanceHint_createSession"));
        loaded.update_target =
            reinterpret_cast<AdpfApi::UpdateTargetFn>(dlsym(lib, "APerformanceHint_updateTargetWorkDuration"));
        loaded.report_actual =
            reinterpret_cast<AdpfApi::ReportActualFn>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
        loaded.close_session = reinterpret_cast<AdpfApi::CloseSessionFn>(dlsym(lib, "APerformanceHint_closeSession"));
        return loaded;
    }();
    return api;
}
#endif

} // namespace

AndroidPerformanceSession::~AndroidPerformanceSession() {
    stop();
}

bool AndroidPerformanceSession::start(std::int64_t target_duration_ns) {
#if defined(__ANDROID__)
    stop();
    const char *disabled = std::getenv("PW_NO_PERFORMANCE_HINT");
    if (disabled != nullptr && disabled[0] != '\0' && disabled[0] != '0') return false;
    if (target_duration_ns <= 0) return false;

    const auto &api = adpf_api();
    if (!api.ready()) return false;
    void *manager = api.get_manager();
    if (!manager) return false;

    const std::int32_t tid = static_cast<std::int32_t>(gettid());
    session_ = api.create_session(manager, &tid, 1u, target_duration_ns);
    return session_ != nullptr;
#else
    (void)target_duration_ns;
    return false;
#endif
}

void AndroidPerformanceSession::update_target_work_duration(std::int64_t target_duration_ns) {
#if defined(__ANDROID__)
    if (!session_ || target_duration_ns <= 0) return;
    adpf_api().update_target(session_, target_duration_ns);
#else
    (void)target_duration_ns;
#endif
}

void AndroidPerformanceSession::report_actual_work_duration(std::int64_t actual_duration_ns) {
#if defined(__ANDROID__)
    if (!session_ || actual_duration_ns <= 0) return;
    adpf_api().report_actual(session_, actual_duration_ns);
#else
    (void)actual_duration_ns;
#endif
}

void AndroidPerformanceSession::stop() {
#if defined(__ANDROID__)
    if (!session_) return;
    adpf_api().close_session(session_);
    session_ = nullptr;
#endif
}

} // namespace pw::platform
