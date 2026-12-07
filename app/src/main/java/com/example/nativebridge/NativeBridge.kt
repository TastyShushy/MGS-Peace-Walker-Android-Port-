package com.example.nativebridge

import android.view.Surface
import com.example.model.EbootDecryptResultModel
import com.example.model.EbootHeaderDiagnosticsModel
import com.example.model.FrameTelemetryModel
import com.example.model.GpuCapabilitiesModel
import com.example.model.PspModuleStatusModel
import com.example.model.RuntimeSessionStatusModel
import org.json.JSONArray
import org.json.JSONObject

object NativeBridge {

    val isLoaded: Boolean
    val loadError: String?

    init {
        var loaded = false
        var error: String? = null
        try {
            System.loadLibrary("pw_native")
            loaded = true
        } catch (t: Throwable) {
            error = "${t.javaClass.simpleName}: ${t.message}"
        }
        isLoaded = loaded
        loadError = error
    }

    private external fun nativeInitEngine(): Long
    private external fun nativeDestroyEngine(handle: Long)
    private external fun nativeProbeGpuCapabilities(handle: Long, allowVulkanProbe: Boolean): String
    private external fun nativeAttachSurface(
        handle: Long,
        surface: Surface,
        width: Int,
        height: Int,
        preferredBackend: Int
    ): Boolean

    private external fun nativeResizeSurface(handle: Long, width: Int, height: Int)
    private external fun nativeDetachSurface(handle: Long)
    private external fun nativeUpdateRenderConfig(
        handle: Long,
        preferredBackend: Int,
        resolutionTier: Int,
        resolutionScale: Float,
        targetFps: Int,
        dynamicResolution: Boolean,
        anisotropicLevel: Int
    )

    private external fun nativeGetTelemetryJson(handle: Long): String
    private external fun nativeGetPspCompatibilityJson(): String
    private external fun nativeTranslatePspAddress(virtualAddress: Long, extended64Mb: Boolean): Long

    private external fun nativeStartRuntimeSession(
        handle: Long,
        discFd: Int,
        discDisplayName: String,
        discPath: String,
        ebootPath: String,
        memoryStickDir: String,
        nidsCsvPath: String,
        cacheDir: String
    ): Boolean

    private external fun nativeStopRuntimeSession(handle: Long)

    private external fun nativeSetControllerInput(
        handle: Long,
        buttons: Int,
        analogX: Int,
        analogY: Int,
        rightX: Int,
        rightY: Int
    )

    private external fun nativeGetRuntimeStatusJson(handle: Long): String

    private external fun nativeInspectIsoEbootHeaderJson(
        discFd: Int,
        discDisplayName: String,
        cacheDir: String
    ): String

    private external fun nativeDecryptEbootBytesJson(
        ebootBytes: ByteArray,
        sourceDisplayName: String,
        outputElfPath: String
    ): String

    private external fun nativeDecryptIsoEbootFromFdJson(
        discFd: Int,
        discDisplayName: String,
        outputElfPath: String,
        cacheDir: String
    ): String

    fun initEngine(): Long = if (isLoaded) nativeInitEngine() else 0L

    fun destroyEngine(handle: Long) {
        if (isLoaded && handle != 0L) nativeDestroyEngine(handle)
    }

