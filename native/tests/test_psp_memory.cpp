#include "psp_runtime/psp_memory_bus.h"
#include "psp_runtime/psp_memory_map.h"
#include "psp_runtime/psp_partition_allocator.h"
#include "psp_runtime/psp_runtime_interface.h"
#include "psp_runtime/psprecomp_bridge.h"
#include "psp_runtime/audio/atrac_decoder.hpp"
#include "psp_runtime/audio/audio_sink.hpp"
#include "psp_runtime/audio/guest_pcm.hpp"
#include "psp_runtime/audio/sas_core.hpp"
#include "psprecomp/decoder.hpp"
#include "psprecomp/deflate.hpp"
#include "psprecomp/interpreter.hpp"
#include "psprecomp/nid_registry.hpp"
#include "psprecomp/runtime.hpp"
#include "psprecomp/sha256.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <span>
#include <vector>

namespace {

using namespace pw;
using namespace pw::runtime;

void testBasicTypedReadsWritesAndLittleEndian() {
    PspMemoryBus bus(PspHardwareProfile::makePsp2000Profile());

    // 1. Checked 8/16/32-bit reads & writes + little-endian byte order verification
    constexpr uint32_t kAddr = 0x08804000u;
    assert(bus.writeU32(kAddr, 0x11223344u) == PspStatus::kOk);

    uint32_t v32 = 0;
    assert(bus.readU32(kAddr, v32) == PspStatus::kOk);
    assert(v32 == 0x11223344u);

    uint8_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
    assert(bus.readU8(kAddr + 0u, b0) == PspStatus::kOk);
    assert(bus.readU8(kAddr + 1u, b1) == PspStatus::kOk);
    assert(bus.readU8(kAddr + 2u, b2) == PspStatus::kOk);
    assert(bus.readU8(kAddr + 3u, b3) == PspStatus::kOk);
    assert(b0 == 0x44u);
    assert(b1 == 0x33u);
    assert(b2 == 0x22u);
    assert(b3 == 0x11u);

    uint16_t lo16 = 0, hi16 = 0;
    assert(bus.readU16(kAddr + 0u, lo16) == PspStatus::kOk);
    assert(bus.readU16(kAddr + 2u, hi16) == PspStatus::kOk);
    assert(lo16 == 0x3344u);
    assert(hi16 == 0x1122u);

    // Modify via U16 and U8 and verify U32 reflects little-endian mutation
    assert(bus.writeU16(kAddr + 2u, 0xAABB) == PspStatus::kOk);
    assert(bus.writeU8(kAddr + 0u, 0xEEu) == PspStatus::kOk);
    assert(bus.readU32(kAddr, v32) == PspStatus::kOk);
    assert(v32 == 0xAABB33EEu);

    // Natural alignment enforcement (MIPS32/Allegrex lh/lw/sh/sw semantics)
    assert(bus.readU16(kAddr + 1u, lo16) == PspStatus::kErrUnalignedAccess);
    assert(bus.writeU16(kAddr + 3u, 0x1234u) == PspStatus::kErrUnalignedAccess);
    assert(bus.readU32(kAddr + 1u, v32) == PspStatus::kErrUnalignedAccess);
    assert(bus.readU32(kAddr + 2u, v32) == PspStatus::kErrUnalignedAccess);
    assert(bus.writeU32(kAddr + 2u, 0xDEADBEEFu) == PspStatus::kErrUnalignedAccess);

    // Optional relaxed-alignment profile check
    auto relaxedProfile = PspHardwareProfile::makePsp2000Profile();
    relaxedProfile.enforceNaturalAlignment = false;
    PspMemoryBus relaxedBus(relaxedProfile);
    assert(relaxedBus.writeU32(kAddr + 1u, 0xCAFEBABEu) == PspStatus::kOk);
    assert(relaxedBus.readU32(kAddr + 1u, v32) == PspStatus::kOk);
    assert(v32 == 0xCAFEBABEu);

    std::cout << "[PASS] testBasicTypedReadsWritesAndLittleEndian\n";
}

void testMainRamBoundariesPsp1000AndPsp2000() {
    // PSP-1000 (32 MiB Main RAM: 0x08000000..0x09FFFFFF)
    PspMemoryBus bus1000(PspHardwareProfile::makePsp1000Profile());
    assert(bus1000.mainRamSizeBytes() == PspMemoryMap::kMainRamSize32Mb);

    uint8_t byteVal = 0;
    uint32_t wordVal = 0;
    assert(bus1000.writeU8(0x08000000u, 0x5Au) == PspStatus::kOk);
    assert(bus1000.readU8(0x08000000u, byteVal) == PspStatus::kOk && byteVal == 0x5Au);

    assert(bus1000.writeU8(0x09FFFFFFu, 0xA5u) == PspStatus::kOk);
    assert(bus1000.readU8(0x09FFFFFFu, byteVal) == PspStatus::kOk && byteVal == 0xA5u);

    assert(bus1000.writeU32(0x09FFFFFCu, 0x13579BDFu) == PspStatus::kOk);
    assert(bus1000.readU32(0x09FFFFFCu, wordVal) == PspStatus::kOk && wordVal == 0x13579BDFu);

    // Just before start, exact one-past-end, and boundary-straddling accesses must fail
    assert(bus1000.readU8(0x07FFFFFFu, byteVal) == PspStatus::kErrInvalidAddress);
    assert(bus1000.readU8(0x0A000000u, byteVal) == PspStatus::kErrInvalidAddress);
    assert(bus1000.writeU8(0x0A000000u, 0x11u) == PspStatus::kErrInvalidAddress);
    assert(bus1000.readU32(0x09FFFFFEu, wordVal) == PspStatus::kErrInvalidAddress);

    // PSP-2000/3000 (64 MiB Main RAM: 0x08000000..0x0BFFFFFF)
    PspMemoryBus bus2000(PspHardwareProfile::makePsp2000Profile());
    assert(bus2000.mainRamSizeBytes() == PspMemoryMap::kMainRamSize64Mb);

    assert(bus2000.writeU32(0x0A000000u, 0x2468ACE0u) == PspStatus::kOk);
    assert(bus2000.readU32(0x0A000000u, wordVal) == PspStatus::kOk && wordVal == 0x2468ACE0u);

    assert(bus2000.writeU8(0x0BFFFFFFu, 0x7Eu) == PspStatus::kOk);
    assert(bus2000.readU8(0x0BFFFFFFu, byteVal) == PspStatus::kOk && byteVal == 0x7Eu);

    assert(bus2000.writeU32(0x0BFFFFFCu, 0xDEADC0DEu) == PspStatus::kOk);
    assert(bus2000.readU32(0x0BFFFFFCu, wordVal) == PspStatus::kOk && wordVal == 0xDEADC0DEu);

    assert(bus2000.readU8(0x0C000000u, byteVal) == PspStatus::kErrInvalidAddress);
    assert(bus2000.readU32(0x0BFFFFFEu, wordVal) == PspStatus::kErrInvalidAddress);

    std::cout << "[PASS] testMainRamBoundariesPsp1000AndPsp2000\n";
}

void testVramAndScratchpadBoundaries() {
    PspMemoryBus bus(PspHardwareProfile::makePsp2000Profile());
    uint8_t b = 0;
    uint32_t w = 0;

    // VRAM base 2 MiB: 0x04000000..0x041FFFFF
    assert(bus.vramSizeBytes() == PspMemoryMap::kVramSize);
    assert(bus.writeU8(0x04000000u, 0x12u) == PspStatus::kOk);
    assert(bus.writeU8(0x041FFFFFu, 0x34u) == PspStatus::kOk);
    assert(bus.readU8(0x04000000u, b) == PspStatus::kOk && b == 0x12u);
    assert(bus.readU8(0x041FFFFFu, b) == PspStatus::kOk && b == 0x34u);

    // Just before VRAM, straddling 2 MiB bank boundary, and beyond 8 MiB mirror span
    assert(bus.readU8(0x03FFFFFFu, b) == PspStatus::kErrInvalidAddress);
    assert(bus.readU32(0x041FFFFEu, w) == PspStatus::kErrInvalidAddress);
    assert(bus.readU8(0x04800000u, b) == PspStatus::kErrInvalidAddress);

    // Profile with VRAM mirrors disabled rejects 0x04200000..0x047FFFFF
    auto noMirrorProfile = PspHardwareProfile::makePsp2000Profile();
    noMirrorProfile.enableVramMirrors = false;
    PspMemoryBus strictVramBus(noMirrorProfile);
    assert(strictVramBus.writeU32(0x041FFFFCu, 0xFACEB00Cu) == PspStatus::kOk);
    assert(strictVramBus.readU32(0x04200000u, w) == PspStatus::kErrInvalidAddress);

    // Scratchpad 16 KiB: 0x00010000..0x00013FFF
    assert(bus.scratchpadSizeBytes() == PspMemoryMap::kScratchpadSize);
    assert(bus.writeU8(0x00010000u, 0x99u) == PspStatus::kOk);
    assert(bus.writeU8(0x00013FFFu, 0x66u) == PspStatus::kOk);
    assert(bus.readU8(0x00010000u, b) == PspStatus::kOk && b == 0x99u);
    assert(bus.readU8(0x00013FFFu, b) == PspStatus::kOk && b == 0x66u);
    assert(bus.readU8(0x0000FFFFu, b) == PspStatus::kErrInvalidAddress);
    assert(bus.readU8(0x00014000u, b) == PspStatus::kErrInvalidAddress);
    assert(bus.readU32(0x00013FFEu, w) == PspStatus::kErrInvalidAddress);

    // Profile with Scratchpad disabled rejects 0x00010000
    auto noSpadProfile = PspHardwareProfile::makePsp1000Profile();
    noSpadProfile.enableScratchpad = false;
    PspMemoryBus noSpadBus(noSpadProfile);
    assert(noSpadBus.scratchpadSizeBytes() == 0u);
    assert(noSpadBus.readU8(0x00010000u, b) == PspStatus::kErrInvalidAddress);

    std::cout << "[PASS] testVramAndScratchpadBoundaries\n";
}

void testCachedAndUncachedAliasConsistency() {
    PspMemoryBus bus(PspHardwareProfile::makePsp2000Profile());
    uint32_t val = 0;

    // Main RAM aliases: KU0 (0x08..), KU1 uncached (0x48..), KSEG0 (0x88..), KSEG1 uncached (0xA8..)
    assert(bus.writeU32(0x08804100u, 0xFEEDFACEu) == PspStatus::kOk);
    assert(bus.readU32(0x48804100u, val) == PspStatus::kOk && val == 0xFEEDFACEu);
    assert(bus.readU32(0x88804100u, val) == PspStatus::kOk && val == 0xFEEDFACEu);
    assert(bus.readU32(0xA8804100u, val) == PspStatus::kOk && val == 0xFEEDFACEu);

    // Mutate via uncached user alias -> visible in cached & kernel aliases
    assert(bus.writeU32(0x48804100u, 0x01234567u) == PspStatus::kOk);
    assert(bus.readU32(0x08804100u, val) == PspStatus::kOk && val == 0x01234567u);
    assert(bus.readU32(0xA8804100u, val) == PspStatus::kOk && val == 0x01234567u);

    // VRAM aliases: cached base, uncached base, and linear mirror bank
    assert(bus.writeU32(0x04000800u, 0x89ABCDEFu) == PspStatus::kOk);
    assert(bus.readU32(0x44000800u, val) == PspStatus::kOk && val == 0x89ABCDEFu);
    assert(bus.readU32(0x04200800u, val) == PspStatus::kOk && val == 0x89ABCDEFu);
    assert(bus.readU32(0x44600800u, val) == PspStatus::kOk && val == 0x89ABCDEFu);

    // Scratchpad aliases
    assert(bus.writeU32(0x00010200u, 0x55AA55AAu) == PspStatus::kOk);
    assert(bus.readU32(0x40010200u, val) == PspStatus::kOk && val == 0x55AA55AAu);
    assert(bus.readU32(0x80010200u, val) == PspStatus::kOk && val == 0x55AA55AAu);
    assert(bus.readU32(0xA0010200u, val) == PspStatus::kOk && val == 0x55AA55AAu);

    // Verify user-only profile rejects kernel segment aliases (KSEG0/KSEG1)
    auto userOnly = PspHardwareProfile::makePsp2000Profile();
    userOnly.allowKernelSegmentAliases = false;
    PspMemoryBus userBus(userOnly);
    assert(userBus.writeU32(0x08800000u, 0x42u) == PspStatus::kOk);
    assert(userBus.readU32(0x48800000u, val) == PspStatus::kOk && val == 0x42u);
    assert(userBus.readU32(0x88800000u, val) == PspStatus::kErrInvalidAddress);
    assert(userBus.readU32(0xA8800000u, val) == PspStatus::kErrInvalidAddress);

    std::cout << "[PASS] testCachedAndUncachedAliasConsistency\n";
}

void testInvalidAddressesNeverWrap() {
    PspMemoryBus bus(PspHardwareProfile::makePsp2000Profile());
    assert(bus.writeU32(0x08800000u, 0x11112222u) == PspStatus::kOk);

    uint32_t out = 0x99999999u;
    const std::array<uint32_t, 12> invalidAddresses = {
        0x00000000u, // Null page
        0x0000FFFCu, // End of null page before scratchpad
        0x00020000u, // Unmapped gap
        0x07FFFFFCu, // Before Main RAM
        0x0C000000u, // Past 64 MiB Main RAM
        0x1C000000u, // Hardware MMIO (unsupported in Phase 6B.1)
        0x1FC00000u, // Boot ROM (unsupported)
        0xBC100000u, // Kernel MMIO Sysreg
        0x28800000u, // Illegal segment 1 (must NOT wrap to 0x08800000!)
        0x68800000u, // Illegal segment 3 (must NOT wrap to 0x08800000!)
        0xC8800000u, // Illegal KSEG2 segment 6 (must NOT wrap!)
        0xE8800000u  // Illegal KSEG3 segment 7 (must NOT wrap!)
    };

    for (uint32_t addr : invalidAddresses) {
        assert(bus.readU32(addr, out) == PspStatus::kErrInvalidAddress);
        assert(bus.writeU32(addr, 0xABCDEF01u) == PspStatus::kErrInvalidAddress);
        assert(bus.translateToHostPointer(addr, 4u) == nullptr);
        assert(!bus.isMappedRange(addr, 4u));
    }
    // Ensure valid Main RAM was never corrupted by rejected writes
    assert(bus.readU32(0x08800000u, out) == PspStatus::kOk && out == 0x11112222u);

    std::cout << "[PASS] testInvalidAddressesNeverWrap\n";
}

void testOverflowSafeByteSpansAndRegionIsolation() {
    PspMemoryBus bus(PspHardwareProfile::makePsp2000Profile());

    // Valid unaligned byte-span round trip
    const std::array<uint8_t, 7> pattern = {0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76};
    std::array<uint8_t, 7> readBack{};
    assert(bus.writeBytes(0x08801003u, pattern) == PspStatus::kOk);
    assert(bus.readBytes(0x48801003u, readBack) == PspStatus::kOk);
    assert(readBack == pattern);

    // Zero-length span on valid vs invalid address
    std::span<uint8_t> emptyOut{};
    std::span<const uint8_t> emptyIn{};
    assert(bus.readBytes(0x08801003u, emptyOut) == PspStatus::kOk);
    assert(bus.writeBytes(0x08801003u, emptyIn) == PspStatus::kOk);
    assert(bus.readBytes(0x00000000u, emptyOut) == PspStatus::kErrInvalidAddress);
    assert(bus.writeBytes(0x28800000u, emptyIn) == PspStatus::kErrInvalidAddress);

    // Overflow-safe range checks: 32-bit wraparound & huge size_t lengths
    std::array<uint8_t, 16> buf16{};
    assert(bus.readBytes(0xFFFFFFFCu, buf16) == PspStatus::kErrInvalidAddress);
    assert(bus.writeBytes(0xFFFFFFFCu, buf16) == PspStatus::kErrInvalidAddress);
    assert(bus.translateToHostPointer(0x08800000u, std::numeric_limits<size_t>::max()) == nullptr);
    assert(bus.translateToHostPointer(0x0BFFFFF8u, 16u) == nullptr);
    assert(bus.readBytes(0x0BFFFFF8u, buf16) == PspStatus::kErrInvalidAddress);
    assert(bus.readBytes(0x041FFFF8u, buf16) == PspStatus::kErrInvalidAddress);
    assert(bus.readBytes(0x00013FF8u, buf16) == PspStatus::kErrInvalidAddress);

    // Exact last 16 bytes of each region must succeed
    assert(bus.writeBytes(0x0BFFFFF0u, buf16) == PspStatus::kOk);
    assert(bus.writeBytes(0x041FFFF0u, buf16) == PspStatus::kOk);
    assert(bus.writeBytes(0x00013FF0u, buf16) == PspStatus::kOk);

    // Distinct region isolation (same offset +0x100 in Scratchpad, VRAM, Main RAM)
    assert(bus.writeU32(0x00010100u, 0xAAAAAAAAu) == PspStatus::kOk);
    assert(bus.writeU32(0x04000100u, 0xBBBBBBBBu) == PspStatus::kOk);
    assert(bus.writeU32(0x08000100u, 0xCCCCCCCCu) == PspStatus::kOk);

    uint32_t vSpad = 0, vVram = 0, vRam = 0;
    assert(bus.readU32(0x00010100u, vSpad) == PspStatus::kOk && vSpad == 0xAAAAAAAAu);
    assert(bus.readU32(0x04000100u, vVram) == PspStatus::kOk && vVram == 0xBBBBBBBBu);
    assert(bus.readU32(0x08000100u, vRam) == PspStatus::kOk && vRam == 0xCCCCCCCCu);

    // Reset zeroes all regions cleanly
    bus.reset();
    assert(bus.readU32(0x00010100u, vSpad) == PspStatus::kOk && vSpad == 0u);
    assert(bus.readU32(0x04000100u, vVram) == PspStatus::kOk && vVram == 0u);
    assert(bus.readU32(0x08000100u, vRam) == PspStatus::kOk && vRam == 0u);

    std::cout << "[PASS] testOverflowSafeByteSpansAndRegionIsolation\n";
}

void testPartitionAllocatorCoreAndEdgeCases() {
    PspMemoryBus bus(PspHardwareProfile::makePsp1000Profile());

    // Invalid partition construction fails closed
    PspPartitionAllocator invalidAlloc(bus, 0x0C000000u, 4096u);
    assert(!invalidAlloc.isValid());
    PspMemoryBlock dummy{};
    assert(invalidAlloc.allocate(64u, 64u, PspAllocationStrategy::Low, "bad", dummy) ==
           PspStatus::kErrNotInitialized);
    assert(invalidAlloc.free(1) == PspStatus::kErrNotInitialized);

    // Synthetic 4 KiB partition inside user RAM for deterministic exhaustion & fragmentation tests
    constexpr uint32_t kPartBase = 0x08900000u;
    constexpr uint32_t kPartSize = 4096u;
    PspPartitionAllocator alloc(bus, kPartBase, kPartSize);
    assert(alloc.isValid());

    auto st = alloc.stats();
    assert(st.totalFreeBytes == kPartSize);
    assert(st.largestFreeBlockBytes == kPartSize);
    assert(st.totalAllocatedBytes == 0u);
    assert(st.activeBlockCount == 0u);

    // Invalid arguments rejected
    assert(alloc.allocate(0u, 64u, PspAllocationStrategy::Low, "zero", dummy) ==
           PspStatus::kErrInvalidArgument);
    assert(alloc.allocate(64u, 0u, PspAllocationStrategy::Low, "align0", dummy) ==
           PspStatus::kErrInvalidArgument);
    assert(alloc.allocate(64u, 48u, PspAllocationStrategy::Low, "nonpow2", dummy) ==
           PspStatus::kErrInvalidArgument);

    // Alignment test (allocate 16B then 512B aligned to 256B -> must skip forward to 256B boundary)
    PspMemoryBlock bSmall{}, bAligned{};
    assert(alloc.allocate(16u, 16u, PspAllocationStrategy::Low, "small", bSmall) == PspStatus::kOk);
    assert(bSmall.baseAddress == kPartBase);
    assert(alloc.allocate(512u, 256u, PspAllocationStrategy::Low, "aligned256", bAligned) ==
           PspStatus::kOk);
    assert((bAligned.baseAddress % 256u) == 0u);
    assert(bAligned.baseAddress == kPartBase + 256u);

    // High placement strategy
    PspMemoryBlock bHigh{};
    assert(alloc.allocate(256u, 256u, PspAllocationStrategy::High, "high", bHigh) == PspStatus::kOk);
    assert(bHigh.baseAddress == kPartBase + kPartSize - 256u);

    // Clean reset for fragmentation + coalescing + exhaustion + reuse test
    alloc.reset();
    PspMemoryBlock blkA{}, blkB{}, blkC{}, blkD{};
    assert(alloc.allocate(1024u, 64u, PspAllocationStrategy::Low, "A", blkA) == PspStatus::kOk);
    assert(alloc.allocate(1024u, 64u, PspAllocationStrategy::Low, "B", blkB) == PspStatus::kOk);
    assert(alloc.allocate(1024u, 64u, PspAllocationStrategy::Low, "C", blkC) == PspStatus::kOk);
    assert(alloc.allocate(1024u, 64u, PspAllocationStrategy::Low, "D", blkD) == PspStatus::kOk);

    // Exhaustion check
    st = alloc.stats();
    assert(st.totalFreeBytes == 0u);
    assert(st.largestFreeBlockBytes == 0u);
    assert(alloc.allocate(1u, 1u, PspAllocationStrategy::Low, "oom", dummy) ==
           PspStatus::kErrOutOfMemory);

    // Write dirty data into B before freeing to verify zero-on-reuse
    assert(bus.writeU32(blkB.baseAddress, 0xDEAD1234u) == PspStatus::kOk);

    // Create fragmentation: free A and C (non-adjacent -> 2048B total free, largest block only 1024B)
    assert(alloc.free(blkA.blockId) == PspStatus::kOk);
    assert(alloc.free(blkC.blockId) == PspStatus::kOk);
    st = alloc.stats();
    assert(st.totalFreeBytes == 2048u);
    assert(st.largestFreeBlockBytes == 1024u);
    assert(st.freeSegmentCount == 2u);
    assert(alloc.allocate(2048u, 64u, PspAllocationStrategy::Low, "too_big_frag", dummy) ==
           PspStatus::kErrOutOfMemory);

    // Free B -> coalesces A + B + C into one contiguous 3072B segment!
    assert(alloc.free(blkB.blockId) == PspStatus::kOk);
    st = alloc.stats();
    assert(st.totalFreeBytes == 3072u);
    assert(st.largestFreeBlockBytes == 3072u);
    assert(st.freeSegmentCount == 1u);

    // Reuse coalesced 3072B region and verify previously dirty bytes were deterministically zeroed
    PspMemoryBlock blkLarge{};
    assert(alloc.allocate(3072u, 64u, PspAllocationStrategy::Low, "reused3k", blkLarge) ==
           PspStatus::kOk);
    assert(blkLarge.baseAddress == kPartBase);
    uint32_t checkZero = 0xFFFFFFFFu;
    assert(bus.readU32(blkB.baseAddress, checkZero) == PspStatus::kOk && checkZero == 0u);

    // Invalid free & double free detection
    assert(alloc.free(0) == PspStatus::kErrInvalidBlockId);
    assert(alloc.free(-5) == PspStatus::kErrInvalidBlockId);
    assert(alloc.free(99999) == PspStatus::kErrInvalidBlockId);
    assert(alloc.free(blkB.blockId) == PspStatus::kErrDoubleFree);

    // FixedAddress strategy check
    assert(alloc.free(blkLarge.blockId) == PspStatus::kOk);
    PspMemoryBlock blkFixed{};
    assert(alloc.allocate(512u, 256u, PspAllocationStrategy::FixedAddress, "fixed_unaligned",
                          blkFixed, kPartBase + 128u) == PspStatus::kErrUnalignedAccess);
    assert(alloc.allocate(512u, 256u, PspAllocationStrategy::FixedAddress, "fixed_ok",
                          blkFixed, kPartBase + 512u) == PspStatus::kOk);
    assert(blkFixed.baseAddress == kPartBase + 512u);

    // User RAM helper factory check on PSP-1000 (24 MiB) and PSP-2000 (56 MiB)
    auto userAlloc1000 = PspPartitionAllocator::createUserRamAllocator(bus);
    assert(userAlloc1000.isValid());
    assert(userAlloc1000.stats().partitionBase == PspMemoryMap::kUserRamBase);
    assert(userAlloc1000.stats().partitionSizeBytes == 24u * 1024u * 1024u);

    PspMemoryBus bus2000(PspHardwareProfile::makePsp2000Profile());
    auto userAlloc2000 = PspPartitionAllocator::createUserRamAllocator(bus2000);
    assert(userAlloc2000.isValid());
    assert(userAlloc2000.stats().partitionSizeBytes == 56u * 1024u * 1024u);

    std::cout << "[PASS] testPartitionAllocatorCoreAndEdgeCases\n";
}

void testRuntimeContextIntegrationWithMemoryBus() {
    PspCpuState cpu{};
    PspMemoryBus mem(PspHardwareProfile::makePsp2000Profile());
    UnimplementedPspRuntime unimpl{};

    PspRuntimeContext ctx{};
    ctx.cpu = &cpu;
    ctx.memory = &mem;
    ctx.kernel = &unimpl;
    ctx.filesystem = &unimpl;
    ctx.vfpu = &unimpl;
    ctx.ge = &unimpl;
    ctx.audio = &unimpl;
    ctx.timing = &unimpl;

    // Memory bus works through PspRuntimeContext::memory
    assert(ctx.memory->writeU32(0x08804000u, 0x03E00008u) == PspStatus::kOk);
    uint32_t insn = 0;
    assert(ctx.memory->readU32(0x48804000u, insn) == PspStatus::kOk);
    assert(insn == 0x03E00008u);

    // Unimplemented subsystems remain strictly fail-closed
    int32_t outId = 0;
    assert(ctx.kernel->createThread("test", 0x08804000u, 0x20, 4096u, outId) ==
           PspStatus::kErrUnsupported);
    assert(ctx.ge->enqueueDisplayList(0x08810000u, 0u, -1, outId) == PspStatus::kErrUnsupported);

    std::cout << "[PASS] testRuntimeContextIntegrationWithMemoryBus\n";
}

void testPspRecompHeaderBridgeAndPeaceWalkerProfile() {
    assert(PeaceWalkerRuntimeProfile::kDiscId == "ULUS-10509");
    assert(PeaceWalkerRuntimeProfile::kSaveId == "ULUS10509");
    assert(PeaceWalkerRuntimeProfile::kRamSizeBytes == 64u * 1024u * 1024u);
    assert(PeaceWalkerRuntimeProfile::kDefaultLoadBase == 0x08804000u);
    assert(verifyPspRecompMemoryMapAlignment());

    auto ctx = createInitialPeaceWalkerContext(0x08804000u, 0x09FFF000u, 0x08900000u);
    assert(ctx.pc == 0x08804000u);
    assert(ctx.gpr[28] == 0x08900000u);
    assert(ctx.gpr[29] == 0x09FFF000u);
    ctx.set_gpr(0u, 0xDEADBEEFu);
    assert(ctx.gpr[0] == 0u); // Allegrex $zero remains immutable

    // Exercise integrated VFPU vector dot product helper from allegrex_context.hpp
    const float vecA[3] = {1.0f, 2.0f, 3.0f};
    const float vecB[3] = {4.0f, 5.0f, 6.0f};
    ctx.write_vfpu_vector(vecA, 0x00u, 3u); // C000 (3-lane)
    ctx.write_vfpu_vector(vecB, 0x01u, 3u); // C010 (3-lane)
    ctx.execute_vfpu_vdot(0x02u, 0x00u, 0x01u, 3u);
    float dotOut[1]{};
    ctx.read_vfpu_vector(dotOut, 0x02u, 1u);
    assert(dotOut[0] == 32.0f);

    std::cout << "[PASS] testPspRecompHeaderBridgeAndPeaceWalkerProfile\n";
}

void testPspRecompDecoderInterpreterAndUtilities() {
    // 1. Allegrex decoder + bounded interpreter execution via Runtime
    psprecomp::Runtime rt(PeaceWalkerRuntimeProfile::kRamSizeBytes);
    auto &mem = rt.memory();
    constexpr uint32_t kEntry = 0x08804000u;
    constexpr uint32_t kReturn = 0x08804100u;
    // addiu $v0, $a0, 7  (0x24820007)
    // jr $ra             (0x03E00008)
    // addiu $v0, $v0, 5  (0x24420005) [delay slot]
    mem.store32(kEntry + 0u, 0x24820007u);
    mem.store32(kEntry + 4u, 0x03E00008u);
    mem.store32(kEntry + 8u, 0x24420005u);

    const auto d0 = psprecomp::decode_allegrex(mem.load32(kEntry));
    assert(d0.kind == psprecomp::OpcodeKind::Addiu);
    assert(d0.rs == 4u && d0.rt == 2u && d0.immediate == 7);

    auto ctx = createInitialPeaceWalkerContext(kEntry, 0x09FFF000u, 0x08900000u);
    ctx.set_gpr(4u, 30u);      // $a0 = 30
    ctx.set_gpr(31u, kReturn); // $ra = kReturn
    rt.register_function(kReturn, [](psprecomp::Runtime &runtime, psprecomp::AllegrexContext &) {
        runtime.stop("returned_ok");
    }, "test_exit");

    assert(psprecomp::interpret_allegrex(rt, ctx, 64u) == psprecomp::InterpreterExit::Dispatch);
    assert(ctx.pc == kReturn);
    assert(ctx.gpr[2] == 42u); // 30 + 7 + 5

    // 2. SHA-256 NIST standard vector ("abc")
    const std::array<uint8_t, 3> abc = {'a', 'b', 'c'};
    assert(psprecomp::sha256_bytes(std::span<const uint8_t>(abc)) ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    // 3. Raw DEFLATE stored block ("PW") directly in guest memory
    const std::array<uint8_t, 7> rawDeflate = {0x01u, 0x02u, 0x00u, 0xFDu, 0xFFu, 'P', 'W'};
    constexpr uint32_t kDeflateIn = 0x08820000u;
    constexpr uint32_t kDeflateOut = 0x08820100u;
    mem.copy_in(kDeflateIn, rawDeflate);
    const auto inflated = psprecomp::inflate_raw_deflate(mem, kDeflateOut, 16u, kDeflateIn);
    assert(inflated.status == psprecomp::RawDeflateStatus::Ok);
    assert(inflated.output_size == 2u);
    assert(mem.load8(kDeflateOut + 0u) == 'P' && mem.load8(kDeflateOut + 1u) == 'W');

    // 4. NID registry lookup
    psprecomp::NidRegistry nids;
    nids.add("ThreadManForUser", 0x446D8DE6u, "sceKernelCreateThread");
    const auto resolved = nids.resolve("ThreadManForUser", 0x446D8DE6u);
    assert(resolved.has_value() && *resolved == "sceKernelCreateThread");

    std::cout << "[PASS] testPspRecompDecoderInterpreterAndUtilities\n";
}

void testGenericPspAudioEngine() {
    psprecomp::GuestMemory mem(PeaceWalkerRuntimeProfile::kRamSizeBytes);
    constexpr uint32_t kPcmAddr = 0x08810000u;
    const std::array<int16_t, 4> monoSamples = {1000, -1000, 2000, -2000};
    for (size_t i = 0; i < monoSamples.size(); ++i) {
        mem.store16(kPcmAddr + static_cast<uint32_t>(i * 2u), static_cast<uint16_t>(monoSamples[i]));
    }

    // 1. Guest PCM staging (mono -> stereo duplication + invalid address rejection)
    std::vector<int16_t> staged;
    assert(pw::audio::stage_guest_pcm(mem, kPcmAddr, 4u, true, staged));
    assert(staged.size() == 8u);
    assert(staged[0] == 1000 && staged[1] == 1000);
    assert(staged[4] == 2000 && staged[5] == 2000);
    assert(!pw::audio::stage_guest_pcm(mem, 0u, 4u, true, staged));
    assert(staged.size() == 8u); // previous staging untouched on failure

    // 2. SAS core 32-voice PCM rendering
    pw::audio::SasCore sas;
    sas.init(256u, 32u, 0u);
    sas.set_voice_pcm(0u, kPcmAddr, static_cast<uint32_t>(monoSamples.size() * 2u), 0);
    sas.set_volume(0u, 0x1000, 0x1000);
    sas.set_pitch(0u, 0x1000u);
    sas.key_on(0u);
    assert((sas.end_flag() & 1u) == 0u); // voice 0 active
    std::array<int16_t, 16> rendered{};
    sas.render(mem, rendered.data(), 8u);
    bool anyNonZero = false;
    for (int16_t s : rendered) {
        if (s != 0) anyNonZero = true;
    }
    assert(anyNonZero);
    sas.key_off(0u);
    assert((sas.end_flag() & 1u) != 0u); // voice 0 stopped

    // 3. Portable AudioSink circular buffer mixing + pull_frames + volume/pause
    pw::audio::AudioSink sink;
    sink.set_external_drainer(true);
    sink.set_volume(0.5f);
    uint64_t cursor = 0u;
    std::array<int16_t, 8> stereoIn = {4000, -4000, 4000, -4000, 4000, -4000, 4000, -4000};
    sink.mix(cursor, stereoIn.data(), 4u, 0x8000u, 0x8000u);
    assert(sink.buffered_frames() >= 4u);

    // Pull past the 2048-frame prebuffer up to mixed frames
    std::vector<int16_t> pulled(2052u * 2u, 0);
    sink.pull_frames(pulled.data(), 2052u);
    assert(pulled[2048u * 2u] == 2000);
    assert(pulled[2048u * 2u + 1u] == -2000);

    // Paused sink outputs silence
    sink.set_paused(true);
    std::array<int16_t, 8> pausedOut = {1, 1, 1, 1, 1, 1, 1, 1};
    sink.pull_frames(pausedOut.data(), 4u);
    for (int16_t s : pausedOut) assert(s == 0);

    // 4. ATRAC decoder graceful fallback without FFmpeg
    pw::audio::AtracDecoder atrac;
    assert(!pw::audio::AtracDecoder::available());
    assert(!atrac.is_open());
    assert(!atrac.open(pw::audio::AtracCodec::Atrac3Plus, 2u, 384u, {}));

    std::cout << "[PASS] testGenericPspAudioEngine\n";
}

} // namespace

int main() {
    testBasicTypedReadsWritesAndLittleEndian();
    testMainRamBoundariesPsp1000AndPsp2000();
    testVramAndScratchpadBoundaries();
    testCachedAndUncachedAliasConsistency();
    testInvalidAddressesNeverWrap();
    testOverflowSafeByteSpansAndRegionIsolation();
    testPartitionAllocatorCoreAndEdgeCases();
    testRuntimeContextIntegrationWithMemoryBus();
    testPspRecompHeaderBridgeAndPeaceWalkerProfile();
    testPspRecompDecoderInterpreterAndUtilities();
    testGenericPspAudioEngine();
    std::cout << "All PSP memory bus, psprecomp core runtime, and generic audio tests passed.\n";
    return 0;
}
