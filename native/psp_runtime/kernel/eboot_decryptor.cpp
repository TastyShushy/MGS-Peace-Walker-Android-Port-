#include "psp_runtime/kernel/eboot_decryptor.hpp"

#include "PrxDecrypter.h"
#include "psprecomp/sha256.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <system_error>

namespace pw::kernel {

namespace {

std::mutex &kirk_prx_mutex() {
    static std::mutex mutex;
    return mutex;
}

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

constexpr std::int32_t read_le32_signed(std::span<const std::uint8_t> buf, std::size_t off) noexcept {
    return static_cast<std::int32_t>(read_le32(buf, off));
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

std::string format_magic_hex(std::span<const std::uint8_t> bytes) {
    const std::size_t n = std::min<std::size_t>(bytes.size(), 4u);
    if (n == 0u) return "";
    std::ostringstream os;
    os << std::uppercase << std::hex << std::setfill('0');
    for (std::size_t i = 0u; i < n; ++i) {
        if (i > 0u) os << ' ';
        os << std::setw(2) << static_cast<unsigned>(bytes[i]);
    }
    return os.str();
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

std::string escape_json(const std::string &in) {
    std::string out;
    out.reserve(in.size() + 8u);
    for (char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20u) {
                    char esc[8];
                    std::snprintf(esc, sizeof(esc), "\\u%04X", static_cast<unsigned char>(c));
                    out += esc;
                } else {
                    out += c;
                }
                break;
        }
    }
    return out;
}

bool has_psp_magic(std::span<const std::uint8_t> b) noexcept {
    return b.size() >= 4u &&
           b[0] == 0x7Eu && b[1] == 0x50u && b[2] == 0x53u && b[3] == 0x50u;
}

bool has_elf_magic(std::span<const std::uint8_t> b) noexcept {
    return b.size() >= 4u &&
           b[0] == 0x7Fu && b[1] == 0x45u && b[2] == 0x4Cu && b[3] == 0x46u;
}

bool has_gzip_magic(std::span<const std::uint8_t> b) noexcept {
    return b.size() >= 2u && b[0] == 0x1Fu && b[1] == 0x8Bu;
}

void inspect_verified_elf_header(std::span<const std::uint8_t> elf, EbootDecryptResult &result) {
    result.valid_elf_magic = true;
    // ELF32 little-endian header offsets:
    //   e_ident[4] = EI_CLASS (1 = ELFCLASS32)
    //   e_ident[5] = EI_DATA  (1 = ELFDATA2LSB)
    //   0x12 (18)  = e_machine (u16 LE; 8 = EM_MIPS)
    //   0x18 (24)  = e_entry   (u32 LE)
    const bool is_elf32_le = (elf.size() >= EbootDecryptResult::kElf32MinHeaderSize) &&
                             (elf[4] == 1u) && (elf[5] == 1u);
    if (is_elf32_le) {
        result.elf_machine = read_le16(elf, 18u);
        result.elf_entry_point = read_le32(elf, 24u);
        result.elf_is_mips = (result.elf_machine == 8u);
    }
    result.output_sha256 = psprecomp::sha256_bytes(elf);
}

const char *describe_prx_error_code(int code) noexcept {
    switch (code) {
        case -1: return "Unsupported or unknown PRX encryption tag (-1)";
        case -2: return "Non-zero reserved signature/check region (-2)";
        case -3: return "PRX header SHA-1 verification failed (-3)";
        case -4: return "KIRK CMD1 decryption or CMAC verification failed (-4)";
        default: return "pspDecryptPRX() returned a negative error code";
    }
}

} // namespace

EbootDecryptResult decrypt_eboot_prx_bytes(
    std::span<const std::uint8_t> input_bytes,
    std::string source_display_name) {
    EbootDecryptResult result{};
    result.source_display_name = std::move(source_display_name);
    result.input_size = input_bytes.size();

    if (input_bytes.empty()) {
        result.ok = false;
        result.status_code = "INPUT_EMPTY";
        result.error_message = "Input EBOOT buffer is empty.";
        return result;
    }

    if (input_bytes.size() > EbootDecryptResult::kMaxEbootSizeBytes) {
        result.ok = false;
        result.status_code = "INPUT_TOO_LARGE";
        result.error_message =
            "Input EBOOT buffer (" + std::to_string(input_bytes.size()) +
            " bytes) exceeds safety limit (" + std::to_string(EbootDecryptResult::kMaxEbootSizeBytes) +
            " bytes).";
        return result;
    }

    if (input_bytes.size() < 4u) {
        result.ok = false;
        result.status_code = "INPUT_TOO_SMALL";
        result.error_message =
            "Input EBOOT buffer is smaller than 4 bytes (" + std::to_string(input_bytes.size()) + " bytes).";
        return result;
    }

    // Pass-through if input is already an unencrypted ELF.
    if (has_elf_magic(input_bytes)) {
        result.output_magic_hex = format_magic_hex(input_bytes);
        if (input_bytes.size() < EbootDecryptResult::kElf32MinHeaderSize) {
            result.ok = false;
            result.status_code = "TRUNCATED_ELF";
            result.error_message =
                "Input starts with ELF magic but is shorter than 52 bytes (" +
                std::to_string(input_bytes.size()) + " bytes).";
            return result;
        }
        result.output_bytes.assign(input_bytes.begin(), input_bytes.end());
        result.decrypted_size = result.output_bytes.size();
        result.already_decrypted = true;
        inspect_verified_elf_header(result.output_bytes, result);
        result.ok = true;
        result.status_code = "ALREADY_DECRYPTED_ELF";
        return result;
    }

    if (!has_psp_magic(input_bytes)) {
        result.ok = false;
        result.status_code = "UNSUPPORTED_MAGIC";
        result.output_magic_hex = format_magic_hex(input_bytes);
        result.error_message =
            "Input does not start with ~PSP (7E 50 53 50) or ELF (7F 45 4C 46) magic; found " +
            result.output_magic_hex + ".";
        return result;
    }

    // Validate full 0x150-byte PSP_Header before reading any header fields.
    if (input_bytes.size() < EbootDecryptResult::kPspHeaderSize) {
        result.ok = false;
        result.status_code = "INPUT_TOO_SMALL";
        result.error_message =
            "Encrypted ~PSP buffer is smaller than the 0x150-byte PSP_Header (" +
            std::to_string(input_bytes.size()) + " bytes).";
        return result;
    }

    // Parse verified Sony PSP_Header fields safely using explicit LE reads.
    result.comp_attribute = read_le16(input_bytes, 0x06u);
    result.module_name = extract_cstr_sanitized(input_bytes, 0x0Au, 28u);
    result.declared_elf_size = read_le32(input_bytes, 0x28u);
    result.declared_psp_size = read_le32(input_bytes, 0x2Cu);
    const std::int32_t comp_size_signed = read_le32_signed(input_bytes, 0xB0u);
    result.declared_data_offset = read_le32(input_bytes, 0xB4u);
    result.tag = read_le32(input_bytes, 0xD0u);

    if (comp_size_signed <= 0) {
        result.ok = false;
        result.status_code = "INVALID_COMP_SIZE";
        result.error_message =
            "Invalid ~PSP header: comp_size at 0xB0 is non-positive (" +
            std::to_string(comp_size_signed) + ").";
        return result;
    }

    const std::uint64_t comp_size = static_cast<std::uint64_t>(comp_size_signed);
    result.declared_comp_size = static_cast<std::uint32_t>(comp_size);

    if (result.declared_psp_size != 0u && result.declared_psp_size < EbootDecryptResult::kPspHeaderSize) {
        result.ok = false;
        result.status_code = "INVALID_PRX_HEADER";
        result.error_message =
            "Invalid ~PSP header: declared psp_size (" + std::to_string(result.declared_psp_size) +
            ") is smaller than 0x150 bytes.";
        return result;
    }

    if (result.declared_data_offset > input_bytes.size()) {
        result.ok = false;
        result.status_code = "INVALID_DATA_OFFSET";
        result.error_message =
            "Invalid ~PSP header: KIRK data_offset at 0xB4 (" +
            format_u32_hex(result.declared_data_offset) + ") exceeds input size (" +
            std::to_string(input_bytes.size()) + " bytes).";
        return result;
    }

    const std::uint64_t header_plus_comp =
        static_cast<std::uint64_t>(EbootDecryptResult::kPspHeaderSize) + comp_size;
    // In pspDecryptType2/5/6, KIRK_CMD1_HEADER is placed at outbuf + 0x40, so
    // kirk_CMD1/kirk_CMD10 reads from outbuf + 0xD0 + data_offset for round_up_16(comp_size) bytes.
    const std::uint64_t kirk_payload_end =
        0xD0ull + static_cast<std::uint64_t>(result.declared_data_offset) + comp_size;

    if (header_plus_comp > input_bytes.size() || kirk_payload_end > input_bytes.size()) {
        result.ok = false;
        result.status_code = "TRUNCATED_PRX_PAYLOAD";
        result.error_message =
            "Truncated ~PSP payload: comp_size (" + std::to_string(comp_size) +
            " bytes) with data_offset " + format_u32_hex(result.declared_data_offset) +
            " exceeds input buffer size (" + std::to_string(input_bytes.size()) + " bytes).";
        return result;
    }

    // Allocate a separate zero-initialized output buffer with sufficient capacity for:
    // - full copy of input_bytes made by pspDecryptPRX()
    // - 16-byte rounded AES/CMAC block tail read by kirk_CMD1/kirk_CMD10
    // - declared ELF size (when within safety cap)
    // - 0x100 bytes of extra safety slack
    const std::uint64_t padded_comp_size = (comp_size + 15ull) & ~15ull;
    const std::uint64_t kirk_padded_end =
        0xD0ull + static_cast<std::uint64_t>(result.declared_data_offset) + padded_comp_size;
    std::uint64_t out_capacity = std::max<std::uint64_t>(input_bytes.size(), kirk_padded_end);
    if (result.declared_elf_size <= EbootDecryptResult::kMaxEbootSizeBytes) {
        out_capacity = std::max<std::uint64_t>(out_capacity, result.declared_elf_size);
    }
    out_capacity += 0x100ull;

    if (out_capacity > (EbootDecryptResult::kMaxEbootSizeBytes + 0x10000ull)) {
        result.ok = false;
        result.status_code = "OUTPUT_BUFFER_TOO_LARGE";
        result.error_message =
            "Required output buffer size (" + std::to_string(out_capacity) +
            " bytes) exceeds maximum allowed limit.";
        return result;
    }

    std::vector<std::uint8_t> outbuf;
    try {
        outbuf.assign(static_cast<std::size_t>(out_capacity), 0u);
    } catch (const std::exception &ex) {
        result.ok = false;
        result.status_code = "OUT_OF_MEMORY";
        result.error_message =
            std::string("Failed to allocate PRX decryption output buffer: ") + ex.what();
        return result;
    }

    int decrypt_ret = 0;
    {
        std::lock_guard<std::mutex> lock(kirk_prx_mutex());
        decrypt_ret = pspDecryptPRX(
            input_bytes.data(),
            outbuf.data(),
            static_cast<u32>(input_bytes.size()),
            nullptr,
            false);
    }
    result.prx_decrypt_return_code = decrypt_ret;

    if (decrypt_ret <= 0) {
        result.ok = false;
        result.status_code = "PRX_DECRYPT_FAILED";
        result.error_message =
            std::string("pspDecryptPRX() failed for tag ") + format_u32_hex(result.tag) +
            ": " + describe_prx_error_code(decrypt_ret) +
            " (return code " + std::to_string(decrypt_ret) + ").";
        return result;
    }

    const std::size_t decrypted_size = static_cast<std::size_t>(decrypt_ret);
    if (decrypted_size > outbuf.size()) {
        result.ok = false;
        result.status_code = "DECRYPTED_SIZE_OUT_OF_BOUNDS";
        result.error_message =
            "pspDecryptPRX() returned size " + std::to_string(decrypted_size) +
            " exceeding output buffer capacity " + std::to_string(outbuf.size()) + ".";
        return result;
    }

    outbuf.resize(decrypted_size);
    result.decrypted_size = decrypted_size;
    result.output_magic_hex = format_magic_hex(outbuf);

    if (has_gzip_magic(outbuf)) {
        result.gzip_compressed_output = true;
        result.valid_elf_magic = false;
        result.ok = false;
        result.status_code = "OUTPUT_GZIP_COMPRESSED";
        result.error_message =
            "PRX decryption succeeded (" + std::to_string(decrypted_size) +
            " bytes), but output starts with gzip magic (1F 8B) rather than raw ELF (7F 45 4C 46). "
            "Decompression is required before ELF execution.";
        return result;
    }

    if (!has_elf_magic(outbuf) || decrypted_size < EbootDecryptResult::kElf32MinHeaderSize) {
        result.valid_elf_magic = false;
        result.ok = false;
        result.status_code = "INVALID_ELF_MAGIC";
        result.error_message =
            "pspDecryptPRX() returned " + std::to_string(decrypted_size) +
            " bytes, but output failed ELF verification (magic: " +
            (result.output_magic_hex.empty() ? "none" : result.output_magic_hex) +
            ", expected 7F 45 4C 46 and >= 52 bytes).";
        return result;
    }

    inspect_verified_elf_header(outbuf, result);
    result.output_bytes = std::move(outbuf);
    result.ok = true;
    result.status_code = "DECRYPTED_ELF_VERIFIED";
    return result;
}

bool write_decrypted_elf_atomically(
    const std::filesystem::path &output_path,
    std::span<const std::uint8_t> elf_bytes,
    std::string &error_out) {
    error_out.clear();
    if (output_path.empty()) {
        error_out = "Output ELF path is empty.";
        return false;
    }
    if (elf_bytes.size() < EbootDecryptResult::kElf32MinHeaderSize || !has_elf_magic(elf_bytes)) {
        error_out = "Refusing to write unverified non-ELF bytes to storage.";
        return false;
    }

    std::error_code ec;
    const auto parent = output_path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            error_out = "Failed to create output directory '" + parent.string() + "': " + ec.message();
            return false;
        }
    }

    std::filesystem::path temp_path = output_path;
    temp_path += ".tmp";

    {
        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            error_out = "Failed to open temporary output file '" + temp_path.string() + "' for writing.";
            return false;
        }
        out.write(
            reinterpret_cast<const char *>(elf_bytes.data()),
            static_cast<std::streamsize>(elf_bytes.size()));
        out.flush();
        if (!out.good()) {
            out.close();
            std::filesystem::remove(temp_path, ec);
            error_out = "I/O write failure while writing decrypted ELF to '" + temp_path.string() + "'.";
            return false;
        }
    }

    std::filesystem::rename(temp_path, output_path, ec);
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(temp_path, rm_ec);
        error_out = "Failed to commit decrypted ELF to '" + output_path.string() + "': " + ec.message();
        return false;
    }
    return true;
}

