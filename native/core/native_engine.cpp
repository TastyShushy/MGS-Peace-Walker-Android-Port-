#include "core/native_engine.h"

#include "graphics/dynamic_resolution/resolution_scaler.h"
#include "graphics/opengles/gles_backend.h"
#include "graphics/vulkan/vulkan_backend.h"
#include "platform/android_display.hpp"
#include "platform/android_performance.hpp"

#include <android/log.h>
#include <android/native_window.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <numeric>
#include <vector>

#define PW_ENG_TAG "PW_Engine"
#define PW_ENG_LOGI(...) __android_log_print(ANDROID_LOG_INFO, PW_ENG_TAG, __VA_ARGS__)
#define PW_ENG_LOGW(...) __android_log_print(ANDROID_LOG_WARN, PW_ENG_TAG, __VA_ARGS__)

namespace pw {

namespace {
constexpr int64_t kDefaultAdpfTargetNs = 16'666'667LL;

int64_t targetDurationNsForFps(int32_t targetFps) {
    if (targetFps <= 0) {
        return kDefaultAdpfTargetNs;
    }
    return std::max<int64_t>(4'000'000LL, 1'000'000'000LL / static_cast<int64_t>(targetFps));
}
} // namespace

NativeEngine::NativeEngine() = default;

NativeEngine::~NativeEngine() {
    runtimeSession_.stop();
    detachSurface();
}

GpuCapabilities NativeEngine::probeGpuCapabilities(bool allowVulkanProbe) {
    GpuCapabilities caps{};

    bool vkOk = false;
    if (allowVulkanProbe) {
        VulkanBackend vkProbe;
        vkOk = vkProbe.probeCapabilities(caps);
    }

    OpenGLESBackend glProbe;
    glProbe.probeCapabilities(caps);

    if (!vkOk) {
        caps.vulkanSupported = false;
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        capabilities_ = caps;
    }
    return caps;
}

bool NativeEngine::attachSurface(
    ANativeWindow* window,
    int32_t width,
    int32_t height,
    GraphicsBackendType preferredBackend
) {
    detachSurface();
    if (!window) {
        return false;
    }

    ANativeWindow_acquire(window);
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        config_.preferredBackend = preferredBackend;
        telemetry_ = FrameTelemetry{};
        telemetry_.statusMessage = "Initializing graphics backend...";
    }

    running_.store(true);
    resizePending_.store(false);
    renderThread_ = std::thread(
        &NativeEngine::renderLoop,
        this,
        window,
        std::max(width, 1),
        std::max(height, 1),
        preferredBackend
    );
    return true;
}

void NativeEngine::resizeSurface(int32_t width, int32_t height) {
    if (width <= 0 || height <= 0) return;
    pendingWidth_.store(width);
    pendingHeight_.store(height);
    resizePending_.store(true);
}

void NativeEngine::detachSurface() {
    running_.store(false);
    if (renderThread_.joinable()) {
        renderThread_.join();
    }
    std::lock_guard<std::mutex> lock(stateMutex_);
    telemetry_.activeBackend = GraphicsBackendType::None;
    telemetry_.statusMessage = "Surface detached";
}

void NativeEngine::updateRenderConfig(const RenderConfig& config) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    config_ = config;
}

FrameTelemetry NativeEngine::getTelemetrySnapshot() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return telemetry_;
}

GpuCapabilities NativeEngine::getLastCapabilities() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return capabilities_;
}

bool NativeEngine::startPeaceWalkerSession(
    int discFd,
    const std::string& discDisplayName,
    const std::string& discImagePath,
    const std::string& ebootElfPath,
    const std::string& memoryStickDir,
    const std::string& nidsCsvPath,
    const std::string& cacheDir
) {
    return runtimeSession_.start(
        discFd,
        discDisplayName,
        discImagePath,
        ebootElfPath,
        memoryStickDir,
        nidsCsvPath,
        cacheDir
    );
}

void NativeEngine::stopPeaceWalkerSession() {
    runtimeSession_.stop();
}

void NativeEngine::setControllerInput(
    uint32_t buttons,
    uint8_t analogX,
    uint8_t analogY,
    uint8_t rightX,
    uint8_t rightY
) {
    runtimeSession_.setControllerInput(buttons, analogX, analogY, rightX, rightY);
}

