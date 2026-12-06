// Clean-room FIPS-197 AES-128 single-block cipher for PSP savedata KIRK crypto.
#pragma once

#include <array>
#include <cstdint>

namespace pw::savedata {

using Block = std::array<std::uint8_t, 16>;

class Aes128 {
public:
    explicit Aes128(const Block &key);

    [[nodiscard]] Block encrypt(const Block &input) const;
    [[nodiscard]] Block decrypt(const Block &input) const;

private:
    std::array<std::uint8_t, 176> round_keys_{};
};

[[nodiscard]] inline Block xor_blocks(const Block &a, const Block &b) {
    Block out{};
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>(a[i] ^ b[i]);
    return out;
}

} // namespace pw::savedata