EbootDecryptResult decrypt_iso_eboot_from_iso(
    const IsoImage &iso,
    const std::filesystem::path &output_elf_path) {
    EbootDecryptResult result{};
    result.source_display_name = iso.display_name();

    if (!iso.is_open()) {
        result.ok = false;
        result.status_code = "ISO_NOT_OPEN";
        result.error_message = "ISO image is not open.";
        return result;
    }

    const auto entry = iso.find(EbootDecryptResult::kDefaultEntryPath);
    if (!entry.has_value()) {
        result.ok = false;
        result.status_code = "EBOOT_MISSING";
        result.error_message = "PSP_GAME/SYSDIR/EBOOT.BIN was not found in the ISO9660 filesystem.";
        return result;
    }
    if (entry->directory) {
        result.ok = false;
        result.status_code = "INVALID_EBOOT_ENTRY";
        result.error_message = "PSP_GAME/SYSDIR/EBOOT.BIN resolved to a directory instead of a file.";
        return result;
    }
    if (entry->size == 0u) {
        result.ok = false;
        result.status_code = "INPUT_EMPTY";
        result.error_message = "PSP_GAME/SYSDIR/EBOOT.BIN has zero size.";
        return result;
    }
    if (entry->size > EbootDecryptResult::kMaxEbootSizeBytes) {
        result.ok = false;
        result.status_code = "INPUT_TOO_LARGE";
        result.error_message =
            "PSP_GAME/SYSDIR/EBOOT.BIN size (" + std::to_string(entry->size) +
            " bytes) exceeds maximum allowed limit (" +
            std::to_string(EbootDecryptResult::kMaxEbootSizeBytes) + " bytes).";
        return result;
    }

    const std::uint64_t file_offset =
        static_cast<std::uint64_t>(entry->lba) * static_cast<std::uint64_t>(IsoImage::kSectorSize);
    if (file_offset >= iso.size_bytes() || (file_offset + entry->size) > iso.size_bytes()) {
        result.ok = false;
        result.status_code = "ISO_READ_FAILED";
        result.error_message =
            "PSP_GAME/SYSDIR/EBOOT.BIN at LBA " + std::to_string(entry->lba) +
            " extends beyond ISO image size (" + std::to_string(iso.size_bytes()) + " bytes).";
        return result;
    }

    std::vector<std::uint8_t> eboot_bytes;
    try {
        eboot_bytes.assign(entry->size, 0u);
    } catch (const std::exception &ex) {
        result.ok = false;
        result.status_code = "OUT_OF_MEMORY";
        result.error_message =
            std::string("Failed to allocate buffer for EBOOT.BIN bytes: ") + ex.what();
        return result;
    }

    const std::size_t bytes_read = iso.read(file_offset, eboot_bytes);
    if (bytes_read != eboot_bytes.size()) {
        result.ok = false;
        result.status_code = "ISO_READ_FAILED";
        result.error_message =
            "Incomplete read of PSP_GAME/SYSDIR/EBOOT.BIN from ISO: expected " +
            std::to_string(eboot_bytes.size()) + " bytes, read " + std::to_string(bytes_read) + " bytes.";
        return result;
    }

    result = decrypt_eboot_prx_bytes(eboot_bytes, iso.display_name());
    if (result.ok && !output_elf_path.empty()) {
        std::string io_err;
        if (!write_decrypted_elf_atomically(output_elf_path, result.output_bytes, io_err)) {
            result.ok = false;
            result.wrote_output_file = false;
            result.status_code = "OUTPUT_WRITE_FAILED";
            result.error_message = io_err;
            return result;
        }
        result.wrote_output_file = true;
        result.output_path = output_elf_path.string();
    }
    return result;
}

