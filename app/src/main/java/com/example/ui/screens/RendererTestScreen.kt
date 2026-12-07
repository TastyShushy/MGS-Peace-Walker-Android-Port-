package com.example.ui.screens

import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Fullscreen
import androidx.compose.material.icons.filled.FullscreenExit
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Speed
import androidx.compose.material.icons.filled.Stop
import androidx.compose.material3.Button
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import com.example.R
import com.example.model.FpsTarget
import com.example.model.GraphicsBackendPreference
import com.example.ui.components.PerformanceOverlayHud
import com.example.ui.components.SectionHeader
import com.example.ui.components.StatusPill
import com.example.ui.components.TacticalCard
import com.example.ui.components.TelemetryRow
import com.example.viewmodel.LauncherUiState

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun RendererTestScreen(
    uiState: LauncherUiState,
    isFullscreen: Boolean,
    onToggleFullscreen: () -> Unit,
    onToggleOverlay: () -> Unit,
    onSwitchBackend: (GraphicsBackendPreference) -> Unit,
    onSelectFps: (FpsTarget) -> Unit,
    onStartRuntime: () -> Unit,
    onStopRuntime: () -> Unit,
    onSurfaceCreated: (android.view.Surface, Int, Int) -> Unit,
    onSurfaceChanged: (Int, Int) -> Unit,
    onSurfaceDestroyed: () -> Unit,
    modifier: Modifier = Modifier
) {
    if (isFullscreen) {
        Box(
            modifier = modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background)
        ) {
            NativeRenderSurface(
                onSurfaceCreated = onSurfaceCreated,
                onSurfaceChanged = onSurfaceChanged,
                onSurfaceDestroyed = onSurfaceDestroyed,
                modifier = Modifier.fillMaxSize()
            )

            if (uiState.settings.showPerformanceOverlay) {
                PerformanceOverlayHud(
                    telemetry = uiState.telemetry,
                    frameTimeHistoryMs = uiState.frameTimeHistoryMs,
                    gpuCaps = uiState.gpuCaps,
                    deviceInfo = uiState.deviceInfo,
                    modifier = Modifier
                        .align(Alignment.TopStart)
                        .padding(16.dp)
                )
            }

            Row(
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .padding(16.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Surface(
                    shape = RoundedCornerShape(10.dp),
                    color = MaterialTheme.colorScheme.background.copy(alpha = 0.8f),
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline)
                ) {
                    Row {
                        IconButton(
                            onClick = onToggleOverlay,
                            modifier = Modifier.testTag("fullscreen_toggle_overlay_button")
                        ) {
                            Icon(
                                Icons.Default.Speed,
                                contentDescription = stringResource(R.string.cd_toggle_overlay),
                                tint = if (uiState.settings.showPerformanceOverlay) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant
                            )
                        }
                        IconButton(
                            onClick = onToggleFullscreen,
                            modifier = Modifier.testTag("exit_fullscreen_button")
                        ) {
                            Icon(
                                Icons.Default.FullscreenExit,
                                contentDescription = stringResource(R.string.cd_exit_fullscreen),
                                tint = MaterialTheme.colorScheme.onSurface
                            )
                        }
                    }
                }
            }
            if (uiState.runtimeStatus.isRunning && !uiState.telemetry.presentingGuestFrame) {
                ViewportWaitingBadge(
                    uiState = uiState,
                    modifier = Modifier
                        .align(Alignment.BottomCenter)
                        .padding(16.dp)
                )
            }
        }
        return
    }

    val scrollState = rememberScrollState()
    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(scrollState)
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = if (uiState.runtimeStatus.isRunning) {
                        "Peace Walker Viewport"
                    } else {
                        "Peace Walker Viewport (Idle Testbed)"
                    },
                    style = MaterialTheme.typography.headlineSmall
                )
                Text(
                    text = uiState.telemetry.statusMessage,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Row {
                IconButton(
                    onClick = onToggleOverlay,
                    modifier = Modifier.testTag("toggle_overlay_button")
                ) {
                    Icon(
                        Icons.Default.Speed,
                        contentDescription = stringResource(R.string.cd_toggle_overlay),
                        tint = if (uiState.settings.showPerformanceOverlay) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                IconButton(
                    onClick = onToggleFullscreen,
                    modifier = Modifier.testTag("enter_fullscreen_button")
                ) {
                    Icon(
                        Icons.Default.Fullscreen,
                        contentDescription = stringResource(R.string.cd_toggle_fullscreen),
                        tint = MaterialTheme.colorScheme.primary
                    )
                }
            }
        }

        // Live 16:9 SurfaceView Viewport (PSP aspect ratio)
        Surface(
            modifier = Modifier
                .fillMaxWidth()
                .aspectRatio(16f / 9f)
                .clip(RoundedCornerShape(12.dp)),
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.7f)),
            color = MaterialTheme.colorScheme.background
        ) {
            Box(modifier = Modifier.fillMaxSize()) {
                NativeRenderSurface(
                    onSurfaceCreated = onSurfaceCreated,
                    onSurfaceChanged = onSurfaceChanged,
                    onSurfaceDestroyed = onSurfaceDestroyed,
                    modifier = Modifier
                        .fillMaxSize()
                        .testTag("native_renderer_surface")
                )

                if (uiState.settings.showPerformanceOverlay) {
                    PerformanceOverlayHud(
                        telemetry = uiState.telemetry,
                        frameTimeHistoryMs = uiState.frameTimeHistoryMs,
                        gpuCaps = uiState.gpuCaps,
                        deviceInfo = uiState.deviceInfo,
                        modifier = Modifier
                            .align(Alignment.TopStart)
                            .padding(8.dp)
                    )
                }
                if (uiState.runtimeStatus.isRunning && !uiState.telemetry.presentingGuestFrame) {
                    ViewportWaitingBadge(
                        uiState = uiState,
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .padding(8.dp)
                    )
                }
            }
        }

        // PSP GE & Framebuffer Pipeline Diagnostics (Honest live counters)
        PspGePipelineCard(uiState = uiState)

        // Live Backend Switcher
        TacticalCard {
            SectionHeader(
                title = "Graphics Backend Selector",
                trailingTag = "ACTIVE: ${uiState.telemetry.activeBackend.uppercase()}"
            )
            Spacer(modifier = Modifier.height(10.dp))
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                GraphicsBackendPreference.entries.forEach { pref ->
                    val enabled = when (pref) {
                        GraphicsBackendPreference.VULKAN -> uiState.gpuCaps.vulkanSupported || !uiState.gpuCaps.nativeLoaded
                        else -> true
                    }
                    FilterChip(
                        selected = uiState.settings.backendPreference == pref,
                        onClick = { onSwitchBackend(pref) },
                        enabled = enabled,
                        label = { Text(pref.label) },
                        modifier = Modifier.testTag("backend_chip_${pref.name.lowercase()}")
                    )
                }
            }
            if (!uiState.gpuCaps.vulkanSupported && uiState.gpuCaps.nativeLoaded) {
                Spacer(modifier = Modifier.height(6.dp))
                Text(
                    text = "Vulkan driver not detected on this device; OpenGL ES fallback is active automatically.",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.primary
                )
            }
        }

        // Frame Rate Target Strip
        TacticalCard {
            SectionHeader(
                title = "Frame-Rate Pacing Target",
                trailingTag = "DISPLAY MAX: ${uiState.deviceInfo.maxDisplayRefreshHz.toInt()} Hz"
            )
            Spacer(modifier = Modifier.height(10.dp))
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                FpsTarget.entries.forEach { fps ->
                    val avail = uiState.gpuCaps.evaluateFpsSupport(fps, uiState.deviceInfo.maxDisplayRefreshHz)
                    FilterChip(
                        selected = uiState.settings.fpsTarget == fps,
                        onClick = { onSelectFps(fps) },
                        enabled = avail.supported,
                        label = { Text(fps.label) },
                        modifier = Modifier.testTag("fps_chip_${fps.fps}")
                    )
                }
            }
            Spacer(modifier = Modifier.height(8.dp))
            Text(
                text = "Presentation FPS targets are capped by display refresh rate. Peace Walker's original simulation timing will remain decoupled in Phase 8+.",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }

        // Detailed Live Frame Counters
        TacticalCard {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                SectionHeader(title = "Live Render Loop Metrics", modifier = Modifier.weight(1f))
                Spacer(modifier = Modifier.width(8.dp))
                StatusPill(
                    label = if (uiState.isSurfaceAttached) "RUNNING" else "STOPPED",
                    containerColor = if (uiState.isSurfaceAttached) MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.surfaceVariant,
                    contentColor = if (uiState.isSurfaceAttached) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Spacer(modifier = Modifier.height(8.dp))
            TelemetryRow("Frames Rendered", "${uiState.telemetry.totalFrames}")
            TelemetryRow("Current / Avg FPS", "%.1f / %.1f FPS".format(uiState.telemetry.currentFps, uiState.telemetry.averageFps))
            TelemetryRow(
                "Frame Time (Last/Min/Max)",
                "%.2f / %.2f / %.2f ms".format(
                    uiState.telemetry.lastFrameTimeMs,
                    uiState.telemetry.minFrameTimeMs,
                    uiState.telemetry.maxFrameTimeMs
                )
            )
            TelemetryRow("Internal Render Target", "${uiState.telemetry.internalWidth} x ${uiState.telemetry.internalHeight}")
            TelemetryRow("Surface Output", "${uiState.telemetry.outputWidth} x ${uiState.telemetry.outputHeight}")
            TelemetryRow("Pacing Mode", uiState.telemetry.framePacingMode)
            TelemetryRow(
                "PSP Frames (Produced / Presented)",
                "${uiState.runtimeStatus.pspFramesProduced} / ${uiState.telemetry.pspFramesPresented}"
            )
        }

        // Guest Runtime Session Status & Quick Control
        TacticalCard {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                SectionHeader(title = "Peace Walker Guest Runtime", modifier = Modifier.weight(1f))
                Spacer(modifier = Modifier.width(8.dp))
                StatusPill(
                    label = uiState.runtimeStatus.state,
                    containerColor = when (uiState.runtimeStatus.state) {
                        "RUNNING", "READY" -> MaterialTheme.colorScheme.secondaryContainer
                        "ERROR" -> MaterialTheme.colorScheme.errorContainer
                        else -> MaterialTheme.colorScheme.surfaceVariant
                    },
                    contentColor = when (uiState.runtimeStatus.state) {
                        "RUNNING", "READY" -> MaterialTheme.colorScheme.secondary
                        "ERROR" -> MaterialTheme.colorScheme.error
                        else -> MaterialTheme.colorScheme.onSurfaceVariant
                    }
                )
            }
            Spacer(modifier = Modifier.height(8.dp))
            TelemetryRow("HLE Imports", "${uiState.runtimeStatus.implementedImports} / ${uiState.runtimeStatus.totalImports} resolved")
            TelemetryRow("VBlank / Dispatches", "${uiState.runtimeStatus.vblankCount} / ${uiState.runtimeStatus.dispatchCount}")
            TelemetryRow("AAudio Mixer", if (uiState.runtimeStatus.audioActive) "Active (44.1 kHz)" else "Idle")
            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = uiState.runtimeStatus.statusMessage,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Spacer(modifier = Modifier.height(10.dp))
            Button(
                onClick = if (uiState.runtimeStatus.isRunning) onStopRuntime else onStartRuntime,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(48.dp)
                    .testTag("renderer_toggle_runtime_button"),
                shape = RoundedCornerShape(10.dp)
            ) {
                Icon(
                    imageVector = if (uiState.runtimeStatus.isRunning) Icons.Default.Stop else Icons.Default.PlayArrow,
                    contentDescription = stringResource(
                        if (uiState.runtimeStatus.isRunning) R.string.cd_stop_runtime else R.string.cd_launch_runtime
                    )
                )
                Spacer(modifier = Modifier.width(6.dp))
                Text(if (uiState.runtimeStatus.isRunning) "Stop Guest Runtime" else "Start Guest Runtime")
            }
        }
    }
}