    fun probeGpuCapabilities(handle: Long, allowVulkanProbe: Boolean = true): GpuCapabilitiesModel {
        if (!isLoaded || handle == 0L) {
            return GpuCapabilitiesModel(
                nativeLoaded = false,
                nativeError = loadError ?: "Native engine unavailable"
            )
        }
        val raw = nativeProbeGpuCapabilities(handle, allowVulkanProbe)
        return runCatching {
            val json = JSONObject(raw)
            val extArr = json.optJSONArray("vulkanExtensions") ?: JSONArray()
            val exts = buildList {
                for (i in 0 until extArr.length()) {
                    add(extArr.optString(i))
                }
            }
            GpuCapabilitiesModel(
                nativeLoaded = true,
                vendor = json.optString("vendor", "Unknown"),
                vendorId = json.optInt("vendorId", 0),
                deviceId = json.optInt("deviceId", 0),
                deviceName = json.optString("deviceName", "Unknown GPU"),
                driverInfo = json.optString("driverInfo", "Unknown"),
                vulkanSupported = json.optBoolean("vulkanSupported", false),
                vulkanVersion = json.optString("vulkanVersion", "0.0.0"),
                vulkanExtensions = exts,
                glesSupported = json.optBoolean("glesSupported", false),
                glesMajor = json.optInt("glesMajor", 0),
                glesMinor = json.optInt("glesMinor", 0),
                glesVersionString = json.optString("glesVersionString", "Unavailable"),
                glesRendererString = json.optString("glesRendererString", "Unavailable"),
                glesVendorString = json.optString("glesVendorString", "Unavailable"),
                maxTextureDimension2D = json.optInt("maxTextureDimension2D", 0),
                estimatedMemoryBudgetMb = json.optLong("estimatedMemoryBudgetMb", 0L),
                supportsAnisotropy = json.optBoolean("supportsAnisotropy", false),
                supportsAstc = json.optBoolean("supportsAstc", false),
                supportsEtc2 = json.optBoolean("supportsEtc2", false),
                isSoftwareRenderer = json.optBoolean("isSoftwareRenderer", false)
            )
        }.getOrElse {
            GpuCapabilitiesModel(nativeLoaded = true, nativeError = it.message)
        }
    }

    fun attachSurface(
        handle: Long,
        surface: Surface,
        width: Int,
        height: Int,
        preferredBackend: Int
    ): Boolean {
        if (!isLoaded || handle == 0L) return false
        return nativeAttachSurface(handle, surface, width, height, preferredBackend)
    }

    fun resizeSurface(handle: Long, width: Int, height: Int) {
        if (isLoaded && handle != 0L) nativeResizeSurface(handle, width, height)
    }

    fun detachSurface(handle: Long) {
        if (isLoaded && handle != 0L) nativeDetachSurface(handle)
    }

    fun updateRenderConfig(
        handle: Long,
        preferredBackend: Int,
        resolutionTier: Int,
        resolutionScale: Float,
        targetFps: Int,
        dynamicResolution: Boolean,
        anisotropicLevel: Int
    ) {
        if (isLoaded && handle != 0L) {
            nativeUpdateRenderConfig(
                handle,
                preferredBackend,
                resolutionTier,
                resolutionScale,
                targetFps,
                dynamicResolution,
                anisotropicLevel
            )
        }
    }

    fun startRuntimeSession(
        handle: Long,
        discFd: Int = -1,
        discDisplayName: String = "",
        discPath: String = "",
        ebootPath: String = "",
        memoryStickDir: String = "",
        nidsCsvPath: String = "",
        cacheDir: String = ""
    ): Boolean {
        if (!isLoaded || handle == 0L) return false
        return nativeStartRuntimeSession(
            handle,
            discFd,
            discDisplayName,
            discPath,
            ebootPath,
            memoryStickDir,
            nidsCsvPath,
            cacheDir
        )
    }

    fun stopRuntimeSession(handle: Long) {
        if (isLoaded && handle != 0L) {
            nativeStopRuntimeSession(handle)
        }
    }

    fun setControllerInput(
        handle: Long,
        buttons: Int,
        analogX: Int,
        analogY: Int,
        rightX: Int = 128,
        rightY: Int = 128
    ) {
        if (isLoaded && handle != 0L) {
            nativeSetControllerInput(handle, buttons, analogX, analogY, rightX, rightY)
        }
    }

    fun getRuntimeStatus(handle: Long): RuntimeSessionStatusModel {
        if (!isLoaded || handle == 0L) {
            return RuntimeSessionStatusModel(
                state = "ERROR",
                statusMessage = loadError ?: "Native runtime library not loaded"
            )
        }
        val raw = nativeGetRuntimeStatusJson(handle)
        return runCatching {
            val json = JSONObject(raw)
            RuntimeSessionStatusModel(
                state = json.optString("state", "IDLE"),
                hasCompiledCorpus = json.optBoolean("hasCompiledCorpus", false),
                audioActive = json.optBoolean("audioActive", false),
                entryAddressHex = json.optString("entryAddressHex", "0x00000000"),
                totalImports = json.optInt("totalImports", 0),
                implementedImports = json.optInt("implementedImports", 0),
                stubbedImports = json.optInt("stubbedImports", 0),
                vblankCount = json.optLong("vblankCount", 0L),
                presentedFrames = json.optLong("presentedFrames", 0L),
                pspFramesProduced = json.optLong("pspFramesProduced", json.optLong("presentedFrames", 0L)),
                geListExecutions = json.optLong("geListExecutions", 0L),
                geDrawCalls = json.optLong("geDrawCalls", 0L),
                geBlockTransfers = json.optLong("geBlockTransfers", 0L),
                geUnhandledCommands = json.optLong("geUnhandledCommands", 0L),
                fbWidth = json.optInt("fbWidth", 0),
                fbHeight = json.optInt("fbHeight", 0),
                fbStride = json.optInt("fbStride", 0),
                fbPixelFormat = json.optInt("fbPixelFormat", 0),
                fbAddressHex = json.optString("fbAddressHex", "0x00000000"),
                dispatchCount = json.optLong("dispatchCount", 0L),
                lastGeError = json.optString("lastGeError", ""),
                statusMessage = json.optString("statusMessage", "Runtime idle")
            )
        }.getOrElse {
            RuntimeSessionStatusModel(state = "ERROR", statusMessage = "Status parse error: ${it.message}")
        }
    }

