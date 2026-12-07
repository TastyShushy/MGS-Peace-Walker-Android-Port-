#pragma once

#include "psp_runtime/kernel/iso_image.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace pw::kernel {

enum class EbootMagicKind {
    EncryptedPsp, // "~PSP" (7E 50 53 50)
    Elf,          // "\x7FELF" (7F 45 4C 46)
    Unknown,
};

struct EbootHeaderReport {
    static constexpr const char *kDefaultEntryPath = "PSP_GAME/SYSDIR/EBOOT.BIN";
    static constexpr std::uint32_t kHeaderDumpLength = 0x180u;      // 0x00..0x17F (384 bytes)
    static constexpr std::uint32_t kPspHeaderSize = 0x150u;         // Standard ~PSP header size (336 bytes)
    static constexpr std::uint32_t kPspTagOffset = 0xD0u;           // Little-endian 4-byte encryption tag
    static constexpr std::uint32_t kElf32MinHeaderSize = 52u;       // Standard ELF32 header size

    bool ok{false};
    std::string error_stage;   // Empty when ok; e.g. ISO_OPEN_FAILED, EBOOT_MISSING, FILE_TOO_SMALL, ISO_READ_FAILED, INVALID_HEADER, UNSUPPORTED_MAGIC
    std::string error_message;

    std::string iso_display_name;
    std::string entry_path{kDefaultEntryPath};
    bool entry_found{false};
    std::uint32_t entry_lba{0u};
    std::uint32_t total_size{0u};
    std::uint32_t bytes_read{0u};

    bool has_magic{false};
    std::array<std::uint8_t, 4> magic_bytes{};
    EbootMagicKind magic_kind{EbootMagicKind::Unknown};

    // 4-byte encryption tag at offset 0xD0 (little-endian), populated only for ~PSP when >= 0xD4 bytes are read.
    bool has_encryption_tag{false};
    std::uint32_t encryption_tag{0u};
    std::array<std::uint8_t, 4> encryption_tag_bytes{};

    // Verified Sony PSP ~PSP (PSP_Header, 0x150 bytes) metadata fields.
    // Populated ONLY when magic_kind == EncryptedPsp and bytes_read >= 0x150.
    bool has_psp_header_fields{false};
    std::string psp_module_name;         // 0x0A..0x25 (28 bytes, null-terminated)
    std::uint16_t psp_mod_attr{0u};      // 0x04..0x05 (LE u16)
    std::uint16_t psp_comp_attr{0u};     // 0x06..0x07 (LE u16; bit 0 = gzip compressed)
    std::uint32_t psp_elf_size{0u};      // 0x28..0x2B (LE u32, declared decompressed/decrypted ELF size)
    std::uint32_t psp_file_size{0u};     // 0x2C..0x2F (LE u32, declared total ~PSP file size incl. 0x150 header)
    std::uint32_t psp_boot_entry{0u};    // 0x30..0x33 (LE u32)
    std::uint32_t psp_modinfo_offset{0u};// 0x34..0x37 (LE u32)
    std::uint32_t psp_bss_size{0u};      // 0x38..0x3B (LE u32)
    std::uint32_t psp_devkit_version{0u};// 0x78..0x7B (LE u32)
    std::uint8_t psp_decrypt_mode{0u};   // 0x7C (u8)
    std::uint32_t psp_comp_size{0u};     // 0xB0..0xB3 (LE u32, declared compressed/encrypted payload size)
    std::uint32_t psp_comp_offset{0u};   // 0xB4..0xB7 (LE u32)

    // Raw header bytes captured from offset 0x00 through min(total_size, 0x180) - 1.
    std::vector<std::uint8_t> raw_header;

    std::vector<std::string> warnings;
};

[[nodiscard]] const char *eboot_magic_kind_to_string(EbootMagicKind kind) noexcept;

// Parses already-read header bytes (typically up to 0x180 bytes) without decryption or I/O.
[[nodiscard]] EbootHeaderReport parse_eboot_header_bytes(
    std::span<const std::uint8_t> header_bytes,
    std::uint32_t total_size,
    std::uint32_t entry_lba = 0u,
    std::string iso_display_name = {});

// Locates PSP_GAME/SYSDIR/EBOOT.BIN inside an already-opened IsoImage and reads at most
// 0x180 bytes (0x00..0x17F) via stateless pread(). Never loads the full ISO or full EBOOT.
[[nodiscard]] EbootHeaderReport inspect_eboot_header_from_iso(const IsoImage &iso);

// Opens the ISO through the existing POSIX file descriptor path (IsoImage::from_fd, never
// reopening /proc/self/fd), reads at most 0x180 bytes of PSP_GAME/SYSDIR/EBOOT.BIN, and
// returns a structured diagnostic report.
[[nodiscard]] EbootHeaderReport inspect_eboot_header_from_fd(
    int disc_fd,
    std::string display_name = {},
    const std::filesystem::path &cache_dir = {});

// Formats a hex+ASCII dump (16 bytes per line) of the captured header bytes (0x00..0x17F).
[[nodiscard]] std::string format_eboot_header_hex_dump(std::span<const std::uint8_t> bytes);

// Formats a complete human-readable diagnostic report suitable for display and sharing.
[[nodiscard]] std::string format_eboot_header_report_text(const EbootHeaderReport &report);

} // namespace pw::kernel
