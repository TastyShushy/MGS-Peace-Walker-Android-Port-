package com.example.ui.screens

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.PrimaryTabRow
import androidx.compose.material3.Tab
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.dp
import com.example.ui.components.SectionHeader
import com.example.ui.components.StatusPill
import com.example.ui.components.TacticalCard
import com.example.ui.components.TelemetryRow
import com.example.viewmodel.LauncherUiState

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun DiagnosticsScreen(
    uiState: LauncherUiState,
    modifier: Modifier = Modifier
) {
    var selectedTab by rememberSaveable { mutableIntStateOf(0) }
    val tabs = listOf("GPU Probe", "PSP Runtime", "Phases & Licenses")

    Column(modifier = modifier.fillMaxSize()) {
        PrimaryTabRow(
            selectedTabIndex = selectedTab,
            containerColor = MaterialTheme.colorScheme.surface
        ) {
            tabs.forEachIndexed { idx, title ->
                Tab(
                    selected = selectedTab == idx,
                    onClick = { selectedTab = idx },
                    text = { Text(title, style = MaterialTheme.typography.labelLarge) },
                    modifier = Modifier.testTag("diag_tab_$idx")
                )
            }
        }

        val scroll = rememberScrollState()
        Column(
            modifier = Modifier
                .fillMaxSize()
                .verticalScroll(scroll)
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            when (selectedTab) {
                0 -> GpuProbeTab(uiState)
                1 -> PspRuntimeTab(uiState)
                else -> PhasesAndLicensesTab()
            }
        }
    }
}

