#include "psp_runtime/psp_memory_bus.h"

#include <algorithm>
#include <cstring>

namespace pw::runtime {

PspMemoryBus::PspMemoryBus(PspHardwareProfile profile)
    : profile_(profile),
      mainRam_(profile_.mainRamSizeBytes, 0u),
      vram_(profile_.vramSizeBytes, 0u),
      scratchpad_(profile_.enableScratchpad ? PspMemoryMap::kScratchpadSize : 0u, 0u) {}

void PspMemoryBus::reset() {
    std::fill(mainRam_.begin(), mainRam_.end(), 0u);
    std::fill(vram_.begin(), vram_.end(), 0u);
    std::fill(scratchpad_.begin(), scratchpad_.end(), 0u);
}

uint8_t* PspMemoryBus::regionData(PspMemoryRegion region) {
    switch (region) {
        case PspMemoryRegion::MainRam:
            return mainRam_.empty() ? nullptr : mainRam_.data();
        case PspMemoryRegion::Vram:
            return vram_.empty() ? nullptr : vram_.data();
        case PspMemoryRegion::Scratchpad:
            return scratchpad_.empty() ? nullptr : scratchpad_.data();
        case PspMemoryRegion::Invalid:
        default:
            return nullptr;
    }
}

const uint8_t* PspMemoryBus::regionData(PspMemoryRegion region) const {
    switch (region) {
        case PspMemoryRegion::MainRam:
            return mainRam_.empty() ? nullptr : mainRam_.data();
        case PspMemoryRegion::Vram:
            return vram_.empty() ? nullptr : vram_.data();
        case PspMemoryRegion::Scratchpad:
            return scratchpad_.empty() ? nullptr : scratchpad_.data();
        case PspMemoryRegion::Invalid:
        default:
            return nullptr;
    }
}

size_t PspMemoryBus::regionBackingSize(PspMemoryRegion region) const {
    switch (region) {
        case PspMemoryRegion::MainRam:
            return mainRam_.size();
        case PspMemoryRegion::Vram:
            return vram_.size();
        case PspMemoryRegion::Scratchpad:
            return scratchpad_.size();
        case PspMemoryRegion::Invalid:
        default:
            return 0u;
    }
}

PspStatus PspMemoryBus::resolveRange(
    uint32_t guestAddr,
    size_t byteLength,
    PspTranslatedAddress& outTranslated
) const {
    outTranslated = translatePspAddress(guestAddr, profile_);
    if (!outTranslated.valid) {
        return PspStatus::kErrInvalidAddress;
    }

    const size_t backingSize = regionBackingSize(outTranslated.region);
    if (backingSize == 0u || static_cast<size_t>(outTranslated.regionOffset) >= backingSize) {
        return PspStatus::kErrInvalidAddress;
    }

    if (byteLength == 0u) {
        return PspStatus::kOk;
    }

    // Overflow-safe check against 32-bit guest virtual address space wraparound.
    const uint64_t maxVirtualSpan =
        static_cast<uint64_t>(0xFFFFFFFFu) - static_cast<uint64_t>(guestAddr) + 1ULL;
    if (static_cast<uint64_t>(byteLength) > maxVirtualSpan) {
        return PspStatus::kErrInvalidAddress;
    }

    // Overflow-safe check against current backing region bank boundary (subtraction only).
    // For VRAM mirror windows, this also guarantees a single contiguous span cannot silently
    // wrap across a 2 MiB mirror bank boundary into an adjacent mirror or unmapped memory.
    const size_t remainingInBank = backingSize - static_cast<size_t>(outTranslated.regionOffset);
    if (byteLength > remainingInBank) {
        return PspStatus::kErrInvalidAddress;
    }

    // Ensure the inclusive end virtual address remains in the exact same Allegrex segment.
    const uint32_t endGuestAddr = guestAddr + static_cast<uint32_t>(byteLength - 1u);
    if ((guestAddr >> 29u) != (endGuestAddr >> 29u)) {
        return PspStatus::kErrInvalidAddress;
    }

    return PspStatus::kOk;
}

bool PspMemoryBus::isMappedRange(uint32_t guestAddr, size_t byteLength) const {
    PspTranslatedAddress translated{};
    return resolveRange(guestAddr, byteLength, translated) == PspStatus::kOk;
}

PspStatus PspMemoryBus::readU8(uint32_t guestAddr, uint8_t& outValue) const {
    PspTranslatedAddress translated{};
    const PspStatus status = resolveRange(guestAddr, 1u, translated);
    if (status != PspStatus::kOk) {
        return status;
    }
    const uint8_t* base = regionData(translated.region);
    outValue = base[translated.regionOffset];
    return PspStatus::kOk;
}

PspStatus PspMemoryBus::readU16(uint32_t guestAddr, uint16_t& outValue) const {
    PspTranslatedAddress translated{};
    const PspStatus status = resolveRange(guestAddr, 2u, translated);
    if (status != PspStatus::kOk) {
        return status;
    }
    if (profile_.enforceNaturalAlignment && (guestAddr & 1u) != 0u) {
        return PspStatus::kErrUnalignedAccess;
    }
    const uint8_t* p = regionData(translated.region) + translated.regionOffset;
    outValue = static_cast<uint16_t>(p[0]) |
               static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8u);
    return PspStatus::kOk;
}

