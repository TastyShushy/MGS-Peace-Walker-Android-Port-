#pragma once

#include "core/engine_types.h"
#include <string>

struct ANativeWindow;

namespace pw {

class IGraphicsBackend {
public:
    virtual ~IGraphicsBackend() = default;

    virtual GraphicsBackendType getBackendType() const = 0;
    virtual bool probeCapabilities(GpuCapabilities& outCaps) = 0;
    virtual bool initialize(ANativeWindow* window, int32_t width, int32_t height) = 0;
    virtual bool resize(int32_t width, int32_t height) = 0;
    virtual bool renderTestFrame(
        double elapsedSeconds,
        const RenderConfig& config,
        FrameTelemetry& telemetry
    ) = 0;
    virtual bool presentWaitingFrame(
        const RenderConfig& config,
        FrameTelemetry& telemetry
    ) = 0;
    virtual bool presentRgbaFrame(
        const uint32_t* rgbaPixels,
        int32_t width,
        int32_t height,
        uint64_t frameSequence,
        const RenderConfig& config,
        FrameTelemetry& telemetry
    ) {
        (void)rgbaPixels;
        (void)width;
        (void)height;
        (void)frameSequence;
        (void)config;
        (void)telemetry;
        return false;
    }
    virtual void shutdown() = 0;
    virtual const GpuCapabilities& getCapabilities() const = 0;
    virtual std::string getLastError() const = 0;
};

} // namespace pw
