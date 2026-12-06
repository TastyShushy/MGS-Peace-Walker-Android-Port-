package com.example.data

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import com.example.model.ExecutableHeaderType
import com.example.model.IsoEntryInfo
import com.example.model.IsoInspectionResult
import java.io.FileInputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel
import java.security.MessageDigest

interface RandomAccessIsoSource {
    val sizeBytes: Long
    fun readAt(offset: Long, length: Int): ByteArray
}

class ByteArrayIsoSource(private val data: ByteArray) : RandomAccessIsoSource {
    override val sizeBytes: Long = data.size.toLong()
    override fun readAt(offset: Long, length: Int): ByteArray {
        if (offset < 0 || offset >= data.size || length <= 0) return ByteArray(0)
        val actual = minOf(length.toLong(), data.size.toLong() - offset).toInt()
        return data.copyOfRange(offset.toInt(), offset.toInt() + actual)
    }
}

class FileChannelIsoSource(private val channel: FileChannel) : RandomAccessIsoSource {
    override val sizeBytes: Long = channel.size()
    override fun readAt(offset: Long, length: Int): ByteArray {
        if (offset < 0 || offset >= sizeBytes || length <= 0) return ByteArray(0)
        val actual = minOf(length.toLong(), sizeBytes - offset).toInt()
        val buf = ByteBuffer.allocate(actual)
        var pos = offset
        while (buf.hasRemaining()) {
            val read = channel.read(buf, pos)
            if (read <= 0) break
            pos += read
        }
        return if (buf.position() == actual) buf.array() else buf.array().copyOf(buf.position())
    }
}

object PspIsoInspector {

    private const val SECTOR_SIZE = 2048L
    private const val PVD_SECTOR = 16L
    private const val EXPECTED_DISC_ID = "ULUS10509"

    private data class DirRecord(
        val name: String,
        val lba: Long,
        val sizeBytes: Long,
        val isDirectory: Boolean
    )

    fun inspectUri(context: Context, uri: Uri): IsoInspectionResult {
        val displayName = resolveDisplayName(context, uri)
        return runCatching {
            context.contentResolver.openFileDescriptor(uri, "r")?.use { pfd ->
                FileInputStream(pfd.fileDescriptor).use { fis ->
                    inspectSource(FileChannelIsoSource(fis.channel), displayName)
                }
            } ?: IsoInspectionResult(
                fileName = displayName,
                errorMessage = "Unable to open selected file descriptor via Storage Access Framework."
            )
        }.getOrElse { err ->
            IsoInspectionResult(
                fileName = displayName,
                errorMessage = "ISO inspection failed: ${err.message}"
            )
        }
    }

