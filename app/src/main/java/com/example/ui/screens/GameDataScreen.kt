package com.example.ui.screens

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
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
import androidx.compose.material.icons.filled.FolderOpen
import androidx.compose.material.icons.filled.Memory
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Stop
import androidx.compose.material.icons.filled.VerifiedUser
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.example.R
import com.example.model.ExecutableHeaderType
import com.example.model.IsoInspectionResult
import com.example.model.RuntimeSessionStatusModel
import com.example.ui.components.SectionHeader
import com.example.ui.components.StatusPill
import com.example.ui.components.TacticalCard
import com.example.ui.components.TelemetryRow

@Composable
fun GameDataScreen(
    isoResult: IsoInspectionResult?,
    isInspecting: Boolean,
    decryptedEbootName: String?,
    isCopyingEboot: Boolean,
    runtimeStatus: RuntimeSessionStatusModel,
    onSelectIsoUri: (Uri) -> Unit,
    onSelectEbootUri: (Uri) -> Unit,
    onStartRuntime: () -> Unit,
    onStopRuntime: () -> Unit,
    onOpenViewport: () -> Unit,
    modifier: Modifier = Modifier
) {
    val pickerLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri != null) {
            onSelectIsoUri(uri)
        }
    }

    val ebootPickerLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri != null) {
            onSelectEbootUri(uri)
        }
    }

    val scrollState = rememberScrollState()
    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(scrollState)
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        Text(
            text = "Game Data & Runtime Boot",
            style = MaterialTheme.typography.headlineSmall
        )

        // Legal & Data Separation Notice
        TacticalCard(accentBorder = MaterialTheme.colorScheme.outline) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(
                    imageVector = Icons.Default.VerifiedUser,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary
                )
                Spacer(modifier = Modifier.width(8.dp))
                Text(
                    text = stringResource(R.string.legal_notice_title),
                    style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.primary
                )
            }
            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = stringResource(R.string.legal_notice_body),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Spacer(modifier = Modifier.height(12.dp))
            Button(
                onClick = { pickerLauncher.launch(arrayOf("*/*")) },
                enabled = !isInspecting,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(52.dp)
                    .testTag("select_iso_file_button"),
                shape = RoundedCornerShape(10.dp)
            ) {
                if (isInspecting) {
                    CircularProgressIndicator(
                        color = MaterialTheme.colorScheme.onPrimary,
                        strokeWidth = 2.dp
                    )
                    Spacer(modifier = Modifier.width(10.dp))
                    Text("Inspecting ISO9660 & SHA-256...")
                } else {
                    Icon(Icons.Default.FolderOpen, contentDescription = stringResource(R.string.cd_select_iso))
                    Spacer(modifier = Modifier.width(8.dp))
                    Text("Select User-Supplied PSP ISO (.iso)")
                }
            }
        }

        // Peace Walker Runtime Boot Card
        TacticalCard(
            accentBorder = when (runtimeStatus.state) {
                "RUNNING", "READY" -> MaterialTheme.colorScheme.secondary
                "ERROR" -> MaterialTheme.colorScheme.error
                else -> MaterialTheme.colorScheme.outline
            }
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                SectionHeader(title = "Peace Walker Runtime Boot", modifier = Modifier.weight(1f))
                Spacer(modifier = Modifier.width(8.dp))
                StatusPill(
                    label = runtimeStatus.state,
                    containerColor = when (runtimeStatus.state) {
                        "RUNNING", "READY" -> MaterialTheme.colorScheme.secondaryContainer
                        "ERROR" -> MaterialTheme.colorScheme.errorContainer
                        else -> MaterialTheme.colorScheme.surfaceVariant
                    },
                    contentColor = when (runtimeStatus.state) {
                        "RUNNING", "READY" -> MaterialTheme.colorScheme.secondary
                        "ERROR" -> MaterialTheme.colorScheme.error
                        else -> MaterialTheme.colorScheme.onSurfaceVariant
                    }
                )
            }
            Spacer(modifier = Modifier.height(8.dp))
            TelemetryRow("Staged EBOOT.ELF", decryptedEbootName ?: "None (will read ISO EBOOT.BIN)")
            TelemetryRow("Execution Mode", if (runtimeStatus.hasCompiledCorpus) "AOT Corpus + Interpreter" else "Interpreter + Cooperative Kernel")
            TelemetryRow("Entry / Imports", "${runtimeStatus.entryAddressHex} (${runtimeStatus.implementedImports}/${runtimeStatus.totalImports} HLE)")
            TelemetryRow("VBlank / Presented", "${runtimeStatus.vblankCount} / ${runtimeStatus.presentedFrames} frames")
            TelemetryRow("AAudio Output", if (runtimeStatus.audioActive) "Active (44.1 kHz Stereo)" else "Idle")
            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = runtimeStatus.statusMessage,
                style = MaterialTheme.typography.bodyMedium,
                color = if (runtimeStatus.state == "ERROR") MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant
            )
            Spacer(modifier = Modifier.height(12.dp))
            OutlinedButton(
                onClick = { ebootPickerLauncher.launch(arrayOf("*/*")) },
                enabled = !isCopyingEboot,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(48.dp)
                    .testTag("select_eboot_file_button"),
                shape = RoundedCornerShape(10.dp)
            ) {
                if (isCopyingEboot) {
                    CircularProgressIndicator(strokeWidth = 2.dp)
                    Spacer(modifier = Modifier.width(8.dp))
                    Text("Staging Decrypted EBOOT.ELF...")
                } else {
                    Icon(Icons.Default.Memory, contentDescription = stringResource(R.string.cd_select_eboot))
                    Spacer(modifier = Modifier.width(8.dp))
                    Text("Select Decrypted EBOOT.ELF (Optional)")
                }
            }
            Spacer(modifier = Modifier.height(8.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                if (runtimeStatus.isRunning) {
                    Button(
                        onClick = onStopRuntime,
                        modifier = Modifier
                            .weight(1f)
                            .height(48.dp)
                            .testTag("stop_runtime_button"),
                        shape = RoundedCornerShape(10.dp)
                    ) {
                        Icon(Icons.Default.Stop, contentDescription = stringResource(R.string.cd_stop_runtime))
                        Spacer(modifier = Modifier.width(6.dp))
                        Text("Stop Runtime")
                    }
                    OutlinedButton(
                        onClick = onOpenViewport,
                        modifier = Modifier
                            .weight(1f)
                            .height(48.dp)
                            .testTag("open_viewport_button"),
                        shape = RoundedCornerShape(10.dp)
                    ) {
                        Text("Open Viewport")
                    }
                } else {
                    Button(
                        onClick = onStartRuntime,
                        enabled = !isInspecting && !isCopyingEboot,
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(48.dp)
                            .testTag("launch_runtime_button"),
                        shape = RoundedCornerShape(10.dp)
                    ) {
                        Icon(Icons.Default.PlayArrow, contentDescription = stringResource(R.string.cd_launch_runtime))
                        Spacer(modifier = Modifier.width(6.dp))
                        Text("Launch Peace Walker Runtime")
                    }
                }
            }
        }

        if (isoResult == null) {
            TacticalCard {
                SectionHeader(title = "Expected Target Layout (ULUS-10509)")
                Spacer(modifier = Modifier.height(8.dp))
                TelemetryRow("Target Game ID", "ULUS-10509 (USA PSP Edition)")
                TelemetryRow("Primary Volume Descriptor", "Sector 16 (0x8000), CD001")
                TelemetryRow("Required Metadata", "PSP_GAME/PARAM.SFO")
                TelemetryRow("Primary Executable", "PSP_GAME/SYSDIR/EBOOT.BIN")
                TelemetryRow("Asset Archives", "SLOT.DAT, SLOT.KEY, STAGEDAT.PDT, BGM.PDT")
            }
        } else {
            IsoReportCard(isoResult)
        }
    }
}

