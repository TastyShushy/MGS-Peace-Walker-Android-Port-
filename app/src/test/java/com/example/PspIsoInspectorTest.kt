package com.example

import com.example.data.ByteArrayIsoSource
import com.example.data.PspIsoInspector
import com.example.model.ExecutableHeaderType
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

class PspIsoInspectorTest {

    @Test
    fun `rejects truncated non-iso file with clear error`() {
        val result = PspIsoInspector.inspectSource(ByteArrayIsoSource(ByteArray(1024)), "broken.iso")
        assertFalse(result.validIso9660)
        assertNotNull(result.errorMessage)
    }

    @Test
    fun `parses synthetic ULUS10509 ISO with encrypted PSP PRX EBOOT`() {
        val sfo = buildSyntheticParamSfo(
            mapOf(
                "DISC_ID" to "ULUS10509",
                "TITLE" to "METAL GEAR SOLID PEACE WALKER",
                "DISC_VERSION" to "1.00",
                "PSP_SYSTEM_VER" to "6.20"
            )
        )
        // Encrypted ~PSP header magic
        val eboot = byteArrayOf(0x7E, 0x50, 0x53, 0x50, 0x00, 0x00, 0x00, 0x00) + ByteArray(64)
        val iso = buildMinimalPspIso("ULUS10509", sfo, eboot)

        val result = PspIsoInspector.inspectSource(ByteArrayIsoSource(iso), "ULUS10509.iso")

        assertNull(result.errorMessage)
        assertTrue(result.validIso9660)
        assertTrue(result.isExpectedPeaceWalkerUsa)
        assertEquals("ULUS10509", result.discId)
        assertEquals("METAL GEAR SOLID PEACE WALKER", result.gameTitle)
        assertEquals("6.20", result.pspSystemVer)
        assertEquals(ExecutableHeaderType.ENCRYPTED_PSP_PRX, result.ebootHeaderType)
        assertEquals(64, result.ebootSha256.length)
        assertEquals(64, result.paramSfoSha256.length)
        assertTrue(result.warnings.any { it.contains("KIRK-encrypted") })
    }

    @Test
    fun `parses decrypted MIPS ELF EBOOT and warns on non-Peace Walker DISC_ID`() {
        val sfo = buildSyntheticParamSfo(
            mapOf(
                "DISC_ID" to "ULUS99999",
                "TITLE" to "TEST HOMEBREW",
                "DISC_VERSION" to "1.00",
                "PSP_SYSTEM_VER" to "6.60"
            )
        )
        val elf = ByteArray(64)
        elf[0] = 0x7F; elf[1] = 0x45; elf[2] = 0x4C; elf[3] = 0x46 // \x7FELF
        ByteBuffer.wrap(elf, 18, 2).order(ByteOrder.LITTLE_ENDIAN).putShort(8) // EM_MIPS
        ByteBuffer.wrap(elf, 24, 4).order(ByteOrder.LITTLE_ENDIAN).putInt(0x08804000)

        val iso = buildMinimalPspIso("TESTVOL", sfo, elf)
        val result = PspIsoInspector.inspectSource(ByteArrayIsoSource(iso), "test.iso")

        assertNull(result.errorMessage)
        assertTrue(result.validIso9660)
        assertFalse(result.isExpectedPeaceWalkerUsa)
        assertEquals(ExecutableHeaderType.DECRYPTED_ELF, result.ebootHeaderType)
        assertTrue(result.elfIsMips)
        assertEquals("0x08804000", result.elfEntryPointHex)
        assertTrue(result.warnings.any { it.contains("does not match target Peace Walker USA") })
    }

