// Clean-room Peace Walker (ULUS-10509) PSP static recompilation profile.
#include "game/peace_walker/peace_walker_profile.hpp"

#include "psp_runtime/audio/audio_sink.hpp"
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/kernel/kernel.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>

namespace pw::profile {
namespace {

bool env_flag(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && value[0] != '\0' && value[0] != '0';
}

} // namespace

std::filesystem::path memory_stick_directory(const std::filesystem::path &game_dir) {
    return game_dir / "ms0";
}

std::uint32_t compute_image_end(const psprecomp::Elf32Image &elf, std::uint32_t load_base) {
    std::uint32_t end = load_base;
    const auto &segments = elf.segments();
    for (std::size_t i = 0u; i < segments.size(); ++i) {
        if (segments[i].type != 1u || segments[i].memory_size == 0u) continue;
        const std::uint32_t seg_end = elf.segment_runtime_address(i, load_base) + segments[i].memory_size;
        end = std::max(end, seg_end);
    }
    if (end == load_base) end = load_base + 0x00800000u;
    return (end + 0xFFFu) & ~0xFFFu;
}

ProfileInstallSummary install_peace_walker_profile(
    psprecomp::Runtime &runtime, const psprecomp::Elf32Image &elf, const ProfilePaths &paths) {
    const auto module = elf.find_module_info(runtime.memory(), kLoadBase);
    const std::uint32_t gp = module ? module->gp : 0u;
    const std::uint32_t entry = elf.runtime_entry(kLoadBase);
    const std::uint32_t image_end = compute_image_end(elf, kLoadBase);

    // Reset all HLE subsystem state before installing the cooperative kernel.
    pw::hle::reset_atrac_state();
    pw::hle::reset_utility_state();
    pw::hle::reset_font_state();
    pw::hle::reset_io_state();
    pw::hle::reset_media_state();
    pw::hle::reset_savedata_state();
    pw::hle::reset_mpeg_state();

    pw::audio::AudioSink::instance().initialize();

    auto &k = pw::kernel::kernel();
    k.reset();
    k.install(runtime, gp, image_end);

    pw::hle::KernelHooks hooks{};
    hooks.finish = [](psprecomp::AllegrexContext &ctx, std::uint32_t result) {
        pw::kernel::kernel().finish(ctx, result);
    };
    hooks.finish64 = [](psprecomp::AllegrexContext &ctx, std::uint64_t result) {
        pw::kernel::kernel().finish64(ctx, result);
    };
    hooks.now_us = []() { return pw::kernel::kernel().now_us(); };
    hooks.current_thread_name = []() -> const char * {
        if (auto *t = pw::kernel::kernel().current_thread()) return t->name.c_str();
        return "loader";
    };
    pw::hle::set_kernel_hooks(std::move(hooks));

    // Peace Walker USA (ULUS-10509) default system parameters.
    pw::hle::UtilityConfig util_cfg{};
    util_cfg.language = 1u;       // English
    util_cfg.confirm_button = 1u; // Cross (USA)
    util_cfg.date_format = 1u;    // MMDDYYYY
    util_cfg.time_format = 0u;    // 24-hour
    util_cfg.adhoc_channel = 1u;
    util_cfg.nickname = "BigBoss";
    pw::hle::set_utility_config(std::move(util_cfg));

    const std::filesystem::path memory_stick =
        paths.memory_stick.empty() ? memory_stick_directory(paths.disc_image.parent_path()) : paths.memory_stick;

    pw::hle::HleRegistrar hle(runtime);
    pw::hle::register_threadman(hle);
    pw::hle::register_sysmem_kernel(hle);
    pw::hle::register_system_sync(hle);
    if (paths.disc_iso) {
        pw::hle::register_io(hle, paths.disc_iso, memory_stick);
    } else {
        pw::hle::register_io(hle, paths.disc_image, memory_stick);
    }
    pw::hle::register_media(hle);
    pw::hle::register_atrac(hle, true);
    pw::hle::register_mpeg(hle);
    pw::hle::register_font(hle);
    pw::hle::register_utility(hle);
    pw::hle::register_savedata(hle, memory_stick);

    ProfileInstallSummary summary{};
    summary.gp = gp;
    summary.entry = entry;
    summary.image_end = image_end;

    if (module) {
        const auto imports = elf.scan_imports(runtime.memory(), *module);
        summary.total_imports = imports.size();
        const bool strict = env_flag("PW_STRICT_HLE");
        for (const auto &imp : imports) {
            if (hle.bound(imp.library, imp.nid)) {
                ++summary.implemented_imports;
                continue;
            }
            ++summary.stubbed_imports;
            if (strict) continue;

            std::ostringstream label;
            label << imp.library << "::";
            if (const auto resolved = runtime.nids().resolve(imp.library, imp.nid)) {
                label << *resolved;
            } else {
                label << "0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << imp.nid;
            }
            std::string display_name = label.str();
            runtime.register_hle(imp.library, imp.nid,
                [lib = imp.library, nid = imp.nid, display_name = std::move(display_name)](
                    psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
                    std::ostringstream key;
                    key << "stub_" << lib << "_" << std::hex << nid;
                    pw::hle::log_once(key.str(), "Unimplemented PSP import stubbed -> 0: " + display_name);
                    pw::hle::finish_hle(ctx, 0u);
                });
        }
    }

    // Prepare the EBOOT boot argument string and launch the loader thread.
    static constexpr const char kBootArg[] = "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN";
    pw::hle::write_cstring(runtime.memory(), pw::kernel::kBootArgumentAddress, kBootArg, sizeof(kBootArg));
    runtime.cpu().gpr[4] = static_cast<std::uint32_t>(sizeof(kBootArg));
    runtime.cpu().gpr[5] = pw::kernel::kBootArgumentAddress;
    k.start_loader_thread(runtime.cpu(), entry, 0u);

    return summary;
}

} // namespace pw::profile
