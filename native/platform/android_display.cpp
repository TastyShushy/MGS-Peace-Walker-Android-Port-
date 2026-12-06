// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#include "platform/android_display.hpp"

#include <cstdlib>

#if defined(__ANDROID__)
#include <android/native_window.h>
#include <cstdint>
#include <dlfcn.h>
#endif

namespace pw::platform {

bool request_android_display_frame_rate(ANativeWindow *window, float frame_rate_hz) {
#if defined(__ANDROID__)
    const char *disabled = std::getenv("PW_NO_DISPLAY_RATE_REQUEST");
    if (disabled != nullptr && disabled[0] != '\0' && disabled[0] != '0') return false;
    if (window == nullptr) return false;

    using SetFrameRateFn = std::int32_t (*)(ANativeWindow *, float, std::int8_t);
    static SetFrameRateFn set_frame_rate = []() -> SetFrameRateFn {
        void *lib = dlopen("libandroid.so", RTLD_LAZY | RTLD_LOCAL);
        if (!lib) return nullptr;
        return reinterpret_cast<SetFrameRateFn>(dlsym(lib, "ANativeWindow_setFrameRate"));
    }();
    if (!set_frame_rate) return false;

    // ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT = 0.
    return set_frame_rate(window, frame_rate_hz, 0) == 0;
#else
    (void)window;
    (void)frame_rate_hz;
    return false;
#endif
}

} // namespace pw::platform
