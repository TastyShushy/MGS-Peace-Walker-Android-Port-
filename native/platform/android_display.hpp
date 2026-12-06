// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

struct ANativeWindow;

namespace pw::platform {

// Hints the preferred refresh rate to SurfaceFlinger via ANativeWindow_setFrameRate
// (Android API 30+, resolved dynamically via dlopen("libandroid.so")).
// Pass 0.0f to clear the frame-rate hint. Returns true if the hint was applied.
bool request_android_display_frame_rate(ANativeWindow *window, float frame_rate_hz);

} // namespace pw::platform
