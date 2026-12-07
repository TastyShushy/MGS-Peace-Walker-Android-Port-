package com.example.viewmodel

import android.app.Application
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import android.view.Surface
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.example.data.DeviceSystemProbe
import com.example.data.PspIsoInspector
import com.example.data.SettingsRepository
import com.example.model.DeviceEnvironmentInfo
import com.example.model.EbootDecryptResultModel
import com.example.model.EbootHeaderDiagnosticsModel
import com.example.model.FpsTarget
import com.example.model.FrameTelemetryModel
import com.example.model.GpuCapabilitiesModel
import com.example.model.GraphicsBackendPreference
import com.example.model.IsoInspectionResult
import com.example.model.LauncherSettings
import com.example.model.PerformanceProfile
import com.example.model.PspModuleStatusModel
import com.example.model.ResolutionTier
import com.example.model.RuntimeSessionStatusModel
import com.example.nativebridge.NativeBridge
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

data class LauncherUiState(
    val settings: LauncherSettings = LauncherSettings(),
    val gpuCaps: GpuCapabilitiesModel = GpuCapabilitiesModel(),
    val deviceInfo: DeviceEnvironmentInfo = DeviceEnvironmentInfo(),
    val telemetry: FrameTelemetryModel = FrameTelemetryModel(),
    val runtimeStatus: RuntimeSessionStatusModel = RuntimeSessionStatusModel(),
    val frameTimeHistoryMs: List<Float> = emptyList(),
    val pspCompatibility: List<PspModuleStatusModel> = emptyList(),
    val isoResult: IsoInspectionResult? = null,
    val selectedIsoUri: Uri? = null,
    val ebootDiagnostics: EbootHeaderDiagnosticsModel? = null,
    val isInspectingEbootHeader: Boolean = false,
    val ebootDecryptResult: EbootDecryptResultModel? = null,
    val isDecryptingEboot: Boolean = false,
    val decryptedEbootName: String? = null,
    val decryptedEbootPath: String? = null,
    val isInspectingIso: Boolean = false,
    val isCopyingEboot: Boolean = false,
    val isSurfaceAttached: Boolean = false
)

class LauncherViewModel(application: Application) : AndroidViewModel(application) {

    private val settingsRepo = SettingsRepository(application)
    private val _uiState = MutableStateFlow(LauncherUiState())
    val uiState: StateFlow<LauncherUiState> = _uiState.asStateFlow()

    private var nativeHandle: Long = 0L
    private var telemetryJob: Job? = null
    private var runtimeStatusJob: Job? = null
    private var currentSurface: Surface? = null
    private var currentSurfaceWidth: Int = 0
    private var currentSurfaceHeight: Int = 0
    private val isoFdLock = Any()
    private var activeIsoPfd: ParcelFileDescriptor? = null
    private var extractedNidsPath: String = ""

    init {
        nativeHandle = NativeBridge.initEngine()
        extractBundledNidsCsv()
        refreshHardwareProbe()

        viewModelScope.launch {
            settingsRepo.settingsFlow.collect { saved ->
                _uiState.update { it.copy(settings = saved) }
                pushRenderConfigToNative(saved)
            }
        }
    }

    private fun extractBundledNidsCsv() {
        viewModelScope.launch(Dispatchers.IO) {
            val app = getApplication<Application>()
            val runtimeDir = File(app.filesDir, "runtime").apply { mkdirs() }
            val nidsOut = File(runtimeDir, "nids.csv")
            runCatching {
                app.assets.open("nids.csv").use { input ->
                    nidsOut.outputStream().use { output ->
                        input.copyTo(output)
                    }
                }
                extractedNidsPath = nidsOut.absolutePath
            }
        }
    }

    fun refreshHardwareProbe() {
        viewModelScope.launch(Dispatchers.Default) {
            val app = getApplication<Application>()
            val deviceInfo = DeviceSystemProbe.collect(app)
            val hasVulkanFeature = app.packageManager.hasSystemFeature(
                PackageManager.FEATURE_VULKAN_HARDWARE_LEVEL
            )
            val gpuCaps = NativeBridge.probeGpuCapabilities(nativeHandle, hasVulkanFeature)
            val compatTable = NativeBridge.getPspCompatibilityTable()
            val runtimeStatus = NativeBridge.getRuntimeStatus(nativeHandle)
            _uiState.update {
                it.copy(
                    deviceInfo = deviceInfo,
                    gpuCaps = gpuCaps,
                    pspCompatibility = compatTable,
                    runtimeStatus = runtimeStatus
                )
            }
        }
    }