    fun inspectSource(source: RandomAccessIsoSource, fileName: String): IsoInspectionResult {
        if (source.sizeBytes < (PVD_SECTOR + 1) * SECTOR_SIZE) {
            return IsoInspectionResult(
                fileName = fileName,
                fileSizeBytes = source.sizeBytes,
                errorMessage = "File is smaller than an ISO9660 Primary Volume Descriptor (< 34 KiB)."
            )
        }

        val pvd = source.readAt(PVD_SECTOR * SECTOR_SIZE, SECTOR_SIZE.toInt())
        if (pvd.size < 190 || pvd[0].toInt() != 0x01 ||
            String(pvd, 1, 5, Charsets.US_ASCII) != "CD001"
        ) {
            return IsoInspectionResult(
                fileName = fileName,
                fileSizeBytes = source.sizeBytes,
                errorMessage = "Invalid ISO9660 header at sector 16 (missing '\\x01CD001'). Compressed CSO/CHD images must be decompressed to standard ISO first."
            )
        }

        val volumeId = String(pvd, 40, 32, Charsets.US_ASCII).trim()
        // Root Directory Record starts at byte 156 in Primary Volume Descriptor
        val rootLba = readUInt32LE(pvd, 156 + 2)
        val rootLen = readUInt32LE(pvd, 156 + 10)

        val rootEntries = readDirectory(source, rootLba, rootLen)
        val pspGameDir = rootEntries.firstOrNull { it.isDirectory && it.name.equals("PSP_GAME", ignoreCase = true) }
            ?: return IsoInspectionResult(
                validIso9660 = true,
                fileName = fileName,
                fileSizeBytes = source.sizeBytes,
                volumeIdentifier = volumeId,
                missingRequiredFiles = listOf("PSP_GAME/"),
                errorMessage = "Valid ISO9660 image, but missing PSP_GAME directory. Not a PSP UMD disc image."
            )

        val pspGameEntries = readDirectory(source, pspGameDir.lba, pspGameDir.sizeBytes)
        val paramSfoRec = pspGameEntries.firstOrNull { !it.isDirectory && it.name.equals("PARAM.SFO", ignoreCase = true) }
        val sysDirRec = pspGameEntries.firstOrNull { it.isDirectory && it.name.equals("SYSDIR", ignoreCase = true) }
        val usrDirRec = pspGameEntries.firstOrNull { it.isDirectory && it.name.equals("USRDIR", ignoreCase = true) }

        val sysEntries = sysDirRec?.let { readDirectory(source, it.lba, it.sizeBytes) }.orEmpty()
        val usrEntries = usrDirRec?.let { readDirectory(source, it.lba, it.sizeBytes) }.orEmpty()

        val ebootRec = sysEntries.firstOrNull { !it.isDirectory && it.name.equals("EBOOT.BIN", ignoreCase = true) }
        val bootRec = sysEntries.firstOrNull { !it.isDirectory && it.name.equals("BOOT.BIN", ignoreCase = true) }

        val missing = mutableListOf<String>()
        val warnings = mutableListOf<String>()
        val inspected = mutableListOf<IsoEntryInfo>()

        fun recordEntry(path: String, rec: DirRecord?, required: Boolean) {
            inspected += IsoEntryInfo(
                path = path,
                sizeBytes = rec?.sizeBytes ?: 0L,
                lba = rec?.lba ?: 0L,
                present = rec != null
            )
            if (required && rec == null) missing += path
        }

        recordEntry("PSP_GAME/PARAM.SFO", paramSfoRec, required = true)
        recordEntry("PSP_GAME/SYSDIR/EBOOT.BIN", ebootRec, required = true)
        recordEntry("PSP_GAME/SYSDIR/BOOT.BIN", bootRec, required = false)

        // Expected Peace Walker asset archives inside PSP_GAME/USRDIR (and subdirectories if unpacked)
        val expectedArchives = listOf("SLOT.DAT", "SLOT.KEY", "STAGEDAT.PDT", "BGM.PDT", "DATA.BIN")
        for (archiveName in expectedArchives) {
            val found = usrEntries.firstOrNull { !it.isDirectory && it.name.equals(archiveName, ignoreCase = true) }
            if (found != null) {
                recordEntry("PSP_GAME/USRDIR/$archiveName", found, required = false)
            }
        }
        // Also list first 12 USRDIR files so developer sees actual disc layout
        usrEntries
            .filter { !it.isDirectory }
            .take(12)
            .forEach { entry ->
                val fullPath = "PSP_GAME/USRDIR/${entry.name}"
                if (inspected.none { it.path.equals(fullPath, ignoreCase = true) }) {
                    inspected += IsoEntryInfo(fullPath, entry.sizeBytes, entry.lba, true)
                }
            }

        var discId = ""
        var title = ""
        var discVersion = ""
        var pspSysVer = ""
        var paramSha256 = ""

        if (paramSfoRec != null && paramSfoRec.sizeBytes in 20L..524288L) {
            val sfoBytes = source.readAt(paramSfoRec.lba * SECTOR_SIZE, paramSfoRec.sizeBytes.toInt())
            paramSha256 = sha256Hex(sfoBytes)
            val sfoMap = parseParamSfo(sfoBytes)
            discId = sfoMap["DISC_ID"].orEmpty()
            title = sfoMap["TITLE"].orEmpty()
            discVersion = sfoMap["DISC_VERSION"].orEmpty()
            pspSysVer = sfoMap["PSP_SYSTEM_VER"].orEmpty()
        }

        var headerType = ExecutableHeaderType.MISSING
        var elfEntryHex = ""
        var elfIsMips = false
        var ebootSha256 = ""

        if (ebootRec != null) {
            val hdr = source.readAt(ebootRec.lba * SECTOR_SIZE, minOf(ebootRec.sizeBytes, 64L).toInt())
            if (hdr.size >= 4) {
                val b0 = hdr[0].toInt() and 0xFF
                val b1 = hdr[1].toInt() and 0xFF
                val b2 = hdr[2].toInt() and 0xFF
                val b3 = hdr[3].toInt() and 0xFF
                when {
                    b0 == 0x7E && b1 == 0x50 && b2 == 0x53 && b3 == 0x50 -> {
                        headerType = ExecutableHeaderType.ENCRYPTED_PSP_PRX
                        warnings += "EBOOT.BIN is Sony KIRK-encrypted (~PSP). Decryption on owned hardware/toolchain is required prior to static recompilation."
                    }
                    b0 == 0x7F && b1 == 0x45 && b2 == 0x4C && b3 == 0x46 -> {
                        headerType = ExecutableHeaderType.DECRYPTED_ELF
                        if (hdr.size >= 28) {
                            val eMachine = readUInt16LE(hdr, 18)
                            val eEntry = readUInt32LE(hdr, 24)
                            elfIsMips = (eMachine == 8) // EM_MIPS
                            elfEntryHex = "0x%08X".format(eEntry)
                        }
                    }
                    else -> {
                        headerType = ExecutableHeaderType.UNKNOWN
                        warnings += "EBOOT.BIN header magic (0x%02X%02X%02X%02X) is neither ~PSP nor ELF.".format(b0, b1, b2, b3)
                    }
                }
            }
            // Hash EBOOT.BIN (bounded at 32 MiB to keep UI responsive)
            if (ebootRec.sizeBytes in 1L..(32L * 1024L * 1024L)) {
                ebootSha256 = sha256Range(source, ebootRec.lba * SECTOR_SIZE, ebootRec.sizeBytes)
            }
        }

        val normalizedDiscId = discId.replace("-", "").uppercase()
        val isExpectedPw = normalizedDiscId == EXPECTED_DISC_ID
        if (discId.isNotEmpty() && !isExpectedPw) {
            warnings += "Detected DISC_ID '$discId' does not match target Peace Walker USA ('ULUS10509')."
        }

        return IsoInspectionResult(
            validIso9660 = true,
            isExpectedPeaceWalkerUsa = isExpectedPw,
            fileName = fileName,
            fileSizeBytes = source.sizeBytes,
            volumeIdentifier = volumeId,
            discId = discId,
            gameTitle = title,
            discVersion = discVersion,
            pspSystemVer = pspSysVer,
            ebootHeaderType = headerType,
            elfEntryPointHex = elfEntryHex,
            elfIsMips = elfIsMips,
            ebootSha256 = ebootSha256,
            paramSfoSha256 = paramSha256,
            inspectedEntries = inspected,
            missingRequiredFiles = missing,
            warnings = warnings
        )
    }