@Composable
private fun IsoReportCard(res: IsoInspectionResult) {
    TacticalCard(
        accentBorder = when {
            res.errorMessage != null -> MaterialTheme.colorScheme.error
            res.isExpectedPeaceWalkerUsa -> MaterialTheme.colorScheme.secondary
            else -> MaterialTheme.colorScheme.primary
        }
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(
                text = res.fileName.ifEmpty { "Inspected ISO" },
                style = MaterialTheme.typography.titleMedium,
                modifier = Modifier.weight(1f)
            )
            StatusPill(
                label = when {
                    res.errorMessage != null -> "INVALID"
                    res.isExpectedPeaceWalkerUsa -> "ULUS-10509 MATCH"
                    else -> "OTHER PSP ISO"
                },
                containerColor = when {
                    res.errorMessage != null -> MaterialTheme.colorScheme.errorContainer
                    res.isExpectedPeaceWalkerUsa -> MaterialTheme.colorScheme.secondaryContainer
                    else -> MaterialTheme.colorScheme.primaryContainer
                },
                contentColor = when {
                    res.errorMessage != null -> MaterialTheme.colorScheme.error
                    res.isExpectedPeaceWalkerUsa -> MaterialTheme.colorScheme.secondary
                    else -> MaterialTheme.colorScheme.primary
                }
            )
        }

        if (res.errorMessage != null) {
            Spacer(modifier = Modifier.height(8.dp))
            Text(
                text = res.errorMessage,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.error
            )
            return@TacticalCard
        }

        Spacer(modifier = Modifier.height(10.dp))
        TelemetryRow("File Size", "%.2f MiB".format(res.fileSizeBytes / (1024.0 * 1024.0)))
        TelemetryRow("Volume ID", res.volumeIdentifier.ifEmpty { "N/A" })
        TelemetryRow("PARAM.SFO DISC_ID", res.discId.ifEmpty { "Unavailable" })
        TelemetryRow("PARAM.SFO TITLE", res.gameTitle.ifEmpty { "Unavailable" })
        TelemetryRow("Disc / Firmware Ver", "${res.discVersion.ifEmpty { "?" }} / PSP ${res.pspSystemVer.ifEmpty { "?" }}")
        TelemetryRow(
            label = "EBOOT.BIN Format",
            value = res.ebootHeaderType.label,
            valueColor = if (res.ebootHeaderType == ExecutableHeaderType.DECRYPTED_ELF) {
                MaterialTheme.colorScheme.secondary
            } else {
                MaterialTheme.colorScheme.primary
            }
        )
        if (res.elfEntryPointHex.isNotEmpty()) {
            TelemetryRow("ELF Entry / Arch", "${res.elfEntryPointHex} (${if (res.elfIsMips) "EM_MIPS" else "Non-MIPS"})")
        }
        if (res.ebootSha256.isNotEmpty()) {
            TelemetryRow("EBOOT SHA-256", res.ebootSha256.take(24) + "...")
        }
        if (res.paramSfoSha256.isNotEmpty()) {
            TelemetryRow("PARAM.SFO SHA-256", res.paramSfoSha256.take(24) + "...")
        }

        if (res.warnings.isNotEmpty()) {
            HorizontalDivider(modifier = Modifier.padding(vertical = 8.dp), color = MaterialTheme.colorScheme.outlineVariant)
            res.warnings.forEach { warning ->
                Row(
                    modifier = Modifier.padding(vertical = 3.dp),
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

        if (res.inspectedEntries.isNotEmpty()) {
            HorizontalDivider(modifier = Modifier.padding(vertical = 8.dp), color = MaterialTheme.colorScheme.outlineVariant)
            SectionHeader(title = "Disc Filesystem Inspection", trailingTag = "${res.inspectedEntries.size} entries")
            Spacer(modifier = Modifier.height(6.dp))
            res.inspectedEntries.forEach { entry ->
                TelemetryRow(
                    label = entry.path,
                    value = if (entry.present) {
                        "%.1f KiB @ LBA %d".format(entry.sizeBytes / 1024.0, entry.lba)
                    } else {
                        "MISSING"
                    },
                    valueColor = if (entry.present) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error
                )
            }
        }
    }
}
