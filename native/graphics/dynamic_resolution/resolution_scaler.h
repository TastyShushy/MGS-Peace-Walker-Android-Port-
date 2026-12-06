#pragma once

#include "core/engine_types.h"
#include <utility>

namespace pw {

struct ResolutionDimensions {
    int32_t width = 480;
    int32_t height = 272;
};

struct ResolutionSupportResult {
    bool supported = false;
    std::string reason;
};

ResolutionDimensions getBaseDimensionsForTier(ResolutionTier tier);

ResolutionSupportResult evaluateResolutionTierSupport(
    ResolutionTier tier,
    const GpuCapabilities& caps
);

ResolutionDimensions computeInternalDimensions(
    ResolutionTier tier,
    float scaleFactor,
    uint32_t maxTextureDimension2D
);

float updateDynamicResolutionScale(
    float currentScale,
    double measuredFrameTimeMs,
    double targetFrameTimeMs,
    float minScale = 0.50f,
    float maxScale = 1.00f
);

} // namespace pw