    fun onSurfaceCreated(surface: Surface, width: Int, height: Int) {
        currentSurface = surface
        currentSurfaceWidth = width
        currentSurfaceHeight = height
        val settings = _uiState.value.settings
        pushRenderConfigToNative(settings)
        val ok = NativeBridge.attachSurface(
            nativeHandle,
            surface,
            width,
            height,
            settings.backendPreference.nativeCode
        )
        _uiState.update { it.copy(isSurfaceAttached = ok, frameTimeHistoryMs = emptyList()) }
        startTelemetryPolling()
    }

    fun onSurfaceChanged(width: Int, height: Int) {
        currentSurfaceWidth = width
        currentSurfaceHeight = height
        NativeBridge.resizeSurface(nativeHandle, width, height)
    }

    fun onSurfaceDestroyed() {
        telemetryJob?.cancel()
        telemetryJob = null
        currentSurface = null
        NativeBridge.detachSurface(nativeHandle)
        _uiState.update {
            it.copy(
                isSurfaceAttached = false,
                telemetry = NativeBridge.getTelemetry(nativeHandle)
            )
        }
    }

    fun switchBackendLive(backend: GraphicsBackendPreference) {
        updateSettings { it.copy(backendPreference = backend, profile = PerformanceProfile.CUSTOM) }
        val surf = currentSurface
        if (surf != null && currentSurfaceWidth > 0 && currentSurfaceHeight > 0) {
            val ok = NativeBridge.attachSurface(
                nativeHandle,
                surf,
                currentSurfaceWidth,
                currentSurfaceHeight,
                backend.nativeCode
            )
            _uiState.update { it.copy(isSurfaceAttached = ok, frameTimeHistoryMs = emptyList()) }
        }
    }

    fun applyProfile(profile: PerformanceProfile) {
        val caps = _uiState.value.gpuCaps
        val maxHz = _uiState.value.deviceInfo.maxDisplayRefreshHz

        fun pickSupportedRes(preferred: ResolutionTier): ResolutionTier {
            var candidate = preferred
            while (candidate.ordinal > 0 && !caps.evaluateResolutionSupport(candidate).supported) {
                candidate = ResolutionTier.entries[candidate.ordinal - 1]
            }
            return candidate
        }

        fun pickSupportedFps(preferred: FpsTarget): FpsTarget {
            return if (caps.evaluateFpsSupport(preferred, maxHz).supported) preferred else FpsTarget.FPS_60
        }

        val next = when (profile) {
            PerformanceProfile.BATTERY -> _uiState.value.settings.copy(
                profile = profile,
                resolutionTier = pickSupportedRes(ResolutionTier.R480P),
                resolutionScale = 1.0f,
                fpsTarget = FpsTarget.FPS_30,
                dynamicResolution = true,
                anisotropicLevel = 1
            )
            PerformanceProfile.BALANCED -> _uiState.value.settings.copy(
                profile = profile,
                resolutionTier = pickSupportedRes(ResolutionTier.R720P),
                resolutionScale = 1.0f,
                fpsTarget = pickSupportedFps(FpsTarget.FPS_60),
                dynamicResolution = true,
                anisotropicLevel = if (caps.supportsAnisotropy) 2 else 1
            )
            PerformanceProfile.HIGH -> _uiState.value.settings.copy(
                profile = profile,
                resolutionTier = pickSupportedRes(ResolutionTier.R1080P),
                resolutionScale = 1.0f,
                fpsTarget = pickSupportedFps(FpsTarget.FPS_60),
                dynamicResolution = false,
                anisotropicLevel = if (caps.supportsAnisotropy) 4 else 1
            )
            PerformanceProfile.ULTRA -> _uiState.value.settings.copy(
                profile = profile,
                resolutionTier = pickSupportedRes(ResolutionTier.R1440P),
                resolutionScale = 1.0f,
                fpsTarget = pickSupportedFps(FpsTarget.FPS_120),
                dynamicResolution = false,
                anisotropicLevel = if (caps.supportsAnisotropy) 8 else 1
            )
            PerformanceProfile.CUSTOM -> _uiState.value.settings.copy(
                profile = PerformanceProfile.CUSTOM,
                advancedMode = true
            )
        }
        saveAndApplySettings(next)
    }

    fun updateSettings(transform: (LauncherSettings) -> LauncherSettings) {
        val next = transform(_uiState.value.settings)
        saveAndApplySettings(next)
    }