    internal fun parseParamSfo(bytes: ByteArray): Map<String, String> {
        if (bytes.size < 20) return emptyMap()
        if (bytes[0].toInt() != 0x00 || bytes[1].toInt() != 0x50 ||
            bytes[2].toInt() != 0x53 || bytes[3].toInt() != 0x46
        ) {
            return emptyMap()
        }
        val keyTableStart = readUInt32LE(bytes, 8).toInt()
        val dataTableStart = readUInt32LE(bytes, 12).toInt()
        val entryCount = readUInt32LE(bytes, 16).toInt()
        if (entryCount <= 0 || entryCount > 512) return emptyMap()

        val result = linkedMapOf<String, String>()
        for (i in 0 until entryCount) {
            val base = 20 + i * 16
            if (base + 16 > bytes.size) break
            val keyOffset = readUInt16LE(bytes, base)
            val dataFmt = readUInt16LE(bytes, base + 2)
            val dataLen = readUInt32LE(bytes, base + 4).toInt()
            val dataOffset = readUInt32LE(bytes, base + 12).toInt()

            val keyStart = keyTableStart + keyOffset
            if (keyStart >= bytes.size) continue
            var keyEnd = keyStart
            while (keyEnd < bytes.size && bytes[keyEnd].toInt() != 0) keyEnd++
            val key = String(bytes, keyStart, keyEnd - keyStart, Charsets.UTF_8)

            val valStart = dataTableStart + dataOffset
            if (valStart >= bytes.size) continue
            val safeLen = minOf(dataLen, bytes.size - valStart)
            val value = when (dataFmt) {
                0x0204, 0x0004 -> {
                    String(bytes, valStart, safeLen, Charsets.UTF_8).trimEnd('\u0000')
                }
                0x0404 -> {
                    if (safeLen >= 4) readUInt32LE(bytes, valStart).toString() else ""
                }
                else -> ""
            }
            if (key.isNotEmpty()) {
                result[key] = value
            }
        }
        return result
    }

