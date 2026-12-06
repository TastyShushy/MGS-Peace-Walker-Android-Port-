// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include "psp_runtime/save_data/aes128.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace pw::savedata {

enum class CryptMode : std::uint8_t {
    Mode1 = 1, // no game key
    Mode3 = 3, // game key, firmware 2.x titles
    Mode5 = 5, // game key, SDK 4 and later (Peace Walker ULUS-10509)
};

inline constexpr std::size_t kEncryptedHeaderSize = 16u;

inline constexpr std::size_t kParamsSize = 128u;
inline constexpr std::size_t kParamsFlagsOffset = 0x00u;
inline constexpr std::size_t kParamsHashMode1Offset = 0x10u;
inline constexpr std::size_t kParamsHashConsoleOffset = 0x20u;
inline constexpr std::size_t kParamsHashModeOffset = 0x70u;

[[nodiscard]] bool is_zero(const Block &block);
[[nodiscard]] std::optional<CryptMode> mode_from_flags(std::uint8_t flags);
[[nodiscard]] std::uint8_t flags_for_mode(CryptMode mode);

[[nodiscard]] Block cmac(const Aes128 &cipher, std::span<const std::uint8_t> data);
[[nodiscard]] Block data_file_hash(std::span<const std::uint8_t> encrypted_file, CryptMode mode, const Block *game_key);

[[nodiscard]] std::vector<std::uint8_t> encrypt_data(
    std::span<const std::uint8_t> plain, CryptMode mode, const Block *game_key, const Block &random);
[[nodiscard]] std::optional<std::vector<std::uint8_t>> decrypt_data(
    std::span<const std::uint8_t> file, CryptMode mode, const Block *game_key);

void sign_param_sfo(std::vector<std::uint8_t> &sfo, std::size_t params_offset, CryptMode mode);
[[nodiscard]] bool verify_param_sfo(std::span<const std::uint8_t> sfo, std::size_t params_offset);

} // namespace pw::savedata
