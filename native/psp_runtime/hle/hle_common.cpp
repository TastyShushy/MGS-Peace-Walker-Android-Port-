// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#include "psp_runtime/hle/hle_common.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <unordered_set>

namespace pw::hle {
namespace {

KernelHooks &hooks_storage() {
    static KernelHooks hooks;
    return hooks;
}

std::uint64_t host_monotonic_us() {
    static const auto start = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
}

} // namespace

std::string read_cstring(const GuestMemory &memory, std::uint32_t address, std::size_t max_length) {
    std::string text;
    if (address == 0u) return text;
    for (std::size_t i = 0; i < max_length; ++i) {
        const auto c = static_cast<char>(memory.load8(address + static_cast<std::uint32_t>(i)));
        if (c == '\0') break;
        text.push_back(c);
    }
    return text;
}

void write_cstring(GuestMemory &memory, std::uint32_t address, std::string_view text, std::size_t capacity) {
    if (address == 0u || capacity == 0u) return;
    const std::size_t count = std::min(text.size(), capacity - 1u);
    for (std::size_t i = 0; i < count; ++i)
        memory.store8(address + static_cast<std::uint32_t>(i), static_cast<std::uint8_t>(text[i]));
    memory.store8(address + static_cast<std::uint32_t>(count), 0u);
}

void store64(GuestMemory &memory, std::uint32_t address, std::uint64_t value) {
    memory.store32(address, static_cast<std::uint32_t>(value));
    memory.store32(address + 4u, static_cast<std::uint32_t>(value >> 32u));
}

void set_kernel_hooks(KernelHooks hooks) {
    hooks_storage() = std::move(hooks);
}

void reset_kernel_hooks() {
    hooks_storage() = KernelHooks{};
}

void finish_hle(AllegrexContext &ctx, std::uint32_t result) {
    auto &hooks = hooks_storage();
    if (hooks.finish) {
        hooks.finish(ctx, result);
        return;
    }
    ctx.set_gpr(2u, result);
    ctx.pc = ctx.gpr[31];
}

void finish_hle64(AllegrexContext &ctx, std::uint64_t result) {
    auto &hooks = hooks_storage();
    if (hooks.finish64) {
        hooks.finish64(ctx, result);
        return;
    }
    ctx.set_gpr(2u, static_cast<std::uint32_t>(result));
    ctx.set_gpr(3u, static_cast<std::uint32_t>(result >> 32u));
    ctx.pc = ctx.gpr[31];
}

std::uint64_t now_us() {
    auto &hooks = hooks_storage();
    if (hooks.now_us) return hooks.now_us();
    return host_monotonic_us();
}

const char *current_thread_name() {
    auto &hooks = hooks_storage();
    if (hooks.current_thread_name) {
        const char *name = hooks.current_thread_name();
        if (name != nullptr) return name;
    }
    return "main";
}

void notify_icache_invalidate(Runtime &runtime) {
    auto &hooks = hooks_storage();
    if (hooks.on_icache_invalidate) hooks.on_icache_invalidate(runtime);
}

HleRegistrar::HleRegistrar(Runtime &runtime) : runtime_(runtime) {
    for (const auto &symbol : runtime.nids().all()) {
        nids_by_name_[{symbol.library, symbol.name}] = symbol.nid;
    }
}

bool HleRegistrar::try_add(std::string_view library, std::string_view name, HleFunction function) {
    const auto found = nids_by_name_.find({std::string(library), std::string(name)});
    if (found == nids_by_name_.end()) return false;
    runtime_.register_hle(std::string(library), found->second, std::move(function));
    bound_.insert({std::string(library), found->second});
    return true;
}

void HleRegistrar::add(std::string_view library, std::string_view name, HleFunction function) {
    if (!try_add(library, name, std::move(function))) {
        throw psprecomp::Error("Unknown HLE function " + std::string(library) + "::" + std::string(name) +
            " (missing from configs/nids.csv)");
    }
}

bool HleRegistrar::bound(const std::string &library, std::uint32_t nid) const {
    return bound_.contains({library, nid});
}

bool trace_sync() {
    static const bool enabled = std::getenv("PW_TRACE_SYNC") != nullptr;
    return enabled;
}

void log_sync(const std::string &message) {
    static std::uint64_t remaining = [] {
        const char *limit = std::getenv("PW_TRACE_SYNC_LIMIT");
        return limit != nullptr ? std::strtoull(limit, nullptr, 10) : 4000ull;
    }();
    if (remaining == 0u) return;
    --remaining;
    std::cerr << "[sync] " << current_thread_name() << " " << message << "\n";
}

void log_once(const std::string &key, const std::string &message) {
    static std::mutex mutex;
    static std::unordered_set<std::string> seen;
    std::lock_guard<std::mutex> lock(mutex);
    if (seen.insert(key).second) std::cerr << message << "\n";
}

} // namespace pw::hle
