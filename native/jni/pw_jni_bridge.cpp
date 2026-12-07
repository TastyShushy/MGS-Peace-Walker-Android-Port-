#include "core/native_engine.h"
#include "graphics/dynamic_resolution/resolution_scaler.h"
#include "psp_runtime/kernel/eboot_decryptor.hpp"
#include "psp_runtime/kernel/eboot_header_diagnostics.hpp"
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
       << "\"pspFramesPresented\":" << t.pspFramesPresented << ","
       << "\"lastPresentedGuestSeq\":" << t.lastPresentedGuestSeq << ","
       << "\"presentingGuestFrame\":" << (t.presentingGuestFrame ? "true" : "false") << ","
       << "\"runtimeActive\":" << (t.runtimeActive ? "true" : "false") << ","
       << "\"internalWidth\":" << t.internalWidth << ","
       << "\"internalHeight\":" << t.internalHeight << ","
       << "\"outputWidth\":" << t.outputWidth << ","
       << "\"outputHeight\":" << t.outputHeight << ","
       << "\"dynamicScale\":" << t.currentDynamicScale << ","
       << "\"gpuTimingAvailable\":" << (t.gpuTimingAvailable ? "true" : "false") << ","
       << "\"framePacingMode\":\"" << escapeJson(t.framePacingMode) << "\","
       << "\"textureUploadStatus\":\"" << escapeJson(t.textureUploadStatus) << "\","
       << "\"lastRenderError\":\"" << escapeJson(t.lastRenderError) << "\","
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
    char fbAddrBuf[16];
    snprintf(fbAddrBuf, sizeof(fbAddrBuf), "0x%08X", st.fbAddress);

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
       << "\"pspFramesProduced\":" << st.pspFramesProduced << ","
       << "\"geListExecutions\":" << st.geListExecutions << ","
       << "\"geDrawCalls\":" << st.geDrawCalls << ","
       << "\"geBlockTransfers\":" << st.geBlockTransfers << ","
       << "\"geUnhandledCommands\":" << st.geUnhandledCommands << ","
       << "\"fbWidth\":" << st.fbWidth << ","
       << "\"fbHeight\":" << st.fbHeight << ","
       << "\"fbStride\":" << st.fbStride << ","
       << "\"fbPixelFormat\":" << st.fbPixelFormat << ","
       << "\"fbAddressHex\":\"" << fbAddrBuf << "\","
       << "\"dispatchCount\":" << st.dispatchCount << ","
       << "\"lastGeError\":\"" << escapeJson(st.lastGeError) << "\","
       << "\"statusMessage\":\"" << escapeJson(st.statusMessage) << "\""
       << "}";
    return env->NewStringUTF(js.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_example_nativebridge_NativeBridge_nativeInspectIsoEbootHeaderJson(
    JNIEnv* env,
    jobject,
    jint discFd,
    jstring discDisplayName,
    jstring cacheDir
) {
    auto toStdString = [env](jstring str) -> std::string {
        if (!str) return {};
        const char* chars = env->GetStringUTFChars(str, nullptr);
        if (!chars) return {};
        std::string out(chars);
        env->ReleaseStringUTFChars(str, chars);
        return out;
    };

    const std::string displayName = toStdString(discDisplayName);
    const std::string cacheDirStr = toStdString(cacheDir);
    const pw::kernel::EbootHeaderReport report = pw::kernel::inspect_eboot_header_from_fd(
        static_cast<int>(discFd),
        displayName,
        cacheDirStr.empty() ? std::filesystem::path{} : std::filesystem::path(cacheDirStr)
    );

    auto formatHex4 = [](const std::array<std::uint8_t, 4>& b) -> std::string {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%02X %02X %02X %02X",
                      static_cast<unsigned>(b[0]),
                      static_cast<unsigned>(b[1]),
                      static_cast<unsigned>(b[2]),
                      static_cast<unsigned>(b[3]));
        return std::string(buf);
    };
    auto formatAscii4 = [](const std::array<std::uint8_t, 4>& b) -> std::string {
        std::string out;
        out.reserve(4);
        for (std::uint8_t c : b) {
            out.push_back((c >= 0x20u && c <= 0x7Eu) ? static_cast<char>(c) : '.');
        }
        return out;
    };
    auto hexU32 = [](std::uint32_t v) -> std::string {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%08X", v);
        return std::string(buf);
    };
    auto hexU16 = [](std::uint16_t v) -> std::string {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%04X", v);
        return std::string(buf);
    };
    auto hexU8 = [](std::uint8_t v) -> std::string {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%02X", v);
        return std::string(buf);
    };

    const std::string hexDump = pw::kernel::format_eboot_header_hex_dump(report.raw_header);
    const std::string formattedReport = pw::kernel::format_eboot_header_report_text(report);

    std::ostringstream js;
    js << "{"
       << "\"ok\":" << (report.ok ? "true" : "false") << ","
       << "\"errorStage\":\"" << escapeJson(report.error_stage) << "\","
       << "\"errorMessage\":\"" << escapeJson(report.error_message) << "\","
       << "\"isoDisplayName\":\"" << escapeJson(report.iso_display_name) << "\","
       << "\"entryPath\":\"" << escapeJson(report.entry_path) << "\","
       << "\"entryFound\":" << (report.entry_found ? "true" : "false") << ","
       << "\"entryLba\":" << report.entry_lba << ","
       << "\"totalSize\":" << report.total_size << ","
       << "\"bytesRead\":" << report.bytes_read << ","
       << "\"hasMagic\":" << (report.has_magic ? "true" : "false") << ","
       << "\"magicHex\":\"" << (report.has_magic ? formatHex4(report.magic_bytes) : "") << "\","
       << "\"magicAscii\":\"" << (report.has_magic ? escapeJson(formatAscii4(report.magic_bytes)) : "") << "\","
       << "\"magicKind\":\"" << escapeJson(pw::kernel::eboot_magic_kind_to_string(report.magic_kind)) << "\","
       << "\"hasEncryptionTag\":" << (report.has_encryption_tag ? "true" : "false") << ","
       << "\"encryptionTagHex\":\"" << (report.has_encryption_tag ? hexU32(report.encryption_tag) : "") << "\","
       << "\"encryptionTagRawBytes\":\"" << (report.has_encryption_tag ? formatHex4(report.encryption_tag_bytes) : "") << "\","
       << "\"encryptionTagValue\":" << static_cast<std::uint64_t>(report.encryption_tag) << ","
       << "\"hasPspHeaderFields\":" << (report.has_psp_header_fields ? "true" : "false") << ","
       << "\"pspModuleName\":\"" << escapeJson(report.psp_module_name) << "\","
       << "\"pspModAttrHex\":\"" << hexU16(report.psp_mod_attr) << "\","
       << "\"pspCompAttrHex\":\"" << hexU16(report.psp_comp_attr) << "\","
       << "\"pspIsGzipCompressed\":" << ((report.psp_comp_attr & 0x0001u) != 0u ? "true" : "false") << ","
       << "\"pspElfSize\":" << report.psp_elf_size << ","
       << "\"pspFileSize\":" << report.psp_file_size << ","
       << "\"pspCompSize\":" << report.psp_comp_size << ","
       << "\"pspCompOffsetHex\":\"" << hexU32(report.psp_comp_offset) << "\","
       << "\"pspBootEntryHex\":\"" << hexU32(report.psp_boot_entry) << "\","
       << "\"pspModinfoOffsetHex\":\"" << hexU32(report.psp_modinfo_offset) << "\","
       << "\"pspBssSize\":" << report.psp_bss_size << ","
       << "\"pspDevkitVersionHex\":\"" << hexU32(report.psp_devkit_version) << "\","
       << "\"pspDecryptModeHex\":\"" << hexU8(report.psp_decrypt_mode) << "\","
       << "\"warnings\":[";
    for (size_t i = 0; i < report.warnings.size(); ++i) {
        if (i > 0) js << ",";
        js << "\"" << escapeJson(report.warnings[i]) << "\"";
    }
    js << "],"
       << "\"hexDump\":\"" << escapeJson(hexDump) << "\","
       << "\"formattedReport\":\"" << escapeJson(formattedReport) << "\""
       << "}";
    return env->NewStringUTF(js.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_example_nativebridge_NativeBridge_nativeDecryptEbootBytesJson(
    JNIEnv* env,
    jobject,
    jbyteArray ebootBytes,
    jstring sourceDisplayName,
    jstring outputElfPath
) {
    auto toStdString = [env](jstring str) -> std::string {
        if (!str) return {};
        const char* chars = env->GetStringUTFChars(str, nullptr);
        if (!chars) return {};
        std::string out(chars);
        env->ReleaseStringUTFChars(str, chars);
        return out;
    };

    const std::string displayName = toStdString(sourceDisplayName);
    const std::string outputPathStr = toStdString(outputElfPath);

    if (!ebootBytes) {
        pw::kernel::EbootDecryptResult err{};
        err.ok = false;
        err.status_code = "INPUT_NULL";
        err.source_display_name = displayName;
        err.error_message = "Input EBOOT byte array is null.";
        return env->NewStringUTF(pw::kernel::eboot_decrypt_result_to_json(err).c_str());
    }

    const jsize arrayLen = env->GetArrayLength(ebootBytes);
    if (arrayLen <= 0) {
        pw::kernel::EbootDecryptResult err{};
        err.ok = false;
        err.status_code = "INPUT_EMPTY";
        err.source_display_name = displayName;
        err.error_message = "Input EBOOT byte array is empty.";
        return env->NewStringUTF(pw::kernel::eboot_decrypt_result_to_json(err).c_str());
    }
    if (static_cast<std::size_t>(arrayLen) > pw::kernel::EbootDecryptResult::kMaxEbootSizeBytes) {
        pw::kernel::EbootDecryptResult err{};
        err.ok = false;
        err.status_code = "INPUT_TOO_LARGE";
        err.source_display_name = displayName;
        err.input_size = static_cast<std::size_t>(arrayLen);
        err.error_message = "Input EBOOT byte array exceeds maximum allowed size.";
        return env->NewStringUTF(pw::kernel::eboot_decrypt_result_to_json(err).c_str());
    }

    std::vector<std::uint8_t> buffer(static_cast<std::size_t>(arrayLen));
    env->GetByteArrayRegion(
        ebootBytes,
        0,
        arrayLen,
        reinterpret_cast<jbyte*>(buffer.data())
    );
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        pw::kernel::EbootDecryptResult err{};
        err.ok = false;
        err.status_code = "JNI_COPY_FAILED";
        err.source_display_name = displayName;
        err.error_message = "Failed to copy EBOOT byte array across JNI boundary.";
        return env->NewStringUTF(pw::kernel::eboot_decrypt_result_to_json(err).c_str());
    }

    pw::kernel::EbootDecryptResult result =
        pw::kernel::decrypt_eboot_prx_bytes(buffer, displayName);
    if (result.ok && !outputPathStr.empty()) {
        std::string ioErr;
        if (!pw::kernel::write_decrypted_elf_atomically(
                std::filesystem::path(outputPathStr),
                result.output_bytes,
                ioErr)) {
            result.ok = false;
            result.wrote_output_file = false;
            result.status_code = "OUTPUT_WRITE_FAILED";
            result.error_message = ioErr;
        } else {
            result.wrote_output_file = true;
            result.output_path = outputPathStr;
        }
    }

    return env->NewStringUTF(pw::kernel::eboot_decrypt_result_to_json(result).c_str());
}

JNIEXPORT jstring JNICALL
Java_com_example_nativebridge_NativeBridge_nativeDecryptIsoEbootFromFdJson(
    JNIEnv* env,
    jobject,
    jint discFd,
    jstring discDisplayName,
    jstring outputElfPath,
    jstring cacheDir
) {
    auto toStdString = [env](jstring str) -> std::string {
        if (!str) return {};
        const char* chars = env->GetStringUTFChars(str, nullptr);
        if (!chars) return {};
        std::string out(chars);
        env->ReleaseStringUTFChars(str, chars);
        return out;
    };

    const std::string displayName = toStdString(discDisplayName);
    const std::string outputPathStr = toStdString(outputElfPath);
    const std::string cacheDirStr = toStdString(cacheDir);

    const pw::kernel::EbootDecryptResult result = pw::kernel::decrypt_iso_eboot_from_fd(
        static_cast<int>(discFd),
        displayName,
        outputPathStr.empty() ? std::filesystem::path{} : std::filesystem::path(outputPathStr),
        cacheDirStr.empty() ? std::filesystem::path{} : std::filesystem::path(cacheDirStr)
    );
    return env->NewStringUTF(pw::kernel::eboot_decrypt_result_to_json(result).c_str());
}

} // extern "C"