PspStatus PspMemoryBus::readU32(uint32_t guestAddr, uint32_t& outValue) const {
    PspTranslatedAddress translated{};
    const PspStatus status = resolveRange(guestAddr, 4u, translated);
    if (status != PspStatus::kOk) {
        return status;
    }
    if (profile_.enforceNaturalAlignment && (guestAddr & 3u) != 0u) {
        return PspStatus::kErrUnalignedAccess;
    }
    const uint8_t* p = regionData(translated.region) + translated.regionOffset;
    outValue = static_cast<uint32_t>(p[0]) |
               (static_cast<uint32_t>(p[1]) << 8u) |
               (static_cast<uint32_t>(p[2]) << 16u) |
               (static_cast<uint32_t>(p[3]) << 24u);
    return PspStatus::kOk;
}

PspStatus PspMemoryBus::writeU8(uint32_t guestAddr, uint8_t value) {
    PspTranslatedAddress translated{};
    const PspStatus status = resolveRange(guestAddr, 1u, translated);
    if (status != PspStatus::kOk) {
        return status;
    }
    uint8_t* base = regionData(translated.region);
    base[translated.regionOffset] = value;
    return PspStatus::kOk;
}

PspStatus PspMemoryBus::writeU16(uint32_t guestAddr, uint16_t value) {
    PspTranslatedAddress translated{};
    const PspStatus status = resolveRange(guestAddr, 2u, translated);
    if (status != PspStatus::kOk) {
        return status;
    }
    if (profile_.enforceNaturalAlignment && (guestAddr & 1u) != 0u) {
        return PspStatus::kErrUnalignedAccess;
    }
    uint8_t* p = regionData(translated.region) + translated.regionOffset;
    p[0] = static_cast<uint8_t>(value & 0xFFu);
    p[1] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    return PspStatus::kOk;
}

PspStatus PspMemoryBus::writeU32(uint32_t guestAddr, uint32_t value) {
    PspTranslatedAddress translated{};
    const PspStatus status = resolveRange(guestAddr, 4u, translated);
    if (status != PspStatus::kOk) {
        return status;
    }
    if (profile_.enforceNaturalAlignment && (guestAddr & 3u) != 0u) {
        return PspStatus::kErrUnalignedAccess;
    }
    uint8_t* p = regionData(translated.region) + translated.regionOffset;
    p[0] = static_cast<uint8_t>(value & 0xFFu);
    p[1] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    p[2] = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    p[3] = static_cast<uint8_t>((value >> 24u) & 0xFFu);
    return PspStatus::kOk;
}

PspStatus PspMemoryBus::readBytes(uint32_t guestAddr, std::span<uint8_t> outBuffer) const {
    PspTranslatedAddress translated{};
    const PspStatus status = resolveRange(guestAddr, outBuffer.size(), translated);
    if (status != PspStatus::kOk) {
        return status;
    }
    if (!outBuffer.empty()) {
        const uint8_t* src = regionData(translated.region) + translated.regionOffset;
        std::memcpy(outBuffer.data(), src, outBuffer.size());
    }
    return PspStatus::kOk;
}

PspStatus PspMemoryBus::writeBytes(uint32_t guestAddr, std::span<const uint8_t> data) {
    PspTranslatedAddress translated{};
    const PspStatus status = resolveRange(guestAddr, data.size(), translated);
    if (status != PspStatus::kOk) {
        return status;
    }
    if (!data.empty()) {
        uint8_t* dst = regionData(translated.region) + translated.regionOffset;
        std::memcpy(dst, data.data(), data.size());
    }
    return PspStatus::kOk;
}

void* PspMemoryBus::translateToHostPointer(uint32_t guestAddr, size_t byteLength) {
    PspTranslatedAddress translated{};
    if (resolveRange(guestAddr, byteLength, translated) != PspStatus::kOk) {
        return nullptr;
    }
    uint8_t* base = regionData(translated.region);
    return base ? (base + translated.regionOffset) : nullptr;
}

const void* PspMemoryBus::translateToHostPointer(uint32_t guestAddr, size_t byteLength) const {
    PspTranslatedAddress translated{};
    if (resolveRange(guestAddr, byteLength, translated) != PspStatus::kOk) {
        return nullptr;
    }
    const uint8_t* base = regionData(translated.region);
    return base ? (base + translated.regionOffset) : nullptr;
}

} // namespace pw::runtime
