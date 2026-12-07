#include "core/native_engine.h"
#include "graphics/dynamic_resolution/resolution_scaler.h"
#include "psp_runtime/psp_memory_map.h"

#include <android/native_window_jni.h>
#include <jni.h>

#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>

namespace {

std::string escapeJson(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

pw::NativeEngine* fromHandle(jlong handle) {
    return reinterpret_cast<pw::NativeEngine*>(handle);
}

} // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_com_example_nativebridge_NativeBridge_nativeInitEngine(JNIEnv*, jobject) {
    auto* engine = new pw::NativeEngine();
    return reinterpret_cast<jlong>(engine);
}

JNIEXPORT void JNICALL
Java_com_example_nativebridge_NativeBridge_nativeDestroyEngine(JNIEnv*, jobject, jlong handle) {
    auto* engine = fromHandle(handle);
    delete engine;
}

JNIEXPORT jstring JNICALL
Java_com_example_nativebridge_NativeBridge_nativeProbeGpuCapabilities(
    JNIEnv* env,
    jobject,
    jlong handle,
    jboolean allowVulkanProbe
) {
    auto* engine = fromHandle(handle);
    if (!engine) {
        return env->NewStringUTF("{}");
    }

    const pw::GpuCapabilities caps = engine->probeGpuCapabilities(allowVulkanProbe == JNI_TRUE);
    std::ostringstream js;
    js << "{"
       << "\"vendor\":\"" << escapeJson(pw::gpuVendorToString(caps.vendor)) << "\","
       << "\"vendorId\":" << caps.vendorId << ","
       << "\"deviceId\":" << caps.deviceId << ","
       << "\"deviceName\":\"" << escapeJson(caps.deviceName) << "\","
       << "\"driverInfo\":\"" << escapeJson(caps.driverInfo) << "\","
       << "\"vulkanSupported\":" << (caps.vulkanSupported ? "true" : "false") << ","
       << "\"vulkanVersion\":\"" << caps.vulkanApiMajor << "." << caps.vulkanApiMinor << "." << caps.vulkanApiPatch << "\","
       << "\"glesSupported\":" << (caps.glesSupported ? "true" : "false") << ","
       << "\"glesMajor\":" << caps.glesMajor << ","
       << "\"glesMinor\":" << caps.glesMinor << ","
       << "\"glesVersionString\":\"" << escapeJson(caps.glesVersionString) << "\","
       << "\"glesRendererString\":\"" << escapeJson(caps.glesRendererString) << "\","
       << "\"glesVendorString\":\"" << escapeJson(caps.glesVendorString) << "\","
       << "\"maxTextureDimension2D\":" << caps.maxTextureDimension2D << ","
       << "\"estimatedMemoryBudgetMb\":" << caps.estimatedMemoryBudgetMb << ","
       << "\"supportsAnisotropy\":" << (caps.supportsAnisotropy ? "true" : "false") << ","
       << "\"supportsAstc\":" << (caps.supportsAstc ? "true" : "false") << ","
       << "\"supportsEtc2\":" << (caps.supportsEtc2 ? "true" : "false") << ","
       << "\"isSoftwareRenderer\":" << (caps.isSoftwareRenderer ? "true" : "false") << ","
       << "\"vulkanExtensions\":[";
    for (size_t i = 0; i < caps.vulkanExtensions.size(); ++i) {
        if (i > 0) js << ",";
        js << "\"" << escapeJson(caps.vulkanExtensions[i]) << "\"";
    }
    js << "]}";
    return env->NewStringUTF(js.str().c_str());
}

