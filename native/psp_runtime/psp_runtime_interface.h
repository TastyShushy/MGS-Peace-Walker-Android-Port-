#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace pw::runtime {

// Explicit runtime return codes. Unimplemented HLE APIs MUST return kErrUnsupported
// and NEVER return kOk to fake success.
enum class PspStatus : int32_t {
    kOk = 0,
    kErrUnsupported = -1001,
    kErrInvalidAddress = -1002,
    kErrUnalignedAccess = -1003,
    kErrInvalidArgument = -1004,
    kErrNotInitialized = -1005,
    kErrOutOfMemory = -1006,
    kErrIoFailure = -1007,
    kErrDoubleFree = -1008,
    kErrInvalidBlockId = -1009
};

const char* pspStatusToString(PspStatus status);

// Allegrex MIPS32r2 + FPU (COP1) + VFPU architectural register file
struct PspCpuState {
    std::array<uint32_t, 32> gpr{};       // $zero..$ra ($zero always enforced 0)
    uint32_t hi = 0;
    uint32_t lo = 0;
    uint32_t pc = 0;
    uint32_t nextPc = 0;

    std::array<float, 32> fpr{};          // COP1 single-precision FPU registers
    uint32_t fcr31 = 0;                   // FPU control/status register

    std::array<float, 128> vfpu{};        // 8 matrices x 4x4 = 128 scalar slots
    std::array<uint32_t, 3> vfpuPrefix{}; // S, T, D active prefix encodings
    uint32_t vfpuCc = 0;                  // VFPU condition codes

    bool halted = false;
    uint64_t executedInstructions = 0;
};

// 1. PSP Memory Bus Boundary
class IPspMemoryBus {
public:
    virtual ~IPspMemoryBus() = default;
    virtual PspStatus readU8(uint32_t guestAddr, uint8_t& outValue) const = 0;
    virtual PspStatus readU16(uint32_t guestAddr, uint16_t& outValue) const = 0;
    virtual PspStatus readU32(uint32_t guestAddr, uint32_t& outValue) const = 0;
    virtual PspStatus writeU8(uint32_t guestAddr, uint8_t value) = 0;
    virtual PspStatus writeU16(uint32_t guestAddr, uint16_t value) = 0;
    virtual PspStatus writeU32(uint32_t guestAddr, uint32_t value) = 0;
    virtual PspStatus readBytes(uint32_t guestAddr, std::span<uint8_t> outBuffer) const = 0;
    virtual PspStatus writeBytes(uint32_t guestAddr, std::span<const uint8_t> data) = 0;
    virtual void* translateToHostPointer(uint32_t guestAddr, size_t byteLength) = 0;
    virtual const void* translateToHostPointer(uint32_t guestAddr, size_t byteLength) const = 0;
};

// 2. PSP Kernel Services Boundary (ThreadManForUser / SysMemUserForUser)
class IPspKernelService {
public:
    virtual ~IPspKernelService() = default;
    virtual PspStatus createThread(
        const char* name,
        uint32_t entryGuestAddr,
        int32_t priority,
        uint32_t stackSizeBytes,
        int32_t& outThreadId
    ) = 0;
    virtual PspStatus startThread(int32_t threadId, uint32_t argLen, uint32_t argGuestPtr) = 0;
    virtual PspStatus sleepThread(bool checkCallbacks) = 0;
    virtual PspStatus allocPartitionMemory(
        int32_t partitionId,
        const char* name,
        int32_t type,
        uint32_t sizeBytes,
        uint32_t addrHint,
        int32_t& outBlockId
    ) = 0;
    virtual PspStatus dispatchSyscallNid(
        const char* libraryName,
        uint32_t nid,
        PspCpuState& cpu
    ) = 0;
};

// 3. PSP Filesystem Boundary (IoFileMgrForUser)
class IPspFilesystemService {
public:
    virtual ~IPspFilesystemService() = default;
    virtual PspStatus open(const char* pspPath, int32_t flags, int32_t mode, int32_t& outFd) = 0;
    virtual PspStatus read(int32_t fd, uint32_t dstGuestAddr, uint32_t sizeBytes, int32_t& outBytesRead) = 0;
    virtual PspStatus seek(int32_t fd, int64_t offset, int32_t whence, int64_t& outPos) = 0;
    virtual PspStatus close(int32_t fd) = 0;
};

// 4. VFPU Execution Boundary
class IPspVfpuUnit {
public:
    virtual ~IPspVfpuUnit() = default;
    virtual PspStatus executeInstruction(uint32_t instructionWord, PspCpuState& cpu, IPspMemoryBus& mem) = 0;
};

