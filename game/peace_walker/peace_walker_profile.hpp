// Clean-room Peace Walker (ULUS-10509) PSP static recompilation profile.
#pragma once

#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>

namespace pw::kernel {
class IsoImage;
}

namespace pw::profile {

inline constexpr std::uint32_t kLoadBase = psprecomp::kDefaultPspUserLoadBase;
inline constexpr std::uint32_t kGuestRamBytes = 64u * 1024u * 1024u;
inline constexpr const char *kTitleId = "ULUS10509";
inline constexpr const char *kTitleName = "Metal Gear Solid: Peace Walker (USA)";

struct ProfilePaths {
    std::filesystem::path disc_image;
    std::shared_ptr<pw::kernel::IsoImage> disc_iso;
    std::filesystem::path memory_stick;
};

struct ProfileInstallSummary {
    std::size_t total_imports{};
    std::size_t implemented_imports{};
    std::size_t stubbed_imports{};
    std::uint32_t gp{};
    std::uint32_t entry{};
    std::uint32_t image_end{};
};

[[nodiscard]] std::filesystem::path memory_stick_directory(const std::filesystem::path &game_dir);

[[nodiscard]] std::uint32_t compute_image_end(const psprecomp::Elf32Image &elf, std::uint32_t load_base = kLoadBase);

// Installs the cooperative PSP kernel, wires all Peace Walker USA (ULUS-10509)
// HLE subsystems (ThreadMan, SysMem, ModuleMgr, InterruptManager, Power, IO,
// Display/Ctrl/GE/Audio/SAS, Atrac3+, MPEG, LibFont, Utility, Savedata), binds
// logging stubs for any uncovered imports, and prepares the loader thread.
[[nodiscard]] ProfileInstallSummary install_peace_walker_profile(
    psprecomp::Runtime &runtime, const psprecomp::Elf32Image &elf, const ProfilePaths &paths);

} // namespace pw::profile
