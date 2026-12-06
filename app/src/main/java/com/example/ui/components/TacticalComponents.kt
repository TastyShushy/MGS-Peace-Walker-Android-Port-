package com.example.ui.components

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.example.model.DeviceEnvironmentInfo
import com.example.model.FrameTelemetryModel
import com.example.model.GpuCapabilitiesModel
import com.example.ui.theme.MonoFontFamily

@Composable
fun TacticalCard(
    modifier: Modifier = Modifier,
    accentBorder: Color = MaterialTheme.colorScheme.outline,
    content: @Composable ColumnScope.() -> Unit
) {
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = RoundedCornerShape(12.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, accentBorder)
    ) {
        Column(
            modifier = Modifier.padding(16.dp),
            content = content
        )
    }
}

@Composable
fun StatusPill(
    label: String,
    containerColor: Color,
    contentColor: Color,
    modifier: Modifier = Modifier
) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(6.dp),
        color = containerColor,
        border = BorderStroke(1.dp, contentColor.copy(alpha = 0.45f))
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelSmall,
            fontWeight = FontWeight.SemiBold,
            color = contentColor,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
    }
}

@Composable
fun SectionHeader(
    title: String,
    trailingTag: String? = null,
    modifier: Modifier = Modifier
) {
    Row(
        modifier = modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = title.uppercase(),
            style = MaterialTheme.typography.labelLarge,
            color = MaterialTheme.colorScheme.primary
        )
        if (trailingTag != null) {
            Text(
                text = trailingTag,
                style = MaterialTheme.typography.labelSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
    }
}

@Composable
fun TelemetryRow(
    label: String,
    value: String,
    valueColor: Color = MaterialTheme.colorScheme.onSurface,
    modifier: Modifier = Modifier
) {
    Row(
        modifier = modifier
            .fillMaxWidth()
            .padding(vertical = 4.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.weight(0.45f)
        )
        Spacer(modifier = Modifier.width(8.dp))
        Text(
            text = value,
            style = MaterialTheme.typography.labelMedium,
            fontFamily = MonoFontFamily,
            color = valueColor,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(0.55f)
        )
    }
}

@Composable
fun PerformanceOverlayHud(
    telemetry: FrameTelemetryModel,
    frameTimeHistoryMs: List<Float>,
    gpuCaps: GpuCapabilitiesModel,
    deviceInfo: DeviceEnvironmentInfo,
    modifier: Modifier = Modifier
) {
    val surfaceColor = MaterialTheme.colorScheme.background.copy(alpha = 0.84f)
    val borderColor = MaterialTheme.colorScheme.primary.copy(alpha = 0.65f)
    val amber = MaterialTheme.colorScheme.primary
    val emerald = MaterialTheme.colorScheme.secondary
    val muted = MaterialTheme.colorScheme.onSurfaceVariant

    Column(
        modifier = modifier
            .testTag("performance_overlay_hud")
            .background(surfaceColor, RoundedCornerShape(10.dp))
            .border(1.dp, borderColor, RoundedCornerShape(10.dp))
            .padding(10.dp)
            .width(248.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(
                text = "HUD // ${telemetry.activeBackend.uppercase()}",
                style = MaterialTheme.typography.labelSmall,
                color = amber,
                fontWeight = FontWeight.Bold
            )
            Text(
                text = "%.1f FPS".format(telemetry.currentFps),
                style = MaterialTheme.typography.labelMedium,
                color = emerald,
                fontWeight = FontWeight.Bold
            )
        }

        Spacer(modifier = Modifier.height(6.dp))

        // Live Frame-Time Sparkline Canvas
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(44.dp)
                .background(
                    MaterialTheme.colorScheme.surface.copy(alpha = 0.7f),
                    RoundedCornerShape(6.dp)
                )
                .padding(4.dp)
        ) {
            Canvas(modifier = Modifier.matchParentSize()) {
                val w = size.width
                val h = size.height
                if (w <= 1f || h <= 1f) return@Canvas

                // 16.67ms (60 FPS) reference line
                val maxScaleMs = 40f
                val ref60Y = h - (16.67f / maxScaleMs).coerceIn(0f, 1f) * h
                drawLine(
                    color = muted.copy(alpha = 0.35f),
                    start = Offset(0f, ref60Y),
                    end = Offset(w, ref60Y),
                    strokeWidth = 1.5f
                )

                if (frameTimeHistoryMs.size >= 2) {
                    val path = Path()
                    val stepX = w / (frameTimeHistoryMs.size - 1).coerceAtLeast(1)
                    frameTimeHistoryMs.forEachIndexed { idx, ms ->
                        val x = idx * stepX
                        val norm = (ms / maxScaleMs).coerceIn(0f, 1f)
                        val y = h - norm * h
                        if (idx == 0) path.moveTo(x, y) else path.lineTo(x, y)
                    }
                    drawPath(
                        path = path,
                        color = amber,
                        style = Stroke(width = 2.5f, cap = StrokeCap.Round)
                    )
                }
            }
        }

        Spacer(modifier = Modifier.height(6.dp))
        HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
        Spacer(modifier = Modifier.height(4.dp))

        OverlayLine("Avg FPS", "%.1f (%.2f ms)".format(telemetry.averageFps, telemetry.lastFrameTimeMs))
        OverlayLine("Internal", "${telemetry.internalWidth}x${telemetry.internalHeight} (${"%.0f".format(telemetry.dynamicScale * 100)}%)")
        OverlayLine("Output", "${telemetry.outputWidth}x${telemetry.outputHeight}")
        OverlayLine("GPU", gpuCaps.deviceName.take(22))
        OverlayLine("GPU Time", if (telemetry.gpuTimingAvailable) "Active" else "N/A (unexposed)")
        OverlayLine("Memory", "${deviceInfo.usedMemoryMb} / ${deviceInfo.totalMemoryMb} MB")
        OverlayLine("Thermal", deviceInfo.thermalStatusLabel)
        OverlayLine("Pacing", telemetry.framePacingMode.take(24))
    }
}

@Composable
private fun OverlayLine(label: String, value: String) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 1.dp),
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        Text(
            text = value,
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
    }
}
