#pragma once

#include "graphics/graphics_backend.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <cstdint>
#include <string>

namespace pw {

class OpenGLESBackend final : public IGraphicsBackend {
public:
    OpenGLESBackend();
    ~OpenGLESBackend() override;

    GraphicsBackendType getBackendType() const override { return GraphicsBackendType::OpenGLES; }
    bool probeCapabilities(GpuCapabilities& outCaps) override;
    bool initialize(ANativeWindow* window, int32_t width, int32_t height) override;
    bool resize(int32_t width, int32_t height) override;
    bool renderTestFrame(
        double elapsedSeconds,
        const RenderConfig& config,
        FrameTelemetry& telemetry
    ) override;
    bool presentWaitingFrame(
        const RenderConfig& config,
        FrameTelemetry& telemetry
    ) override;
    bool presentRgbaFrame(
        const uint32_t* rgbaPixels,
        int32_t width,
        int32_t height,
        uint64_t frameSequence,
        const RenderConfig& config,
        FrameTelemetry& telemetry
    ) override;
    void shutdown() override;
    const GpuCapabilities& getCapabilities() const override { return capabilities_; }
    std::string getLastError() const override { return lastError_; }

private:
    bool createProgram();
    bool createBlitProgram();
    GLuint compileShader(GLenum type, const char* source);
    void populateCapsFromCurrentContext(GpuCapabilities& outCaps);

    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLConfig config_ = nullptr;

    GLuint program_ = 0;
    GLint posLoc_ = -1;
    GLint timeLoc_ = -1;
    GLint resLoc_ = -1;

    GLuint blitProgram_ = 0;
    GLint blitPosLoc_ = -1;
    GLint blitTexLoc_ = -1;
    GLuint fbTexture_ = 0;
    int32_t fbTexWidth_ = 0;
    int32_t fbTexHeight_ = 0;
    uint64_t lastUploadedSequence_ = 0;

    int32_t surfaceWidth_ = 0;
    int32_t surfaceHeight_ = 0;
    bool initialized_ = false;
    GpuCapabilities capabilities_{};
    std::string lastError_;
};

} // namespace pw
