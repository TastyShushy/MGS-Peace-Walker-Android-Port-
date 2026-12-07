package com.example.model

enum class GraphicsBackendPreference(val nativeCode: Int, val label: String) {
    AUTO(0, "Auto (Vulkan -> GLES)"),
    VULKAN(1, "Vulkan Only"),
    OPENGLES(2, "OpenGL ES Fallback");

    companion object {
        fun fromCode(code: Int): GraphicsBackendPreference =
            entries.firstOrNull { it.nativeCode == code } ?: AUTO
    }
}

enum class ResolutionTier(
    val nativeCode: Int,
    val label: String,
    val width: Int,
    val height: Int,
    val minMemoryBudgetMb: Long
) {
    PSP_NATIVE(0, "PSP Native (480x272)", 480, 272, 128),
    R480P(1, "480p (854x480)", 854, 480, 128),
    R720P(2, "720p (1280x720)", 1280, 720, 256),
    R900P(3, "900p (1600x900)", 1600, 900, 384),
    R1080P(4, "1080p (1920x1080)", 1920, 1080, 512),
    R1440P(5, "1440p (2560x1440)", 2560, 1440, 1024),
    R4K(6, "4K (3840x2160)", 3840, 2160, 1536);

    companion object {
        fun fromCode(code: Int): ResolutionTier =
            entries.firstOrNull { it.nativeCode == code } ?: R720P
    }
}

data class CapabilityAvailability(
    val supported: Boolean,
    val reason: String
)

enum class FpsTarget(val fps: Int, val label: String) {
    FPS_30(30, "30 FPS"),
    FPS_45(45, "45 FPS"),
    FPS_60(60, "60 FPS"),
    FPS_90(90, "90 FPS"),
    FPS_120(120, "120 FPS"),
    UNLOCKED(0, "Unlocked (Exp.)");

    companion object {
        fun fromFps(fps: Int): FpsTarget =
            entries.firstOrNull { it.fps == fps } ?: FPS_60
    }
}

enum class PerformanceProfile(val label: String, val summary: String) {
    BATTERY("Battery", "480p, 30 FPS target, conservative filtering"),
    BALANCED("Balanced", "720p, 60 FPS target, dynamic resolution enabled"),
    HIGH("High", "1080p, 60 FPS target, 4x anisotropic where supported"),
    ULTRA("Ultra", "1440p, up to 120 FPS where display/GPU allow"),
    CUSTOM("Custom", "Manual control over resolution, FPS, and filters");

    companion object {
        fun fromName(name: String): PerformanceProfile =
            entries.firstOrNull { it.name == name } ?: BALANCED
    }
}

data class GpuCapabilitiesModel(
    val nativeLoaded: Boolean = false,
    val nativeError: String? = null,
    val vendor: String = "Unprobed",
    val vendorId: Int = 0,
    val deviceId: Int = 0,
    val deviceName: String = "Unknown GPU",
    val driverInfo: String = "Unknown",
    val vulkanSupported: Boolean = false,
    val vulkanVersion: String = "0.0.0",
    val vulkanExtensions: List<String> = emptyList(),
    val glesSupported: Boolean = false,
    val glesMajor: Int = 0,
    val glesMinor: Int = 0,
    val glesVersionString: String = "Unavailable",
    val glesRendererString: String = "Unavailable",
    val glesVendorString: String = "Unavailable",
    val maxTextureDimension2D: Int = 0,
    val estimatedMemoryBudgetMb: Long = 0,
    val supportsAnisotropy: Boolean = false,
    val supportsAstc: Boolean = false,
    val supportsEtc2: Boolean = false,
    val isSoftwareRenderer: Boolean = false
) {
    fun evaluateResolutionSupport(tier: ResolutionTier): CapabilityAvailability {
        val reqDim = maxOf(tier.width, tier.height)
        if (maxTextureDimension2D in 1 until reqDim) {
            return CapabilityAvailability(false, "Exceeds GPU max 2D texture size ($maxTextureDimension2D px)")
        }
        if (isSoftwareRenderer && tier.ordinal > ResolutionTier.R720P.ordinal) {
            return CapabilityAvailability(false, "Unavailable above 720p on software renderer")
        }
        if (estimatedMemoryBudgetMb in 1 until tier.minMemoryBudgetMb) {
            return CapabilityAvailability(false, "Requires >= ${tier.minMemoryBudgetMb} MB device-local GPU memory")
        }
        if (!vulkanSupported && glesMajor < 3 && tier.ordinal >= ResolutionTier.R1440P.ordinal) {
            return CapabilityAvailability(false, "Requires Vulkan or OpenGL ES 3.0+ for 1440p/4K")
        }
        return CapabilityAvailability(true, "Supported by detected GPU")
    }

    fun evaluateFpsSupport(target: FpsTarget, maxDisplayHz: Float): CapabilityAvailability {
        if (target == FpsTarget.UNLOCKED) {
            return CapabilityAvailability(true, "Experimental presentation rate; simulation stays locked to original timing")
        }
        if (maxDisplayHz > 0f && target.fps > maxDisplayHz + 1.5f) {
            return CapabilityAvailability(
                false,
                "Display max refresh rate is ${maxDisplayHz.toInt()} Hz"
            )
        }
        return CapabilityAvailability(true, "Within display refresh capability (${maxDisplayHz.toInt()} Hz)")
    }
}

