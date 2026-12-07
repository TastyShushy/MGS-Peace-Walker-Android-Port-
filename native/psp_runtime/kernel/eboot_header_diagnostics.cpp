#include "psp_runtime/kernel/eboot_header_diagnostics.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <iomanip>
#include <sstream>

namespace pw::kernel {

namespace {

constexpr std::uint16_t read_le16(std::span<const std::uint8_t> buf, std::size_t off) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(buf[off + 0u]) |
        (static_cast<std::uint16_t>(buf[off + 1u]) << 8u));
}

constexpr std::uint32_t read_le32(std::span<const std::uint8_t> buf, std::size_t off) noexcept {
    return static_cast<std::uint32_t>(buf[off + 0u]) |
           (static_cast<std::uint32_t>(buf[off + 1u]) << 8u) |
           (static_cast<std::uint32_t>(buf[off + 2u]) << 16u) |
           (static_cast<std::uint32_t>(buf[off + 3u]) << 24u);
}

std::string format_bytes_hex(std::span<const std::uint8_t> bytes) {
    std::ostringstream os;
    os << std::uppercase << std::hex << std::setfill('0');
    for (std::size_t i = 0u; i < bytes.size(); ++i) {
        if (i > 0u) os << ' ';
        os << std::setw(2) << static_cast<unsigned>(bytes[i]);
    }
    return os.str();
}

std::string format_bytes_ascii(std::span<const std::uint8_t> bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (std::uint8_t b : bytes) {
        out.push_back((b >= 0x20u && b <= 0x7Eu) ? static_cast<char>(b) : '.');
    }
    return out;
}

std::string extract_cstr_sanitized(std::span<const std::uint8_t> buf, std::size_t off, std::size_t max_len) {
    std::string out;
    out.reserve(max_len);
    for (std::size_t i = 0u; i < max_len && (off + i) < buf.size(); ++i) {
        const std::uint8_t b = buf[off + i];
        if (b == 0u) break;
        out.push_back((b >= 0x20u && b <= 0x7Eu) ? static_cast<char>(b) : '.');
    }
    return out;
}

std::string format_u32_hex(std::uint32_t value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", value);
    return std::string(buf);
}

std::string format_u16_hex(std::uint16_t value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%04X", value);
    return std::string(buf);
}

std::string format_u8_hex(std::uint8_t value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%02X", value);
    return std::string(buf);
}

} // namespace

const char *eboot_magic_kind_to_string(EbootMagicKind kind) noexcept {
    switch (kind) {
        case EbootMagicKind::EncryptedPsp: return "PSP_PRX (~PSP)";
        case EbootMagicKind::Elf: return "ELF (\\x7FELF)";
        case EbootMagicKind::Unknown:
        default: return "UNKNOWN";
    }
}

