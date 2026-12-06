package com.example.ui.screens

import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Build
import androidx.compose.material.icons.filled.FolderOpen
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Tune
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.example.R
import com.example.ui.components.SectionHeader
import com.example.ui.components.StatusPill
import com.example.ui.components.TacticalCard
import com.example.ui.components.TelemetryRow
import com.example.viewmodel.LauncherUiState

@Composable
fun HomeScreen(
    uiState: LauncherUiState,
    onOpenRenderer: () -> Unit,
    onOpenGameData: () -> Unit,
    onOpenSettings: () -> Unit,
    onOpenDiagnostics: () -> Unit,
    onRefreshProbe: () -> Unit,
    modifier: Modifier = Modifier
) {
    val scrollState = rememberScrollState()
    val gpu = uiState.gpuCaps
    val dev = uiState.deviceInfo

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(scrollState)
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        // Header Identity Block
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.weight(1f)) {
                Image(
                    painter = painterResource(id = R.drawable.pw_launcher_icon_1796478784089),
                    contentDescription = stringResource(R.string.cd_app_emblem),
                    modifier = Modifier
                        .size(52.dp)
                        .clip(RoundedCornerShape(10.dp))
                )
                Spacer(modifier = Modifier.width(12.dp))
                Column {
                    Text(
                        text = stringResource(R.string.app_name),
                        style = MaterialTheme.typography.headlineMedium,
                        color = MaterialTheme.colorScheme.onBackground
                    )
                    Text(
                        text = stringResource(R.string.app_subtitle),
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.primary
                    )
                }
            }
            IconButton(
                onClick = onRefreshProbe,
                modifier = Modifier.testTag("home_refresh_probe_button")
            ) {
                Icon(
                    imageVector = Icons.Default.Refresh,
                    contentDescription = stringResource(R.string.cd_refresh_probe),
                    tint = MaterialTheme.colorScheme.primary
                )
            }
        }

        // Honest Foundation Status Banner
        TacticalCard(accentBorder = MaterialTheme.colorScheme.primary.copy(alpha = 0.65f)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    text = stringResource(R.string.phase_banner_title),
                    style = MaterialTheme.typography.labelLarge,
                    color = MaterialTheme.colorScheme.primary
                )
                StatusPill(
                    label = if (gpu.nativeLoaded) "NDK LOADED" else "JVM FALLBACK",
                    containerColor = if (gpu.nativeLoaded) MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.errorContainer,
                    contentColor = if (gpu.nativeLoaded) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error
                )
            }
            Spacer(modifier = Modifier.height(8.dp))
            Text(
                text = stringResource(R.string.phase_banner_body),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            if (gpu.nativeError != null) {
                Spacer(modifier = Modifier.height(6.dp))
                Text(
                    text = "Native load note: ${gpu.nativeError}",
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.error
                )
            }
        }

        // Primary Actions
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Button(
                onClick = onOpenRenderer,
                modifier = Modifier
                    .weight(1f)
                    .height(52.dp)
                    .testTag("launch_renderer_test_button"),
                colors = ButtonDefaults.buttonColors(
                    containerColor = MaterialTheme.colorScheme.primary,
                    contentColor = MaterialTheme.colorScheme.onPrimary
                ),
                shape = RoundedCornerShape(10.dp)
            ) {
                Icon(Icons.Default.PlayArrow, contentDescription = null)
                Spacer(modifier = Modifier.width(6.dp))
                Text("Renderer Test", style = MaterialTheme.typography.labelLarge)
            }

            OutlinedButton(
                onClick = onOpenGameData,
                modifier = Modifier
                    .weight(1f)
                    .height(52.dp)
                    .testTag("open_iso_validator_button"),
                shape = RoundedCornerShape(10.dp)
            ) {
                Icon(Icons.Default.FolderOpen, contentDescription = null)
                Spacer(modifier = Modifier.width(6.dp))
                Text("Validate ISO", style = MaterialTheme.typography.labelLarge)
            }
        }

        // Live Detected Hardware Snapshot
        TacticalCard {
            SectionHeader(title = "Detected Hardware Telemetry", trailingTag = dev.primaryAbi.ifEmpty { "ABI" })
            Spacer(modifier = Modifier.height(8.dp))
            TelemetryRow("Device", "${dev.manufacturer} ${dev.deviceModel} (API ${dev.apiLevel})")
            TelemetryRow("GPU Vendor", gpu.vendor)
            TelemetryRow("GPU Model", gpu.deviceName)
            TelemetryRow(
                label = "Vulkan Backend",
                value = if (gpu.vulkanSupported) "Supported (API ${gpu.vulkanVersion})" else "Unavailable -> GLES Fallback",
                valueColor = if (gpu.vulkanSupported) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.primary
            )
            TelemetryRow(
                label = "OpenGL ES",
                value = if (gpu.glesSupported) "ES ${gpu.glesMajor}.${gpu.glesMinor}" else "Unavailable"
            )
            TelemetryRow("Max 2D Texture", if (gpu.maxTextureDimension2D > 0) "${gpu.maxTextureDimension2D} px" else "Unprobed")
            TelemetryRow("Display Refresh", "${dev.maxDisplayRefreshHz.toInt()} Hz max")
            TelemetryRow("Thermal Status", dev.thermalStatusLabel)
        }

        // Game Data & Config Summary
        TacticalCard {
            SectionHeader(title = "Active Configuration & Game Data")
            Spacer(modifier = Modifier.height(8.dp))
            TelemetryRow("Profile", uiState.settings.profile.label)
            TelemetryRow("Preferred Backend", uiState.settings.backendPreference.label)
            TelemetryRow("Internal Target", "${uiState.settings.resolutionTier.label} @ ${uiState.settings.fpsTarget.label}")
            HorizontalDivider(modifier = Modifier.padding(vertical = 8.dp), color = MaterialTheme.colorScheme.outlineVariant)
            val iso = uiState.isoResult
            TelemetryRow(
                label = "ULUS-10509 ISO",
                value = when {
                    iso == null -> "Not validated yet"
                    iso.isExpectedPeaceWalkerUsa -> "Verified (${iso.discId} — ${iso.ebootHeaderType.label})"
                    iso.validIso9660 -> "Other PSP ISO (${iso.discId.ifEmpty { "Unknown ID" }})"
                    else -> "Invalid ISO"
                },
                valueColor = when {
                    iso?.isExpectedPeaceWalkerUsa == true -> MaterialTheme.colorScheme.secondary
                    iso?.errorMessage != null -> MaterialTheme.colorScheme.error
                    else -> MaterialTheme.colorScheme.onSurfaceVariant
                }
            )
            Spacer(modifier = Modifier.height(8.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                OutlinedButton(
                    onClick = onOpenSettings,
                    modifier = Modifier
                        .weight(1f)
                        .height(48.dp)
                        .testTag("home_open_settings_button"),
                    shape = RoundedCornerShape(10.dp)
                ) {
                    Icon(Icons.Default.Tune, contentDescription = null)
                    Spacer(modifier = Modifier.width(6.dp))
                    Text("Graphics Config")
                }
                OutlinedButton(
                    onClick = onOpenDiagnostics,
                    modifier = Modifier
                        .weight(1f)
                        .height(48.dp)
                        .testTag("home_open_diagnostics_button"),
                    shape = RoundedCornerShape(10.dp)
                ) {
                    Icon(Icons.Default.Build, contentDescription = null)
                    Spacer(modifier = Modifier.width(6.dp))
                    Text("Compat Table")
                }
            }
        }
    }
}
