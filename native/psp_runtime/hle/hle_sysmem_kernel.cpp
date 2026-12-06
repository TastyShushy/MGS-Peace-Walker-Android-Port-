// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/kernel/kernel.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

namespace pw::hle {
namespace {

using pw::kernel::SceUID;
using pw::kernel::SubInterruptHandler;
using pw::kernel::kernel;

// PSP scePower callback flags: AC power online | battery exists | battery power.
inline constexpr std::uint32_t kPowerCallbackInitialFlags = 0x00001084u;

} // namespace

void register_sysmem_kernel(HleRegistrar &hle) {
    // SysMemUserForUser — partition & memory block management -----------------
    hle.try_add("SysMemUserForUser", "sceKernelAllocPartitionMemory", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string name = read_cstring(rt.memory(), arg(ctx, 1));
        const std::uint32_t type = arg(ctx, 2);
        const std::uint32_t size = arg(ctx, 3);
        const std::uint32_t addr_or_align = arg(ctx, 4);
        const std::int32_t uid = kernel().allocate_block(name, type, size, addr_or_align);
        if (trace_sync()) {
            log_sync("AllocPartitionMemory '" + name + "' size=" + std::to_string(size) +
                " -> " + std::to_string(uid));
        }
        finish_hle(ctx, static_cast<std::uint32_t>(uid));
    });

    hle.try_add("SysMemUserForUser", "sceKernelFreePartitionMemory", [](Runtime &, AllegrexContext &ctx) {
        const auto uid = static_cast<SceUID>(arg(ctx, 0));
        finish_hle(ctx, static_cast<std::uint32_t>(kernel().free_block(uid)));
    });

    hle.try_add("SysMemUserForUser", "sceKernelGetBlockHeadAddr", [](Runtime &, AllegrexContext &ctx) {
        const auto uid = static_cast<SceUID>(arg(ctx, 0));
        const auto *block = kernel().find_block(uid);
        finish_hle(ctx, block ? block->address : 0u);
    });

