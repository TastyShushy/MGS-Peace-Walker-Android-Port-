#pragma once

#include "core/engine_types.h"
#include "core/pw_runtime_session.hpp"
#include "graphics/graphics_backend.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

struct ANativeWindow;

namespace pw {

class NativeEngine {
public:
    NativeEngine();
    ~NativeEngine();

    GpuCapabilities probeGpuCapabilities(bool allowVulkanProbe = true);
    bool attachSurface(
        ANativeWindow* window,
        int32_t width,
        int32_t height,
        GraphicsBackendType preferredBackend
    );
    void resizeSurface(int32_t width, int32_t height);
    void detachSurface();

    void updateRenderConfig(const RenderConfig& config);
    FrameTelemetry getTelemetrySnapshot() const;
    GpuCapabilities getLastCapabilities() const;

    bool startPeaceWalkerSession(
        int discFd,
        const std::string& discDisplayName,
        const std::string& discImagePath,
        const std::string& ebootElfPath,
        const std::string& memoryStickDir,
        const std::string& nidsCsvPath,
        const std::string& cacheDir
    );
    void stopPeaceWalkerSession();
    void setControllerInput(
        uint32_t buttons,
        uint8_t analogX,
        uint8_t analogY,
        uint8_t rightX,
        uint8_t rightY
    );
    void setRuntimePaused(bool paused);
    RuntimeSessionStatus getRuntimeStatus() const;

private:
    void renderLoop(
        ANativeWindow* window,
        int32_t initialWidth,
        int32_t initialHeight,
        GraphicsBackendType requestedBackend
    );
    void applySurfaceFrameRateHint(ANativeWindow* window, int32_t targetFps);

    mutable std::mutex stateMutex_;
    RenderConfig config_{};
    FrameTelemetry telemetry_{};
    GpuCapabilities capabilities_{};

    std::atomic<bool> running_{false};
    std::atomic<bool> resizePending_{false};
    std::atomic<int32_t> pendingWidth_{0};
    std::atomic<int32_t> pendingHeight_{0};
    std::thread renderThread_;

    PeaceWalkerRuntimeSession runtimeSession_;
};

} // namespace pw