EbootHeaderReport parse_eboot_header_bytes(
    std::span<const std::uint8_t> header_bytes,
    std::uint32_t total_size,
    std::uint32_t entry_lba,
    std::string iso_display_name) {
    EbootHeaderReport report{};
    report.iso_display_name = std::move(iso_display_name);
    report.entry_path = EbootHeaderReport::kDefaultEntryPath;
    report.entry_found = true;
    report.entry_lba = entry_lba;
    report.total_size = total_size;

    const std::size_t capture_len = std::min<std::size_t>(
        header_bytes.size(), EbootHeaderReport::kHeaderDumpLength);
    report.raw_header.assign(header_bytes.begin(), header_bytes.begin() + static_cast<std::ptrdiff_t>(capture_len));
    report.bytes_read = static_cast<std::uint32_t>(capture_len);

    if (total_size < 4u || capture_len < 4u) {
        report.ok = false;
        report.error_stage = "FILE_TOO_SMALL";
        report.error_message =
            "EBOOT.BIN is too small to contain a 4-byte executable magic (" +
            std::to_string(total_size) + " bytes total, " +
            std::to_string(capture_len) + " bytes read).";
        return report;
    }

    report.has_magic = true;
    for (std::size_t i = 0u; i < 4u; ++i) {
        report.magic_bytes[i] = report.raw_header[i];
    }

    const bool is_psp =
        report.magic_bytes[0] == 0x7Eu &&
        report.magic_bytes[1] == 0x50u &&
        report.magic_bytes[2] == 0x53u &&
        report.magic_bytes[3] == 0x50u;
    const bool is_elf =
        report.magic_bytes[0] == 0x7Fu &&
        report.magic_bytes[1] == 0x45u &&
        report.magic_bytes[2] == 0x4Cu &&
        report.magic_bytes[3] == 0x46u;

    if (is_psp) {
        report.magic_kind = EbootMagicKind::EncryptedPsp;
    } else if (is_elf) {
        report.magic_kind = EbootMagicKind::Elf;
    } else {
        report.magic_kind = EbootMagicKind::Unknown;
        report.ok = false;
        report.error_stage = "UNSUPPORTED_MAGIC";
        report.error_message =
            "Unsupported or unknown EBOOT.BIN magic: " +
            format_bytes_hex(report.magic_bytes) + " ('" +
            format_bytes_ascii(report.magic_bytes) +
            "'). Expected ~PSP (7E 50 53 50) or ELF (7F 45 4C 46).";
        return report;
    }

    if (report.magic_kind == EbootMagicKind::EncryptedPsp) {
        if (capture_len >= EbootHeaderReport::kPspTagOffset + 4u) {
            report.has_encryption_tag = true;
            report.encryption_tag = read_le32(report.raw_header, EbootHeaderReport::kPspTagOffset);
            for (std::size_t i = 0u; i < 4u; ++i) {
                report.encryption_tag_bytes[i] = report.raw_header[EbootHeaderReport::kPspTagOffset + i];
            }
        }

        if (total_size < EbootHeaderReport::kPspHeaderSize || capture_len < EbootHeaderReport::kPspHeaderSize) {
            report.ok = false;
            report.error_stage = "FILE_TOO_SMALL";
            report.error_message =
                "~PSP EBOOT.BIN is truncated: expected at least 0x150 (336) header bytes, found " +
                std::to_string(total_size) + " bytes total (" +
                std::to_string(capture_len) + " bytes read).";
            return report;
        }

        // Standard Sony PSP ~PSP (PSP_Header, 0x150 bytes) verified offsets:
        //   0x04 mod_attr (u16), 0x06 comp_attr (u16), 0x0A..0x25 modname[28],
        //   0x28 elf_size (u32), 0x2C psp_size (u32), 0x30 boot_entry (u32),
        //   0x34 modinfo_offset (u32), 0x38 bss_size (u32), 0x78 devkit_version (u32),
        //   0x7C decrypt_mode (u8), 0xB0 comp_size (u32), 0xB4 comp_offset (u32),
        //   0xD0 tag (u32 LE).
        report.has_psp_header_fields = true;
        report.psp_mod_attr = read_le16(report.raw_header, 0x04u);
        report.psp_comp_attr = read_le16(report.raw_header, 0x06u);
        report.psp_module_name = extract_cstr_sanitized(report.raw_header, 0x0Au, 28u);
        report.psp_elf_size = read_le32(report.raw_header, 0x28u);
        report.psp_file_size = read_le32(report.raw_header, 0x2Cu);
        report.psp_boot_entry = read_le32(report.raw_header, 0x30u);
        report.psp_modinfo_offset = read_le32(report.raw_header, 0x34u);
        report.psp_bss_size = read_le32(report.raw_header, 0x38u);
        report.psp_devkit_version = read_le32(report.raw_header, 0x78u);
        report.psp_decrypt_mode = report.raw_header[0x7Cu];
        report.psp_comp_size = read_le32(report.raw_header, 0xB0u);
        report.psp_comp_offset = read_le32(report.raw_header, 0xB4u);

        // Validate internal header consistency (flag invalid/corrupt headers cleanly).
        if (report.psp_file_size != 0u && report.psp_file_size < EbootHeaderReport::kPspHeaderSize) {
            report.ok = false;
            report.error_stage = "INVALID_HEADER";
            report.error_message =
                "Invalid ~PSP header: declared psp_size (" + std::to_string(report.psp_file_size) +
                " bytes) is smaller than the 0x150-byte ~PSP header.";
            return report;
        }
        if (report.psp_file_size > total_size) {
            report.ok = false;
            report.error_stage = "INVALID_HEADER";
            report.error_message =
                "Invalid ~PSP header: declared psp_size (" + std::to_string(report.psp_file_size) +
                " bytes) exceeds EBOOT.BIN total size (" + std::to_string(total_size) + " bytes).";
            return report;
        }
        if (report.psp_comp_size > total_size) {
            report.ok = false;
            report.error_stage = "INVALID_HEADER";
            report.error_message =
                "Invalid ~PSP header: declared comp_size (" + std::to_string(report.psp_comp_size) +
                " bytes) exceeds EBOOT.BIN total size (" + std::to_string(total_size) + " bytes).";
            return report;
        }
        if (capture_len < EbootHeaderReport::kHeaderDumpLength) {
            report.warnings.push_back(
                "EBOOT.BIN is shorter than 0x180 bytes (" + std::to_string(capture_len) +
                " bytes captured); raw header dump covers 0x00.." +
                format_u16_hex(static_cast<std::uint16_t>(capture_len - 1u)) + ".");
        }
        report.ok = true;
        return report;
    }

    // ELF magic path (\x7FELF)
    if (total_size < EbootHeaderReport::kElf32MinHeaderSize || capture_len < EbootHeaderReport::kElf32MinHeaderSize) {
        report.ok = false;
        report.error_stage = "FILE_TOO_SMALL";
        report.error_message =
            "ELF EBOOT.BIN is truncated: expected at least 52 bytes for ELF32 header, found " +
            std::to_string(total_size) + " bytes total (" +
            std::to_string(capture_len) + " bytes read).";
        return report;
    }
    if (capture_len < EbootHeaderReport::kHeaderDumpLength) {
        report.warnings.push_back(
            "EBOOT.BIN is shorter than 0x180 bytes (" + std::to_string(capture_len) +
            " bytes captured).");
    }
    report.ok = true;
    return report;
}