    private fun buildSyntheticParamSfo(entries: Map<String, String>): ByteArray {
        val sorted = entries.entries.toList()
        val keyStream = ByteArrayOutputStream()
        val dataStream = ByteArrayOutputStream()
        val keyOffsets = mutableListOf<Int>()
        val dataOffsets = mutableListOf<Int>()
        val dataLengths = mutableListOf<Int>()

        for ((k, v) in sorted) {
            keyOffsets += keyStream.size()
            keyStream.write(k.toByteArray(Charsets.UTF_8))
            keyStream.write(0)

            dataOffsets += dataStream.size()
            val vBytes = v.toByteArray(Charsets.UTF_8) + byteArrayOf(0)
            dataLengths += vBytes.size
            dataStream.write(vBytes)
            while (dataStream.size() % 4 != 0) dataStream.write(0)
        }
        while (keyStream.size() % 4 != 0) keyStream.write(0)

        val keyTableStart = 20 + sorted.size * 16
        val dataTableStart = keyTableStart + keyStream.size()
        val totalSize = dataTableStart + dataStream.size()
        val buf = ByteBuffer.allocate(totalSize).order(ByteOrder.LITTLE_ENDIAN)

        buf.put(byteArrayOf(0x00, 0x50, 0x53, 0x46)) // \x00PSF
        buf.putInt(0x00000101)
        buf.putInt(keyTableStart)
        buf.putInt(dataTableStart)
        buf.putInt(sorted.size)

        for (i in sorted.indices) {
            buf.putShort(keyOffsets[i].toShort())
            buf.putShort(0x0204.toShort()) // UTF-8 null terminated
            buf.putInt(dataLengths[i])
            buf.putInt(dataLengths[i])
            buf.putInt(dataOffsets[i])
        }
        buf.put(keyStream.toByteArray())
        buf.put(dataStream.toByteArray())
        return buf.array()
    }

    private fun buildMinimalPspIso(volumeId: String, paramSfo: ByteArray, eboot: ByteArray): ByteArray {
        // Layout:
        // Sector 16: PVD
        // Sector 17: Root dir (contains PSP_GAME @ sector 18)
        // Sector 18: PSP_GAME dir (contains PARAM.SFO @ 21, SYSDIR @ 19, USRDIR @ 20)
        // Sector 19: SYSDIR dir (contains EBOOT.BIN @ 22)
        // Sector 20: USRDIR dir (contains SLOT.DAT @ 23)
        // Sector 21: PARAM.SFO data
        // Sector 22: EBOOT.BIN data
        // Sector 23: SLOT.DAT placeholder data
        val sectorSize = 2048
        val image = ByteArray(24 * sectorSize)

        // PVD at sector 16
        val pvdOff = 16 * sectorSize
        image[pvdOff] = 0x01
        "CD001".toByteArray(Charsets.US_ASCII).copyInto(image, pvdOff + 1)
        volumeId.padEnd(32, ' ').take(32).toByteArray(Charsets.US_ASCII).copyInto(image, pvdOff + 40)
        // Root dir record inside PVD at +156
        writeDirRecord(image, pvdOff + 156, "\u0000", lba = 17, size = sectorSize, isDir = true)

        // Sector 17: Root directory
        var pos = 17 * sectorSize
        pos += writeDirRecord(image, pos, "PSP_GAME", lba = 18, size = sectorSize, isDir = true)

        // Sector 18: PSP_GAME
        pos = 18 * sectorSize
        pos += writeDirRecord(image, pos, "PARAM.SFO;1", lba = 21, size = paramSfo.size, isDir = false)
        pos += writeDirRecord(image, pos, "SYSDIR", lba = 19, size = sectorSize, isDir = true)
        pos += writeDirRecord(image, pos, "USRDIR", lba = 20, size = sectorSize, isDir = true)

        // Sector 19: SYSDIR
        pos = 19 * sectorSize
        pos += writeDirRecord(image, pos, "EBOOT.BIN;1", lba = 22, size = eboot.size, isDir = false)

        // Sector 20: USRDIR
        pos = 20 * sectorSize
        writeDirRecord(image, pos, "SLOT.DAT;1", lba = 23, size = 128, isDir = false)

        // File payloads
        paramSfo.copyInto(image, 21 * sectorSize)
        eboot.copyInto(image, 22 * sectorSize)

        return image
    }

    private fun writeDirRecord(
        buf: ByteArray,
        offset: Int,
        name: String,
        lba: Int,
        size: Int,
        isDir: Boolean
    ): Int {
        val nameBytes = name.toByteArray(Charsets.US_ASCII)
        var recLen = 33 + nameBytes.size
        if (recLen % 2 != 0) recLen++
        buf[offset] = recLen.toByte()
        ByteBuffer.wrap(buf, offset + 2, 4).order(ByteOrder.LITTLE_ENDIAN).putInt(lba)
        ByteBuffer.wrap(buf, offset + 10, 4).order(ByteOrder.LITTLE_ENDIAN).putInt(size)
        buf[offset + 25] = if (isDir) 0x02 else 0x00
        buf[offset + 32] = nameBytes.size.toByte()
        nameBytes.copyInto(buf, offset + 33)
        return recLen
    }
}
