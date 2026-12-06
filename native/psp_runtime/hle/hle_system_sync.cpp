// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
//
// Kernel-independent synchronous PSP HLE modules:
//   - sceDmac (sceDmacMemcpy with VRAM copy tracking)
//   - SysMemUserForUser (SDK version, compiler version, sceKernelPrintf)
//   - sceSuspendForUser (sceKernelPowerTick, sceKernelVolatileMemLock/Unlock)
//   - UtilsForUser (dcache/icache flushes, GPO, libc time/gettimeofday/clock)
//   - LoadExecForUser (sceKernelRegisterExitCallback, sceKernelExitGame)
//   - StdioForUser (stdin/stdout/stderr)
//   - sceRtc (local clock, UTC clock, tick counters)
//   - sceImpose, sceOpenPSID, scePower (clock frequency & WLAN clock queries)
#include "psp_runtime/hle/hle_common.hpp"

#include "graphics/ge/ge_state.hpp"
#include "psprecomp/common.hpp"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <string>
#include <string_view>

namespace pw::hle {
namespace {

constexpr std::uint64_t kUnixToPspRtcEpochUs = 62135596800000000ull; // 0001-01-01 -> 1970-01-01

std::uint64_t boot_unix_us() {
    static const std::uint64_t value = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
    return value;
}

std::uint64_t guest_unix_us() {
    return boot_unix_us() + now_us();
}

void return_success(Runtime &, AllegrexContext &ctx) {
    finish_hle(ctx, 0u);
}

std::string format_guest(const GuestMemory &memory, const AllegrexContext &ctx, const std::string &format) {
    std::string out;
    unsigned next = 1u;
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%' || i + 1u >= format.size()) {
            out.push_back(format[i]);
            continue;
        }
        std::size_t j = i + 1u;
        while (j < format.size() && std::string_view("-+ #0123456789.lhz").find(format[j]) != std::string_view::npos)
            ++j;
        if (j >= format.size()) break;
        const char conversion = format[j];
        const std::uint32_t value = next < 8u ? arg(ctx, next) : 0u;
        switch (conversion) {
        case '%':
            out.push_back('%');
            break;
        case 'd':
        case 'i':
            out += std::to_string(static_cast<std::int32_t>(value));
            ++next;
            break;
        case 'u':
            out += std::to_string(value);
            ++next;
            break;
        case 'x':
        case 'X':
        case 'p':
            out += psprecomp::hex32(value);
            ++next;
            break;
        case 'c':
            out.push_back(static_cast<char>(value));
            ++next;
            break;
        case 's':
            out += read_cstring(memory, value, 256u);
            ++next;
            break;
        default:
            out += format.substr(i, j - i + 1u);
            ++next;
            break;
        }
        i = j;
    }
    return out;
}

void write_psp_time(GuestMemory &memory, std::uint32_t out, const std::tm &tm, std::uint32_t microseconds) {
    if (out == 0u) return;
    memory.store16(out, static_cast<std::uint16_t>(tm.tm_year + 1900));
    memory.store16(out + 2u, static_cast<std::uint16_t>(tm.tm_mon + 1));
    memory.store16(out + 4u, static_cast<std::uint16_t>(tm.tm_mday));
    memory.store16(out + 6u, static_cast<std::uint16_t>(tm.tm_hour));
    memory.store16(out + 8u, static_cast<std::uint16_t>(tm.tm_min));
    memory.store16(out + 10u, static_cast<std::uint16_t>(tm.tm_sec));
    memory.store32(out + 12u, microseconds);
}

void register_sysmem_and_dmac(HleRegistrar &hle) {
    hle.add("SysMemUserForUser", "sceKernelSetCompilerVersion", return_success);
    hle.try_add("SysMemUserForUser", "sceKernelSetCompiledSdkVersion", return_success);
    hle.add("SysMemUserForUser", "sceKernelSetCompiledSdkVersion603_605", return_success);
    hle.add("SysMemUserForUser", "sceKernelPrintf", [](Runtime &rt, AllegrexContext &ctx) {
        std::cerr << "[guest] " << format_guest(rt.memory(), ctx, read_cstring(rt.memory(), arg(ctx, 0), 1024u));
        finish_hle(ctx, 0u);
    });

    hle.add("sceSuspendForUser", "sceKernelPowerTick", return_success);
    hle.add("sceSuspendForUser", "sceKernelVolatileMemLock", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 1) != 0u) rt.memory().store32(arg(ctx, 1), kVolatileMemoryBase);
        if (arg(ctx, 2) != 0u) rt.memory().store32(arg(ctx, 2), kVolatileMemorySize);
        finish_hle(ctx, 0u);
    });
    hle.add("sceSuspendForUser", "sceKernelVolatileMemUnlock", return_success);

    hle.add("sceDmac", "sceDmacMemcpy", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t destination = arg(ctx, 0);
        const std::uint32_t source = arg(ctx, 1);
        const std::uint32_t size = arg(ctx, 2);
        const auto in_vram = [](std::uint32_t address) { return (address & 0x1F000000u) == 0x04000000u; };
        if (in_vram(source)) gpu::note_vram_copy(destination, source, size);
        if (destination < source || destination >= source + size) {
            for (std::uint32_t i = 0; i < size; ++i)
                rt.memory().store8(destination + i, rt.memory().load8(source + i));
        } else {
            for (std::uint32_t i = size; i-- > 0u;)
                rt.memory().store8(destination + i, rt.memory().load8(source + i));
        }
        finish_hle(ctx, 0u);
    });
}

