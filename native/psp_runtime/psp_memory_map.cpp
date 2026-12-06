#include "psp_runtime/psp_memory_map.h"

namespace pw {

PspHardwareProfile PspHardwareProfile::makePsp1000Profile() {
    PspHardwareProfile profile{};
    profile.model = PspHardwareModel::Psp1000_32Mb;
    profile.mainRamSizeBytes = PspMemoryMap::kMainRamSize32Mb;
    profile.userPartitionBase = PspMemoryMap::kUserRamBase;
    profile.userPartitionSizeBytes =
        PspMemoryMap::kMainRamSize32Mb - PspMemoryMap::kKernelLowPartitionSize; // 24 MiB
    profile.vramSizeBytes = PspMemoryMap::kVramSize;
    profile.enableScratchpad = true;
    profile.enableVramMirrors = true;
    profile.allowKernelSegmentAliases = true;
    profile.enforceNaturalAlignment = true;
    return profile;
}

PspHardwareProfile PspHardwareProfile::makePsp2000Profile() {
    PspHardwareProfile profile{};
    profile.model = PspHardwareModel::Psp2000_64Mb;
    profile.mainRamSizeBytes = PspMemoryMap::kMainRamSize64Mb;
    profile.userPartitionBase = PspMemoryMap::kUserRamBase;
    profile.userPartitionSizeBytes =
        PspMemoryMap::kMainRamSize64Mb - PspMemoryMap::kKernelLowPartitionSize; // 56 MiB
    profile.vramSizeBytes = PspMemoryMap::kVramSize;
    profile.enableScratchpad = true;
    profile.enableVramMirrors = true;
    profile.allowKernelSegmentAliases = true;
    profile.enforceNaturalAlignment = true;
    return profile;
}

PspTranslatedAddress translatePspAddress(uint32_t virtualAddress, const PspHardwareProfile& profile) {
    PspTranslatedAddress out{};

    // Strict Allegrex upper-segment validation:
    // Top 3 bits (bits 31..29) select the virtual memory segment.
    // Unmapped prefixes (0x20000000, 0x60000000, 0xC0000000, 0xE0000000) MUST NEVER
    // silently wrap into valid physical memory.
    const uint32_t segBits = virtualAddress >> 29u;
    switch (segBits) {
        case 0u: // 0x00000000..0x1FFFFFFF (User Cached KU0)
            out.segment = PspAddressSegment::UserCached;
            out.uncached = false;
            break;
        case 2u: // 0x40000000..0x5FFFFFFF (User Uncached / Cache-through KU1)
            out.segment = PspAddressSegment::UserUncached;
            out.uncached = true;
            break;
        case 4u: // 0x80000000..0x9FFFFFFF (Kernel Cached KSEG0)
            if (!profile.allowKernelSegmentAliases) {
                return out;
            }
            out.segment = PspAddressSegment::KernelCached;
            out.uncached = false;
            break;
        case 5u: // 0xA0000000..0xBFFFFFFF (Kernel Uncached KSEG1)
            if (!profile.allowKernelSegmentAliases) {
                return out;
            }
            out.segment = PspAddressSegment::KernelUncached;
            out.uncached = true;
            break;
        default:
            // Segments 1 (0x20..), 3 (0x60..), 6 (0xC0.. KSEG2), 7 (0xE0.. KSEG3) are invalid.
            out.segment = PspAddressSegment::Invalid;
            out.region = PspMemoryRegion::Invalid;
            out.valid = false;
            return out;
    }

    const uint32_t phys = virtualAddress & PspMemoryMap::kPhysicalMask;
    out.physicalAddress = phys;

    // 1. Allegrex 16 KiB Scratchpad SRAM: 0x00010000 .. 0x00013FFF
    if (profile.enableScratchpad &&
        phys >= PspMemoryMap::kScratchpadBase &&
        phys < (PspMemoryMap::kScratchpadBase + PspMemoryMap::kScratchpadSize)) {
        out.region = PspMemoryRegion::Scratchpad;
        out.regionOffset = phys - PspMemoryMap::kScratchpadBase;
        out.valid = true;
        return out;
    }

    // 2. Embedded Video RAM (2 MiB eDRAM): 0x04000000 .. 0x041FFFFF
    //    Optional 4x mirror window:        0x04000000 .. 0x047FFFFF
    const uint32_t vramSpan = profile.enableVramMirrors
        ? PspMemoryMap::kVramMirrorSpan
        : profile.vramSizeBytes;
    if (profile.vramSizeBytes > 0u &&
        phys >= PspMemoryMap::kVramBase &&
        phys < (PspMemoryMap::kVramBase + vramSpan)) {
        out.region = PspMemoryRegion::Vram;
        out.regionOffset = (phys - PspMemoryMap::kVramBase) % profile.vramSizeBytes;
        out.valid = true;
        return out;
    }

    // 3. Main RAM: 0x08000000 .. (0x08000000 + mainRamSizeBytes - 1)
    //    PSP-1000: 32 MiB (0x08000000..0x09FFFFFF)
    //    PSP-2000+: 64 MiB (0x08000000..0x0BFFFFFF)
    if (profile.mainRamSizeBytes > 0u &&
        phys >= PspMemoryMap::kMainRamBase &&
        phys < (PspMemoryMap::kMainRamBase + profile.mainRamSizeBytes)) {
        out.region = PspMemoryRegion::MainRam;
        out.regionOffset = phys - PspMemoryMap::kMainRamBase;
        out.valid = true;
        return out;
    }

    // All other physical ranges (null page 0x00000000..0x0000FFFF, hardware MMIO 0x1C000000+,
    // boot ROM 0x1FC00000+, gaps between regions) are unmapped/unsupported.
    out.region = PspMemoryRegion::Invalid;
    out.valid = false;
    return out;
}

PspTranslatedAddress translatePspAddress(uint32_t virtualAddress, bool extended64MbRam) {
    return translatePspAddress(
        virtualAddress,
        extended64MbRam
            ? PspHardwareProfile::makePsp2000Profile()
            : PspHardwareProfile::makePsp1000Profile()
    );
}

bool isPspAddressAligned(uint32_t address, uint32_t alignmentBytes) {
    if (alignmentBytes == 0u || (alignmentBytes & (alignmentBytes - 1u)) != 0u) {
        return false;
    }
    return (address & (alignmentBytes - 1u)) == 0u;
}

std::vector<PspModuleStatusEntry> getPspRuntimeCompatibilityTable() {
    // Strict honesty rule:
    // - IMPLEMENTED requires integrated C++ subsystem code compiled and unit-tested on synthetic fixtures.
    // - VERIFIED_AGAINST_ULUS10509 requires passing execution against a real user-decrypted ULUS-10509 binary (NONE yet).
    return {
        {"Host PSP Analyzer & Recompiler (psp_recomp)", "Toolchain", ModuleSupportStatus::Implemented,
         "Host C++20 CLI tools decode Allegrex/VFPU, parse ELF32/PRX, reject encrypted ~PSP, and emit AOT C++ translation units via -DPW_GENERATED_CORPUS_DIR."},
        {"psprecomp Allegrex + VFPU Runtime & Interpreter", "CPU", ModuleSupportStatus::Implemented,
         "Full Allegrex MIPS32r2 + VFPU register/matrix runtime, ELF relocator, NID registry, and interpreter fallback active. Requires user-decrypted ULUS-10509 EBOOT.ELF for game boot."},
        {"PSP Memory Bus, SysMem & ModuleMgr", "Memory", ModuleSupportStatus::Implemented,
         "32/64MB Main RAM, 2MB VRAM, 16KB Scratchpad, alias-validated I/O, coalescing partition allocator, and SysMem/ModuleMgr/InterruptManager HLE active."},
        {"Cooperative PSP Kernel (ThreadManForUser)", "Kernel", ModuleSupportStatus::Implemented,
         "Cooperative thread scheduler, semaphores, event flags, mutexes, lwmutexes, msgpipes, alarms, callbacks, and sleep/wakeup queues integrated and unit-tested."},
        {"IoFileMgrForUser & ISO9660/UMD Reader", "Filesystem", ModuleSupportStatus::Implemented,
         "PSP fd table, disc0:/ ISO9660 reader, ms0:/ host mapping, async I/O handles, and sceUmdUser disc callbacks integrated."},
        {"sceGe_user / GE State Machine & Shaders", "Graphics", ModuleSupportStatus::Implemented,
         "GE display-list parser, vertex/texture/CLUT state machine, MMPX/frame interpolation helpers, Vulkan descriptor pools, and live RGBA8888 Vulkan/GLES presenter active."},
        {"sceDisplay & Android Display/ADPF Pacing", "Graphics", ModuleSupportStatus::Implemented,
         "sceDisplaySetFrameBuf VRAM decode (RGB565/RGBA5551/RGBA4444/RGBA8888), VBlank cadence, ANativeWindow_setFrameRate (API 30+), and ADPF performance hints (API 33+)."},
        {"sceAudio / sceSasCore / Dynamic AAudio", "Audio", ModuleSupportStatus::Implemented,
         "Multi-channel PCM/SAS software mixer draining into dynamically loaded libaaudio.so (44.1 kHz stereo PCM16, minSdk 24 safe)."},
        {"sceAtrac3plus / sceMpeg / PSMF Demuxer", "Media Engine", ModuleSupportStatus::PartiallyImplemented,
         "PSMF demuxer, ATRAC/MPEG HLE APIs, and audio mixer wired; full retail Peace Walker BGM.PDT & AVC cutscene verification pending decrypted ULUS-10509 assets."},
        {"sceCtrl (Android Gamepad Bridge)", "Input", ModuleSupportStatus::Implemented,
         "sceCtrlReadBufferPositive / PeekBuffer / Latch HLE wired to Android hardware gamepad key and analog stick events."},
        {"sceUtility (Savedata AES-128/KIRK & Dialogs)", "System", ModuleSupportStatus::Implemented,
         "Clean-room FIPS-197 AES-128 & PSP KIRK savedata crypto, PARAM.SFO serialization, ms0/PSP/SAVEDATA storage, MsgDialog, and OSK HLE active."},
        {"Peace Walker (ULUS-10509) Host Profile", "Game Profile", ModuleSupportStatus::Implemented,
         "Clean-room ULUS-10509 profile & NID table bundled; zero proprietary code shipped. Not yet verified against retail ULUS-10509 EBOOT.ELF."},
        {"sceNetAdhoc / Infrastructure", "Networking", ModuleSupportStatus::NotImplemented,
         "Offline single-player stubs active; Ad-Hoc multiplayer transport excluded (GPL-3.0 code omitted)."}
    };
}

const char* moduleSupportStatusToString(ModuleSupportStatus status) {
    switch (status) {
        case ModuleSupportStatus::Implemented:
            return "IMPLEMENTED";
        case ModuleSupportStatus::PartiallyImplemented:
            return "PARTIALLY_IMPLEMENTED";
        case ModuleSupportStatus::NotImplemented:
            return "NOT_IMPLEMENTED";
        case ModuleSupportStatus::VerifiedAgainstUlus10509:
            return "VERIFIED_AGAINST_ULUS10509";
        case ModuleSupportStatus::RequiresInvestigation:
        default:
            return "REQUIRES_INVESTIGATION";
    }
}

} // namespace pw