    fun inspectIsoUri(uri: Uri) {
        viewModelScope.launch(Dispatchers.IO) {
            val app = getApplication<Application>()
            runCatching {
                app.contentResolver.takePersistableUriPermission(
                    uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                )
            }
            _uiState.update {
                it.copy(
                    isInspectingIso = true,
                    isInspectingEbootHeader = true,
                    ebootDecryptResult = null,
                    selectedIsoUri = uri
                )
            }
            val result = PspIsoInspector.inspectUri(app, uri)
            val displayName = result.fileName.takeIf { it.isNotBlank() }
                ?: resolveDisplayName(app, uri)
                ?: "ULUS-10509.iso"
            val ebootDiag = inspectIsoEbootHeaderFromUri(app, uri, displayName)
            _uiState.update {
                it.copy(
                    isoResult = result,
                    ebootDiagnostics = ebootDiag,
                    isInspectingIso = false,
                    isInspectingEbootHeader = false
                )
            }
        }
    }

    fun refreshEbootHeaderDiagnostics() {
        val uri = _uiState.value.selectedIsoUri ?: return
        viewModelScope.launch(Dispatchers.IO) {
            val app = getApplication<Application>()
            _uiState.update { it.copy(isInspectingEbootHeader = true) }
            val displayName = _uiState.value.isoResult?.fileName?.takeIf { it.isNotBlank() }
                ?: resolveDisplayName(app, uri)
                ?: "ULUS-10509.iso"
            val ebootDiag = inspectIsoEbootHeaderFromUri(app, uri, displayName)
            _uiState.update {
                it.copy(
                    ebootDiagnostics = ebootDiag,
                    isInspectingEbootHeader = false
                )
            }
        }
    }

    private fun inspectIsoEbootHeaderFromUri(
        app: Application,
        uri: Uri,
        displayName: String
    ): EbootHeaderDiagnosticsModel {
        val isoCacheDir = File(app.cacheDir, "iso_cache").apply { mkdirs() }
        val openResult = runCatching {
            app.contentResolver.openFileDescriptor(uri, "r")
        }
        val pfd = openResult.getOrNull()
            ?: return EbootHeaderDiagnosticsModel(
                ok = false,
                errorStage = "ISO_OPEN_FAILED",
                errorMessage = "Failed to acquire ISO descriptor ($displayName): " +
                    (openResult.exceptionOrNull()?.message
                        ?: "ContentResolver returned a null file descriptor"),
                isoDisplayName = displayName
            )
        // Pass the raw POSIX fd directly to IsoImage::from_fd (duplicates via fcntl(F_DUPFD_CLOEXEC)
        // and reads up to 0x180 bytes via pread). Never reopens /proc/self/fd paths.
        return pfd.use { descriptor ->
            NativeBridge.inspectIsoEbootHeader(
                discFd = descriptor.fd,
                discDisplayName = displayName,
                cacheDir = isoCacheDir.absolutePath
            )
        }
    }

    fun runLocalEbootDecryptionTest() {
        val uri = _uiState.value.selectedIsoUri ?: return
        viewModelScope.launch(Dispatchers.IO) {
            val app = getApplication<Application>()
            val displayName = _uiState.value.isoResult?.fileName?.takeIf { it.isNotBlank() }
                ?: resolveDisplayName(app, uri)
                ?: "ULUS-10509.iso"
            _uiState.update { it.copy(isDecryptingEboot = true) }

            val runtimeDir = File(app.filesDir, "runtime").apply { mkdirs() }
            val outputElfFile = File(runtimeDir, "EBOOT_decrypted.elf")
            val isoCacheDir = File(app.cacheDir, "iso_cache").apply { mkdirs() }

            val openResult = runCatching {
                app.contentResolver.openFileDescriptor(uri, "r")
            }
            val pfd = openResult.getOrNull()
            val result = if (pfd == null) {
                EbootDecryptResultModel(
                    ok = false,
                    statusCode = "ISO_OPEN_FAILED",
                    errorMessage = "Failed to acquire ISO descriptor ($displayName): " +
                        (openResult.exceptionOrNull()?.message
                            ?: "ContentResolver returned a null file descriptor"),
                    sourceDisplayName = displayName
                )
            } else {
                // Preserve FD-based ISO reading: pass raw POSIX fd directly to native
                // IsoImage::from_fd (duplicating via fcntl(F_DUPFD_CLOEXEC), never /proc/self/fd).
                pfd.use { descriptor ->
                    NativeBridge.decryptIsoEbootFromFd(
                        discFd = descriptor.fd,
                        discDisplayName = displayName,
                        outputElfPath = outputElfFile.absolutePath,
                        cacheDir = isoCacheDir.absolutePath
                    )
                }
            }

            _uiState.update { state ->
                val stagedValidElf = result.ok && result.wroteOutputFile && result.validElfMagic
                state.copy(
                    ebootDecryptResult = result,
                    isDecryptingEboot = false,
                    decryptedEbootName = if (stagedValidElf) {
                        "EBOOT_decrypted.elf (Local PRX Decrypt)"
                    } else {
                        state.decryptedEbootName
                    },
                    decryptedEbootPath = if (stagedValidElf) {
                        result.outputPath
                    } else {
                        state.decryptedEbootPath
                    }
                )
            }
        }
    }

