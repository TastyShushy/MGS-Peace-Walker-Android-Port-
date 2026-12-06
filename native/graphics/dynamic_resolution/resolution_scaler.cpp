#include "graphics/dynamic_resolution/resolution_scaler.h"

#include <algorithm>
#include <cmath>

namespace pw {

ResolutionDimensions getBaseDimensionsForTier(ResolutionTier tier) {
    switch (tier) {
        case ResolutionTier::PspNative:
            return {480, 272};
        case ResolutionTier::R480p:
            return {854, 480};
        case ResolutionTier::R720p:
            return {1280, 720};
        case ResolutionTier::R900p:
            return {1600, 900};
        case ResolutionTier::R1080p:
            return {1920, 1080};
        case ResolutionTier::R1440p:
            return {2560, 1440};
        case ResolutionTier::R4K:
            return {3840, 2160};
        default:
            return {1280, 720};
    }
}

ResolutionSupportResult evaluateResolutionTierSupport(
    ResolutionTier tier,
    const GpuCapabilities& caps
) {
    const auto dims = getBaseDimensionsForTier(tier);
    const uint32_t requiredMaxDim = static_cast<uint32_t>(std::max(dims.width, dims.height));

    if (caps.maxTextureDimension2D > 0 && caps.maxTextureDimension2D < requiredMaxDim) {
        return {false, "Exceeds GPU max 2D texture dimension"};
    }

    // Estimate memory needed for triple-buffered RGBA16F/RGBA8 + depth/stencil + shadow targets
    uint64_t requiredMemoryMb = 128;
    switch (tier) {
        case ResolutionTier::PspNative:
        case ResolutionTier::R480p:
            requiredMemoryMb = 128;
            break;
        case ResolutionTier::R720p:
            requiredMemoryMb = 256;
            break;
        case ResolutionTier::R900p:
            requiredMemoryMb = 384;
            break;
        case ResolutionTier::R1080p:
            requiredMemoryMb = 512;
            break;
        case ResolutionTier::R1440p:
            requiredMemoryMb = 1024;
            break;
        case ResolutionTier::R4K:
            requiredMemoryMb = 1536;
            break;
    }

    if (caps.isSoftwareRenderer && tier > ResolutionTier::R720p) {
        return {false, "Disabled above 720p on software renderer"};
    }

    if (caps.estimatedMemoryBudgetMb > 0 && caps.estimatedMemoryBudgetMb < requiredMemoryMb) {
        return {false, "Insufficient GPU memory budget for tier"};
    }

    if (!caps.vulkanSupported && caps.glesMajor < 3 && tier >= ResolutionTier::R1440p) {
        return {false, "Requires Vulkan or OpenGL ES 3.0+ for 1440p/4K"};
    }

    return {true, "Supported by detected GPU capabilities"};
}

ResolutionDimensions computeInternalDimensions(
    ResolutionTier tier,
    float scaleFactor,
    uint32_t maxTextureDimension2D
) {
    const auto base = getBaseDimensionsForTier(tier);
    const float clampedScale = std::clamp(scaleFactor, 0.50f, 2.00f);

    int32_t w = static_cast<int32_t>(std::round(static_cast<float>(base.width) * clampedScale));
    int32_t h = static_cast<int32_t>(std::round(static_cast<float>(base.height) * clampedScale));

    // Align to 16-pixel macroblocks for mobile tile-based GPUs (Adreno/Mali/PowerVR)
    w = std::max(256, (w + 8) & ~15);
    h = std::max(144, (h + 8) & ~15);

    if (maxTextureDimension2D >= 512) {
        const int32_t maxDim = static_cast<int32_t>(maxTextureDimension2D);
        w = std::min(w, maxDim);
        h = std::min(h, maxDim);
    }

    return {w, h};
}

float updateDynamicResolutionScale(
    float currentScale,
    double measuredFrameTimeMs,
    double targetFrameTimeMs,
    float minScale,
    float maxScale
) {
    if (targetFrameTimeMs <= 0.0 || measuredFrameTimeMs <= 0.0) {
        return std::clamp(currentScale, minScale, maxScale);
    }

    const double ratio = measuredFrameTimeMs / targetFrameTimeMs;
    float nextScale = currentScale;

    if (ratio > 1.08) {
        // Frame exceeded budget: step down quickly to protect frame pacing
        nextScale -= 0.05f;
    } else if (ratio < 0.80) {
        // Ample GPU headroom: recover resolution gradually to avoid oscillation
        nextScale += 0.02f;
    }

    return std::clamp(nextScale, minScale, maxScale);
}

} // namespace pw
