#pragma once

#include "psp_runtime/psp_memory_bus.h"
#include "psp_runtime/psp_runtime_interface.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace pw::runtime {

// Allocation placement policy mirroring PSP partition semantics.
enum class PspAllocationStrategy : int32_t {
    Low = 0,          // Lowest-address first-fit (analogous to PSP_SMEM_Low)
    High = 1,         // Highest-address fit (analogous to PSP_SMEM_High)
    FixedAddress = 2  // Exact guest address request (analogous to PSP_SMEM_Addr)
};

struct PspMemoryBlock {
    int32_t blockId = 0;
    uint32_t baseAddress = 0;
    uint32_t sizeBytes = 0;
    uint32_t alignment = 1;
    std::string name;
};

struct PspAllocatorStats {
    uint32_t partitionBase = 0;
    uint32_t partitionSizeBytes = 0;
    uint32_t totalAllocatedBytes = 0;
    uint32_t totalFreeBytes = 0;
    uint32_t largestFreeBlockBytes = 0;
    size_t activeBlockCount = 0;
    size_t freeSegmentCount = 0;
};

// Deterministic guest memory partition allocator integrated with PspMemoryBus (Phase 6B.1).
//
// Scope notice:
//   This is a clean-room block allocator backing a contiguous guest partition on PspMemoryBus
//   (supports alignment, Low/High/FixedAddress placement, coalescing on free, fragmentation queries,
//   invalid-free detection, and double-free detection).
//   It is NOT yet a full HLE implementation of Sony's SysMemUserForUser kernel module (which also
//   requires PSP UID object tables, multi-partition IDs 1..11, SDK version quirks, and thread/ISR
//   locking planned for Phase 6B.2).
class PspPartitionAllocator {
public:
    static constexpr uint32_t kDefaultAlignment = 64u;

    PspPartitionAllocator(PspMemoryBus& bus, uint32_t partitionBase, uint32_t partitionSizeBytes);

    static PspPartitionAllocator createUserRamAllocator(PspMemoryBus& bus);

    bool isValid() const { return valid_; }

    PspStatus allocate(
        uint32_t sizeBytes,
        uint32_t alignment,
        PspAllocationStrategy strategy,
        const std::string& name,
        PspMemoryBlock& outBlock,
        uint32_t fixedAddressHint = 0u
    );

    PspStatus free(int32_t blockId);
    PspStatus getBlockInfo(int32_t blockId, PspMemoryBlock& outBlock) const;
    PspAllocatorStats stats() const;
    void reset();

private:
    struct FreeSegment {
        uint32_t base = 0;
        uint32_t size = 0;
    };

    void coalesceFreeSegments();

    PspMemoryBus& bus_;
    uint32_t partitionBase_ = 0;
    uint32_t partitionSizeBytes_ = 0;
    bool valid_ = false;
    int32_t nextBlockId_ = 1;

    std::vector<FreeSegment> freeSegments_;
    std::unordered_map<int32_t, PspMemoryBlock> activeBlocks_;
    std::unordered_set<int32_t> freedBlockIds_;
};

} // namespace pw::runtime