void NativeEngine::setRuntimePaused(bool paused) {
    runtimeSession_.setPaused(paused);
}

RuntimeSessionStatus NativeEngine::getRuntimeStatus() const {
    return runtimeSession_.getStatus();
}

void NativeEngine::applySurfaceFrameRateHint(ANativeWindow* window, int32_t targetFps) {
    if (!window) return;
    const float rate = targetFps > 0 ? static_cast<float>(targetFps) : 0.0f;
    pw::platform::request_android_display_frame_rate(window, rate);
}

void NativeEngine::renderLoop(
    ANativeWindow* window,
    int32_t initialWidth,
    int32_t initialHeight,
    GraphicsBackendType requestedBackend
) {
    std::unique_ptr<IGraphicsBackend> backend;
    std::string initNote;

    bool skipAutoVulkan = false;
    if (requestedBackend == GraphicsBackendType::Auto) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (capabilities_.glesSupported && !capabilities_.vulkanSupported) {
            skipAutoVulkan = true;
        }
    }

    if ((requestedBackend == GraphicsBackendType::Auto && !skipAutoVulkan) ||
        requestedBackend == GraphicsBackendType::Vulkan) {
        auto vk = std::make_unique<VulkanBackend>();
        if (vk->initialize(window, initialWidth, initialHeight)) {
            backend = std::move(vk);
            initNote = "Vulkan active (FIFO swapchain)";
        } else {
            const std::string vkErr = vk->getLastError();
            PW_ENG_LOGW("Vulkan init failed (%s)", vkErr.c_str());
            if (requestedBackend == GraphicsBackendType::Auto) {
                auto gl = std::make_unique<OpenGLESBackend>();
                if (gl->initialize(window, initialWidth, initialHeight)) {
                    backend = std::move(gl);
                    initNote = "OpenGL ES fallback active (Vulkan reason: " + vkErr + ")";
                } else {
                    initNote = "Both Vulkan and OpenGL ES failed: " + gl->getLastError();
                }
            } else {
                initNote = "Forced Vulkan failed: " + vkErr;
            }
        }
    } else if (requestedBackend == GraphicsBackendType::OpenGLES || skipAutoVulkan) {
        auto gl = std::make_unique<OpenGLESBackend>();
        if (gl->initialize(window, initialWidth, initialHeight)) {
            backend = std::move(gl);
            initNote = skipAutoVulkan
                ? "OpenGL ES active (auto fallback — Vulkan hardware unavailable)"
                : "OpenGL ES active (user selected)";
        } else {
            initNote = "OpenGL ES init failed: " + gl->getLastError();
        }
    }

    if (!backend) {
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            telemetry_.activeBackend = GraphicsBackendType::None;
            telemetry_.statusMessage = initNote;
        }
        ANativeWindow_release(window);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        telemetry_.activeBackend = backend->getBackendType();
        telemetry_.statusMessage = initNote;
        // Merge backend-specific capability updates
        const auto& bCaps = backend->getCapabilities();
        if (bCaps.maxTextureDimension2D > capabilities_.maxTextureDimension2D) {
            capabilities_.maxTextureDimension2D = bCaps.maxTextureDimension2D;
        }
        if (bCaps.vulkanSupported) {
            capabilities_.vulkanSupported = true;
            capabilities_.vulkanApiMajor = bCaps.vulkanApiMajor;
            capabilities_.vulkanApiMinor = bCaps.vulkanApiMinor;
            capabilities_.vulkanApiPatch = bCaps.vulkanApiPatch;
            capabilities_.deviceName = bCaps.deviceName;
            capabilities_.vendor = bCaps.vendor;
            capabilities_.vendorId = bCaps.vendorId;
            capabilities_.driverInfo = bCaps.driverInfo;
        }
        if (bCaps.glesSupported) {
            capabilities_.glesSupported = true;
            capabilities_.glesMajor = bCaps.glesMajor;
            capabilities_.glesMinor = bCaps.glesMinor;
            capabilities_.glesVersionString = bCaps.glesVersionString;
            capabilities_.glesRendererString = bCaps.glesRendererString;
            capabilities_.glesVendorString = bCaps.glesVendorString;
        }
    }

    pw::platform::AndroidPerformanceSession perfSession;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        perfSession.start(targetDurationNsForFps(config_.targetFps));
    }

    using Clock = std::chrono::steady_clock;
    const auto startTime = Clock::now();
    auto lastFrameEnd = startTime;

    std::deque<double> frameWindowMs;
    constexpr size_t kWindowSize = 60;
    float dynamicScale = 1.0f;
    int32_t lastHintedFps = -1;
    uint64_t frameCounter = 0;
    uint64_t pspFramesPresented = 0;
    std::string lastRenderError;

    std::vector<uint32_t> guestRgbaBuffer;
    uint32_t guestWidth = 0;
    uint32_t guestHeight = 0;
    uint64_t guestSequence = 0;

    while (running_.load()) {
        if (resizePending_.exchange(false)) {
            backend->resize(pendingWidth_.load(), pendingHeight_.load());
        }

        RenderConfig localConfig;
        uint32_t maxTexDim = 4096;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            localConfig = config_;
            if (capabilities_.maxTextureDimension2D > 0) {
                maxTexDim = capabilities_.maxTextureDimension2D;
            }
        }

        if (localConfig.targetFps != lastHintedFps) {
            applySurfaceFrameRateHint(window, localConfig.targetFps);
            if (perfSession.active()) {
                perfSession.update_target_work_duration(targetDurationNsForFps(localConfig.targetFps));
            }
            lastHintedFps = localConfig.targetFps;
        }

        const auto frameStart = Clock::now();
        const double elapsedSec = std::chrono::duration<double>(frameStart - startTime).count();

        const bool runtimeActive = runtimeSession_.isActive();
        FrameTelemetry localTel{};
        localTel.activeBackend = backend->getBackendType();
        localTel.runtimeActive = runtimeActive;
        localTel.pspFramesPresented = pspFramesPresented;
        localTel.lastRenderError = lastRenderError;
        localTel.statusMessage = initNote;

        const float effectiveScale = localConfig.dynamicResolutionEnabled
            ? (localConfig.resolutionScale * dynamicScale)
            : localConfig.resolutionScale;

        const auto internalDims = computeInternalDimensions(
            localConfig.resolutionTier,
            effectiveScale,
            maxTexDim
        );
        localTel.internalWidth = internalDims.width;
        localTel.internalHeight = internalDims.height;
        localTel.currentDynamicScale = effectiveScale;

        bool loopFrameOk = false;
        if (runtimeActive) {
            if (runtimeSession_.copyLatestFramebuffer(guestRgbaBuffer, guestWidth, guestHeight, guestSequence) &&
                guestWidth > 0 && guestHeight > 0) {
                const bool presented = backend->presentRgbaFrame(
                    guestRgbaBuffer.data(),
                    static_cast<int32_t>(guestWidth),
                    static_cast<int32_t>(guestHeight),
                    guestSequence,
                    localConfig,
                    localTel
                );
                if (presented) {
                    ++pspFramesPresented;
                    lastRenderError.clear();
                    localTel.presentingGuestFrame = true;
                    localTel.pspFramesPresented = pspFramesPresented;
                    localTel.lastPresentedGuestSeq = guestSequence;
                    localTel.lastRenderError.clear();
                    localTel.internalWidth = static_cast<int32_t>(guestWidth);
                    localTel.internalHeight = static_cast<int32_t>(guestHeight);
                    localTel.statusMessage = initNote + " | Presenting PSP VRAM " +
                        std::to_string(guestWidth) + "x" + std::to_string(guestHeight) +
                        " (frame #" + std::to_string(guestSequence) + ")";
                    loopFrameOk = true;
                } else {
                    lastRenderError = backend->getLastError();
                    PW_ENG_LOGW("presentRgbaFrame failed: %s", lastRenderError.c_str());
                    localTel.presentingGuestFrame = false;
                    localTel.lastRenderError = lastRenderError;
                    localTel.textureUploadStatus = "Upload/present failed: " + lastRenderError;
                    localTel.statusMessage = initNote + " | PSP framebuffer present error";
                    // Never fall back to the test grid while Peace Walker runtime is active.
                    loopFrameOk = backend->presentWaitingFrame(localConfig, localTel);
                }
            } else {
                // Runtime is active, waiting for the first real PSP framebuffer from sceDisplaySetFrameBuf / GE.
                localTel.presentingGuestFrame = false;
                localTel.internalWidth = 0;
                localTel.internalHeight = 0;
                localTel.textureUploadStatus = "Waiting for first PSP framebuffer (sceDisplaySetFrameBuf / GE)";
                localTel.statusMessage = initNote + " | Peace Walker runtime active — awaiting PSP framebuffer";
                loopFrameOk = backend->presentWaitingFrame(localConfig, localTel);
                if (!loopFrameOk) {
                    lastRenderError = backend->getLastError();
                    localTel.lastRenderError = lastRenderError;
                }
            }
        } else {
            localTel.presentingGuestFrame = false;
            localTel.textureUploadStatus = "Idle (runtime stopped — test pattern active)";
            loopFrameOk = backend->renderTestFrame(elapsedSec, localConfig, localTel);
            if (!loopFrameOk) {
                lastRenderError = backend->getLastError();
                PW_ENG_LOGW("renderTestFrame returned false: %s", lastRenderError.c_str());
            }
        }

        if (!loopFrameOk) {
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                telemetry_ = localTel;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }

        const auto workDone = Clock::now();
        if (perfSession.active()) {
            const int64_t actualNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                workDone - frameStart
            ).count();
            perfSession.report_actual_work_duration(std::max<int64_t>(1, actualNs));
        }

        // Software frame pacing when targetFps > 0 (complements FIFO/EGL swap interval)
        if (localConfig.targetFps > 0) {
            const double targetMs = 1000.0 / static_cast<double>(localConfig.targetFps);
            const double workMs = std::chrono::duration<double, std::milli>(workDone - frameStart).count();
            if (workMs < targetMs - 0.8) {
                const auto sleepMicros = static_cast<int64_t>((targetMs - workMs - 0.4) * 1000.0);
                if (sleepMicros > 0) {
                    std::this_thread::sleep_for(std::chrono::microseconds(sleepMicros));
                }
            }
            const std::string adpfTag = perfSession.active() ? " + ADPF" : "";
            localTel.framePacingMode = (backend->getBackendType() == GraphicsBackendType::Vulkan)
                ? "Vulkan FIFO + SteadyClock" + adpfTag + " (" + std::to_string(localConfig.targetFps) + " FPS)"
                : "EGL SwapInterval + SteadyClock" + adpfTag + " (" + std::to_string(localConfig.targetFps) + " FPS)";
        } else {
            localTel.framePacingMode = perfSession.active()
                ? "Unlocked Experimental + ADPF (Swapchain-bound)"
                : "Unlocked Experimental (Swapchain-bound)";
        }

        const auto frameEnd = Clock::now();
        const double frameDeltaMs = std::max(
            0.1,
            std::chrono::duration<double, std::milli>(frameEnd - lastFrameEnd).count()
        );
        lastFrameEnd = frameEnd;
        ++frameCounter;

        frameWindowMs.push_back(frameDeltaMs);
        if (frameWindowMs.size() > kWindowSize) {
            frameWindowMs.pop_front();
        }

        const double avgMs = std::accumulate(frameWindowMs.begin(), frameWindowMs.end(), 0.0) /
                             static_cast<double>(frameWindowMs.size());
        const auto [minIt, maxIt] = std::minmax_element(frameWindowMs.begin(), frameWindowMs.end());

        if (localConfig.dynamicResolutionEnabled && localConfig.targetFps > 0) {
            const double targetMs = 1000.0 / static_cast<double>(localConfig.targetFps);
            dynamicScale = updateDynamicResolutionScale(dynamicScale, frameDeltaMs, targetMs);
        } else {
            dynamicScale = 1.0f;
        }

        localTel.lastFrameTimeMs = frameDeltaMs;
        localTel.currentFps = 1000.0 / frameDeltaMs;
        localTel.averageFps = 1000.0 / std::max(0.1, avgMs);
        localTel.minFrameTimeMs = *minIt;
        localTel.maxFrameTimeMs = *maxIt;
        localTel.totalFrames = frameCounter;

        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            telemetry_ = localTel;
        }
    }

    perfSession.stop();
    backend->shutdown();
    ANativeWindow_release(window);
    PW_ENG_LOGI("Render loop exited cleanly after %llu frames", static_cast<unsigned long long>(frameCounter));
}

} // namespace pw