    fun selectDecryptedEbootUri(uri: Uri) {
        viewModelScope.launch(Dispatchers.IO) {
            _uiState.update { it.copy(isCopyingEboot = true) }
            val app = getApplication<Application>()
            val displayName = resolveDisplayName(app, uri) ?: "EBOOT.ELF"
            val runtimeDir = File(app.filesDir, "runtime").apply { mkdirs() }
            val outFile = File(runtimeDir, "EBOOT.ELF")

            val copied = runCatching {
                app.contentResolver.openInputStream(uri)?.use { input ->
                    outFile.outputStream().use { output ->
                        input.copyTo(output)
                    }
                } ?: error("Unable to open selected EBOOT.ELF stream")
                outFile.absolutePath
            }

            copied.onSuccess { path ->
                _uiState.update {
                    it.copy(
                        decryptedEbootName = displayName,
                        decryptedEbootPath = path,
                        isCopyingEboot = false
                    )
                }
            }.onFailure { err ->
                _uiState.update {
                    it.copy(
                        isCopyingEboot = false,
                        runtimeStatus = it.runtimeStatus.copy(
                            state = "ERROR",
                            statusMessage = "Failed to stage EBOOT.ELF: ${err.message}"
                        )
                    )
                }
            }
        }
    }

    fun startPeaceWalkerRuntime() {
        viewModelScope.launch(Dispatchers.IO) {
            val app = getApplication<Application>()
            val state = _uiState.value
            val ebootPath = state.decryptedEbootPath.orEmpty()
            val isoUri = state.selectedIsoUri

            if (ebootPath.isEmpty() && isoUri == null) {
                _uiState.update {
                    it.copy(
                        runtimeStatus = it.runtimeStatus.copy(
                            state = "ERROR",
                            statusMessage = "Select a user-supplied ULUS-10509 ISO or decrypted EBOOT.ELF first."
                        )
                    )
                }
                return@launch
            }

            NativeBridge.stopRuntimeSession(nativeHandle)
            closeIsoDescriptor()

            var discFd = -1
            var discDisplayName = ""
            if (isoUri != null) {
                discDisplayName = state.isoResult?.fileName?.takeIf { it.isNotBlank() }
                    ?: resolveDisplayName(app, isoUri)
                    ?: "ULUS-10509.iso"
                val openResult = runCatching {
                    app.contentResolver.openFileDescriptor(isoUri, "r")
                }
                val pfd = openResult.getOrNull()
                if (pfd == null) {
                    val detail = openResult.exceptionOrNull()?.message
                        ?: "ContentResolver returned a null file descriptor"
                    _uiState.update {
                        it.copy(
                            runtimeStatus = it.runtimeStatus.copy(
                                state = "ERROR",
                                audioActive = false,
                                statusMessage = "Failed to acquire ISO descriptor ($discDisplayName): $detail"
                            )
                        )
                    }
                    return@launch
                }
                // Keep the original ParcelFileDescriptor alive for the complete runtime session;
                // native code duplicates it via fcntl(F_DUPFD_CLOEXEC) and reads via pread().
                synchronized(isoFdLock) {
                    activeIsoPfd = pfd
                }
                discFd = pfd.fd
            }

            val ms0Dir = File(app.filesDir, "ms0").apply {
                File(this, "PSP/SAVEDATA").mkdirs()
            }
            val isoCacheDir = File(app.cacheDir, "iso_cache").apply { mkdirs() }

            if (extractedNidsPath.isEmpty()) {
                val candidate = File(app.filesDir, "runtime/nids.csv")
                if (candidate.exists()) {
                    extractedNidsPath = candidate.absolutePath
                }
            }

            val started = NativeBridge.startRuntimeSession(
                handle = nativeHandle,
                discFd = discFd,
                discDisplayName = discDisplayName,
                discPath = "",
                ebootPath = ebootPath,
                memoryStickDir = ms0Dir.absolutePath,
                nidsCsvPath = extractedNidsPath,
                cacheDir = isoCacheDir.absolutePath
            )
            val status = NativeBridge.getRuntimeStatus(nativeHandle)
            _uiState.update { it.copy(runtimeStatus = status) }

            if (started) {
                startRuntimeStatusPolling()
            } else {
                closeIsoDescriptor()
            }
        }
    }

