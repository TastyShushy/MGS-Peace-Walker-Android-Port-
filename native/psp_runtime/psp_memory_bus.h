#pragma once

#include "psp_runtime/psp_memory_map.h"
#include "psp_runtime/psp_runtime_interface.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace pw::runtime {

// Real, bounds-checked PSP backing memory bus implementing IPspMemoryBus (Phase 6B.1).
//
// Mapped physical backing regions (configured via PspHardwareProfile):
//   - Main RAM:   32 MiB (PSP-1000: 0x08000000..0x09FFFFFF) or
//                 64 MiB (PSP-2000+: 0x08000000..0x0BFFFFFF)
//   - VRAM:        2 MiB (0x04000000..0x041FFFFF; optional 4x linear mirror window 0x04000000..0x047FFFFF)
//   - Scratchpad: 16 KiB (0x00010000..0x00013FFF, when profile.enableScratchpad == true)
//
// Aliasing semantics:
//   - User cached (0x00000000), User uncached (0x40000000), and when enabled Kernel cached (0x80000000)
//     and Kernel uncached (0xA0000000) reference the exact same physical backing bytes.
//   - Unmapped upper segments (0x20000000, 0x60000000, 0xC0000000, 0xE0000000) and unmapped
//     physical regions (null page, hardware MMIO 0x1C000000+, boot ROM, out-of-range RAM) are
//     explicitly rejected with PspStatus::kErrInvalidAddress and NEVER wrap into valid memory.
//
// Validation precedence for typed reads/writes:
//   1. Validate mapped address and overflow-safe span bounds -> PspStatus::kErrInvalidAddress.
//   2. When profile.enforceNaturalAlignment is true, validate 2-byte alignment for U16 and
//      4-byte alignment for U32 -> PspStatus::kErrUnalignedAccess.
class PspMemoryBus final : public IPspMemoryBus {
public:
    explicit PspMemoryBus(PspHardwareProfile profile = PspHardwareProfile::makePsp2000Profile());

    const PspHardwareProfile& profile() const { return profile_; }

    void reset();
    bool isMappedRange(uint32_t guestAddr, size_t byteLength) const;

    PspStatus readU8(uint32_t guestAddr, uint8_t& outValue) const override;
    PspStatus readU16(uint32_t guestAddr, uint16_t& outValue) const override;
    PspStatus readU32(uint32_t guestAddr, uint32_t& outValue) const override;
    PspStatus writeU8(uint32_t guestAddr, uint8_t value) override;
    PspStatus writeU16(uint32_t guestAddr, uint16_t value) override;
    PspStatus writeU32(uint32_t guestAddr, uint32_t value) override;
    PspStatus readBytes(uint32_t guestAddr, std::span<uint8_t> outBuffer) const override;
    PspStatus writeBytes(uint32_t guestAddr, std::span<const uint8_t> data) override;
    void* translateToHostPointer(uint32_t guestAddr, size_t byteLength) override;
    const void* translateToHostPointer(uint32_t guestAddr, size_t byteLength) const override;

    size_t mainRamSizeBytes() const { return mainRam_.size(); }
    size_t vramSizeBytes() const { return vram_.size(); }
    size_t scratchpadSizeBytes() const { return scratchpad_.size(); }

private:
    PspStatus resolveRange(uint32_t guestAddr, size_t byteLength, PspTranslatedAddress& outTranslated) const;
    uint8_t* regionData(PspMemoryRegion region);
    const uint8_t* regionData(PspMemoryRegion region) const;
    size_t regionBackingSize(PspMemoryRegion region) const;

    PspHardwareProfile profile_;
    std::vector<uint8_t> mainRam_;
    std::vector<uint8_t> vram_;
    std::vector<uint8_t> scratchpad_;
};

} // namespace pw::runtime