void register_utils(HleRegistrar &hle) {
    for (const char *name : {"sceKernelDcacheWritebackAll", "sceKernelDcacheWritebackInvalidateAll",
             "sceKernelDcacheInvalidateRange", "sceKernelDcacheWritebackRange", "sceKernelSetGPO"}) {
        hle.add("UtilsForUser", name, return_success);
    }

    const auto flush_icache = [](Runtime &rt, AllegrexContext &ctx) {
        notify_icache_invalidate(rt);
        finish_hle(ctx, 0u);
    };
    hle.add("UtilsForUser", "sceKernelIcacheInvalidateAll", flush_icache);
    hle.add("UtilsForUser", "sceKernelIcacheInvalidateRange", flush_icache);

    hle.add("UtilsForUser", "sceKernelLibcTime", [](Runtime &rt, AllegrexContext &ctx) {
        const auto seconds = static_cast<std::uint32_t>(guest_unix_us() / 1'000'000u);
        if (arg(ctx, 0) != 0u) rt.memory().store32(arg(ctx, 0), seconds);
        finish_hle(ctx, seconds);
    });
    hle.add("UtilsForUser", "sceKernelLibcGettimeofday", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint64_t now = guest_unix_us();
        if (arg(ctx, 0) != 0u) {
            rt.memory().store32(arg(ctx, 0), static_cast<std::uint32_t>(now / 1'000'000u));
            rt.memory().store32(arg(ctx, 0) + 4u, static_cast<std::uint32_t>(now % 1'000'000u));
        }
        if (arg(ctx, 1) != 0u) {
            rt.memory().store32(arg(ctx, 1), 0u);
            rt.memory().store32(arg(ctx, 1) + 4u, 0u);
        }
        finish_hle(ctx, 0u);
    });
    hle.add("UtilsForUser", "sceKernelLibcClock", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, static_cast<std::uint32_t>(now_us()));
    });
}

void register_process_and_platform(HleRegistrar &hle) {
    hle.add("LoadExecForUser", "sceKernelRegisterExitCallback", return_success);
    hle.add("LoadExecForUser", "sceKernelExitGame", [](Runtime &rt, AllegrexContext &ctx) {
        (void)ctx;
        rt.stop("guest called sceKernelExitGame");
    });

    hle.add("StdioForUser", "sceKernelStdin", [](Runtime &, AllegrexContext &ctx) { finish_hle(ctx, 0u); });
    hle.add("StdioForUser", "sceKernelStdout", [](Runtime &, AllegrexContext &ctx) { finish_hle(ctx, 1u); });
    hle.add("StdioForUser", "sceKernelStderr", [](Runtime &, AllegrexContext &ctx) { finish_hle(ctx, 2u); });

    hle.add("scePower", "scePowerSetClockFrequency630", return_success);
    hle.add("scePower", "scePowerCheckWlanCoexistenceClock", return_success);

    hle.add("sceRtc", "sceRtcGetCurrentClockLocalTime", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint64_t now = guest_unix_us();
        const auto seconds = static_cast<std::time_t>(now / 1'000'000u);
        std::tm tm{};
#if defined(_WIN32)
        localtime_s(&tm, &seconds);
#else
        localtime_r(&seconds, &tm);
#endif
        write_psp_time(rt.memory(), arg(ctx, 0), tm, static_cast<std::uint32_t>(now % 1'000'000u));
        finish_hle(ctx, 0u);
    });
    hle.try_add("sceRtc", "sceRtcGetCurrentClock", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint64_t now = guest_unix_us();
        const auto tz_minutes = static_cast<std::int32_t>(arg(ctx, 1));
        const auto seconds = static_cast<std::time_t>(
            static_cast<std::int64_t>(now / 1'000'000u) + static_cast<std::int64_t>(tz_minutes) * 60);
        std::tm tm{};
#if defined(_WIN32)
        gmtime_s(&tm, &seconds);
#else
        gmtime_r(&seconds, &tm);
#endif
        write_psp_time(rt.memory(), arg(ctx, 0), tm, static_cast<std::uint32_t>(now % 1'000'000u));
        finish_hle(ctx, 0u);
    });
    hle.try_add("sceRtc", "sceRtcGetCurrentTick", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 0) != 0u) store64(rt.memory(), arg(ctx, 0), guest_unix_us() + kUnixToPspRtcEpochUs);
        finish_hle(ctx, 0u);
    });
    hle.try_add("sceRtc", "sceRtcGetTickResolution", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 1'000'000u);
    });

    hle.add("sceImpose", "sceImposeSetLanguageMode", return_success);
    hle.add("sceOpenPSID", "sceOpenPSIDGetOpenPSID", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 0) != 0u) {
            for (std::uint32_t i = 0; i < 16u; ++i)
                rt.memory().store8(arg(ctx, 0) + i, static_cast<std::uint8_t>(0x10u + i));
        }
        finish_hle(ctx, 0u);
    });
}

} // namespace

void register_system_sync(HleRegistrar &hle) {
    register_sysmem_and_dmac(hle);
    register_utils(hle);
    register_process_and_platform(hle);
}

} // namespace pw::hle
