#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pw {

// Verified Sony PSP Allegrex physical/virtual memory map constants.
// References: Hitmen "yapspd", TyRaNiD "The Naked PSP", PSPSDK/pspdev, uOFW, pspautotests.
struct PspMemoryMap {
    // 16 KiB on-chip Allegrex CPU Scratchpad SRAM
    static constexpr uint32_t kScratchpadBase = 0x00010000u;
    static constexpr uint32_t kScratchpadSize = 0x00004000u; // 16 KiB

    // 2 MiB embedded DRAM (VRAM) used by the Graphics Engine (GE).
    // Mapped across an 8 MiB window (4x 2 MiB mirrors: 0x04000000..0x047FFFFF).
    // Note: On real hardware, mirrors 1 & 3 (0x04200000 / 0x04600000) apply depth unswizzle
    // transforms on reads; Phase 6B.1 exposes linear VRAM backing only.
    static constexpr uint32_t kVramBase = 0x04000000u;
    static constexpr uint32_t kVramSize = 0x00200000u;       // 2 MiB physical eDRAM
    static constexpr uint32_t kVramMirrorSpan = 0x00800000u; // 4x 2 MiB mirror window

    // Main RAM physical window
    static constexpr uint32_t kMainRamBase = 0x08000000u;
    static constexpr uint32_t kKernelLowPartitionSize = 0x00800000u; // 8 MiB kernel/system base
    static constexpr uint32_t kUserRamBase = 0x08800000u;            // Standard user partition start

    static constexpr uint32_t kMainRamSize32Mb = 0x02000000u; // PSP-1000 (Fat): 32 MiB total (24 MiB user)
    static constexpr uint32_t kMainRamSize64Mb = 0x04000000u; // PSP-2000/3000/Go/Street: 64 MiB total

    // Allegrex virtual address segment prefixes (top 3 bits: virtualAddress >> 29)
    // Only segments 0, 2, 4, 5 map to physical memory; segments 1, 3, 6, 7 are INVALID.
    static constexpr uint32_t kSegmentUserCached = 0x00000000u;    // KU0 (bits 31..29 = 000)
    static constexpr uint32_t kSegmentUserUncached = 0x40000000u;  // KU1 / cache-through (010)
    static constexpr uint32_t kSegmentKernelCached = 0x80000000u;  // KSEG0 (100)
    static constexpr uint32_t kSegmentKernelUncached = 0xA0000000u;// KSEG1 (101)

    // Mask applied ONLY after validating the top 3 segment bits are a legal Allegrex segment.
    static constexpr uint32_t kPhysicalMask = 0x1FFFFFFFu;
};

enum class PspHardwareModel : int32_t {
    Psp1000_32Mb = 0, // Original PSP-1000: 32 MiB Main RAM (0x08000000..0x09FFFFFF)
    Psp2000_64Mb = 1  // PSP-2000/3000/Go/Street: 64 MiB Main RAM (0x08000000..0x0BFFFFFF)
};

enum class PspAddressSegment : int32_t {
    Invalid = 0,
    UserCached = 1,     // 0x00000000..0x1FFFFFFF
    UserUncached = 2,   // 0x40000000..0x5FFFFFFF
    KernelCached = 3,   // 0x80000000..0x9FFFFFFF
    KernelUncached = 4  // 0xA0000000..0xBFFFFFFF
};

struct PspHardwareProfile {
    PspHardwareModel model = PspHardwareModel::Psp2000_64Mb;
    uint32_t mainRamSizeBytes = PspMemoryMap::kMainRamSize64Mb;
    uint32_t userPartitionBase = PspMemoryMap::kUserRamBase;
    uint32_t userPartitionSizeBytes = PspMemoryMap::kMainRamSize64Mb - PspMemoryMap::kKernelLowPartitionSize;
    uint32_t vramSizeBytes = PspMemoryMap::kVramSize;
    bool enableScratchpad = true;
    bool enableVramMirrors = true;
    bool allowKernelSegmentAliases = true;
    bool enforceNaturalAlignment = true;

    static PspHardwareProfile makePsp1000Profile();
    static PspHardwareProfile makePsp2000Profile();
};

enum class PspMemoryRegion : int32_t {
    Invalid = 0,
    Scratchpad = 1,
    Vram = 2,
    MainRam = 3
};

struct PspTranslatedAddress {
    PspMemoryRegion region = PspMemoryRegion::Invalid;
    PspAddressSegment segment = PspAddressSegment::Invalid;
    uint32_t physicalAddress = 0;
    uint32_t regionOffset = 0;
    bool uncached = false;
    bool valid = false;
};

enum class ModuleSupportStatus : int32_t {
    Implemented = 0,
    PartiallyImplemented = 1,
    NotImplemented = 2,
    RequiresInvestigation = 3,
    VerifiedAgainstUlus10509 = 4
};

struct PspModuleStatusEntry {
    std::string moduleName;
    std::string category;
    ModuleSupportStatus status;
    std::string notes;
};

PspTranslatedAddress translatePspAddress(uint32_t virtualAddress, const PspHardwareProfile& profile);
PspTranslatedAddress translatePspAddress(uint32_t virtualAddress, bool extended64MbRam = true);
bool isPspAddressAligned(uint32_t address, uint32_t alignmentBytes);
std::vector<PspModuleStatusEntry> getPspRuntimeCompatibilityTable();
const char* moduleSupportStatusToString(ModuleSupportStatus status);

} // namespace pw