data class FrameTelemetryModel(
    val activeBackend: String = "Inactive",
    val activeBackendCode: Int = 3,
    val currentFps: Double = 0.0,
    val averageFps: Double = 0.0,
    val lastFrameTimeMs: Double = 0.0,
    val minFrameTimeMs: Double = 0.0,
    val maxFrameTimeMs: Double = 0.0,
    val totalFrames: Long = 0L,
    val pspFramesPresented: Long = 0L,
    val lastPresentedGuestSeq: Long = 0L,
    val presentingGuestFrame: Boolean = false,
    val runtimeActive: Boolean = false,
    val internalWidth: Int = 0,
    val internalHeight: Int = 0,
    val outputWidth: Int = 0,
    val outputHeight: Int = 0,
    val dynamicScale: Float = 1.0f,
    val gpuTimingAvailable: Boolean = false,
    val framePacingMode: String = "Uninitialized",
    val textureUploadStatus: String = "Not uploaded",
    val lastRenderError: String = "",
    val statusMessage: String = "Attach renderer surface to begin"
)

data class PspModuleStatusModel(
    val module: String,
    val category: String,
    val status: String,
    val notes: String
)

data class DeviceEnvironmentInfo(
    val deviceModel: String = "",
    val manufacturer: String = "",
    val androidVersion: String = "",
    val apiLevel: Int = 0,
    val supportedAbis: List<String> = emptyList(),
    val primaryAbi: String = "",
    val maxDisplayRefreshHz: Float = 60f,
    val supportedRefreshRatesHz: List<Float> = listOf(60f),
    val thermalStatusLabel: String = "Unavailable",
    val usedMemoryMb: Long = 0L,
    val totalMemoryMb: Long = 0L
)

enum class ExecutableHeaderType(val label: String) {
    ENCRYPTED_PSP_PRX("Encrypted PSP PRX (~PSP)"),
    DECRYPTED_ELF("Decrypted MIPS ELF (\\x7FELF)"),
    UNKNOWN("Unrecognized Binary Header"),
    MISSING("Missing")
}

data class IsoEntryInfo(
    val path: String,
    val sizeBytes: Long,
    val lba: Long,
    val present: Boolean
)

data class IsoInspectionResult(
    val validIso9660: Boolean = false,
    val isExpectedPeaceWalkerUsa: Boolean = false,
    val fileName: String = "",
    val fileSizeBytes: Long = 0L,
    val volumeIdentifier: String = "",
    val discId: String = "",
    val gameTitle: String = "",
    val discVersion: String = "",
    val pspSystemVer: String = "",
    val ebootHeaderType: ExecutableHeaderType = ExecutableHeaderType.MISSING,
    val elfEntryPointHex: String = "",
    val elfIsMips: Boolean = false,
    val ebootSha256: String = "",
    val paramSfoSha256: String = "",
    val inspectedEntries: List<IsoEntryInfo> = emptyList(),
    val missingRequiredFiles: List<String> = emptyList(),
    val warnings: List<String> = emptyList(),
    val errorMessage: String? = null
)

