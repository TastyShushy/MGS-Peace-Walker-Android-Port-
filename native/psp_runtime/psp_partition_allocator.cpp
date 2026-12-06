#include "psp_runtime/psp_partition_allocator.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace pw::runtime {

namespace {

bool isPowerOfTwo(uint32_t value) {
    return value != 0u && (value & (value - 1u)) == 0u;
}

bool alignUpU64(uint64_t value, uint64_t alignment, uint64_t& outAligned) {
    const uint64_t mask = alignment - 1ULL;
    if (value > std::numeric_limits<uint64_t>::max() - mask) {
        return false;
    }
    outAligned = (value + mask) & ~mask;
    return true;
}

} // namespace

PspPartitionAllocator::PspPartitionAllocator(
    PspMemoryBus& bus,
    uint32_t partitionBase,
    uint32_t partitionSizeBytes
) : bus_(bus),
    partitionBase_(partitionBase),
    partitionSizeBytes_(partitionSizeBytes),
    valid_(partitionSizeBytes > 0u && bus_.isMappedRange(partitionBase, partitionSizeBytes)) {
    if (valid_) {
        freeSegments_.push_back(FreeSegment{partitionBase_, partitionSizeBytes_});
    }
}

PspPartitionAllocator PspPartitionAllocator::createUserRamAllocator(PspMemoryBus& bus) {
    const auto& profile = bus.profile();
    return PspPartitionAllocator(bus, profile.userPartitionBase, profile.userPartitionSizeBytes);
}

void PspPartitionAllocator::reset() {
    activeBlocks_.clear();
    freedBlockIds_.clear();
    freeSegments_.clear();
    nextBlockId_ = 1;
    if (valid_) {
        freeSegments_.push_back(FreeSegment{partitionBase_, partitionSizeBytes_});
    }
}

PspStatus PspPartitionAllocator::allocate(
    uint32_t sizeBytes,
    uint32_t alignment,
    PspAllocationStrategy strategy,
    const std::string& name,
    PspMemoryBlock& outBlock,
    uint32_t fixedAddressHint
) {
    if (!valid_) {
        return PspStatus::kErrNotInitialized;
    }
    if (sizeBytes == 0u || !isPowerOfTwo(alignment)) {
        return PspStatus::kErrInvalidArgument;
    }
    if (nextBlockId_ <= 0 || nextBlockId_ == std::numeric_limits<int32_t>::max()) {
        return PspStatus::kErrOutOfMemory;
    }

    size_t chosenIdx = freeSegments_.size();
    uint64_t chosenStart = 0;

    if (strategy == PspAllocationStrategy::Low) {
        for (size_t i = 0; i < freeSegments_.size(); ++i) {
            const uint64_t segStart = freeSegments_[i].base;
            const uint64_t segEnd = segStart + freeSegments_[i].size;
            uint64_t alignedStart = 0;
            if (!alignUpU64(segStart, alignment, alignedStart)) {
                continue;
            }
            if (alignedStart <= segEnd && static_cast<uint64_t>(sizeBytes) <= (segEnd - alignedStart)) {
                chosenIdx = i;
                chosenStart = alignedStart;
                break;
            }
        }
    } else if (strategy == PspAllocationStrategy::High) {
        for (size_t rev = freeSegments_.size(); rev > 0; --rev) {
            const size_t i = rev - 1u;
            const uint64_t segStart = freeSegments_[i].base;
            const uint64_t segEnd = segStart + freeSegments_[i].size;
            if (static_cast<uint64_t>(sizeBytes) > (segEnd - segStart)) {
                continue;
            }
            const uint64_t maxStart = segEnd - static_cast<uint64_t>(sizeBytes);
            const uint64_t alignedStart = maxStart & ~(static_cast<uint64_t>(alignment) - 1ULL);
            if (alignedStart >= segStart) {
                chosenIdx = i;
                chosenStart = alignedStart;
                break;
            }
        }
    } else if (strategy == PspAllocationStrategy::FixedAddress) {
        if ((fixedAddressHint & (alignment - 1u)) != 0u) {
            return PspStatus::kErrUnalignedAccess;
        }
        const uint64_t reqStart = fixedAddressHint;
        const uint64_t reqEnd = reqStart + static_cast<uint64_t>(sizeBytes);
        for (size_t i = 0; i < freeSegments_.size(); ++i) {
            const uint64_t segStart = freeSegments_[i].base;
            const uint64_t segEnd = segStart + freeSegments_[i].size;
            if (reqStart >= segStart && reqEnd <= segEnd) {
                chosenIdx = i;
                chosenStart = reqStart;
                break;
            }
        }
    } else {
        return PspStatus::kErrInvalidArgument;
    }

    if (chosenIdx >= freeSegments_.size()) {
        return PspStatus::kErrOutOfMemory;
    }

    const uint32_t allocBase = static_cast<uint32_t>(chosenStart);
    void* hostPtr = bus_.translateToHostPointer(allocBase, sizeBytes);
    if (!hostPtr) {
        return PspStatus::kErrInvalidAddress;
    }

    // Split chosen free segment into optional prefix and suffix leftovers.
    const FreeSegment seg = freeSegments_[chosenIdx];
    const uint64_t segStart = seg.base;
    const uint64_t segEnd = segStart + seg.size;
    const uint64_t allocEnd = chosenStart + static_cast<uint64_t>(sizeBytes);

    freeSegments_.erase(freeSegments_.begin() + static_cast<std::ptrdiff_t>(chosenIdx));
    size_t insertPos = chosenIdx;
    if (chosenStart > segStart) {
        freeSegments_.insert(
            freeSegments_.begin() + static_cast<std::ptrdiff_t>(insertPos),
            FreeSegment{static_cast<uint32_t>(segStart), static_cast<uint32_t>(chosenStart - segStart)}
        );
        ++insertPos;
    }
    if (allocEnd < segEnd) {
        freeSegments_.insert(
            freeSegments_.begin() + static_cast<std::ptrdiff_t>(insertPos),
            FreeSegment{static_cast<uint32_t>(allocEnd), static_cast<uint32_t>(segEnd - allocEnd)}
        );
    }

    // Deterministically zero newly allocated guest bytes.
    std::memset(hostPtr, 0, sizeBytes);

    PspMemoryBlock block{};
    block.blockId = nextBlockId_++;
    block.baseAddress = allocBase;
    block.sizeBytes = sizeBytes;
    block.alignment = alignment;
    block.name = name;

    activeBlocks_.emplace(block.blockId, block);
    outBlock = block;
    return PspStatus::kOk;
}