@Composable
private fun GpuProbeTab(uiState: LauncherUiState) {
    val gpu = uiState.gpuCaps
    val dev = uiState.deviceInfo

    TacticalCard {
        SectionHeader(title = "Vulkan & OpenGL ES Capability Probe")
        Spacer(modifier = Modifier.height(8.dp))
        TelemetryRow("Native Library (libpw_native)", if (gpu.nativeLoaded) "Loaded" else "Not Loaded")
        TelemetryRow("Vendor Classification", gpu.vendor)
        TelemetryRow("PCI Vendor / Device ID", "0x%04X / 0x%04X".format(gpu.vendorId, gpu.deviceId))
        TelemetryRow("GPU Model", gpu.deviceName)
        TelemetryRow("Driver Info", gpu.driverInfo)
        TelemetryRow("Vulkan Supported", if (gpu.vulkanSupported) "Yes (API ${gpu.vulkanVersion})" else "No")
        TelemetryRow("OpenGL ES Supported", if (gpu.glesSupported) "Yes (${gpu.glesVersionString})" else "No")
        TelemetryRow("GLES Vendor / Renderer", "${gpu.glesVendorString} / ${gpu.glesRendererString}")
        TelemetryRow("Max 2D Texture Size", "${gpu.maxTextureDimension2D} px")
        TelemetryRow("Device-Local Memory Budget", if (gpu.estimatedMemoryBudgetMb > 0) "${gpu.estimatedMemoryBudgetMb} MB" else "Unreported")
        TelemetryRow("Sampler Anisotropy", if (gpu.supportsAnisotropy) "Supported" else "Not Supported")
        TelemetryRow("ASTC / ETC2 Textures", "${if (gpu.supportsAstc) "ASTC" else "No ASTC"} / ${if (gpu.supportsEtc2) "ETC2" else "No ETC2"}")
        TelemetryRow("Software Renderer", if (gpu.isSoftwareRenderer) "Yes" else "No")
    }

    TacticalCard {
        SectionHeader(title = "Device & Display Environment")
        Spacer(modifier = Modifier.height(8.dp))
        TelemetryRow("Hardware", "${dev.manufacturer} ${dev.deviceModel}")
        TelemetryRow("Android Release", "Android ${dev.androidVersion} (API ${dev.apiLevel})")
        TelemetryRow("Supported CPU ABIs", dev.supportedAbis.joinToString(", "))
        TelemetryRow("Display Refresh Modes", dev.supportedRefreshRatesHz.joinToString(", ") { "${it.toInt()} Hz" })
        TelemetryRow("Thermal Status", dev.thermalStatusLabel)
        TelemetryRow("Process / Total RAM", "${dev.usedMemoryMb} MB / ${dev.totalMemoryMb} MB")
    }

    if (gpu.vulkanExtensions.isNotEmpty()) {
        TacticalCard {
            SectionHeader(title = "Detected Vulkan Extensions", trailingTag = "${gpu.vulkanExtensions.size} shown")
            Spacer(modifier = Modifier.height(8.dp))
            Text(
                text = gpu.vulkanExtensions.joinToString("\n"),
                style = MaterialTheme.typography.labelSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
    }
}

@Composable
private fun PspRuntimeTab(uiState: LauncherUiState) {
    TacticalCard(accentBorder = MaterialTheme.colorScheme.primary.copy(alpha = 0.5f)) {
        Text(
            text = "PSP HLE & Recompiler Compatibility Registry",
            style = MaterialTheme.typography.titleMedium,
            color = MaterialTheme.colorScheme.primary
        )
        Spacer(modifier = Modifier.height(4.dp))
        Text(
            text = "Strict 5-tier verification rule: Synthetic tests never promote any module to VERIFIED_AGAINST_ULUS10509.",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }

    uiState.pspCompatibility.forEach { entry ->
        val (bg, fg) = when (entry.status) {
            "VERIFIED_AGAINST_ULUS10509" -> MaterialTheme.colorScheme.secondaryContainer to MaterialTheme.colorScheme.secondary
            "IMPLEMENTED" -> MaterialTheme.colorScheme.secondaryContainer to MaterialTheme.colorScheme.secondary
            "PARTIALLY_IMPLEMENTED" -> MaterialTheme.colorScheme.primaryContainer to MaterialTheme.colorScheme.primary
            "REQUIRES_INVESTIGATION" -> MaterialTheme.colorScheme.surfaceVariant to MaterialTheme.colorScheme.tertiary
            else -> MaterialTheme.colorScheme.errorContainer to MaterialTheme.colorScheme.error
        }

        TacticalCard {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(entry.module, style = MaterialTheme.typography.titleMedium)
                    Text(
                        entry.category.uppercase(),
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                StatusPill(label = entry.status, containerColor = bg, contentColor = fg)
            }
            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = entry.notes,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
    }
}

@Composable
private fun PhasesAndLicensesTab() {
    val phases = listOf(
        Triple("Phase 1", "COMPLETE", "Dependency audit, licenses, technical feasibility"),
        Triple("Phase 2", "FOUNDATION READY", "ISO9660/PARAM.SFO/EBOOT validator built; awaits user ULUS-10509 dump analysis"),
        Triple("Phase 4", "COMPLETE", "Android ARM64/ARMv7 NDK + CMake + JNI foundation"),
        Triple("Phase 5", "COMPLETE", "Vulkan primary + OpenGL ES fallback test renderer & capability probe"),
        Triple("Phase 6A", "COMPLETE", "Pinned psprecomp (3fe3fb1), host pw_psp_analyzer CLI, ULUS-10509 profile & fail-closed runtime boundary"),
        Triple("Phase 6B.1", "COMPLETE", "Real 32/64MB PSP memory bus, strict segment aliases & deterministic partition allocator (synthetic tests)"),
        Triple("Phase 6B.2–6B.3", "NEXT", "ThreadMan/SysMem/IoFileMgr kernel HLE & full 128-reg VFPU prefix/matrix execution"),
        Triple("Phase 7–9", "PENDING", "Decrypted ULUS-10509 static recompilation, GE translation, first scene & gameplay"),
        Triple("Phase 10–13", "PENDING", "Audio/controls/saves, optimization, broad device matrix, release")
    )

    TacticalCard {
        SectionHeader(title = "Development Phase Status")
        Spacer(modifier = Modifier.height(8.dp))
        phases.forEachIndexed { idx, (phase, status, desc) ->
            if (idx > 0) HorizontalDivider(modifier = Modifier.padding(vertical = 8.dp), color = MaterialTheme.colorScheme.outlineVariant)
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(phase, style = MaterialTheme.typography.titleMedium)
                StatusPill(
                    label = status,
                    containerColor = if (status.contains("COMPLETE")) MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.surfaceVariant,
                    contentColor = if (status.contains("COMPLETE")) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Spacer(modifier = Modifier.height(2.dp))
            Text(desc, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }

    TacticalCard {
        SectionHeader(title = "Audited Upstream References & Licenses")
        Spacer(modifier = Modifier.height(8.dp))
        TelemetryRow("sp00nznet/psprecomp", "MIT License (C11 static recompiler & HLE reference)")
        TelemetryRow("Jayveer/Chrysalis", "MIT License (C++11 + Zlib SLOT.DAT/STAGEDAT.PDT tool)")
        TelemetryRow("psp-re.github.io", "Community documentation (PRX/ELF/NID RE hub)")
        TelemetryRow("Android NDK / Jetpack / Vulkan", "Apache-2.0 License")
        TelemetryRow("PPSSPP (Oracle Only)", "GPL-2.0 — External behavior reference ONLY; zero code copied")
    }
}