    fun getTelemetry(handle: Long): FrameTelemetryModel {
        if (!isLoaded || handle == 0L) {
            return FrameTelemetryModel(
                statusMessage = loadError ?: "Native runtime not loaded"
            )
        }
        val raw = nativeGetTelemetryJson(handle)
        return runCatching {
            val json = JSONObject(raw)
            FrameTelemetryModel(
                activeBackend = json.optString("activeBackend", "Inactive"),
                activeBackendCode = json.optInt("activeBackendCode", 3),
                currentFps = json.optDouble("currentFps", 0.0),
                averageFps = json.optDouble("averageFps", 0.0),
                lastFrameTimeMs = json.optDouble("lastFrameTimeMs", 0.0),
                minFrameTimeMs = json.optDouble("minFrameTimeMs", 0.0),
                maxFrameTimeMs = json.optDouble("maxFrameTimeMs", 0.0),
                totalFrames = json.optLong("totalFrames", 0L),
                pspFramesPresented = json.optLong("pspFramesPresented", 0L),
                lastPresentedGuestSeq = json.optLong("lastPresentedGuestSeq", 0L),
                presentingGuestFrame = json.optBoolean("presentingGuestFrame", false),
                runtimeActive = json.optBoolean("runtimeActive", false),
                internalWidth = json.optInt("internalWidth", 0),
                internalHeight = json.optInt("internalHeight", 0),
                outputWidth = json.optInt("outputWidth", 0),
                outputHeight = json.optInt("outputHeight", 0),
                dynamicScale = json.optDouble("dynamicScale", 1.0).toFloat(),
                gpuTimingAvailable = json.optBoolean("gpuTimingAvailable", false),
                framePacingMode = json.optString("framePacingMode", "Uninitialized"),
                textureUploadStatus = json.optString("textureUploadStatus", "Not uploaded"),
                lastRenderError = json.optString("lastRenderError", ""),
                statusMessage = json.optString("statusMessage", "Idle")
            )
        }.getOrElse { FrameTelemetryModel(statusMessage = "Telemetry parse error: ${it.message}") }
    }

    fun getPspCompatibilityTable(): List<PspModuleStatusModel> {
        if (!isLoaded) {
            return fallbackCompatibilityTable()
        }
        return runCatching {
            val arr = JSONArray(nativeGetPspCompatibilityJson())
            buildList {
                for (i in 0 until arr.length()) {
                    val obj = arr.getJSONObject(i)
                    add(
                        PspModuleStatusModel(
                            module = obj.optString("module"),
                            category = obj.optString("category"),
                            status = obj.optString("status"),
                            notes = obj.optString("notes")
                        )
                    )
                }
            }
        }.getOrElse { fallbackCompatibilityTable() }
    }

    fun translatePspAddress(virtualAddress: Long, extended64Mb: Boolean = true): Long {
        if (!isLoaded) return -1L
        return nativeTranslatePspAddress(virtualAddress, extended64Mb)
    }

