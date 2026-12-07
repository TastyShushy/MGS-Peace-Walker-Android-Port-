#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pw {

enum class GraphicsBackendType : int32_t {
    Auto = 0,
    Vulkan = 1,
    OpenGLES = 2,
    None = 3
};

enum class GpuVendor : int32_t {
    Unknown = 0,
    QualcommAdreno = 1,
    ArmMali = 2,
    SamsungXclipse = 3,
    ImaginationPowerVR = 4,
    NvidiaTegra = 5,
    Intel = 6,
    GoogleSwiftShader = 7
};

enum class ResolutionTier : int32_t {
    PspNative = 0, // 480x272
    R480p = 1,     // 854x480
    R720p = 2,     // 1280x720
    R900p = 3,     // 1600x900
    R1080p = 4,    // 1920x1080
    R1440p = 5,    // 2560x1440
    R4K = 6        // 3840x2160
};

enum class PerformanceProfile : int32_t {
    Battery = 0,
    Balanced = 1,
    High = 2,
    Ultra = 3,
    Custom = 4
};

struct GpuCapabilities {
    GpuVendor vendor = GpuVendor::Unknown;
    uint32_t vendorId = 0;
    uint32_t deviceId = 0;
    std::string deviceName = "Unknown GPU";
    std::string driverInfo = "Unknown";

    bool vulkanSupported = false;
    uint32_t vulkanApiMajor = 0;
    uint32_t vulkanApiMinor = 0;
    uint32_t vulkanApiPatch = 0;
    std::vector<std::string> vulkanExtensions;

    bool glesSupported = false;
    uint32_t glesMajor = 0;
    uint32_t glesMinor = 0;
    std::string glesVersionString = "Unavailable";
    std::string glesVendorString = "Unavailable";
    std::string glesRendererString = "Unavailable";

    uint32_t maxTextureDimension2D = 0;
    uint64_t estimatedMemoryBudgetMb = 0;
    bool supportsAnisotropy = false;
    bool supportsAstc = false;
    bool supportsEtc2 = false;
    bool isSoftwareRenderer = false;
};

struct RenderConfig {
    GraphicsBackendType preferredBackend = GraphicsBackendType::Auto;
    ResolutionTier resolutionTier = ResolutionTier::R720p;
    float resolutionScale = 1.0f;
    int32_t targetFps = 60; // 0 = Unlocked experimental
    bool dynamicResolutionEnabled = false;
    int32_t anisotropicLevel = 1;
};

struct FrameTelemetry {
    GraphicsBackendType activeBackend = GraphicsBackendType::None;
    double currentFps = 0.0;
    double averageFps = 0.0;
    double lastFrameTimeMs = 0.0;
    double minFrameTimeMs = 0.0;
    double maxFrameTimeMs = 0.0;
    uint64_t totalFrames = 0;
    uint64_t pspFramesPresented = 0;
    uint64_t lastPresentedGuestSeq = 0;
    bool presentingGuestFrame = false;
    bool runtimeActive = false;
    int32_t internalWidth = 0;
    int32_t internalHeight = 0;
    int32_t outputWidth = 0;
    int32_t outputHeight = 0;
    float currentDynamicScale = 1.0f;
    bool gpuTimingAvailable = false;
    std::string framePacingMode = "Uninitialized";
    std::string textureUploadStatus = "Not uploaded";
    std::string lastRenderError;
    std::string statusMessage = "Idle";
};

GpuVendor classifyGpuVendor(uint32_t pciVendorId, const std::string& rendererName);
const char* gpuVendorToString(GpuVendor vendor);
const char* backendTypeToString(GraphicsBackendType type);
const char* resolutionTierToString(ResolutionTier tier);

} // namespace pw
