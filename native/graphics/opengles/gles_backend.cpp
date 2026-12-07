#include "graphics/opengles/gles_backend.h"

#include <android/log.h>
#include <android/native_window.h>

#include <algorithm>
#include <cstring>
#include <string>

#define PW_GL_TAG "PW_GLES"
#define PW_GL_LOGI(...) __android_log_print(ANDROID_LOG_INFO, PW_GL_TAG, __VA_ARGS__)
#define PW_GL_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, PW_GL_TAG, __VA_ARGS__)

namespace pw {

namespace {

constexpr const char* kVertexShaderSrc = R"(
attribute vec2 aPos;
varying vec2 vUv;
void main() {
    vUv = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// GLSL ES 1.00 fragment shader compatible with both OpenGL ES 2.0 and 3.0+
constexpr const char* kFragmentShaderSrc = R"(
precision mediump float;
varying vec2 vUv;
uniform float uTime;
uniform vec2 uResolution;

void main() {
    vec2 aspect = vec2(uResolution.x / max(uResolution.y, 1.0), 1.0);
    vec2 p = (vUv - 0.5) * aspect;

    // Deep olive-charcoal tactical canvas
    vec3 col = vec3(0.055, 0.072, 0.062);

    // Precision tactical grid
    vec2 grid = abs(fract(vUv * vec2(12.0, 6.0) - 0.5) - 0.5) / vec2(0.03, 0.03);
    float line = min(grid.x, grid.y);
    float gridMask = 1.0 - smoothstep(0.0, 1.2, line);
    col += vec3(0.07, 0.11, 0.09) * gridMask;

    // Radar sweep line
    float sweepPos = fract(uTime * 0.28);
    float sweepDist = abs(vUv.y - sweepPos);
    float sweepGlow = exp(-sweepDist * 45.0);
    col += vec3(0.91, 0.66, 0.22) * sweepGlow * 0.85;

    // Rotating tactical compass ring & crosshair
    float dist = length(p);
    float ring = smoothstep(0.008, 0.002, abs(dist - 0.26));
    float innerRing = smoothstep(0.006, 0.001, abs(dist - 0.10));

    float a = uTime * 1.1;
    mat2 rot = mat2(cos(a), -sin(a), sin(a), cos(a));
    vec2 rp = rot * p;
    float crossX = smoothstep(0.006, 0.001, abs(rp.y)) * step(abs(rp.x), 0.30);
    float crossY = smoothstep(0.006, 0.001, abs(rp.x)) * step(abs(rp.y), 0.30);

    col += vec3(0.29, 0.87, 0.50) * (ring * 0.85 + innerRing * 0.55);
    col += vec3(0.91, 0.66, 0.22) * clamp(crossX + crossY, 0.0, 1.0) * 0.75;

    gl_FragColor = vec4(col, 1.0);
}
)";

constexpr const char* kBlitVertexShaderSrc = R"(
attribute vec2 aPos;
varying vec2 vUv;
void main() {
    vUv = vec2(aPos.x * 0.5 + 0.5, 0.5 - aPos.y * 0.5);
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

constexpr const char* kBlitFragmentShaderSrc = R"(
precision mediump float;
varying vec2 vUv;
uniform sampler2D uTex;
void main() {
    gl_FragColor = vec4(texture2D(uTex, vUv).rgb, 1.0);
}
)";

const char* safeGlString(GLenum name) {
    const GLubyte* s = glGetString(name);
    return s ? reinterpret_cast<const char*>(s) : "Unavailable";
}

} // namespace

OpenGLESBackend::OpenGLESBackend() = default;

OpenGLESBackend::~OpenGLESBackend() {
    shutdown();
}

void OpenGLESBackend::populateCapsFromCurrentContext(GpuCapabilities& outCaps) {
    outCaps.glesSupported = true;
    outCaps.glesVendorString = safeGlString(GL_VENDOR);
    outCaps.glesRendererString = safeGlString(GL_RENDERER);
    outCaps.glesVersionString = safeGlString(GL_VERSION);

    if (outCaps.deviceName == "Unknown GPU" || outCaps.deviceName.empty()) {
        outCaps.deviceName = outCaps.glesRendererString;
        outCaps.vendor = classifyGpuVendor(0, outCaps.glesRendererString);
        outCaps.isSoftwareRenderer = (outCaps.vendor == GpuVendor::GoogleSwiftShader);
    }

    if (outCaps.glesVersionString.find("ES 3.") != std::string::npos) {
        outCaps.glesMajor = 3;
        if (outCaps.glesVersionString.find("ES 3.2") != std::string::npos) outCaps.glesMinor = 2;
        else if (outCaps.glesVersionString.find("ES 3.1") != std::string::npos) outCaps.glesMinor = 1;
        else outCaps.glesMinor = 0;
    } else {
        outCaps.glesMajor = 2;
        outCaps.glesMinor = 0;
    }

    GLint maxTex = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    if (maxTex > 0 && outCaps.maxTextureDimension2D == 0) {
        outCaps.maxTextureDimension2D = static_cast<uint32_t>(maxTex);
    }

    const std::string extStr = safeGlString(GL_EXTENSIONS);
    if (extStr.find("GL_EXT_texture_filter_anisotropic") != std::string::npos) {
        outCaps.supportsAnisotropy = true;
    }
    if (extStr.find("texture_compression_astc") != std::string::npos) {
        outCaps.supportsAstc = true;
    }
    if (outCaps.glesMajor >= 3 || extStr.find("ETC2") != std::string::npos) {
        outCaps.supportsEtc2 = true;
    }
}

bool OpenGLESBackend::probeCapabilities(GpuCapabilities& outCaps) {
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY) {
        outCaps.glesSupported = false;
        lastError_ = "eglGetDisplay returned EGL_NO_DISPLAY";
        return false;
    }
    if (!eglInitialize(dpy, nullptr, nullptr)) {
        outCaps.glesSupported = false;
        lastError_ = "eglInitialize failed during GLES probe";
        return false;
    }

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg = nullptr;
    EGLint numConfigs = 0;
    if (!eglChooseConfig(dpy, configAttribs, &cfg, 1, &numConfigs) || numConfigs < 1) {
        eglReleaseThread();
        outCaps.glesSupported = false;
        return false;
    }