    private fun readDirectory(source: RandomAccessIsoSource, lba: Long, length: Long): List<DirRecord> {
        val safeLen = minOf(length, 256L * 1024L).toInt()
        if (safeLen <= 0) return emptyList()
        val raw = source.readAt(lba * SECTOR_SIZE, safeLen)
        val out = mutableListOf<DirRecord>()
        var offset = 0
        while (offset < raw.size) {
            val recordLen = raw[offset].toInt() and 0xFF
            if (recordLen == 0) {
                // ISO9660 records do not cross 2048-byte sector boundaries; jump to next sector
                val nextSector = ((offset / SECTOR_SIZE.toInt()) + 1) * SECTOR_SIZE.toInt()
                if (nextSector >= raw.size) break
                offset = nextSector
                continue
            }
            if (offset + recordLen > raw.size || recordLen < 34) break
            val recLba = readUInt32LE(raw, offset + 2)
            val recSize = readUInt32LE(raw, offset + 10)
            val flags = raw[offset + 25].toInt() and 0xFF
            val nameLen = raw[offset + 32].toInt() and 0xFF
            if (offset + 33 + nameLen <= raw.size && nameLen > 0) {
                val rawName = String(raw, offset + 33, nameLen, Charsets.US_ASCII)
                val isSpecial = nameLen == 1 && (raw[offset + 33].toInt() == 0 || raw[offset + 33].toInt() == 1)
                if (!isSpecial) {
                    val cleanName = rawName.substringBefore(';')
                    out += DirRecord(
                        name = cleanName,
                        lba = recLba,
                        sizeBytes = recSize,
                        isDirectory = (flags and 0x02) != 0
                    )
                }
            }
            offset += recordLen
        }
        return out
    }

    private fun readUInt16LE(buf: ByteArray, offset: Int): Int {
        return ByteBuffer.wrap(buf, offset, 2).order(ByteOrder.LITTLE_ENDIAN).short.toInt() and 0xFFFF
    }

    private fun readUInt32LE(buf: ByteArray, offset: Int): Long {
        return ByteBuffer.wrap(buf, offset, 4).order(ByteOrder.LITTLE_ENDIAN).int.toLong() and 0xFFFFFFFFL
    }

    private fun sha256Hex(data: ByteArray): String {
        val digest = MessageDigest.getInstance("SHA-256").digest(data)
        return digest.joinToString("") { "%02x".format(it) }
    }

    private fun sha256Range(source: RandomAccessIsoSource, startOffset: Long, length: Long): String {
        val md = MessageDigest.getInstance("SHA-256")
        var remaining = length
        var pos = startOffset
        val chunkSize = 65536
        while (remaining > 0) {
            val toRead = minOf(chunkSize.toLong(), remaining).toInt()
            val chunk = source.readAt(pos, toRead)
            if (chunk.isEmpty()) break
            md.update(chunk)
            pos += chunk.size
            remaining -= chunk.size
        }
        return md.digest().joinToString("") { "%02x".format(it) }
    }

    private fun resolveDisplayName(context: Context, uri: Uri): String {
        return runCatching {
            context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
                ?.use { cursor ->
                    if (cursor.moveToFirst()) cursor.getString(0) else null
                }
        }.getOrNull() ?: uri.lastPathSegment ?: "selected.iso"
    }
}