EbootHeaderReport inspect_eboot_header_from_iso(const IsoImage &iso) {
    EbootHeaderReport report{};
    report.iso_display_name = iso.display_name();
    report.entry_path = EbootHeaderReport::kDefaultEntryPath;

    if (!iso.is_open()) {
        report.ok = false;
        report.error_stage = "ISO_OPEN_FAILED";
        report.error_message = "ISO image is not open.";
        return report;
    }

    const auto entry = iso.find(EbootHeaderReport::kDefaultEntryPath);
    if (!entry.has_value()) {
        report.ok = false;
        report.error_stage = "EBOOT_MISSING";
        report.error_message = "PSP_GAME/SYSDIR/EBOOT.BIN was not found in the ISO9660 filesystem.";
        return report;
    }
    if (entry->directory) {
        report.ok = false;
        report.error_stage = "INVALID_HEADER";
        report.error_message = "PSP_GAME/SYSDIR/EBOOT.BIN resolved to a directory instead of a file.";
        return report;
    }

    report.entry_found = true;
    report.entry_lba = entry->lba;
    report.total_size = entry->size;

    const std::uint64_t file_offset =
        static_cast<std::uint64_t>(entry->lba) * static_cast<std::uint64_t>(IsoImage::kSectorSize);
    const std::uint32_t to_read = std::min<std::uint32_t>(entry->size, EbootHeaderReport::kHeaderDumpLength);

    if (to_read == 0u) {
        return parse_eboot_header_bytes({}, entry->size, entry->lba, iso.display_name());
    }

    if (file_offset >= iso.size_bytes() || (file_offset + to_read) > iso.size_bytes()) {
        report.ok = false;
        report.error_stage = "ISO_READ_FAILED";
        report.error_message =
            "ISO read failure: PSP_GAME/SYSDIR/EBOOT.BIN at LBA " + std::to_string(entry->lba) +
            " (offset " + std::to_string(file_offset) + ") extends past ISO image size (" +
            std::to_string(iso.size_bytes()) + " bytes).";
        return report;
    }

    std::vector<std::uint8_t> header_buf(to_read, 0u);
    const std::size_t got = iso.read(file_offset, header_buf);
    if (got < to_read) {
        report.ok = false;
        report.error_stage = "ISO_READ_FAILED";
        report.error_message =
            "ISO read failure while reading PSP_GAME/SYSDIR/EBOOT.BIN header: expected " +
            std::to_string(to_read) + " bytes at LBA " + std::to_string(entry->lba) +
            ", read " + std::to_string(got) + " bytes.";
        report.raw_header.assign(header_buf.begin(), header_buf.begin() + static_cast<std::ptrdiff_t>(got));
        report.bytes_read = static_cast<std::uint32_t>(got);
        return report;
    }

    return parse_eboot_header_bytes(header_buf, entry->size, entry->lba, iso.display_name());
}