JNIEXPORT jboolean JNICALL
Java_com_example_nativebridge_NativeBridge_nativeAttachSurface(
    JNIEnv* env,
    jobject,
    jlong handle,
    jobject surface,
    jint width,
    jint height,
    jint preferredBackend
) {
    auto* engine = fromHandle(handle);
    if (!engine || !surface) return JNI_FALSE;

    ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
    if (!window) return JNI_FALSE;

    const auto backendType = static_cast<pw::GraphicsBackendType>(preferredBackend);
    const bool ok = engine->attachSurface(window, width, height, backendType);
    // NativeEngine acquired its own reference; release local JNI ref
    ANativeWindow_release(window);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_example_nativebridge_NativeBridge_nativeResizeSurface(
    JNIEnv*,
    jobject,
    jlong handle,
    jint width,
    jint height
) {
    if (auto* engine = fromHandle(handle)) {
        engine->resizeSurface(width, height);
    }
}

JNIEXPORT void JNICALL
Java_com_example_nativebridge_NativeBridge_nativeDetachSurface(JNIEnv*, jobject, jlong handle) {
    if (auto* engine = fromHandle(handle)) {
        engine->detachSurface();
    }
}

JNIEXPORT void JNICALL
Java_com_example_nativebridge_NativeBridge_nativeUpdateRenderConfig(
    JNIEnv*,
    jobject,
    jlong handle,
    jint preferredBackend,
    jint resolutionTier,
    jfloat resolutionScale,
    jint targetFps,
    jboolean dynamicResolution,
    jint anisotropicLevel
) {
    if (auto* engine = fromHandle(handle)) {
        pw::RenderConfig cfg{};
        cfg.preferredBackend = static_cast<pw::GraphicsBackendType>(preferredBackend);
        cfg.resolutionTier = static_cast<pw::ResolutionTier>(resolutionTier);
        cfg.resolutionScale = resolutionScale;
        cfg.targetFps = targetFps;
        cfg.dynamicResolutionEnabled = (dynamicResolution == JNI_TRUE);
        cfg.anisotropicLevel = anisotropicLevel;
        engine->updateRenderConfig(cfg);
    }
}

JNIEXPORT jstring JNICALL
Java_com_example_nativebridge_NativeBridge_nativeGetTelemetryJson(JNIEnv* env, jobject, jlong handle) {
    auto* engine = fromHandle(handle);
    if (!engine) return env->NewStringUTF("{}");

    const pw::FrameTelemetry t = engine->getTelemetrySnapshot();
    std::ostringstream js;
    js << "{"
       << "\"activeBackend\":\"" << escapeJson(pw::backendTypeToString(t.activeBackend)) << "\","
       << "\"activeBackendCode\":" << static_cast<int>(t.activeBackend) << ","
       << "\"currentFps\":" << t.currentFps << ","
       << "\"averageFps\":" << t.averageFps << ","
       << "\"lastFrameTimeMs\":" << t.lastFrameTimeMs << ","
       << "\"minFrameTimeMs\":" << t.minFrameTimeMs << ","
       << "\"maxFrameTimeMs\":" << t.maxFrameTimeMs << ","
       << "\"totalFrames\":" << t.totalFrames << ","
       << "\"internalWidth\":" << t.internalWidth << ","
       << "\"internalHeight\":" << t.internalHeight << ","
       << "\"outputWidth\":" << t.outputWidth << ","
       << "\"outputHeight\":" << t.outputHeight << ","
       << "\"dynamicScale\":" << t.currentDynamicScale << ","
       << "\"gpuTimingAvailable\":" << (t.gpuTimingAvailable ? "true" : "false") << ","
       << "\"framePacingMode\":\"" << escapeJson(t.framePacingMode) << "\","
       << "\"statusMessage\":\"" << escapeJson(t.statusMessage) << "\""
       << "}";
    return env->NewStringUTF(js.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_example_nativebridge_NativeBridge_nativeGetPspCompatibilityJson(JNIEnv* env, jobject) {
    const auto table = pw::getPspRuntimeCompatibilityTable();
    std::ostringstream js;
    js << "[";
    for (size_t i = 0; i < table.size(); ++i) {
        if (i > 0) js << ",";
        js << "{"
           << "\"module\":\"" << escapeJson(table[i].moduleName) << "\","
           << "\"category\":\"" << escapeJson(table[i].category) << "\","
           << "\"status\":\"" << pw::moduleSupportStatusToString(table[i].status) << "\","
           << "\"notes\":\"" << escapeJson(table[i].notes) << "\""
           << "}";
    }
    js << "]";
    return env->NewStringUTF(js.str().c_str());
}

JNIEXPORT jlong JNICALL
Java_com_example_nativebridge_NativeBridge_nativeTranslatePspAddress(
    JNIEnv*,
    jobject,
    jlong virtualAddress,
    jboolean extended64Mb
) {
    const auto translated = pw::translatePspAddress(
        static_cast<uint32_t>(virtualAddress),
        extended64Mb == JNI_TRUE
    );
    if (!translated.valid) return -1;
    return static_cast<jlong>(translated.regionOffset);
}

JNIEXPORT jboolean JNICALL
Java_com_example_nativebridge_NativeBridge_nativeStartRuntimeSession(
    JNIEnv* env,
    jobject,
    jlong handle,
    jint discFd,
    jstring discDisplayName,
    jstring discPath,
    jstring ebootPath,
    jstring memoryStickDir,
    jstring nidsCsvPath,
    jstring cacheDir
) {
    auto* engine = fromHandle(handle);
    if (!engine) return JNI_FALSE;

    auto toStdString = [env](jstring str) -> std::string {
        if (!str) return {};
        const char* chars = env->GetStringUTFChars(str, nullptr);
        if (!chars) return {};
        std::string out(chars);
        env->ReleaseStringUTFChars(str, chars);
        return out;
    };

    const bool ok = engine->startPeaceWalkerSession(
        static_cast<int>(discFd),
        toStdString(discDisplayName),
        toStdString(discPath),
        toStdString(ebootPath),
        toStdString(memoryStickDir),
        toStdString(nidsCsvPath),
        toStdString(cacheDir)
    );
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_example_nativebridge_NativeBridge_nativeStopRuntimeSession(
    JNIEnv*,
    jobject,
    jlong handle
) {
    if (auto* engine = fromHandle(handle)) {
        engine->stopPeaceWalkerSession();
    }
}

JNIEXPORT void JNICALL
Java_com_example_nativebridge_NativeBridge_nativeSetControllerInput(
    JNIEnv*,
    jobject,
    jlong handle,
    jint buttons,
    jint analogX,
    jint analogY,
    jint rightX,
    jint rightY
) {
    if (auto* engine = fromHandle(handle)) {
        engine->setControllerInput(
            static_cast<uint32_t>(buttons),
            static_cast<uint8_t>(analogX & 0xFF),
            static_cast<uint8_t>(analogY & 0xFF),
            static_cast<uint8_t>(rightX & 0xFF),
            static_cast<uint8_t>(rightY & 0xFF)
        );
    }
}

JNIEXPORT jstring JNICALL
Java_com_example_nativebridge_NativeBridge_nativeGetRuntimeStatusJson(
    JNIEnv* env,
    jobject,
    jlong handle
) {
    auto* engine = fromHandle(handle);
    if (!engine) return env->NewStringUTF("{}");

    const pw::RuntimeSessionStatus st = engine->getRuntimeStatus();
    auto stateToString = [](pw::RuntimeSessionState s) -> const char* {
        switch (s) {
            case pw::RuntimeSessionState::Idle: return "IDLE";
            case pw::RuntimeSessionState::Ready: return "READY";
            case pw::RuntimeSessionState::Running: return "RUNNING";
            case pw::RuntimeSessionState::Stopped: return "STOPPED";
            case pw::RuntimeSessionState::Error: return "ERROR";
            default: return "IDLE";
        }
    };

    char hexBuf[16];
    snprintf(hexBuf, sizeof(hexBuf), "0x%08X", st.entryAddress);

    std::ostringstream js;
    js << "{"
       << "\"state\":\"" << stateToString(st.state) << "\","
       << "\"hasCompiledCorpus\":" << (st.hasCompiledCorpus ? "true" : "false") << ","
       << "\"audioActive\":" << (st.audioActive ? "true" : "false") << ","
       << "\"entryAddressHex\":\"" << hexBuf << "\","
       << "\"totalImports\":" << st.totalImports << ","
       << "\"implementedImports\":" << st.implementedImports << ","
       << "\"stubbedImports\":" << st.stubbedImports << ","
       << "\"vblankCount\":" << st.vblankCount << ","
       << "\"presentedFrames\":" << st.presentedFrames << ","
       << "\"geDrawCalls\":" << st.geDrawCalls << ","
       << "\"dispatchCount\":" << st.dispatchCount << ","
       << "\"statusMessage\":\"" << escapeJson(st.statusMessage) << "\""
       << "}";
    return env->NewStringUTF(js.str().c_str());
}

} // extern "C"