@Composable
private fun ViewportWaitingBadge(
    uiState: LauncherUiState,
    modifier: Modifier = Modifier
) {
    val combinedError = listOf(uiState.telemetry.lastRenderError, uiState.runtimeStatus.lastGeError)
        .filter { it.isNotBlank() }
        .joinToString(" | ")
    val message = if (combinedError.isNotBlank()) {
        "Render / GE error: $combinedError"
    } else {
        "Runtime active (GE lists: ${uiState.runtimeStatus.geListExecutions}, draws: ${uiState.runtimeStatus.geDrawCalls}) — awaiting first PSP framebuffer"
    }
    Surface(
        modifier = modifier.testTag("viewport_waiting_badge"),
        shape = RoundedCornerShape(8.dp),
        color = MaterialTheme.colorScheme.background.copy(alpha = 0.85f),
        border = BorderStroke(
            1.dp,
            if (combinedError.isNotBlank()) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.outline
        )
    ) {
        Text(
            text = message,
            style = MaterialTheme.typography.labelMedium,
            color = if (combinedError.isNotBlank()) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface,
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp)
        )
    }
}

@Composable
private fun PspGePipelineCard(uiState: LauncherUiState) {
    val rs = uiState.runtimeStatus
    val tel = uiState.telemetry
    val (pillLabel, pillBg, pillFg) = when {
        tel.presentingGuestFrame -> Triple(
            "PRESENTING PSP",
            MaterialTheme.colorScheme.secondaryContainer,
            MaterialTheme.colorScheme.secondary
        )
        rs.isRunning -> Triple(
            "AWAITING FB",
            MaterialTheme.colorScheme.primaryContainer,
            MaterialTheme.colorScheme.primary
        )
        else -> Triple(
            "TESTBED IDLE",
            MaterialTheme.colorScheme.surfaceVariant,
            MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
    val fbSummary = if (rs.fbWidth > 0 && rs.fbHeight > 0) {
        "${rs.fbWidth} x ${rs.fbHeight} (stride ${rs.fbStride}, ${rs.fbPixelFormatName} @ ${rs.fbAddressHex})"
    } else {
        "Not configured (0 x 0)"
    }
    val combinedError = listOf(
        rs.lastGeError.takeIf { it.isNotBlank() }?.let { "GE: $it" },
        tel.lastRenderError.takeIf { it.isNotBlank() }?.let { "Render: $it" }
    ).filterNotNull().joinToString(" | ")

    TacticalCard(
        accentBorder = if (combinedError.isNotBlank()) {
            MaterialTheme.colorScheme.error.copy(alpha = 0.7f)
        } else {
            pillFg.copy(alpha = 0.55f)
        },
        modifier = Modifier.testTag("psp_ge_pipeline_card")
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionHeader(title = "PSP GE & Framebuffer Pipeline", modifier = Modifier.weight(1f))
            Spacer(modifier = Modifier.width(8.dp))
            StatusPill(
                label = pillLabel,
                containerColor = pillBg,
                contentColor = pillFg,
                modifier = Modifier.testTag("psp_pipeline_status_pill")
            )
        }
        Spacer(modifier = Modifier.height(8.dp))
        TelemetryRow(
            "GE Display-List Executions",
            "${rs.geListExecutions} (${rs.geDrawCalls} draws, ${rs.geBlockTransfers} xfers)"
        )
        TelemetryRow("PSP Framebuffer Dimensions", fbSummary)
        TelemetryRow("PSP Frames Produced", "${rs.pspFramesProduced}")
        TelemetryRow("PSP Frames Presented", "${tel.pspFramesPresented}")
        TelemetryRow(
            "Vulkan / GLES Upload Status",
            tel.textureUploadStatus.ifBlank { "Not uploaded" }
        )
        TelemetryRow(
            "Last GE / Render Error",
            combinedError.ifBlank { "None" },
            valueColor = if (combinedError.isNotBlank()) {
                MaterialTheme.colorScheme.error
            } else {
                MaterialTheme.colorScheme.onSurfaceVariant
            }
        )
    }
}

@Composable
private fun NativeRenderSurface(
    onSurfaceCreated: (android.view.Surface, Int, Int) -> Unit,
    onSurfaceChanged: (Int, Int) -> Unit,
    onSurfaceDestroyed: () -> Unit,
    modifier: Modifier = Modifier
) {
    AndroidView(
        modifier = modifier,
        factory = { context ->
            SurfaceView(context).apply {
                holder.addCallback(object : SurfaceHolder.Callback {
                    override fun surfaceCreated(holder: SurfaceHolder) {
                        val rect = holder.surfaceFrame
                        onSurfaceCreated(
                            holder.surface,
                            rect.width().coerceAtLeast(width.coerceAtLeast(1)),
                            rect.height().coerceAtLeast(height.coerceAtLeast(1))
                        )
                    }

                    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
                        onSurfaceChanged(width, height)
                    }

                    override fun surfaceDestroyed(holder: SurfaceHolder) {
                        onSurfaceDestroyed()
                    }
                })
            }
        }
    )
}