// 5. Graphics Engine Command Boundary (sceGe_user / sceDisplay)
class IPspGeService {
public:
    virtual ~IPspGeService() = default;
    virtual PspStatus enqueueDisplayList(
        uint32_t listGuestAddr,
        uint32_t stallGuestAddr,
        int32_t callbackId,
        int32_t& outListId
    ) = 0;
    virtual PspStatus updateStallAddress(int32_t listId, uint32_t stallGuestAddr) = 0;
    virtual PspStatus syncDisplayList(int32_t listId, int32_t syncType) = 0;
    virtual PspStatus setFrameBuffer(uint32_t fbGuestAddr, int32_t bufferWidth, int32_t pixelFormat) = 0;
};

// 6. Audio Services Boundary (sceAudio / sceSasCore / sceAtrac3plus)
class IPspAudioService {
public:
    virtual ~IPspAudioService() = default;
    virtual PspStatus reserveChannel(int32_t channel, int32_t sampleCount, int32_t format, int32_t& outChannel) = 0;
    virtual PspStatus outputPcmBlocking(int32_t channel, int32_t volume, uint32_t bufGuestAddr) = 0;
    virtual PspStatus decodeAtracFrame(int32_t atracId, uint32_t outGuestBuf, int32_t& outSamples) = 0;
};

// 7. Timing & Synchronization Boundary (Strictly decoupled from Android presentation FPS)
class IPspTimingService {
public:
    virtual ~IPspTimingService() = default;
    virtual PspStatus getSystemTimeMicros(uint64_t& outMicros) const = 0;
    virtual PspStatus getVblankCount(uint32_t& outVblanks) const = 0;
    virtual PspStatus waitVblankStart(bool checkCallbacks) = 0;
};

// Aggregate Runtime Context passed to generated recompiled functions
struct PspRuntimeContext {
    PspCpuState* cpu = nullptr;
    IPspMemoryBus* memory = nullptr;
    IPspKernelService* kernel = nullptr;
    IPspFilesystemService* filesystem = nullptr;
    IPspVfpuUnit* vfpu = nullptr;
    IPspGeService* ge = nullptr;
    IPspAudioService* audio = nullptr;
    IPspTimingService* timing = nullptr;
};

// Explicit Fail-Closed Unimplemented Runtime (never fakes success)
class UnimplementedPspRuntime final :
    public IPspMemoryBus,
    public IPspKernelService,
    public IPspFilesystemService,
    public IPspVfpuUnit,
    public IPspGeService,
    public IPspAudioService,
    public IPspTimingService {
public:
    uint64_t unsupportedCallCount() const { return unsupportedCalls_; }
    const std::string& lastUnsupportedApi() const { return lastApi_; }

    PspStatus readU8(uint32_t, uint8_t&) const override;
    PspStatus readU16(uint32_t, uint16_t&) const override;
    PspStatus readU32(uint32_t, uint32_t&) const override;
    PspStatus writeU8(uint32_t, uint8_t) override;
    PspStatus writeU16(uint32_t, uint16_t) override;
    PspStatus writeU32(uint32_t, uint32_t) override;
    PspStatus readBytes(uint32_t, std::span<uint8_t>) const override;
    PspStatus writeBytes(uint32_t, std::span<const uint8_t>) override;
    void* translateToHostPointer(uint32_t, size_t) override;
    const void* translateToHostPointer(uint32_t, size_t) const override;

    PspStatus createThread(const char*, uint32_t, int32_t, uint32_t, int32_t&) override;
    PspStatus startThread(int32_t, uint32_t, uint32_t) override;
    PspStatus sleepThread(bool) override;
    PspStatus allocPartitionMemory(int32_t, const char*, int32_t, uint32_t, uint32_t, int32_t&) override;
    PspStatus dispatchSyscallNid(const char*, uint32_t, PspCpuState&) override;

    PspStatus open(const char*, int32_t, int32_t, int32_t&) override;
    PspStatus read(int32_t, uint32_t, uint32_t, int32_t&) override;
    PspStatus seek(int32_t, int64_t, int32_t, int64_t&) override;
    PspStatus close(int32_t) override;

    PspStatus executeInstruction(uint32_t, PspCpuState&, IPspMemoryBus&) override;

    PspStatus enqueueDisplayList(uint32_t, uint32_t, int32_t, int32_t&) override;
    PspStatus updateStallAddress(int32_t, uint32_t) override;
    PspStatus syncDisplayList(int32_t, int32_t) override;
    PspStatus setFrameBuffer(uint32_t, int32_t, int32_t) override;

    PspStatus reserveChannel(int32_t, int32_t, int32_t, int32_t&) override;
    PspStatus outputPcmBlocking(int32_t, int32_t, uint32_t) override;
    PspStatus decodeAtracFrame(int32_t, uint32_t, int32_t&) override;

    PspStatus getSystemTimeMicros(uint64_t&) const override;
    PspStatus getVblankCount(uint32_t&) const override;
    PspStatus waitVblankStart(bool) override;

private:
    PspStatus recordUnsupported(const char* apiName) const;

    mutable uint64_t unsupportedCalls_ = 0;
    mutable std::string lastApi_;
};

} // namespace pw::runtime
