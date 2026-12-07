// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include "psprecomp/runtime.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace pw::gpu {
struct DrawCall;
}

namespace pw::kernel {
class IsoImage;
}

namespace pw::hle {

using psprecomp::AllegrexContext;
using psprecomp::GuestMemory;
using psprecomp::Runtime;
using HleFunction = std::function<void(Runtime &, AllegrexContext &)>;

// PSP volatile RAM window exposed by sceKernelVolatileMemLock (4 MiB).
inline constexpr std::uint32_t kVolatileMemoryBase = 0x08400000u;
inline constexpr std::uint32_t kVolatileMemorySize = 0x00400000u;

// PSP EABI argument registers: a0-a3 then t0-t3.
[[nodiscard]] inline std::uint32_t arg(const AllegrexContext &ctx, unsigned index) noexcept {
    return index < 4u ? ctx.gpr[4u + index] : ctx.gpr[8u + (index - 4u)];
}

// 64-bit arguments occupy an even-aligned register pair, low word first.
[[nodiscard]] inline std::uint64_t arg64(const AllegrexContext &ctx, unsigned low_index) noexcept {
    return static_cast<std::uint64_t>(arg(ctx, low_index)) |
        (static_cast<std::uint64_t>(arg(ctx, low_index + 1u)) << 32u);
}

[[nodiscard]] std::string read_cstring(
    const GuestMemory &memory, std::uint32_t address, std::size_t max_length = 512u);
void write_cstring(GuestMemory &memory, std::uint32_t address, std::string_view text, std::size_t capacity);
void store64(GuestMemory &memory, std::uint32_t address, std::uint64_t value);

// Optional kernel hooks installed once the cooperative PSP kernel (pw::kernel)
// is active. Until then, HLE calls finish directly via v0/v1 + ra and use a
// steady host clock.
struct KernelHooks {
    std::function<void(AllegrexContext &, std::uint32_t)> finish;
    std::function<void(AllegrexContext &, std::uint64_t)> finish64;
    std::function<std::uint64_t()> now_us;
    std::function<const char *()> current_thread_name;
    std::function<void(Runtime &)> on_icache_invalidate;
};

void set_kernel_hooks(KernelHooks hooks);
void reset_kernel_hooks();

void finish_hle(AllegrexContext &ctx, std::uint32_t result);
void finish_hle64(AllegrexContext &ctx, std::uint64_t result);
[[nodiscard]] std::uint64_t now_us();
[[nodiscard]] const char *current_thread_name();
void notify_icache_invalidate(Runtime &runtime);

// Registers HLE handlers by function name, resolving NIDs from the runtime's
// NID registry, and tracks what was bound so profiles can stub remaining imports.
class HleRegistrar {
public:
    explicit HleRegistrar(Runtime &runtime);

    void add(std::string_view library, std::string_view name, HleFunction function);
    // Binds `function` if the name exists in configs/nids.csv; returns false otherwise.
    bool try_add(std::string_view library, std::string_view name, HleFunction function);
    [[nodiscard]] bool bound(const std::string &library, std::uint32_t nid) const;
    [[nodiscard]] std::size_t count() const noexcept { return bound_.size(); }

private:
    Runtime &runtime_;
    std::map<std::pair<std::string, std::string>, std::uint32_t> nids_by_name_;
    std::set<std::pair<std::string, std::uint32_t>> bound_;
};

// True when PW_TRACE_SYNC is set: logs kernel object activity.
[[nodiscard]] bool trace_sync();
void log_sync(const std::string &message);

// Prints a diagnostic message the first time `key` is seen.
void log_once(const std::string &key, const std::string &message);

// Optional host text-input hook for sceUtilityOsk (e.g. Android dialog).
struct OskRequest {
    std::string title;
    std::string prompt;
    std::string initial;
    std::size_t max_length{};
};
using OskCallback = std::function<void(std::optional<std::string>)>;
using OskLauncher = std::function<bool(OskRequest, OskCallback)>;

// Peace Walker USA (ULUS-10509) default system parameters.
struct UtilityConfig {
    std::uint32_t language{1u};       // PSP_SYSTEMPARAM_LANGUAGE_ENGLISH
    std::uint32_t confirm_button{1u}; // PSP_SYSTEMPARAM_BUTTON_CROSS (USA)
    std::uint32_t date_format{1u};    // MMDDYYYY (USA)
    std::uint32_t time_format{0u};    // 24-hour clock
    std::uint32_t adhoc_channel{1u};  // Automatic
    std::string nickname{"BigBoss"};
    OskLauncher osk_launcher;
};

void set_utility_config(UtilityConfig config);
[[nodiscard]] const UtilityConfig &utility_config();

// Thread-safe PSP controller state fed by Android touch controls / gamepads.
struct HostInputState {
    std::uint32_t buttons{0u};
    std::uint8_t analog_x{0x80u};
    std::uint8_t analog_y{0x80u};
    std::uint8_t right_x{0x80u};
    std::uint8_t right_y{0x80u};
};

void set_host_input(const HostInputState &input);
[[nodiscard]] HostInputState host_input();

// Optional host rendering hooks wired to Android Vulkan/GLES surface.
struct FramePresentInfo {
    std::uint32_t framebuffer{};
    std::uint32_t width{480u};
    std::uint32_t height{272u};
    std::uint32_t buffer_width{512u};
    std::uint32_t pixel_format{3u};
};
using FramePresentHook = std::function<void(Runtime &, const FramePresentInfo &)>;
using GeDrawHook = std::function<void(const pw::gpu::DrawCall &, GuestMemory &)>;

struct GeRuntimeMetrics {
    std::uint64_t ge_list_submissions{0u};
    std::uint64_t ge_list_executions{0u};
    std::uint64_t ge_draw_calls{0u};
    std::uint64_t ge_block_transfers{0u};
    std::uint64_t ge_unhandled_commands{0u};
    std::string last_ge_error;
};

void set_frame_present_hook(FramePresentHook hook);
void set_ge_draw_hook(GeDrawHook hook);
void record_ge_error(std::string_view error);
[[nodiscard]] GeRuntimeMetrics get_ge_runtime_metrics();

// Direct file read helper used by sceKernelLoadModuleByID.
[[nodiscard]] std::size_t read_open_file(std::uint32_t fd, std::uint64_t offset, std::uint8_t *output, std::size_t size);
[[nodiscard]] bool mpeg_active();

// Core HLE module registration functions.
void register_atrac(HleRegistrar &hle, bool allow_silent_fallback = true);
void register_utility(HleRegistrar &hle);
void register_font(HleRegistrar &hle);
void register_system_sync(HleRegistrar &hle);
void register_threadman(HleRegistrar &hle);
void register_sysmem_kernel(HleRegistrar &hle);
void register_io(
    HleRegistrar &hle, const std::filesystem::path &disc_image, const std::filesystem::path &memory_stick);
void register_io(
    HleRegistrar &hle, std::shared_ptr<pw::kernel::IsoImage> disc_iso, const std::filesystem::path &memory_stick);
void register_media(HleRegistrar &hle);
void register_savedata(HleRegistrar &hle, const std::filesystem::path &memory_stick);
void register_mpeg(HleRegistrar &hle);

// State reset helpers for deterministic unit tests and session restarts.
void reset_atrac_state();
void reset_utility_state();
void reset_font_state();
void reset_io_state();
void reset_media_state();
void reset_savedata_state();
void reset_mpeg_state();

} // namespace pw::hle
