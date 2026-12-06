package com.example.ui.screens

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.dp
import com.example.model.FpsTarget
import com.example.model.GraphicsBackendPreference
import com.example.model.LauncherSettings
import com.example.model.PerformanceProfile
import com.example.model.ResolutionTier
import com.example.ui.components.SectionHeader
import com.example.ui.components.StatusPill
import com.example.ui.components.TacticalCard
import com.example.viewmodel.LauncherUiState

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SettingsScreen(
    uiState: LauncherUiState,
    onApplyProfile: (PerformanceProfile) -> Unit,
    onUpdateSettings: ((LauncherSettings) -> LauncherSettings) -> Unit,
    modifier: Modifier = Modifier
) {
    val settings = uiState.settings
    val gpu = uiState.gpuCaps
    val maxHz = uiState.deviceInfo.maxDisplayRefreshHz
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
                    text = "Graphics & Performance",
                    style = MaterialTheme.typography.headlineSmall
                )
                Text(
                    text = if (settings.advancedMode) "Advanced Mode (Manual Overrides)" else "Simple Mode (Hardware-Safe Presets)",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    text = "Advanced",
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(end = 8.dp)
                )
                Switch(
                    checked = settings.advancedMode,
                    onCheckedChange = { checked ->
                        onUpdateSettings { it.copy(advancedMode = checked) }
                    },
                    modifier = Modifier.testTag("advanced_mode_switch")
                )
            }
        }

        // Performance Profiles
        TacticalCard {
            SectionHeader(title = "Performance Profiles", trailingTag = "AUTO-GATED BY GPU")
            Spacer(modifier = Modifier.height(10.dp))
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                PerformanceProfile.entries.forEach { profile ->
                    val selected = settings.profile == profile
                    Surface(
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = 56.dp)
                            .testTag("profile_card_${profile.name.lowercase()}")
                            .clickable { onApplyProfile(profile) },
                        shape = RoundedCornerShape(10.dp),
                        color = if (selected) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceVariant,
                        border = BorderStroke(
                            1.dp,
                            if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline
                        )
                    ) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 14.dp, vertical = 10.dp),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Column(modifier = Modifier.weight(1f)) {
                                Text(
                                    text = profile.label,
                                    style = MaterialTheme.typography.titleMedium,
                                    color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface
                                )
                                Text(
                                    text = profile.summary,
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant
                                )
                            }
                            if (selected) {
                                StatusPill(
                                    label = "ACTIVE",
                                    containerColor = MaterialTheme.colorScheme.secondaryContainer,
                                    contentColor = MaterialTheme.colorScheme.secondary
                                )
                            }
                        }
                    }
                }
            }
            Spacer(modifier = Modifier.height(8.dp))
            Text(
                text = "Note: Ultra targets are automatically clamped to your detected GPU memory, texture limit, and display refresh rate. No hardware performance is guaranteed without on-device benchmarking.",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }

        // Overlay Toggle (available in both modes)
        TacticalCard {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text("In-Renderer Performance Overlay", style = MaterialTheme.typography.titleMedium)
                    Text(
                        "Displays real FPS, frame-time sparkline, resolution, memory, and thermal state.",
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                Switch(
                    checked = settings.showPerformanceOverlay,
                    onCheckedChange = { enabled ->
                        onUpdateSettings { it.copy(showPerformanceOverlay = enabled) }
                    },
                    modifier = Modifier.testTag("settings_overlay_switch")
                )
            }
        }

        if (settings.advancedMode) {
            // Backend Selection
            TacticalCard {
                SectionHeader(title = "Rendering Backend")
                Spacer(modifier = Modifier.height(8.dp))
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    GraphicsBackendPreference.entries.forEach { pref ->
                        val supported = pref != GraphicsBackendPreference.VULKAN || gpu.vulkanSupported || !gpu.nativeLoaded
                        FilterChip(
                            selected = settings.backendPreference == pref,
                            onClick = {
                                onUpdateSettings {
                                    it.copy(backendPreference = pref, profile = PerformanceProfile.CUSTOM)
                                }
                            },
                            enabled = supported,
                            label = {
                                Text(if (supported) pref.label else "${pref.label} (Unavailable)")
                            },
                            modifier = Modifier.testTag("settings_backend_${pref.name.lowercase()}")
                        )
                    }
                }
            }

            // Internal Resolution Tiers (strictly hardware-gated)
            TacticalCard {
                SectionHeader(title = "Internal Render Resolution", trailingTag = "MAX TEX: ${gpu.maxTextureDimension2D}px")
                Spacer(modifier = Modifier.height(10.dp))
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    ResolutionTier.entries.forEach { tier ->
                        val avail = gpu.evaluateResolutionSupport(tier)
                        val selected = settings.resolutionTier == tier
                        Surface(
                            modifier = Modifier
                                .fillMaxWidth()
                                .heightIn(min = 48.dp)
                                .testTag("res_tier_${tier.name.lowercase()}")
                                .then(
                                    if (avail.supported) {
                                        Modifier.clickable {
                                            onUpdateSettings {
                                                it.copy(resolutionTier = tier, profile = PerformanceProfile.CUSTOM)
                                            }
                                        }
                                    } else {
                                        Modifier
                                    }
                                ),
                            shape = RoundedCornerShape(8.dp),
                            color = when {
                                !avail.supported -> MaterialTheme.colorScheme.background
                                selected -> MaterialTheme.colorScheme.primaryContainer
                                else -> MaterialTheme.colorScheme.surfaceVariant
                            },
                            border = BorderStroke(
                                1.dp,
                                when {
                                    !avail.supported -> MaterialTheme.colorScheme.outlineVariant
                                    selected -> MaterialTheme.colorScheme.primary
                                    else -> MaterialTheme.colorScheme.outline
                                }
                            )
                        ) {
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(horizontal = 12.dp, vertical = 10.dp),
                                horizontalArrangement = Arrangement.SpaceBetween,
                                verticalAlignment = Alignment.CenterVertically
                            ) {
                                Column(modifier = Modifier.weight(1f)) {
                                    Text(
                                        text = tier.label,
                                        style = MaterialTheme.typography.titleMedium,
                                        color = if (avail.supported) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurfaceVariant
                                    )
                                    Text(
                                        text = avail.reason,
                                        style = MaterialTheme.typography.labelSmall,
                                        color = if (avail.supported) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.error
                                    )
                                }
                                StatusPill(
                                    label = when {
                                        !avail.supported -> "UNAVAILABLE"
                                        selected -> "SELECTED"
                                        else -> "AVAILABLE"
                                    },
                                    containerColor = when {
                                        !avail.supported -> MaterialTheme.colorScheme.errorContainer
                                        selected -> MaterialTheme.colorScheme.secondaryContainer
                                        else -> MaterialTheme.colorScheme.surface
                                    },
                                    contentColor = when {
                                        !avail.supported -> MaterialTheme.colorScheme.error
                                        selected -> MaterialTheme.colorScheme.secondary
                                        else -> MaterialTheme.colorScheme.onSurfaceVariant
                                    }
                                )
                            }
                        }
                    }
                }

                HorizontalDivider(modifier = Modifier.padding(vertical = 12.dp), color = MaterialTheme.colorScheme.outlineVariant)

                // Scale Slider & Dynamic Resolution
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Text("Resolution Scale Multiplier", style = MaterialTheme.typography.titleMedium)
                    Text(
                        "${"%.0f".format(settings.resolutionScale * 100)}%",
                        style = MaterialTheme.typography.labelLarge,
                        color = MaterialTheme.colorScheme.primary
                    )
                }
                Slider(
                    value = settings.resolutionScale,
                    onValueChange = { v ->
                        onUpdateSettings { it.copy(resolutionScale = v, profile = PerformanceProfile.CUSTOM) }
                    },
                    valueRange = 0.5f..1.5f,
                    steps = 9,
                    modifier = Modifier.testTag("resolution_scale_slider")
                )

                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text("Dynamic Resolution Scaling", style = MaterialTheme.typography.titleMedium)
                        Text(
                            "Steps down render scale automatically when frame time exceeds target budget.",
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                    Switch(
                        checked = settings.dynamicResolution,
                        onCheckedChange = { enabled ->
                            onUpdateSettings { it.copy(dynamicResolution = enabled, profile = PerformanceProfile.CUSTOM) }
                        },
                        modifier = Modifier.testTag("dynamic_res_switch")
                    )
                }
            }

            // FPS Target & Anisotropy
            TacticalCard {
                SectionHeader(title = "Frame-Rate Target & Filtering", trailingTag = "${maxHz.toInt()} Hz PANEL")
                Spacer(modifier = Modifier.height(10.dp))
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    FpsTarget.entries.forEach { target ->
                        val avail = gpu.evaluateFpsSupport(target, maxHz)
                        FilterChip(
                            selected = settings.fpsTarget == target,
                            onClick = {
                                onUpdateSettings { it.copy(fpsTarget = target, profile = PerformanceProfile.CUSTOM) }
                            },
                            enabled = avail.supported,
                            label = {
                                Text(if (avail.supported) target.label else "${target.label} (N/A)")
                            },
                            modifier = Modifier.testTag("settings_fps_${target.fps}")
                        )
                    }
                }

                HorizontalDivider(modifier = Modifier.padding(vertical = 12.dp), color = MaterialTheme.colorScheme.outlineVariant)

                Text(
                    text = if (gpu.supportsAnisotropy) "Anisotropic Texture Filtering" else "Anisotropic Filtering (Unavailable on GPU)",
                    style = MaterialTheme.typography.titleMedium
                )
                Spacer(modifier = Modifier.height(8.dp))
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(1, 2, 4, 8, 16).forEach { level ->
                        val enabled = level == 1 || gpu.supportsAnisotropy
                        FilterChip(
                            selected = settings.anisotropicLevel == level,
                            onClick = {
                                onUpdateSettings { it.copy(anisotropicLevel = level, profile = PerformanceProfile.CUSTOM) }
                            },
                            enabled = enabled,
                            label = { Text(if (level == 1) "Off (1x)" else "${level}x") },
                            modifier = Modifier.testTag("settings_aniso_$level")
                        )
                    }
                }
            }
        }
    }
}