    hle.try_add("SysMemUserForUser", "sceKernelAllocMemoryBlock", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string name = read_cstring(rt.memory(), arg(ctx, 0));
        const std::uint32_t type = arg(ctx, 1);
        const std::uint32_t size = arg(ctx, 2);
        const std::int32_t uid = kernel().allocate_block(name, type, size, 0u);
        finish_hle(ctx, static_cast<std::uint32_t>(uid));
    });

    hle.try_add("SysMemUserForUser", "sceKernelGetMemoryBlockAddr", [](Runtime &rt, AllegrexContext &ctx) {
        const auto uid = static_cast<SceUID>(arg(ctx, 0));
        const std::uint32_t out_addr = arg(ctx, 1);
        const auto *block = kernel().find_block(uid);
        if (!block) {
            finish_hle(ctx, pw::kernel::error::kUnknownUid);
            return;
        }
        if (out_addr != 0u) rt.memory().store32(out_addr, block->address);
        finish_hle(ctx, 0u);
    });

    hle.try_add("SysMemUserForUser", "sceKernelFreeMemoryBlock", [](Runtime &, AllegrexContext &ctx) {
        const auto uid = static_cast<SceUID>(arg(ctx, 0));
        finish_hle(ctx, static_cast<std::uint32_t>(kernel().free_block(uid)));
    });

    hle.try_add("SysMemUserForUser", "sceKernelMaxFreeMemSize", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, kernel().free_memory());
    });

    hle.try_add("SysMemUserForUser", "sceKernelTotalFreeMemSize", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, kernel().free_memory());
    });

    // ModuleMgrForUser --------------------------------------------------------
    hle.try_add("ModuleMgrForUser", "sceKernelGetModuleId", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 1u);
    });

    hle.try_add("ModuleMgrForUser", "sceKernelGetModuleIdByAddress", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 1u);
    });

    hle.try_add("ModuleMgrForUser", "sceKernelLoadModuleByID", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t fd = arg(ctx, 0);
        std::array<std::uint8_t, 4> magic{};
        const std::size_t got = read_open_file(fd, 0u, magic.data(), magic.size());
        const bool is_psp_prx =
            got == 4u && magic[0] == '~' && magic[1] == 'P' && magic[2] == 'S' && magic[3] == 'P';
        const SceUID uid = kernel().allocate_uid();
        log_once("load_module_by_id_" + std::to_string(fd),
            std::string("ModuleMgrForUser::sceKernelLoadModuleByID fd=") + std::to_string(fd) +
                (is_psp_prx ? " (~PSP PRX)" : " (module)") + " -> uid=" + std::to_string(uid));
        finish_hle(ctx, static_cast<std::uint32_t>(uid));
    });

    hle.try_add("ModuleMgrForUser", "sceKernelLoadModule", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string path = read_cstring(rt.memory(), arg(ctx, 0));
        const SceUID uid = kernel().allocate_uid();
        log_once("load_module_" + path,
            "ModuleMgrForUser::sceKernelLoadModule '" + path + "' -> uid=" + std::to_string(uid));
        finish_hle(ctx, static_cast<std::uint32_t>(uid));
    });

    hle.try_add("ModuleMgrForUser", "sceKernelStartModule", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t uid = arg(ctx, 0);
        const std::uint32_t status_ptr = arg(ctx, 3);
        if (status_ptr != 0u) rt.memory().store32(status_ptr, 0u);
        finish_hle(ctx, uid);
    });

    hle.try_add("ModuleMgrForUser", "sceKernelStopModule", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t status_ptr = arg(ctx, 3);
        if (status_ptr != 0u) rt.memory().store32(status_ptr, 0u);
        finish_hle(ctx, 0u);
    });

    hle.try_add("ModuleMgrForUser", "sceKernelUnloadModule", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    hle.try_add("ModuleMgrForUser", "sceKernelStopUnloadSelfModuleWithStatus", [](Runtime &, AllegrexContext &ctx) {
        const auto exit_status = static_cast<std::int32_t>(arg(ctx, 0));
        kernel().exit_current_thread(ctx, exit_status, true);
    });

    // InterruptManager --------------------------------------------------------
    hle.try_add("InterruptManager", "sceKernelRegisterSubIntrHandler", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t intr = arg(ctx, 0);
        const std::uint32_t sub = arg(ctx, 1);
        const std::uint32_t handler = arg(ctx, 2);
        const std::uint32_t argument = arg(ctx, 3);
        kernel().sub_interrupts[intr][sub] = SubInterruptHandler{handler, argument, false};
        finish_hle(ctx, 0u);
    });

    hle.try_add("InterruptManager", "sceKernelReleaseSubIntrHandler", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t intr = arg(ctx, 0);
        const std::uint32_t sub = arg(ctx, 1);
        auto it = kernel().sub_interrupts.find(intr);
        if (it != kernel().sub_interrupts.end()) it->second.erase(sub);
        finish_hle(ctx, 0u);
    });

    hle.try_add("InterruptManager", "sceKernelEnableSubIntr", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t intr = arg(ctx, 0);
        const std::uint32_t sub = arg(ctx, 1);
        auto it = kernel().sub_interrupts.find(intr);
        if (it != kernel().sub_interrupts.end()) {
            auto sit = it->second.find(sub);
            if (sit != it->second.end()) sit->second.enabled = true;
        }
        finish_hle(ctx, 0u);
    });

    hle.try_add("InterruptManager", "sceKernelDisableSubIntr", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t intr = arg(ctx, 0);
        const std::uint32_t sub = arg(ctx, 1);
        auto it = kernel().sub_interrupts.find(intr);
        if (it != kernel().sub_interrupts.end()) {
            auto sit = it->second.find(sub);
            if (sit != it->second.end()) sit->second.enabled = false;
        }
        finish_hle(ctx, 0u);
    });

    // scePower ----------------------------------------------------------------
    hle.try_add("scePower", "scePowerRegisterCallback", [](Runtime &, AllegrexContext &ctx) {
        const auto slot = static_cast<std::int32_t>(arg(ctx, 0));
        const auto cbid = static_cast<SceUID>(arg(ctx, 1));
        if (cbid > 0) kernel().notify_callback(cbid, kPowerCallbackInitialFlags);
        finish_hle(ctx, static_cast<std::uint32_t>(slot < 0 ? 0 : slot));
    });

    hle.try_add("scePower", "scePowerUnregisterCallback", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    hle.try_add("scePower", "scePowerGetBatteryLifePercent", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 100u);
    });

    hle.try_add("scePower", "scePowerIsPowerOnline", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 1u);
    });

    hle.try_add("scePower", "scePowerIsBatteryExist", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 1u);
    });

    hle.try_add("scePower", "scePowerTick", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });
}

} // namespace pw::hle