    fun inspectIsoEbootHeader(
        discFd: Int,
        discDisplayName: String = "",
        cacheDir: String = ""
    ): EbootHeaderDiagnosticsModel {
        if (!isLoaded) {
            return EbootHeaderDiagnosticsModel(
                ok = false,
                errorStage = "NATIVE_UNAVAILABLE",
                errorMessage = loadError ?: "Native library libpw_native is not loaded.",
                isoDisplayName = discDisplayName
            )
        }
        val raw = nativeInspectIsoEbootHeaderJson(discFd, discDisplayName, cacheDir)
        return runCatching {
            val json = JSONObject(raw)
            val warnArr = json.optJSONArray("warnings") ?: JSONArray()
            val warnings = buildList {
                for (i in 0 until warnArr.length()) {
                    add(warnArr.optString(i))
                }
            }
            EbootHeaderDiagnosticsModel(
                ok = json.optBoolean("ok", false),
                errorStage = json.optString("errorStage", ""),
                errorMessage = json.optString("errorMessage", ""),
                isoDisplayName = json.optString("isoDisplayName", discDisplayName),
                entryPath = json.optString("entryPath", "PSP_GAME/SYSDIR/EBOOT.BIN"),
                entryFound = json.optBoolean("entryFound", false),
                entryLba = json.optLong("entryLba", 0L),
                totalSize = json.optLong("totalSize", 0L),
                bytesRead = json.optInt("bytesRead", 0),
                hasMagic = json.optBoolean("hasMagic", false),
                magicHex = json.optString("magicHex", ""),
                magicAscii = json.optString("magicAscii", ""),
                magicKind = json.optString("magicKind", "UNKNOWN"),
                hasEncryptionTag = json.optBoolean("hasEncryptionTag", false),
                encryptionTagHex = json.optString("encryptionTagHex", ""),
                encryptionTagRawBytes = json.optString("encryptionTagRawBytes", ""),
                encryptionTagValue = json.optLong("encryptionTagValue", 0L),
                hasPspHeaderFields = json.optBoolean("hasPspHeaderFields", false),
                pspModuleName = json.optString("pspModuleName", ""),
                pspModAttrHex = json.optString("pspModAttrHex", ""),
                pspCompAttrHex = json.optString("pspCompAttrHex", ""),
                pspIsGzipCompressed = json.optBoolean("pspIsGzipCompressed", false),
                pspElfSize = json.optLong("pspElfSize", 0L),
                pspFileSize = json.optLong("pspFileSize", 0L),
                pspCompSize = json.optLong("pspCompSize", 0L),
                pspCompOffsetHex = json.optString("pspCompOffsetHex", ""),
                pspBootEntryHex = json.optString("pspBootEntryHex", ""),
                pspModinfoOffsetHex = json.optString("pspModinfoOffsetHex", ""),
                pspBssSize = json.optLong("pspBssSize", 0L),
                pspDevkitVersionHex = json.optString("pspDevkitVersionHex", ""),
                pspDecryptModeHex = json.optString("pspDecryptModeHex", ""),
                warnings = warnings,
                hexDump = json.optString("hexDump", ""),
                formattedReport = json.optString("formattedReport", "")
            )
        }.getOrElse { err ->
            EbootHeaderDiagnosticsModel(
                ok = false,
                errorStage = "DIAGNOSTIC_PARSE_ERROR",
                errorMessage = "Failed to parse native EBOOT diagnostic JSON: ${err.message}",
                isoDisplayName = discDisplayName
            )
        }
    }

    fun decryptEbootBytes(
        ebootBytes: ByteArray,
        sourceDisplayName: String = "EBOOT.BIN",
        outputElfPath: String = ""
    ): EbootDecryptResultModel {
        if (!isLoaded) {
            return EbootDecryptResultModel(
                ok = false,
                statusCode = "NATIVE_UNAVAILABLE",
                errorMessage = loadError ?: "Native library libpw_native is not loaded.",
                sourceDisplayName = sourceDisplayName
            )
        }
        val raw = nativeDecryptEbootBytesJson(ebootBytes, sourceDisplayName, outputElfPath)
        return parseEbootDecryptResultJson(raw, sourceDisplayName)
    }

    fun decryptIsoEbootFromFd(
        discFd: Int,
        discDisplayName: String = "",
        outputElfPath: String = "",
        cacheDir: String = ""
    ): EbootDecryptResultModel {
        if (!isLoaded) {
            return EbootDecryptResultModel(
                ok = false,
                statusCode = "NATIVE_UNAVAILABLE",
                errorMessage = loadError ?: "Native library libpw_native is not loaded.",
                sourceDisplayName = discDisplayName
            )
        }
        val raw = nativeDecryptIsoEbootFromFdJson(discFd, discDisplayName, outputElfPath, cacheDir)
        return parseEbootDecryptResultJson(raw, discDisplayName)
    }