    const EGLint pbufAttribs[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    EGLSurface pbuf = eglCreatePbufferSurface(dpy, cfg, pbufAttribs);
    const EGLint ctxAttribs3[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint ctxAttribs2[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttribs3);
    if (ctx == EGL_NO_CONTEXT) {
        ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttribs2);
    }

    bool ok = false;
    if (pbuf != EGL_NO_SURFACE && ctx != EGL_NO_CONTEXT) {
        if (eglMakeCurrent(dpy, pbuf, pbuf, ctx)) {
            populateCapsFromCurrentContext(outCaps);
            capabilities_ = outCaps;
            ok = true;
            eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
    }

    if (ctx != EGL_NO_CONTEXT) eglDestroyContext(dpy, ctx);
    if (pbuf != EGL_NO_SURFACE) eglDestroySurface(dpy, pbuf);
    // Never call eglTerminate(EGL_DEFAULT_DISPLAY) on Android: it is shared with HWUI/Compose.
    eglReleaseThread();
    return ok;
}

GLuint OpenGLESBackend::compileShader(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    if (shader == 0) return 0;
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char logBuf[512] = {};
        glGetShaderInfoLog(shader, sizeof(logBuf), nullptr, logBuf);
        lastError_ = std::string("GLES shader compile failed: ") + logBuf;
        PW_GL_LOGE("%s", lastError_.c_str());
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

bool OpenGLESBackend::createProgram() {
    GLuint vs = compileShader(GL_VERTEX_SHADER, kVertexShaderSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragmentShaderSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }

    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (!linked) {
        char logBuf[512] = {};
        glGetProgramInfoLog(program_, sizeof(logBuf), nullptr, logBuf);
        lastError_ = std::string("GLES program link failed: ") + logBuf;
        glDeleteProgram(program_);
        program_ = 0;
        return false;
    }

    posLoc_ = glGetAttribLocation(program_, "aPos");
    timeLoc_ = glGetUniformLocation(program_, "uTime");
    resLoc_ = glGetUniformLocation(program_, "uResolution");
    return true;
}

bool OpenGLESBackend::createBlitProgram() {
    GLuint vs = compileShader(GL_VERTEX_SHADER, kBlitVertexShaderSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kBlitFragmentShaderSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }

    blitProgram_ = glCreateProgram();
    glAttachShader(blitProgram_, vs);
    glAttachShader(blitProgram_, fs);
    glLinkProgram(blitProgram_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(blitProgram_, GL_LINK_STATUS, &linked);
    if (!linked) {
        glDeleteProgram(blitProgram_);
        blitProgram_ = 0;
        return false;
    }

    blitPosLoc_ = glGetAttribLocation(blitProgram_, "aPos");
    blitTexLoc_ = glGetUniformLocation(blitProgram_, "uTex");
    glGenTextures(1, &fbTexture_);
    glBindTexture(GL_TEXTURE_2D, fbTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

bool OpenGLESBackend::initialize(ANativeWindow* window, int32_t width, int32_t height) {
    shutdown();
    if (!window) {
        lastError_ = "ANativeWindow is null";
        return false;
    }

    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr)) {
        lastError_ = "Failed to initialize EGL display";
        shutdown();
        return false;
    }

    const EGLint attribs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };

    const EGLint fallbackAttribs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_NONE
    };

    EGLint numConfigs = 0;
    if ((!eglChooseConfig(display_, attribs, &config_, 1, &numConfigs) || numConfigs < 1) &&
        (!eglChooseConfig(display_, fallbackAttribs, &config_, 1, &numConfigs) || numConfigs < 1)) {
        lastError_ = "eglChooseConfig failed for OpenGL ES";
        shutdown();
        return false;
    }

    surface_ = eglCreateWindowSurface(display_, config_, window, nullptr);
    if (surface_ == EGL_NO_SURFACE) {
        lastError_ = "eglCreateWindowSurface failed";
        shutdown();
        return false;
    }

    const EGLint ctxAttribs3[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint ctxAttribs2[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, ctxAttribs3);
    if (context_ == EGL_NO_CONTEXT) {
        context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, ctxAttribs2);
    }
    if (context_ == EGL_NO_CONTEXT) {
        lastError_ = "eglCreateContext failed for ES 3 and ES 2";
        shutdown();
        return false;
    }

    if (!eglMakeCurrent(display_, surface_, surface_, context_)) {
        lastError_ = "eglMakeCurrent failed";
        shutdown();
        return false;
    }

    eglSwapInterval(display_, 1);
    populateCapsFromCurrentContext(capabilities_);

    if (!createProgram()) {
        shutdown();
        return false;
    }
    (void)createBlitProgram();

    surfaceWidth_ = std::max(width, 1);
    surfaceHeight_ = std::max(height, 1);
    initialized_ = true;

    PW_GL_LOGI("OpenGL ES initialized: %s (%s)",
               capabilities_.glesRendererString.c_str(),
               capabilities_.glesVersionString.c_str());
    return true;
}

bool OpenGLESBackend::resize(int32_t width, int32_t height) {
    if (!initialized_ || width <= 0 || height <= 0) return false;
    surfaceWidth_ = width;
    surfaceHeight_ = height;
    return true;
}

bool OpenGLESBackend::renderTestFrame(
    double elapsedSeconds,
    const RenderConfig& config,
    FrameTelemetry& telemetry
) {
    if (!initialized_ || display_ == EGL_NO_DISPLAY || surface_ == EGL_NO_SURFACE) {
        return false;
    }

    EGLint actualW = surfaceWidth_;
    EGLint actualH = surfaceHeight_;
    eglQuerySurface(display_, surface_, EGL_WIDTH, &actualW);
    eglQuerySurface(display_, surface_, EGL_HEIGHT, &actualH);
    if (actualW > 0 && actualH > 0) {
        surfaceWidth_ = actualW;
        surfaceHeight_ = actualH;
    }

    glViewport(0, 0, surfaceWidth_, surfaceHeight_);
    glClearColor(0.05f, 0.07f, 0.06f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(program_);
    if (timeLoc_ >= 0) {
        glUniform1f(timeLoc_, static_cast<float>(elapsedSeconds));
    }
    if (resLoc_ >= 0) {
        glUniform2f(resLoc_, static_cast<float>(surfaceWidth_), static_cast<float>(surfaceHeight_));
    }

    static constexpr GLfloat kQuadVerts[] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
        -1.0f,  1.0f,
         1.0f,  1.0f
    };

    if (posLoc_ >= 0) {
        glEnableVertexAttribArray(static_cast<GLuint>(posLoc_));
        glVertexAttribPointer(static_cast<GLuint>(posLoc_), 2, GL_FLOAT, GL_FALSE, 0, kQuadVerts);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisableVertexAttribArray(static_cast<GLuint>(posLoc_));
    }

    if (!eglSwapBuffers(display_, surface_)) {
        lastError_ = "eglSwapBuffers failed";
        return false;
    }

    telemetry.outputWidth = surfaceWidth_;
    telemetry.outputHeight = surfaceHeight_;
    telemetry.gpuTimingAvailable = false;
    return true;
}

bool OpenGLESBackend::presentWaitingFrame(
    const RenderConfig& /*config*/,
    FrameTelemetry& telemetry
) {
    if (!initialized_ || display_ == EGL_NO_DISPLAY || surface_ == EGL_NO_SURFACE) {
        lastError_ = "OpenGL ES surface not initialized";
        return false;
    }

    EGLint actualW = surfaceWidth_;
    EGLint actualH = surfaceHeight_;
    eglQuerySurface(display_, surface_, EGL_WIDTH, &actualW);
    eglQuerySurface(display_, surface_, EGL_HEIGHT, &actualH);
    if (actualW > 0 && actualH > 0) {
        surfaceWidth_ = actualW;
        surfaceHeight_ = actualH;
    }

    glViewport(0, 0, surfaceWidth_, surfaceHeight_);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!eglSwapBuffers(display_, surface_)) {
        lastError_ = "eglSwapBuffers failed during waiting frame";
        return false;
    }

    telemetry.outputWidth = surfaceWidth_;
    telemetry.outputHeight = surfaceHeight_;
    telemetry.gpuTimingAvailable = false;
    return true;
}

bool OpenGLESBackend::presentRgbaFrame(
    const uint32_t* rgbaPixels,
    int32_t width,
    int32_t height,
    uint64_t frameSequence,
    const RenderConfig& /*config*/,
    FrameTelemetry& telemetry
) {
    if (!initialized_ || display_ == EGL_NO_DISPLAY || surface_ == EGL_NO_SURFACE) {
        lastError_ = "OpenGL ES context/surface not initialized";
        return false;
    }
    if (!rgbaPixels || width <= 0 || height <= 0) {
        lastError_ = "Invalid PSP framebuffer dimensions or pixel buffer";
        return false;
    }
    if (blitProgram_ == 0 || fbTexture_ == 0) {
        lastError_ = "OpenGL ES framebuffer blit shader/texture unavailable";
        return false;
    }

    EGLint actualW = surfaceWidth_;
    EGLint actualH = surfaceHeight_;
    eglQuerySurface(display_, surface_, EGL_WIDTH, &actualW);
    eglQuerySurface(display_, surface_, EGL_HEIGHT, &actualH);
    if (actualW > 0 && actualH > 0) {
        surfaceWidth_ = actualW;
        surfaceHeight_ = actualH;
    }

    glViewport(0, 0, surfaceWidth_, surfaceHeight_);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // Aspect-ratio preserving letterbox viewport (PSP 480:272 ~= 16:9).
    const float srcAspect = static_cast<float>(width) / static_cast<float>(height);
    const float dstAspect = static_cast<float>(surfaceWidth_) / static_cast<float>(std::max(surfaceHeight_, 1));
    int32_t vpW = surfaceWidth_;
    int32_t vpH = surfaceHeight_;
    int32_t vpX = 0;
    int32_t vpY = 0;
    if (dstAspect > srcAspect) {
        vpW = std::max(1, static_cast<int32_t>(static_cast<float>(surfaceHeight_) * srcAspect));
        vpX = (surfaceWidth_ - vpW) / 2;
    } else {
        vpH = std::max(1, static_cast<int32_t>(static_cast<float>(surfaceWidth_) / srcAspect));
        vpY = (surfaceHeight_ - vpH) / 2;
    }
    glViewport(vpX, vpY, vpW, vpH);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, fbTexture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    const bool needsUpload = (fbTexWidth_ != width || fbTexHeight_ != height ||
                              frameSequence == 0 || frameSequence != lastUploadedSequence_);
    if (needsUpload) {
        if (fbTexWidth_ != width || fbTexHeight_ != height) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgbaPixels);
            fbTexWidth_ = width;
            fbTexHeight_ = height;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgbaPixels);
        }
        const GLenum glErr = glGetError();
        if (glErr != GL_NO_ERROR) {
            lastError_ = "GLES texture upload failed (glError=" + std::to_string(static_cast<unsigned>(glErr)) + ")";
            glBindTexture(GL_TEXTURE_2D, 0);
            return false;
        }
        lastUploadedSequence_ = frameSequence;
    }

    glUseProgram(blitProgram_);
    if (blitTexLoc_ >= 0) {
        glUniform1i(blitTexLoc_, 0);
    }

    static constexpr GLfloat kQuadVerts[] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
        -1.0f,  1.0f,
         1.0f,  1.0f
    };

    if (blitPosLoc_ >= 0) {
        glEnableVertexAttribArray(static_cast<GLuint>(blitPosLoc_));
        glVertexAttribPointer(static_cast<GLuint>(blitPosLoc_), 2, GL_FLOAT, GL_FALSE, 0, kQuadVerts);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisableVertexAttribArray(static_cast<GLuint>(blitPosLoc_));
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    if (!eglSwapBuffers(display_, surface_)) {
        lastError_ = "eglSwapBuffers failed during guest frame presentation";
        return false;
    }

    lastError_.clear();
    telemetry.outputWidth = surfaceWidth_;
    telemetry.outputHeight = surfaceHeight_;
    telemetry.internalWidth = width;
    telemetry.internalHeight = height;
    telemetry.gpuTimingAvailable = false;
    telemetry.textureUploadStatus = std::string(needsUpload ? "OpenGL ES uploaded " : "OpenGL ES drew cached ") +
        std::to_string(width) + "x" + std::to_string(height) + " RGBA8 (seq #" +
        std::to_string(frameSequence) + ")";
    return true;
}