EbootDecryptResult decrypt_iso_eboot_from_fd(
    int disc_fd,
    std::string display_name,
    const std::filesystem::path &output_elf_path,
    const std::filesystem::path &cache_dir) {
    EbootDecryptResult result{};
    result.source_display_name = display_name;

    try {
        auto iso = IsoImage::from_fd(disc_fd, std::move(display_name), cache_dir);
        if (!iso || !iso->is_open()) {
            result.ok = false;
            result.status_code = "ISO_OPEN_FAILED";
            result.error_message = "Failed to open ISO image from file descriptor.";
            return result;
        }
        return decrypt_iso_eboot_from_iso(*iso, output_elf_path);
    } catch (const std::exception &ex) {
        result.ok = false;
        result.status_code = "ISO_OPEN_FAILED";
        result.error_message = ex.what();
        return result;
    }
}

std::string format_eboot_decrypt_report_text(const EbootDecryptResult &result) {
    std::ostringstream os;
    os << "=== LOCAL PSP EBOOT.BIN DECRYPTION REPORT ===\n";
    os << "Status              : " << (result.ok ? "OK" : "FAILED")
       << " (" << result.status_code << ")\n";
    if (!result.source_display_name.empty()) {
        os << "Source              : " << result.source_display_name << "\n";
    }
    os << "Input Size          : " << result.input_size << " bytes\n";
    if (!result.already_decrypted && result.tag != 0u) {
        os << "PRX Module Name     : " << (result.module_name.empty() ? "(empty)" : result.module_name) << "\n";
        os << "PRX Encryption Tag  : " << format_u32_hex(result.tag) << "\n";
        os << "PRX Comp Attribute  : " << format_u16_hex(result.comp_attribute) << "\n";
        os << "Declared ELF Size   : " << result.declared_elf_size << " bytes\n";
        os << "Declared Comp Size  : " << result.declared_comp_size << " bytes\n";
        os << "pspDecryptPRX() ret : " << result.prx_decrypt_return_code << "\n";
    }
    os << "Decrypted Size      : " << result.decrypted_size << " bytes\n";
    os << "Output Magic        : " << (result.output_magic_hex.empty() ? "Unavailable" : result.output_magic_hex) << "\n";
    os << "Valid ELF Magic     : " << (result.valid_elf_magic ? "Yes (\\x7FELF)" : "No") << "\n";
    if (result.valid_elf_magic) {
        os << "ELF Machine         : " << result.elf_machine
           << (result.elf_is_mips ? " (EM_MIPS)" : " (non-MIPS)") << "\n";
        os << "ELF Entry Point     : " << format_u32_hex(result.elf_entry_point) << "\n";
        os << "Output SHA-256      : " << result.output_sha256 << "\n";
    }
    if (result.wrote_output_file) {
        os << "Stored Output Path  : " << result.output_path << "\n";
    }
    if (!result.error_message.empty()) {
        os << "Error               : " << result.error_message << "\n";
    }
    return os.str();
}