    private fun parseEbootDecryptResultJson(
        raw: String,
        fallbackDisplayName: String
    ): EbootDecryptResultModel {
        return runCatching {
            val json = JSONObject(raw)
            EbootDecryptResultModel(
                ok = json.optBoolean("ok", false),
                alreadyDecrypted = json.optBoolean("alreadyDecrypted", false),
                statusCode = json.optString("statusCode", ""),
                errorMessage = json.optString("errorMessage", ""),
                sourceDisplayName = json.optString("sourceDisplayName", fallbackDisplayName),
                inputSize = json.optLong("inputSize", 0L),
                declaredElfSize = json.optLong("declaredElfSize", 0L),
                declaredPspSize = json.optLong("declaredPspSize", 0L),
                declaredCompSize = json.optLong("declaredCompSize", 0L),
                compAttributeHex = json.optString("compAttributeHex", ""),
                tagHex = json.optString("tagHex", ""),
                moduleName = json.optString("moduleName", ""),
                prxDecryptReturnCode = json.optInt("prxDecryptReturnCode", 0),
                decryptedSize = json.optLong("decryptedSize", 0L),
                validElfMagic = json.optBoolean("validElfMagic", false),
                gzipCompressedOutput = json.optBoolean("gzipCompressedOutput", false),
                outputMagicHex = json.optString("outputMagicHex", ""),
                elfEntryPointHex = json.optString("elfEntryPointHex", ""),
                elfMachine = json.optInt("elfMachine", 0),
                elfIsMips = json.optBoolean("elfIsMips", false),
                outputSha256 = json.optString("outputSha256", ""),
                wroteOutputFile = json.optBoolean("wroteOutputFile", false),
                outputPath = json.optString("outputPath", ""),
                formattedReport = json.optString("formattedReport", "")
            )
        }.getOrElse { err ->
            EbootDecryptResultModel(
                ok = false,
                statusCode = "DECRYPT_PARSE_ERROR",
                errorMessage = "Failed to parse native EBOOT decryption JSON: ${err.message}",
                sourceDisplayName = fallbackDisplayName
            )
        }
    }

    private fun fallbackCompatibilityTable(): List<PspModuleStatusModel> = listOf(
        PspModuleStatusModel(
            "Host PSP Analyzer & Recompiler (psp_recomp)",
            "Toolchain",
            "IMPLEMENTED",
            "Host C++20 CLI decodes Allegrex/VFPU, rejects ~PSP, and emits AOT C++ translation units."
        ),
        PspModuleStatusModel(
            "psprecomp Allegrex + VFPU Runtime & Interpreter",
            "CPU",
            "IMPLEMENTED",
            "Full Allegrex/VFPU runtime, ELF relocator, NID registry, and interpreter active; requires user-decrypted ULUS-10509 EBOOT.ELF."
        ),
        PspModuleStatusModel(
            "Cooperative PSP Kernel (ThreadManForUser)",
            "Kernel",
            "IMPLEMENTED",
            "Cooperative thread scheduler, sync primitives, alarms, and callbacks integrated."
        ),
        PspModuleStatusModel(
            "IoFileMgrForUser & ISO9660/UMD Reader",
            "Filesystem",
            "IMPLEMENTED",
            "disc0:/ ISO9660 reader, ms0:/ host mapping, and sceUmdUser callbacks active."
        ),
        PspModuleStatusModel(
            "sceGe_user / sceDisplay / Vulkan & GLES Presenter",
            "Graphics",
            "IMPLEMENTED",
            "GE display-list state machine, VRAM RGBA8888 presenter, ANativeWindow_setFrameRate, and ADPF pacing active."
        ),
        PspModuleStatusModel(
            "sceAudio / sceSasCore / Dynamic AAudio",
            "Audio",
            "IMPLEMENTED",
            "44.1 kHz stereo PCM/SAS mixer draining into dynamically loaded libaaudio.so."
        ),
        PspModuleStatusModel(
            "sceUtility (Savedata AES-128/KIRK) & sceCtrl",
            "System",
            "IMPLEMENTED",
            "FIPS-197 AES-128/KIRK savedata storage, MsgDialog/OSK, and Android hardware gamepad bridge active."
        )
    )
}