    fun stopPeaceWalkerRuntime() {
        runtimeStatusJob?.cancel()
        runtimeStatusJob = null
        viewModelScope.launch(Dispatchers.IO) {
            NativeBridge.stopRuntimeSession(nativeHandle)
            closeIsoDescriptor()
            val status = NativeBridge.getRuntimeStatus(nativeHandle)
            _uiState.update { it.copy(runtimeStatus = status) }
        }
    }

    fun updateControllerInput(
        buttons: Int,
        analogX: Int,
        analogY: Int,
        rightX: Int = 128,
        rightY: Int = 128
    ) {
        NativeBridge.setControllerInput(nativeHandle, buttons, analogX, analogY, rightX, rightY)
    }

    private fun startRuntimeStatusPolling() {
        runtimeStatusJob?.cancel()
        runtimeStatusJob = viewModelScope.launch(Dispatchers.Default) {
            while (isActive) {
                val status = NativeBridge.getRuntimeStatus(nativeHandle)
                _uiState.update { it.copy(runtimeStatus = status) }
                if (!status.isRunning) {
                    NativeBridge.stopRuntimeSession(nativeHandle)
                    closeIsoDescriptor()
                    break
                }
                delay(250L)
            }
        }
    }

    private fun closeIsoDescriptor() {
        val pfdToClose = synchronized(isoFdLock) {
            val current = activeIsoPfd
            activeIsoPfd = null
            current
        }
        runCatching { pfdToClose?.close() }
    }

    private fun resolveDisplayName(app: Application, uri: Uri): String? {
        return runCatching {
            app.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
                if (cursor.moveToFirst()) cursor.getString(0) else null
            }
        }.getOrNull()
    }

    private fun saveAndApplySettings(next: LauncherSettings) {
        _uiState.update { it.copy(settings = next) }
        pushRenderConfigToNative(next)
        viewModelScope.launch {
            settingsRepo.saveSettings(next)
        }
    }

    private fun pushRenderConfigToNative(settings: LauncherSettings) {
        NativeBridge.updateRenderConfig(
            handle = nativeHandle,
            preferredBackend = settings.backendPreference.nativeCode,
            resolutionTier = settings.resolutionTier.nativeCode,
            resolutionScale = settings.resolutionScale,
            targetFps = settings.fpsTarget.fps,
            dynamicResolution = settings.dynamicResolution,
            anisotropicLevel = settings.anisotropicLevel
        )
    }

    private fun startTelemetryPolling() {
        telemetryJob?.cancel()
        telemetryJob = viewModelScope.launch(Dispatchers.Default) {
            var tick = 0
            while (isActive) {
                val tel = NativeBridge.getTelemetry(nativeHandle)
                val runtimeSt = NativeBridge.getRuntimeStatus(nativeHandle)
                val envUpdate = if (tick % 8 == 0) {
                    DeviceSystemProbe.collect(getApplication())
                } else {
                    null
                }
                _uiState.update { state ->
                    val history = if (tel.lastFrameTimeMs > 0.0) {
                        (state.frameTimeHistoryMs + tel.lastFrameTimeMs.toFloat()).takeLast(60)
                    } else {
                        state.frameTimeHistoryMs
                    }
                    state.copy(
                        telemetry = tel,
                        runtimeStatus = runtimeSt,
                        frameTimeHistoryMs = history,
                        deviceInfo = envUpdate ?: state.deviceInfo
                    )
                }
                tick++
                delay(200L)
            }
        }
    }

    override fun onCleared() {
        telemetryJob?.cancel()
        runtimeStatusJob?.cancel()
        NativeBridge.stopRuntimeSession(nativeHandle)
        closeIsoDescriptor()
        NativeBridge.detachSurface(nativeHandle)
        NativeBridge.destroyEngine(nativeHandle)
        nativeHandle = 0L
        super.onCleared()
    }
}