void OpenGLESBackend::shutdown() {
    initialized_ = false;
    if (display_ != EGL_NO_DISPLAY) {
        if (context_ != EGL_NO_CONTEXT && surface_ != EGL_NO_SURFACE) {
            if (eglMakeCurrent(display_, surface_, surface_, context_)) {
                if (program_ != 0) {
                    glDeleteProgram(program_);
                    program_ = 0;
                }
                if (blitProgram_ != 0) {
                    glDeleteProgram(blitProgram_);
                    blitProgram_ = 0;
                }
                if (fbTexture_ != 0) {
                    glDeleteTextures(1, &fbTexture_);
                    fbTexture_ = 0;
                    fbTexWidth_ = 0;
                    fbTexHeight_ = 0;
                    lastUploadedSequence_ = 0;
                }
            }
        }
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (context_ != EGL_NO_CONTEXT) {
            eglDestroyContext(display_, context_);
            context_ = EGL_NO_CONTEXT;
        }
        if (surface_ != EGL_NO_SURFACE) {
            eglDestroySurface(display_, surface_);
            surface_ = EGL_NO_SURFACE;
        }
        // Never call eglTerminate(EGL_DEFAULT_DISPLAY) on Android: it is shared with HWUI/Compose.
        eglReleaseThread();
        display_ = EGL_NO_DISPLAY;
    }
}

} // namespace pw
