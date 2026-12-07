package com.example.ui.screens

import android.content.ClipData
import android.content.ClipboardManager
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.ContentCopy
import androidx.compose.material.icons.filled.FolderOpen
import androidx.compose.material.icons.filled.LockOpen
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Security
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.PrimaryTabRow
import androidx.compose.material3.Tab
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.example.R
import com.example.model.EbootDecryptResultModel
import com.example.model.EbootHeaderDiagnosticsModel
import com.example.ui.components.SectionHeader
import com.example.ui.components.StatusPill
import com.example.ui.components.TacticalCard
import com.example.ui.components.TelemetryRow
import com.example.ui.theme.MonoFontFamily
import com.example.viewmodel.LauncherUiState

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun DiagnosticsScreen(
    uiState: LauncherUiState,
    onSelectIsoUri: (Uri) -> Unit = {},
    onRefreshEbootHeader: () -> Unit = {},
    onRunLocalEbootDecryption: () -> Unit = {},
    modifier: Modifier = Modifier
) {
    var selectedTab by rememberSaveable { mutableIntStateOf(0) }
    val tabs = listOf("GPU Probe", "EBOOT Header", "PSP Runtime", "Phases")

    Column(modifier = modifier.fillMaxSize()) {
        PrimaryTabRow(
            selectedTabIndex = selectedTab,
            containerColor = MaterialTheme.colorScheme.surface
        ) {
            tabs.forEachIndexed { idx, title ->
                Tab(
                    selected = selectedTab == idx,
                    onClick = { selectedTab = idx },
                    text = {
                        Text(
                            text = title,
                            style = MaterialTheme.typography.labelLarge,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    },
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
                1 -> EbootHeaderTab(
                    uiState = uiState,
                    onSelectIsoUri = onSelectIsoUri,
                    onRefreshEbootHeader = onRefreshEbootHeader,
                    onRunLocalEbootDecryption = onRunLocalEbootDecryption
                )
                2 -> PspRuntimeTab(uiState)
                else -> PhasesAndLicensesTab()
            }
        }
    }
}

@Composable
private fun EbootHeaderTab(
    uiState: LauncherUiState,
    onSelectIsoUri: (Uri) -> Unit,
    onRefreshEbootHeader: () -> Unit,
    onRunLocalEbootDecryption: () -> Unit
) {
    val context = LocalContext.current
    var copiedFeedback by remember(uiState.ebootDiagnostics) { mutableStateOf(false) }
    var decryptCopiedFeedback by remember(uiState.ebootDecryptResult) { mutableStateOf(false) }

    val isoPickerLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri != null) {
            onSelectIsoUri(uri)
        }
    }

    // Scope & read-only notice card
    TacticalCard(accentBorder = MaterialTheme.colorScheme.primary.copy(alpha = 0.55f)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Icon(
                imageVector = Icons.Default.Security,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary
            )
            Spacer(modifier = Modifier.width(8.dp))
            Text(
                text = "EBOOT.BIN Header & Local PRX Decryption",
                style = MaterialTheme.typography.titleMedium,
                color = MaterialTheme.colorScheme.primary
            )
        }
        Spacer(modifier = Modifier.height(6.dp))
        Text(
            text = "Inspects PSP_GAME/SYSDIR/EBOOT.BIN via the native ISO file descriptor (IsoImage::from_fd) and runs local pspDecryptPRX() verification, storing verified ELF output in app-private storage without modifying the ISO.",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        Spacer(modifier = Modifier.height(12.dp))
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Button(
                onClick = { isoPickerLauncher.launch(arrayOf("*/*")) },
                enabled = !uiState.isInspectingEbootHeader && !uiState.isInspectingIso && !uiState.isDecryptingEboot,
                modifier = Modifier
                    .weight(1f)
                    .height(48.dp)
                    .testTag("diag_select_iso_button"),
                shape = RoundedCornerShape(10.dp)
            ) {
                Icon(
                    imageVector = Icons.Default.FolderOpen,
                    contentDescription = stringResource(R.string.cd_select_iso)
                )
                Spacer(modifier = Modifier.width(6.dp))
                Text(if (uiState.selectedIsoUri == null) "Select ISO" else "Change ISO")
            }

            if (uiState.selectedIsoUri != null) {
                OutlinedButton(
                    onClick = onRefreshEbootHeader,
                    enabled = !uiState.isInspectingEbootHeader && !uiState.isInspectingIso && !uiState.isDecryptingEboot,
                    modifier = Modifier
                        .weight(1f)
                        .height(48.dp)
                        .testTag("diag_refresh_eboot_button"),
                    shape = RoundedCornerShape(10.dp)
                ) {
                    if (uiState.isInspectingEbootHeader) {
                        CircularProgressIndicator(strokeWidth = 2.dp)
                        Spacer(modifier = Modifier.width(6.dp))
                        Text("Scanning...")
                    } else {
                        Icon(
                            imageVector = Icons.Default.Refresh,
                            contentDescription = stringResource(R.string.cd_refresh_eboot_diag)
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text("Re-inspect")
                    }
                }
            }
        }

        if (uiState.selectedIsoUri != null) {
            Spacer(modifier = Modifier.height(10.dp))
            Button(
                onClick = onRunLocalEbootDecryption,
                enabled = !uiState.isDecryptingEboot && !uiState.isInspectingIso && !uiState.isInspectingEbootHeader,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(48.dp)
                    .testTag("test_local_eboot_decryption_button"),
                shape = RoundedCornerShape(10.dp)
            ) {
                if (uiState.isDecryptingEboot) {
                    CircularProgressIndicator(
                        strokeWidth = 2.dp,
                        color = MaterialTheme.colorScheme.onPrimary
                    )
                    Spacer(modifier = Modifier.width(8.dp))
                    Text("Decrypting EBOOT.BIN...")
                } else {
                    Icon(
                        imageVector = Icons.Default.LockOpen,
                        contentDescription = stringResource(R.string.cd_test_local_eboot_decrypt)
                    )
                    Spacer(modifier = Modifier.width(8.dp))
                    Text("Test Local EBOOT Decryption")
                }
            }
        }
    }

    uiState.ebootDecryptResult?.let { decryptRes ->
        EbootDecryptionResultCard(
            result = decryptRes,
            copiedFeedback = decryptCopiedFeedback,
            onCopyReport = {
                val text = decryptRes.formattedReport
                if (text.isNotBlank()) {
                    val cm = context.getSystemService(ClipboardManager::class.java)
                    cm?.setPrimaryClip(ClipData.newPlainText("EBOOT.BIN Decryption Report", text))
                    decryptCopiedFeedback = true
                }
            }
        )
    }

    val diag = uiState.ebootDiagnostics
    if (diag == null) {
        TacticalCard {
            SectionHeader(title = "Awaiting ISO Selection")
            Spacer(modifier = Modifier.height(8.dp))
            Text(
                text = "Select your user-supplied ULUS-10509 ISO above (or on the Game Data tab) to inspect PSP_GAME/SYSDIR/EBOOT.BIN, detect ~PSP vs ELF magic, read the little-endian encryption tag at 0xD0, and capture raw header bytes 0x00..0x17F.",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        return
    }

    EbootReportSummaryCard(
        diag = diag,
        copiedFeedback = copiedFeedback,
        onCopyReport = {
            val textToCopy = diag.formattedReport.ifBlank { diag.hexDump }
            if (textToCopy.isNotBlank()) {
                val cm = context.getSystemService(ClipboardManager::class.java)
                cm?.setPrimaryClip(ClipData.newPlainText("EBOOT.BIN Header Diagnostics", textToCopy))
                copiedFeedback = true
            }
        }
    )

    if (diag.hasPspHeaderFields) {
        TacticalCard {
            SectionHeader(
                title = "Verified ~PSP Header Fields",
                trailingTag = "PSP_Header (0x150 B)"
            )
            Spacer(modifier = Modifier.height(8.dp))
            TelemetryRow("Module Name (0x0A)", diag.pspModuleName.ifEmpty { "(empty)" })
            TelemetryRow("Mod Attr (0x04)", diag.pspModAttrHex)
            TelemetryRow(
                "Comp Attr (0x06)",
                "${diag.pspCompAttrHex} (${if (diag.pspIsGzipCompressed) "gzip bit0=1" else "bit0=0"})"
            )
            TelemetryRow(
                "Declared ELF Size (0x28)",
                "${diag.pspElfSize} B (0x%08X)".format(diag.pspElfSize)
            )
            TelemetryRow(
                "Declared ~PSP Size (0x2C)",
                "${diag.pspFileSize} B (0x%08X)".format(diag.pspFileSize)
            )
            TelemetryRow(
                "Declared Comp Size (0xB0)",
                "${diag.pspCompSize} B (0x%08X)".format(diag.pspCompSize)
            )
            TelemetryRow("Comp Offset (0xB4)", diag.pspCompOffsetHex)
            TelemetryRow("Boot Entry (0x30)", diag.pspBootEntryHex)
            TelemetryRow("ModInfo Offset (0x34)", diag.pspModinfoOffsetHex)
            TelemetryRow(
                "BSS Size (0x38)",
                "${diag.pspBssSize} B (0x%08X)".format(diag.pspBssSize)
            )
            TelemetryRow("Devkit Version (0x78)", diag.pspDevkitVersionHex)
            TelemetryRow("Decrypt Mode (0x7C)", diag.pspDecryptModeHex)
        }
    }

    if (diag.hexDump.isNotBlank()) {
        TacticalCard {
            SectionHeader(
                title = "Raw Header Bytes (0x00..0x17F)",
                trailingTag = "${diag.bytesRead} bytes"
            )
            Spacer(modifier = Modifier.height(8.dp))
            val hScroll = rememberScrollState()
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(
                        MaterialTheme.colorScheme.background,
                        RoundedCornerShape(8.dp)
                    )
                    .border(
                        1.dp,
                        MaterialTheme.colorScheme.outlineVariant,
                        RoundedCornerShape(8.dp)
                    )
                    .horizontalScroll(hScroll)
                    .padding(10.dp)
                    .testTag("eboot_hex_dump_box")
            ) {
                Text(
                    text = diag.hexDump,
                    fontFamily = MonoFontFamily,
                    fontSize = 11.sp,
                    lineHeight = 16.sp,
                    color = MaterialTheme.colorScheme.onSurface
                )
            }
        }
    }
}

@Composable
private fun EbootReportSummaryCard(
    diag: EbootHeaderDiagnosticsModel,
    copiedFeedback: Boolean,
    onCopyReport: () -> Unit
) {
    val isPsp = diag.magicKind.startsWith("PSP_PRX")
    val isElf = diag.magicKind.startsWith("ELF")
    val statusLabel = when {
        !diag.ok -> diag.errorStage.ifBlank { "ERROR" }
        isPsp -> "~PSP ENCRYPTED"
        isElf -> "DECRYPTED ELF"
        else -> "INSPECTED"
    }
    val (pillBg, pillFg) = when {
        !diag.ok -> MaterialTheme.colorScheme.errorContainer to MaterialTheme.colorScheme.error
        isElf -> MaterialTheme.colorScheme.secondaryContainer to MaterialTheme.colorScheme.secondary
        else -> MaterialTheme.colorScheme.primaryContainer to MaterialTheme.colorScheme.primary
    }

    TacticalCard(accentBorder = pillFg.copy(alpha = 0.65f)) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionHeader(
                title = "EBOOT.BIN Inspection Report",
                modifier = Modifier.weight(1f)
            )
            Spacer(modifier = Modifier.width(8.dp))
            StatusPill(
                label = statusLabel,
                containerColor = pillBg,
                contentColor = pillFg,
                modifier = Modifier.testTag("eboot_status_pill")
            )
        }

        Spacer(modifier = Modifier.height(10.dp))
        if (diag.isoDisplayName.isNotBlank()) {
            TelemetryRow("ISO Image", diag.isoDisplayName)
        }
        TelemetryRow("Entry Path", diag.entryPath)
        TelemetryRow(
            "Entry Found",
            if (diag.entryFound) "Yes (LBA ${diag.entryLba})" else "No",
            valueColor = if (diag.entryFound) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error
        )
        if (diag.entryFound) {
            TelemetryRow(
                "EBOOT.BIN Total Size",
                "${diag.totalSize} B (%.2f KiB)".format(diag.totalSize / 1024.0)
            )
            TelemetryRow("Header Bytes Read", "${diag.bytesRead} / 384 B (0x00..0x17F)")
        }
        TelemetryRow(
            "Magic (0x00..0x03)",
            if (diag.hasMagic) "${diag.magicHex} ('${diag.magicAscii}')" else "Unavailable"
        )
        TelemetryRow(
            "Detected Format",
            if (diag.hasMagic) diag.magicKind else "Unavailable",
            valueColor = when {
                isElf -> MaterialTheme.colorScheme.secondary
                isPsp -> MaterialTheme.colorScheme.primary
                else -> MaterialTheme.colorScheme.error
            }
        )
        TelemetryRow(
            label = "Encryption Tag (0xD0 LE)",
            value = when {
                diag.hasEncryptionTag -> "${diag.encryptionTagHex} (bytes: ${diag.encryptionTagRawBytes})"
                isElf -> "N/A (unencrypted ELF)"
                else -> "Unavailable"
            },
            valueColor = if (diag.hasEncryptionTag) {
                MaterialTheme.colorScheme.primary
            } else {
                MaterialTheme.colorScheme.onSurfaceVariant
            },
            modifier = Modifier.testTag("eboot_encryption_tag_row")
        )
        TelemetryRow(
            label = "Decryption Engine",
            value = "pspdecrypt (PRX/KIRK) — Local Test Ready",
            valueColor = MaterialTheme.colorScheme.secondary
        )

        if (diag.errorMessage.isNotBlank()) {
            HorizontalDivider(
                modifier = Modifier.padding(vertical = 8.dp),
                color = MaterialTheme.colorScheme.outlineVariant
            )
            Row(verticalAlignment = Alignment.Top) {
                Icon(
                    imageVector = Icons.Default.Warning,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.error
                )
                Spacer(modifier = Modifier.width(6.dp))
                Text(
                    text = diag.errorMessage,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.error,
                    fontWeight = FontWeight.Medium
                )
            }
        }

        if (diag.warnings.isNotEmpty()) {
            HorizontalDivider(
                modifier = Modifier.padding(vertical = 8.dp),
                color = MaterialTheme.colorScheme.outlineVariant
            )
            diag.warnings.forEach { warning ->
                Row(
                    modifier = Modifier.padding(vertical = 2.dp),
                    verticalAlignment = Alignment.Top
                ) {
                    Icon(
                        imageVector = Icons.Default.Warning,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary
                    )
                    Spacer(modifier = Modifier.width(6.dp))
                    Text(
                        text = warning,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.primary
                    )
                }
            }
        }

        if (diag.formattedReport.isNotBlank() || diag.hexDump.isNotBlank()) {
            Spacer(modifier = Modifier.height(12.dp))
            OutlinedButton(
                onClick = onCopyReport,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(48.dp)
                    .testTag("copy_eboot_report_button"),
                shape = RoundedCornerShape(10.dp)
            ) {
                Icon(
                    imageVector = Icons.Default.ContentCopy,
                    contentDescription = stringResource(R.string.cd_copy_eboot_diag)
                )
                Spacer(modifier = Modifier.width(8.dp))
                Text(if (copiedFeedback) "Diagnostic Report Copied" else "Copy Full Diagnostic Report")
            }
        }
    }
}