std::string eboot_decrypt_result_to_json(const EbootDecryptResult &result) {
    const std::string report_text = format_eboot_decrypt_report_text(result);
    std::ostringstream js;
    js << "{"
       << "\"ok\":" << (result.ok ? "true" : "false") << ","
       << "\"alreadyDecrypted\":" << (result.already_decrypted ? "true" : "false") << ","
       << "\"statusCode\":\"" << escape_json(result.status_code) << "\","
       << "\"errorMessage\":\"" << escape_json(result.error_message) << "\","
       << "\"sourceDisplayName\":\"" << escape_json(result.source_display_name) << "\","
       << "\"inputSize\":" << result.input_size << ","
       << "\"declaredElfSize\":" << result.declared_elf_size << ","
       << "\"declaredPspSize\":" << result.declared_psp_size << ","
       << "\"declaredCompSize\":" << result.declared_comp_size << ","
       << "\"compAttributeHex\":\"" << format_u16_hex(result.comp_attribute) << "\","
       << "\"tagHex\":\"" << format_u32_hex(result.tag) << "\","
       << "\"moduleName\":\"" << escape_json(result.module_name) << "\","
       << "\"prxDecryptReturnCode\":" << result.prx_decrypt_return_code << ","
       << "\"decryptedSize\":" << result.decrypted_size << ","
       << "\"validElfMagic\":" << (result.valid_elf_magic ? "true" : "false") << ","
       << "\"gzipCompressedOutput\":" << (result.gzip_compressed_output ? "true" : "false") << ","
       << "\"outputMagicHex\":\"" << escape_json(result.output_magic_hex) << "\","
       << "\"elfEntryPointHex\":\"" << format_u32_hex(result.elf_entry_point) << "\","
       << "\"elfMachine\":" << result.elf_machine << ","
       << "\"elfIsMips\":" << (result.elf_is_mips ? "true" : "false") << ","
       << "\"outputSha256\":\"" << escape_json(result.output_sha256) << "\","
       << "\"wroteOutputFile\":" << (result.wrote_output_file ? "true" : "false") << ","
       << "\"outputPath\":\"" << escape_json(result.output_path) << "\","
       << "\"formattedReport\":\"" << escape_json(report_text) << "\""
       << "}";
    return js.str();
}

} // namespace pw::kernel
