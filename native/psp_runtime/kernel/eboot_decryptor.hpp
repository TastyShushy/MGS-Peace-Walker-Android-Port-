#pragma once

#include "psp_runtime/kernel/iso_image.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace pw::kernel {

struct EbootDecryptResult {
    static constexpr const char *kDefaultEntryPath = "PSP_GAME/SYSDIR/EBOOT.BIN";
    static constexpr std::size_t kPspHeaderSize = 0x150u;
    static constexpr std::size_t kElf32MinHeaderSize = 52u;
    static constexpr std::size_t kMaxEbootSizeBytes = 64u * 1024u * 1024u; // 64 MiB safety cap

    bool ok{false};
    bool already_decrypted{false};
    std::string status_code;
    std::string error_message;

    std::string source_display_name;
    std::size_t input_size{0u};
    std::uint32_t declared_elf_size{0u};
    std::uint32_t declared_psp_size{0u};
    std::uint32_t declared_comp_size{0u};
    std::uint32_t declared_data_offset{0u};
    std::uint16_t comp_attribute{0u};
    std::uint32_t tag{0u};
    std::string module_name;

    int prx_decrypt_return_code{0};
    std::size_t decrypted_size{0u};
    bool valid_elf_magic{false};
    bool gzip_compressed_output{false};
    std::string output_magic_hex;
    std::uint32_t elf_entry_point{0u};
    std::uint16_t elf_machine{0u};
    bool elf_is_mips{false};
    std::string output_sha256;

    bool wrote_output_file{false};
    std::string output_path;

    std::vector<std::uint8_t> output_bytes;
};

// Safely validates bounds/header fields, allocates a separate output buffer, invokes the
// verbatim pspdecrypt pspDecryptPRX() routine (guarded by a mutex for KIRK global state),
// and verifies the returned decrypted size and \x7FELF magic.
[[nodiscard]] EbootDecryptResult decrypt_eboot_prx_bytes(
    std::span<const std::uint8_t> input_bytes,
    std::string source_display_name = {});

// Atomically writes verified decrypted ELF bytes to app-private storage (creates parent
// directories, writes a sibling .tmp file, and renames into place).
[[nodiscard]] bool write_decrypted_elf_atomically(
    const std::filesystem::path &output_path,
    std::span<const std::uint8_t> elf_bytes,
    std::string &error_out);

// Reads PSP_GAME/SYSDIR/EBOOT.BIN from an already-opened IsoImage, decrypts and verifies
// it via decrypt_eboot_prx_bytes(), and optionally writes the verified ELF to output_elf_path.
[[nodiscard]] EbootDecryptResult decrypt_iso_eboot_from_iso(
    const IsoImage &iso,
    const std::filesystem::path &output_elf_path = {});

// Opens the ISO through the existing POSIX file descriptor path (IsoImage::from_fd, never
// reopening /proc/self/fd), reads PSP_GAME/SYSDIR/EBOOT.BIN, decrypts and verifies ELF magic,
// and optionally writes the verified ELF to app-private output_elf_path.
[[nodiscard]] EbootDecryptResult decrypt_iso_eboot_from_fd(
    int disc_fd,
    std::string display_name = {},
    const std::filesystem::path &output_elf_path = {},
    const std::filesystem::path &cache_dir = {});

// Serializes an EbootDecryptResult (excluding raw output_bytes) into JSON for JNI transport.
[[nodiscard]] std::string eboot_decrypt_result_to_json(const EbootDecryptResult &result);

// Formats a human-readable diagnostic summary of a local decryption attempt.
[[nodiscard]] std::string format_eboot_decrypt_report_text(const EbootDecryptResult &result);

} // namespace pw::kernel