@Composable
private fun EbootDecryptionResultCard(
    result: EbootDecryptResultModel,
    copiedFeedback: Boolean,
    onCopyReport: () -> Unit
) {
    val statusLabel = when {
        result.ok && result.alreadyDecrypted -> "ALREADY ELF"
        result.ok && result.validElfMagic -> "VERIFIED ELF"
        else -> result.statusCode.ifBlank { "FAILED" }
    }
    val (pillBg, pillFg) = if (result.ok && result.validElfMagic) {
        MaterialTheme.colorScheme.secondaryContainer to MaterialTheme.colorScheme.secondary
    } else {
        MaterialTheme.colorScheme.errorContainer to MaterialTheme.colorScheme.error
    }

    TacticalCard(accentBorder = pillFg.copy(alpha = 0.65f)) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionHeader(
                title = "Local PRX Decryption Test Result",
                modifier = Modifier.weight(1f)
            )
            Spacer(modifier = Modifier.width(8.dp))
            StatusPill(
                label = statusLabel,
                containerColor = pillBg,
                contentColor = pillFg,
                modifier = Modifier.testTag("eboot_decrypt_status_pill")
            )
        }

        Spacer(modifier = Modifier.height(10.dp))
        TelemetryRow("Status Code", result.statusCode.ifBlank { "UNKNOWN" })
        TelemetryRow("Input EBOOT Size", "${result.inputSize} B")
        if (result.moduleName.isNotBlank()) {
            TelemetryRow("PRX Module Name", result.moduleName)
        }
        if (result.tagHex.isNotBlank() && result.tagHex != "0x00000000") {
            TelemetryRow("PRX Tag", result.tagHex)
        }
        if (!result.alreadyDecrypted) {
            TelemetryRow("pspDecryptPRX() Return", result.prxDecryptReturnCode.toString())
        }
        TelemetryRow(
            "Decrypted Output Size",
            "${result.decryptedSize} B (declared ELF: ${result.declaredElfSize} B)"
        )
        TelemetryRow(
            "Output Magic",
            if (result.outputMagicHex.isNotBlank()) {
                "${result.outputMagicHex} (${if (result.validElfMagic) "Valid \\x7FELF" else "Not ELF"})"
            } else {
                "Unavailable"
            },
            valueColor = if (result.validElfMagic) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error
        )
        if (result.validElfMagic) {
            TelemetryRow(
                "ELF Machine / Entry",
                "${result.elfMachine} (${if (result.elfIsMips) "EM_MIPS" else "non-MIPS"}) / ${result.elfEntryPointHex}"
            )
            if (result.outputSha256.isNotBlank()) {
                TelemetryRow("ELF SHA-256", result.outputSha256.take(24) + "...")
            }
        }
        if (result.wroteOutputFile && result.outputPath.isNotBlank()) {
            TelemetryRow(
                "Stored App-Private Path",
                result.outputPath,
                valueColor = MaterialTheme.colorScheme.secondary
            )
        }

        if (result.errorMessage.isNotBlank()) {
            HorizontalDivider(
                modifier = Modifier.padding(vertical = 8.dp),
                color = MaterialTheme.colorScheme.outlineVariant
            )
            Row(verticalAlignment = Alignment.Top) {
                Icon(
                    imageVector = Icons.Default.Warning,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.error
                )
                Spacer(modifier = Modifier.width(6.dp))
                Text(
                    text = result.errorMessage,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.error,
                    fontWeight = FontWeight.Medium
                )
            }
        }

        if (result.formattedReport.isNotBlank()) {
            Spacer(modifier = Modifier.height(12.dp))
            OutlinedButton(
                onClick = onCopyReport,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(48.dp)
                    .testTag("copy_eboot_decrypt_report_button"),
                shape = RoundedCornerShape(10.dp)
            ) {
                Icon(
                    imageVector = Icons.Default.ContentCopy,
                    contentDescription = stringResource(R.string.cd_copy_eboot_decrypt_report)
                )
                Spacer(modifier = Modifier.width(8.dp))
                Text(if (copiedFeedback) "Decryption Report Copied" else "Copy Decryption Report")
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
    val rs = uiState.runtimeStatus
    val tel = uiState.telemetry
    val fbSummary = if (rs.fbWidth > 0 && rs.fbHeight > 0) {
        "${rs.fbWidth} x ${rs.fbHeight} (stride ${rs.fbStride}, ${rs.fbPixelFormatName} @ ${rs.fbAddressHex})"
    } else {
        "Not configured (0 x 0)"
    }
    val combinedError = listOf(
        rs.lastGeError.takeIf { it.isNotBlank() }?.let { "GE: $it" },
        tel.lastRenderError.takeIf { it.isNotBlank() }?.let { "Render: $it" }
    ).filterNotNull().joinToString(" | ")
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
            rs.state,
            MaterialTheme.colorScheme.surfaceVariant,
            MaterialTheme.colorScheme.onSurfaceVariant
        )
    }

    TacticalCard(
        accentBorder = if (combinedError.isNotBlank()) {
            MaterialTheme.colorScheme.error.copy(alpha = 0.7f)
        } else {
            pillFg.copy(alpha = 0.55f)
        },
        modifier = Modifier.testTag("diag_psp_ge_pipeline_card")
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionHeader(title = "Live PSP GE & Framebuffer Pipeline", modifier = Modifier.weight(1f))
            Spacer(modifier = Modifier.width(8.dp))
            StatusPill(label = pillLabel, containerColor = pillBg, contentColor = pillFg)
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
        TelemetryRow("pspdecrypt (PrxDecrypter / libkirk)", "GPL-2.0 / GPL-3.0 (PPSSPP, Draan KIRK-ENGINE, OpenBSD AES, SHA-1)")
        TelemetryRow("Android NDK / Jetpack / Vulkan", "Apache-2.0 License")
    }
}
