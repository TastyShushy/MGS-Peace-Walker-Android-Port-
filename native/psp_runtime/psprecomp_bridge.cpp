#include "psp_runtime/psprecomp_bridge.h"

namespace pw {

static_assert(psprecomp::GuestMemory::kPhysicalBase == PspMemoryMap::kMainRamBase,
              "psprecomp RAM physical base must match verified PspMemoryMap");
static_assert(psprecomp::GuestMemory::kVramPhysicalBase == PspMemoryMap::kVramBase,
              "psprecomp VRAM physical base must match verified PspMemoryMap");
static_assert(psprecomp::GuestMemory::kVramSize == PspMemoryMap::kVramSize,
              "psprecomp VRAM size must match verified PspMemoryMap");
static_assert(psprecomp::GuestMemory::kVramAddressSpan == PspMemoryMap::kVramMirrorSpan,
              "psprecomp VRAM mirror span must match verified PspMemoryMap");

psprecomp::AllegrexContext createInitialPeaceWalkerContext(
    std::uint32_t entryAddress,
    std::uint32_t stackPointer,
    std::uint32_t globalPointer) noexcept {
    psprecomp::AllegrexContext ctx{};
    ctx.pc = entryAddress;
    ctx.set_gpr(28u, globalPointer); // $gp
    ctx.set_gpr(29u, stackPointer);  // $sp
    ctx.eat_vfpu_prefixes();
    return ctx;
}

bool verifyPspRecompMemoryMapAlignment() noexcept {
    const auto syncStmt = psprecomp::codegen::memory_ordering_statement(psprecomp::OpcodeKind::Sync);
    const auto cacheStmt = psprecomp::codegen::memory_ordering_statement(psprecomp::OpcodeKind::Cache);
    return !syncStmt.empty() && !cacheStmt.empty() &&
           psprecomp::GuestMemory::canonical(0x44000000u) == PspMemoryMap::kVramBase &&
           psprecomp::GuestMemory::canonical(0x88804000u) == PeaceWalkerRuntimeProfile::kDefaultLoadBase;
}

} // namespace pw
