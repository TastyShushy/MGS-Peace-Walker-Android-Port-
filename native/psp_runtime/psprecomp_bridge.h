#pragma once

#include "psp_runtime/psp_memory_map.h"
#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/codegen_policy.hpp"
#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"
#include "psprecomp/deflate.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/function_registration.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/interpreter.hpp"
#include "psprecomp/nid_registry.hpp"
#include "psprecomp/program_analysis.hpp"
#include "psprecomp/runtime.hpp"
#include "psprecomp/sha256.hpp"

#include <cstdint>
#include <string_view>

namespace pw {

// Clean-room Peace Walker (ULUS-10509) runtime profile descriptor used by the
// static recompilation host/runtime bridge. Replaces MHP3rd's NPJB-40001 profile.
struct PeaceWalkerRuntimeProfile {
    static constexpr std::string_view kGameName = "Metal Gear Solid: Peace Walker";
    static constexpr std::string_view kDiscId = "ULUS-10509";
    static constexpr std::string_view kPspDiscId = "ULUS10509";
    static constexpr std::string_view kSaveId = "ULUS10509";
    static constexpr std::string_view kRegion = "USA";
    static constexpr std::uint32_t kRamSizeBytes = PspMemoryMap::kMainRamSize64Mb;
    static constexpr std::uint32_t kDefaultLoadBase = psprecomp::kDefaultPspUserLoadBase;
    static constexpr std::uint32_t kVramSizeBytes = psprecomp::GuestMemory::kVramSize;
};

// Creates a cleanly initialized Allegrex/VFPU context with default identity
// prefixes (0xE4 / 0xE4 / 0x0) and zeroed GPR/FPR/VFPU banks.
[[nodiscard]] psprecomp::AllegrexContext createInitialPeaceWalkerContext(
    std::uint32_t entryAddress,
    std::uint32_t stackPointer,
    std::uint32_t globalPointer) noexcept;

// Validates that the integrated psprecomp::GuestMemory physical constants align
// with PW Native's verified Phase 6B.1 PspMemoryMap constants.
[[nodiscard]] bool verifyPspRecompMemoryMapAlignment() noexcept;

} // namespace pw