PspStatus PspPartitionAllocator::free(int32_t blockId) {
    if (!valid_) {
        return PspStatus::kErrNotInitialized;
    }
    if (blockId <= 0) {
        return PspStatus::kErrInvalidBlockId;
    }

    const auto it = activeBlocks_.find(blockId);
    if (it == activeBlocks_.end()) {
        if (freedBlockIds_.find(blockId) != freedBlockIds_.end()) {
            return PspStatus::kErrDoubleFree;
        }
        return PspStatus::kErrInvalidBlockId;
    }

    const FreeSegment released{it->second.baseAddress, it->second.sizeBytes};
    activeBlocks_.erase(it);
    freedBlockIds_.insert(blockId);

    // Insert in sorted address order and coalesce contiguous free spans.
    auto pos = std::lower_bound(
        freeSegments_.begin(),
        freeSegments_.end(),
        released.base,
        [](const FreeSegment& seg, uint32_t addr) { return seg.base < addr; }
    );
    freeSegments_.insert(pos, released);
    coalesceFreeSegments();

    return PspStatus::kOk;
}

void PspPartitionAllocator::coalesceFreeSegments() {
    if (freeSegments_.size() <= 1u) {
        return;
    }
    std::vector<FreeSegment> merged;
    merged.reserve(freeSegments_.size());
    merged.push_back(freeSegments_[0]);
    for (size_t i = 1; i < freeSegments_.size(); ++i) {
        FreeSegment& back = merged.back();
        const FreeSegment& cur = freeSegments_[i];
        if (static_cast<uint64_t>(back.base) + back.size == static_cast<uint64_t>(cur.base)) {
            back.size += cur.size;
        } else {
            merged.push_back(cur);
        }
    }
    freeSegments_ = std::move(merged);
}

PspStatus PspPartitionAllocator::getBlockInfo(int32_t blockId, PspMemoryBlock& outBlock) const {
    if (!valid_) {
        return PspStatus::kErrNotInitialized;
    }
    const auto it = activeBlocks_.find(blockId);
    if (it == activeBlocks_.end()) {
        return (freedBlockIds_.find(blockId) != freedBlockIds_.end())
            ? PspStatus::kErrDoubleFree
            : PspStatus::kErrInvalidBlockId;
    }
    outBlock = it->second;
    return PspStatus::kOk;
}

PspAllocatorStats PspPartitionAllocator::stats() const {
    PspAllocatorStats st{};
    st.partitionBase = partitionBase_;
    st.partitionSizeBytes = partitionSizeBytes_;
    st.activeBlockCount = activeBlocks_.size();
    st.freeSegmentCount = freeSegments_.size();

    uint32_t totalFree = 0u;
    uint32_t largestFree = 0u;
    for (const auto& seg : freeSegments_) {
        totalFree += seg.size;
        if (seg.size > largestFree) {
            largestFree = seg.size;
        }
    }
    st.totalFreeBytes = totalFree;
    st.largestFreeBlockBytes = largestFree;
    st.totalAllocatedBytes = partitionSizeBytes_ - totalFree;
    return st;
}

} // namespace pw::runtime