EbootHeaderReport inspect_eboot_header_from_fd(
    int disc_fd,
    std::string display_name,
    const std::filesystem::path &cache_dir) {
    EbootHeaderReport report{};
    report.iso_display_name = display_name;
    report.entry_path = EbootHeaderReport::kDefaultEntryPath;

    try {
        auto iso = IsoImage::from_fd(disc_fd, std::move(display_name), cache_dir);
        if (!iso || !iso->is_open()) {
            report.ok = false;
            report.error_stage = "ISO_OPEN_FAILED";
            report.error_message = "Failed to open ISO image from file descriptor.";
            return report;
        }
        return inspect_eboot_header_from_iso(*iso);
    } catch (const std::exception &ex) {
        report.ok = false;
        report.error_stage = "ISO_OPEN_FAILED";
        report.error_message = ex.what();
        return report;
    }
}

std::string format_eboot_header_hex_dump(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) {
        return "(no header bytes available)";
    }

    std::ostringstream os;
    char line_prefix[16];
    for (std::size_t row = 0u; row < bytes.size(); row += 16u) {
        if (row > 0u) os << '\n';
        std::snprintf(line_prefix, sizeof(line_prefix), "%04X: ", static_cast<unsigned>(row));
        os << line_prefix;

        for (std::size_t col = 0u; col < 16u; ++col) {
            if (col == 8u) os << ' ';
            if (row + col < bytes.size()) {
                char hex_byte[4];
                std::snprintf(hex_byte, sizeof(hex_byte), "%02X ", static_cast<unsigned>(bytes[row + col]));
                os << hex_byte;
            } else {
                os << "   ";
            }
        }
        os << '|';
        for (std::size_t col = 0u; col < 16u && (row + col) < bytes.size(); ++col) {
            const std::uint8_t b = bytes[row + col];
            os << ((b >= 0x20u && b <= 0x7Eu) ? static_cast<char>(b) : '.');
        }
        os << '|';
    }
    return os.str();
}

