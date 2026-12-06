// SPDX-License-Identifier: MIT
// Integrated from TeamGDB/Yakumo (include/psprecomp/interpreter.hpp)
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace psprecomp {

struct AllegrexContext;
class Runtime;

// Last-resort execution for guest addresses the AOT corpus does not cover.
enum class InterpreterExit {
    // ctx.pc reached an address the runtime can dispatch normally: a registered
    // function, an import stub, or an address a hook has just made valid.
    Dispatch,
    // The instruction budget ran out.  ctx.pc is the next instruction; the
    // caller regains control so scheduling and preemption still happen.
    Budget,
    // Runtime::stop() was called with a diagnostic.
    Stopped,
    // The entry address holds no readable guest instruction, so the caller
    // keeps its own diagnostic instead.
    Unreachable,
};

struct InterpreterStats {
    std::uint64_t instructions{};
    std::uint64_t entries{};
    std::size_t distinct_entry_addresses{};
};

InterpreterExit interpret_allegrex(Runtime &runtime, AllegrexContext &ctx, std::uint64_t instruction_budget = 0u);

[[nodiscard]] bool interpreter_fallback_enabled() noexcept;
void set_interpreter_fallback_enabled(bool enabled) noexcept;
[[nodiscard]] std::uint64_t interpreter_instruction_budget() noexcept;

[[nodiscard]] InterpreterStats interpreter_stats() noexcept;
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint64_t>> interpreter_entry_profile();
void report_interpreter_stats(std::size_t limit = 20u);
void reset_interpreter_stats() noexcept;

} // namespace psprecomp