data class RuntimeSessionStatusModel(
    val state: String = "IDLE",
    val hasCompiledCorpus: Boolean = false,
    val audioActive: Boolean = false,
    val entryAddressHex: String = "0x00000000",
    val totalImports: Int = 0,
    val implementedImports: Int = 0,
    val stubbedImports: Int = 0,
    val vblankCount: Long = 0L,
    val presentedFrames: Long = 0L,
    val pspFramesProduced: Long = 0L,
    val geListExecutions: Long = 0L,
    val geDrawCalls: Long = 0L,
    val geBlockTransfers: Long = 0L,
    val geUnhandledCommands: Long = 0L,
    val fbWidth: Int = 0,
    val fbHeight: Int = 0,
    val fbStride: Int = 0,
    val fbPixelFormat: Int = 0,
    val fbAddressHex: String = "0x00000000",
    val dispatchCount: Long = 0L,
    val lastGeError: String = "",
    val statusMessage: String = "Runtime idle — select a decrypted ULUS-10509 EBOOT.ELF or unencrypted ISO to boot"
) {
    val isRunning: Boolean
        get() = state == "RUNNING" || state == "READY"

    val fbPixelFormatName: String
        get() = when (fbPixelFormat) {
            0 -> "RGB565"
            1 -> "RGBA5551"
            2 -> "RGBA4444"
            3 -> "RGBA8888"
            else -> "FMT($fbPixelFormat)"
        }
}

data class LauncherSettings(
    val advancedMode: Boolean = false,
    val profile: PerformanceProfile = PerformanceProfile.BALANCED,
    val backendPreference: GraphicsBackendPreference = GraphicsBackendPreference.AUTO,
    val resolutionTier: ResolutionTier = ResolutionTier.R720P,
    val resolutionScale: Float = 1.0f,
    val fpsTarget: FpsTarget = FpsTarget.FPS_60,
    val dynamicResolution: Boolean = true,
    val anisotropicLevel: Int = 1,
    val showPerformanceOverlay: Boolean = true
)

data class EbootHeaderDiagnosticsModel(
    val ok: Boolean = false,
    val errorStage: String = "",
    val errorMessage: String = "",
    val isoDisplayName: String = "",
    val entryPath: String = "PSP_GAME/SYSDIR/EBOOT.BIN",
    val entryFound: Boolean = false,
    val entryLba: Long = 0L,
    val totalSize: Long = 0L,
    val bytesRead: Int = 0,
    val hasMagic: Boolean = false,
    val magicHex: String = "",
    val magicAscii: String = "",
    val magicKind: String = "UNKNOWN",
    val hasEncryptionTag: Boolean = false,
    val encryptionTagHex: String = "",
    val encryptionTagRawBytes: String = "",
    val encryptionTagValue: Long = 0L,
    val hasPspHeaderFields: Boolean = false,
    val pspModuleName: String = "",
    val pspModAttrHex: String = "",
    val pspCompAttrHex: String = "",
    val pspIsGzipCompressed: Boolean = false,
    val pspElfSize: Long = 0L,
    val pspFileSize: Long = 0L,
    val pspCompSize: Long = 0L,
    val pspCompOffsetHex: String = "",
    val pspBootEntryHex: String = "",
    val pspModinfoOffsetHex: String = "",
    val pspBssSize: Long = 0L,
    val pspDevkitVersionHex: String = "",
    val pspDecryptModeHex: String = "",
    val warnings: List<String> = emptyList(),
    val hexDump: String = "",
    val formattedReport: String = ""
)

data class EbootDecryptResultModel(
    val ok: Boolean = false,
    val alreadyDecrypted: Boolean = false,
    val statusCode: String = "",
    val errorMessage: String = "",
    val sourceDisplayName: String = "",
    val inputSize: Long = 0L,
    val declaredElfSize: Long = 0L,
    val declaredPspSize: Long = 0L,
    val declaredCompSize: Long = 0L,
    val compAttributeHex: String = "",
    val tagHex: String = "",
    val moduleName: String = "",
    val prxDecryptReturnCode: Int = 0,
    val decryptedSize: Long = 0L,
    val validElfMagic: Boolean = false,
    val gzipCompressedOutput: Boolean = false,
    val outputMagicHex: String = "",
    val elfEntryPointHex: String = "",
    val elfMachine: Int = 0,
    val elfIsMips: Boolean = false,
    val outputSha256: String = "",
    val wroteOutputFile: Boolean = false,
    val outputPath: String = "",
    val formattedReport: String = ""
)