std::string format_eboot_header_report_text(const EbootHeaderReport &report) {
    std::ostringstream os;
    os << "=== PSP EBOOT.BIN HEADER DIAGNOSTICS (READ-ONLY) ===\n";
    os << "Status             : " << (report.ok ? "OK" : ("ERROR (" + report.error_stage + ")")) << "\n";
    if (!report.iso_display_name.empty()) {
        os << "ISO Image          : " << report.iso_display_name << "\n";
    }
    os << "ISO Entry Path     : " << report.entry_path << "\n";
    os << "Entry Found        : " << (report.entry_found ? "Yes" : "No") << "\n";
    if (report.entry_found) {
        os << "ISO Sector (LBA)   : " << report.entry_lba << "\n";
        os << "EBOOT.BIN Size     : " << report.total_size << " bytes ("
           << std::fixed << std::setprecision(2)
           << (static_cast<double>(report.total_size) / 1024.0) << " KiB)\n";
        os << "Header Bytes Read  : " << report.bytes_read << " / "
           << EbootHeaderReport::kHeaderDumpLength << " bytes (0x00..0x17F)\n";
    }

    if (report.has_magic) {
        os << "Magic (0x00..0x03) : " << format_bytes_hex(report.magic_bytes)
           << " ('" << format_bytes_ascii(report.magic_bytes) << "')\n";
        os << "Detected Format    : " << eboot_magic_kind_to_string(report.magic_kind) << "\n";
    } else {
        os << "Magic (0x00..0x03) : Unavailable\n";
        os << "Detected Format    : Unavailable\n";
    }

    if (report.has_encryption_tag) {
        os << "Tag @ 0xD0 (LE u32): " << format_u32_hex(report.encryption_tag)
           << " (raw bytes: " << format_bytes_hex(report.encryption_tag_bytes) << ")\n";
    } else if (report.magic_kind == EbootMagicKind::Elf) {
        os << "Tag @ 0xD0 (LE u32): N/A (unencrypted ELF header)\n";
    } else {
        os << "Tag @ 0xD0 (LE u32): Unavailable\n";
    }

    if (report.has_psp_header_fields) {
        const bool is_gzip = (report.psp_comp_attr & 0x0001u) != 0u;
        os << "\n--- Verified ~PSP Header Fields (PSP_Header, 0x150 bytes) ---\n";
        os << "Module Name (0x0A) : " << (report.psp_module_name.empty() ? "(empty)" : report.psp_module_name) << "\n";
        os << "Mod Attr    (0x04) : " << format_u16_hex(report.psp_mod_attr) << "\n";
        os << "Comp Attr   (0x06) : " << format_u16_hex(report.psp_comp_attr)
           << (is_gzip ? " (bit0=1: gzip compressed)" : " (bit0=0: uncompressed)") << "\n";
        os << "ELF Size    (0x28) : " << report.psp_elf_size << " bytes ("
           << format_u32_hex(report.psp_elf_size) << ") [declared decompressed/decrypted ELF size]\n";
        os << "PSP Size    (0x2C) : " << report.psp_file_size << " bytes ("
           << format_u32_hex(report.psp_file_size) << ") [declared total ~PSP size incl. 0x150 header]\n";
        os << "Comp Size   (0xB0) : " << report.psp_comp_size << " bytes ("
           << format_u32_hex(report.psp_comp_size) << ") [declared encrypted/compressed payload size]\n";
        os << "Comp Offset (0xB4) : " << format_u32_hex(report.psp_comp_offset) << "\n";
        os << "Boot Entry  (0x30) : " << format_u32_hex(report.psp_boot_entry) << "\n";
        os << "ModInfo Off (0x34) : " << format_u32_hex(report.psp_modinfo_offset) << "\n";
        os << "BSS Size    (0x38) : " << report.psp_bss_size << " bytes ("
           << format_u32_hex(report.psp_bss_size) << ")\n";
        os << "Devkit Ver  (0x78) : " << format_u32_hex(report.psp_devkit_version) << "\n";
        os << "DecryptMode (0x7C) : " << format_u8_hex(report.psp_decrypt_mode) << "\n";
    }

    if (!report.error_message.empty()) {
        os << "\nError              : " << report.error_message << "\n";
    }

    if (!report.warnings.empty()) {
        os << "\nWarnings:\n";
        for (const auto &w : report.warnings) {
            os << "  - " << w << "\n";
        }
    }

    os << "\nDecryption Status  : NOT IMPLEMENTED (diagnostic header inspection only)\n";

    if (!report.raw_header.empty()) {
        os << "\n--- Raw Header Bytes (0x00..0x17F, " << report.raw_header.size() << " bytes) ---\n";
        os << format_eboot_header_hex_dump(report.raw_header) << "\n";
    }

    return os.str();
}

} // namespace pw::kernel
