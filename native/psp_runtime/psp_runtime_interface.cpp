#include "psp_runtime/psp_runtime_interface.h"

namespace pw::runtime {

const char* pspStatusToString(PspStatus status) {
    switch (status) {
        case PspStatus::kOk: return "PSP_OK";
        case PspStatus::kErrUnsupported: return "PSP_ERR_UNSUPPORTED";
        case PspStatus::kErrInvalidAddress: return "PSP_ERR_INVALID_ADDRESS";
        case PspStatus::kErrUnalignedAccess: return "PSP_ERR_UNALIGNED_ACCESS";
        case PspStatus::kErrInvalidArgument: return "PSP_ERR_INVALID_ARGUMENT";
        case PspStatus::kErrNotInitialized: return "PSP_ERR_NOT_INITIALIZED";
        case PspStatus::kErrOutOfMemory: return "PSP_ERR_OUT_OF_MEMORY";
        case PspStatus::kErrIoFailure: return "PSP_ERR_IO_FAILURE";
        case PspStatus::kErrDoubleFree: return "PSP_ERR_DOUBLE_FREE";
        case PspStatus::kErrInvalidBlockId: return "PSP_ERR_INVALID_BLOCK_ID";
        default: return "PSP_ERR_UNKNOWN";
    }
}

PspStatus UnimplementedPspRuntime::recordUnsupported(const char* apiName) const {
    ++unsupportedCalls_;
    lastApi_ = apiName ? apiName : "unknown";
    return PspStatus::kErrUnsupported;
}

PspStatus UnimplementedPspRuntime::readU8(uint32_t, uint8_t&) const { return recordUnsupported("Memory::readU8"); }
PspStatus UnimplementedPspRuntime::readU16(uint32_t, uint16_t&) const { return recordUnsupported("Memory::readU16"); }
PspStatus UnimplementedPspRuntime::readU32(uint32_t, uint32_t&) const { return recordUnsupported("Memory::readU32"); }
PspStatus UnimplementedPspRuntime::writeU8(uint32_t, uint8_t) { return recordUnsupported("Memory::writeU8"); }
PspStatus UnimplementedPspRuntime::writeU16(uint32_t, uint16_t) { return recordUnsupported("Memory::writeU16"); }
PspStatus UnimplementedPspRuntime::writeU32(uint32_t, uint32_t) { return recordUnsupported("Memory::writeU32"); }
PspStatus UnimplementedPspRuntime::readBytes(uint32_t, std::span<uint8_t>) const {
    return recordUnsupported("Memory::readBytes");
}
PspStatus UnimplementedPspRuntime::writeBytes(uint32_t, std::span<const uint8_t>) {
    return recordUnsupported("Memory::writeBytes");
}
void* UnimplementedPspRuntime::translateToHostPointer(uint32_t, size_t) {
    recordUnsupported("Memory::translateToHostPointer");
    return nullptr;
}
const void* UnimplementedPspRuntime::translateToHostPointer(uint32_t, size_t) const {
    recordUnsupported("Memory::translateToHostPointer");
    return nullptr;
}

PspStatus UnimplementedPspRuntime::createThread(const char*, uint32_t, int32_t, uint32_t, int32_t&) {
    return recordUnsupported("Kernel::sceKernelCreateThread");
}
PspStatus UnimplementedPspRuntime::startThread(int32_t, uint32_t, uint32_t) {
    return recordUnsupported("Kernel::sceKernelStartThread");
}
PspStatus UnimplementedPspRuntime::sleepThread(bool) {
    return recordUnsupported("Kernel::sceKernelSleepThread");
}
PspStatus UnimplementedPspRuntime::allocPartitionMemory(int32_t, const char*, int32_t, uint32_t, uint32_t, int32_t&) {
    return recordUnsupported("Kernel::sceKernelAllocPartitionMemory");
}
PspStatus UnimplementedPspRuntime::dispatchSyscallNid(const char* lib, uint32_t, PspCpuState&) {
    return recordUnsupported(lib ? lib : "Kernel::dispatchSyscallNid");
}

PspStatus UnimplementedPspRuntime::open(const char*, int32_t, int32_t, int32_t&) {
    return recordUnsupported("Filesystem::sceIoOpen");
}
PspStatus UnimplementedPspRuntime::read(int32_t, uint32_t, uint32_t, int32_t&) {
    return recordUnsupported("Filesystem::sceIoRead");
}
PspStatus UnimplementedPspRuntime::seek(int32_t, int64_t, int32_t, int64_t&) {
    return recordUnsupported("Filesystem::sceIoLseek");
}
PspStatus UnimplementedPspRuntime::close(int32_t) {
    return recordUnsupported("Filesystem::sceIoClose");
}

PspStatus UnimplementedPspRuntime::executeInstruction(uint32_t, PspCpuState&, IPspMemoryBus&) {
    return recordUnsupported("VFPU::executeInstruction");
}

PspStatus UnimplementedPspRuntime::enqueueDisplayList(uint32_t, uint32_t, int32_t, int32_t&) {
    return recordUnsupported("GE::sceGeListEnQueue");
}
PspStatus UnimplementedPspRuntime::updateStallAddress(int32_t, uint32_t) {
    return recordUnsupported("GE::sceGeListUpdateStallAddr");
}
PspStatus UnimplementedPspRuntime::syncDisplayList(int32_t, int32_t) {
    return recordUnsupported("GE::sceGeListSync");
}
PspStatus UnimplementedPspRuntime::setFrameBuffer(uint32_t, int32_t, int32_t) {
    return recordUnsupported("Display::sceDisplaySetFrameBuf");
}

PspStatus UnimplementedPspRuntime::reserveChannel(int32_t, int32_t, int32_t, int32_t&) {
    return recordUnsupported("Audio::sceAudioChReserve");
}
PspStatus UnimplementedPspRuntime::outputPcmBlocking(int32_t, int32_t, uint32_t) {
    return recordUnsupported("Audio::sceAudioOutputBlocking");
}
PspStatus UnimplementedPspRuntime::decodeAtracFrame(int32_t, uint32_t, int32_t&) {
    return recordUnsupported("MediaEngine::sceAtracDecodeData");
}

PspStatus UnimplementedPspRuntime::getSystemTimeMicros(uint64_t&) const {
    return recordUnsupported("Timing::sceKernelGetSystemTimeWide");
}
PspStatus UnimplementedPspRuntime::getVblankCount(uint32_t&) const {
    return recordUnsupported("Timing::sceDisplayGetVcount");
}
PspStatus UnimplementedPspRuntime::waitVblankStart(bool) {
    return recordUnsupported("Timing::sceDisplayWaitVblankStart");
}

} // namespace pw::runtime
