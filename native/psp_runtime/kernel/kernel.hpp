// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/runtime.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Cooperative PSP kernel for Peace Walker (ULUS-10509) and generic PSP titles:
// threads with a deterministic virtual clock, synchronization objects,
// partition memory, and guest interrupt delivery (VBlank sub-interrupts,
// VTimers, GE callbacks).
namespace pw::kernel {

using psprecomp::AllegrexContext;
using psprecomp::Runtime;
using SceUID = std::int32_t;

namespace error {
inline constexpr std::uint32_t kIllegalArgument = 0x800200D2u;
inline constexpr std::uint32_t kIllegalMemblockType = 0x800200D8u;
inline constexpr std::uint32_t kUnknownUid = 0x800200CBu;
inline constexpr std::uint32_t kNoMemory = 0x80020190u;
inline constexpr std::uint32_t kIllegalEntry = 0x80020192u;
inline constexpr std::uint32_t kIllegalPriority = 0x80020193u;
inline constexpr std::uint32_t kIllegalStackSize = 0x80020194u;
inline constexpr std::uint32_t kIllegalMode = 0x80020195u;
inline constexpr std::uint32_t kIllegalThid = 0x80020197u;
inline constexpr std::uint32_t kUnknownThid = 0x80020198u;
inline constexpr std::uint32_t kUnknownSemid = 0x80020199u;
inline constexpr std::uint32_t kUnknownEvfid = 0x8002019Au;
inline constexpr std::uint32_t kUnknownCbid = 0x800201A1u;
inline constexpr std::uint32_t kDormant = 0x800201A2u;
inline constexpr std::uint32_t kNotDormant = 0x800201A4u;
inline constexpr std::uint32_t kCanNotWait = 0x800201A7u;
inline constexpr std::uint32_t kWaitTimeout = 0x800201A8u;
inline constexpr std::uint32_t kSemaZero = 0x800201ADu;
inline constexpr std::uint32_t kSemaOverflow = 0x800201AEu;
inline constexpr std::uint32_t kEvfCond = 0x800201AFu;
inline constexpr std::uint32_t kEvfMulti = 0x800201B0u;
inline constexpr std::uint32_t kEvfIllegalPattern = 0x800201B1u;
inline constexpr std::uint32_t kWaitDelete = 0x800201B5u;
inline constexpr std::uint32_t kIllegalMemblock = 0x800201B6u;
inline constexpr std::uint32_t kIllegalCount = 0x800201BDu;
inline constexpr std::uint32_t kUnknownVtid = 0x800201BEu;
inline constexpr std::uint32_t kMutexNotFound = 0x800201C3u;
inline constexpr std::uint32_t kMutexLocked = 0x800201C4u;
inline constexpr std::uint32_t kMutexUnlocked = 0x800201C5u;
inline constexpr std::uint32_t kMutexLockOverflow = 0x800201C6u;
inline constexpr std::uint32_t kMutexUnlockUnderflow = 0x800201C7u;
inline constexpr std::uint32_t kMutexRecursiveNotAllowed = 0x800201C8u;
} // namespace error

// Guest addresses reserved by the host. 0x08800000..0x08804000 lies in user
// RAM below the load image, inside the runtime's direct dispatch window.
inline constexpr std::uint32_t kThreadExitStub = 0x08800000u;
inline constexpr std::uint32_t kInterruptReturnStub = 0x08800004u;
inline constexpr std::uint32_t kIdleStub = 0x08800008u;
inline constexpr std::uint32_t kGuestCallReturnStub = 0x0880000Cu;
// Kernel partition scratch used by the host (boot arguments, interrupt stack).
inline constexpr std::uint32_t kBootArgumentAddress = 0x08100000u;
inline constexpr std::uint32_t kInterruptStackTop = 0x08200000u;
inline constexpr std::uint32_t kVolatileMemoryBase = 0x08400000u;
inline constexpr std::uint32_t kVolatileMemorySize = 0x00400000u;
inline constexpr std::uint32_t kUserMemoryEnd = 0x0C000000u;

inline constexpr std::uint64_t kVBlankPeriodUs = 16'683u;
inline constexpr std::uint64_t kHostWaitPollUs = 1'000u;
inline constexpr std::uint32_t kVBlankInterrupt = 30u;

enum class ThreadStatus { Dormant, Ready, Running, Waiting, Dead };

enum class WaitType {
    None,
    Delay,
    Sleep,
    Semaphore,
    EventFlag,
    Mutex,
    VBlank,
    ThreadEnd,
    Host,
};

using HostWaitPoll = std::function<std::optional<std::uint32_t>(bool timed_out)>;

struct WaitState {
    WaitType type{WaitType::None};
    SceUID object{};
    std::uint32_t value{};       // requested count / bit pattern
    std::uint32_t mode{};        // event flag wait mode
    std::uint32_t out_address{}; // event flag result pattern pointer
    std::uint32_t timeout_address{};
    std::optional<std::uint64_t> deadline_us;
    HostWaitPoll host_poll;
};

struct Thread {
    SceUID uid{};
    std::string name;
    std::uint32_t entry{};
    std::uint32_t priority{};
    std::uint32_t initial_priority{};
    std::uint32_t attributes{};
    std::uint32_t stack_size{};
    std::uint32_t stack_bottom{};
    std::uint32_t control_block{}; // $k0 block, 256 bytes at the stack top
    std::uint32_t gp{};
    SceUID stack_block{};
    ThreadStatus status{ThreadStatus::Dormant};
    AllegrexContext context{};
    WaitState wait{};
    std::int32_t exit_status{};
    std::uint32_t wakeup_count{};
    std::uint64_t ready_sequence{};
};

struct Semaphore {
    std::string name;
    std::uint32_t attributes{};
    std::int32_t count{};
    std::int32_t max_count{};
    std::deque<SceUID> waiters;
};

struct EventFlag {
    std::string name;
    std::uint32_t attributes{};
    std::uint32_t pattern{};
    std::deque<SceUID> waiters;
};

struct Mutex {
    std::string name;
    std::uint32_t attributes{};
    SceUID owner{};
    std::int32_t lock_count{};
    std::deque<SceUID> waiters;
};

struct Callback {
    std::string name;
    std::uint32_t function{};
    std::uint32_t argument{};
    SceUID owner{};
    std::uint32_t notify_count{};
    std::uint32_t notify_argument{};
    bool pending{};
};

struct VTimer {
    std::string name;
    bool active{};
    std::uint64_t base_us{};        // virtual clock value when started
    std::uint64_t accumulated_us{}; // timer value while stopped
    std::uint64_t schedule_us{};    // timer value at which the handler fires
    std::uint32_t handler{};
    std::uint32_t common{};
};

struct MemoryBlock {
    std::string name;
    std::uint32_t address{};
    std::uint32_t size{};
};

struct SubInterruptHandler {
    std::uint32_t handler{};
    std::uint32_t argument{};
    bool enabled{};
};

struct InterruptCall {
    std::uint32_t function{};
    std::array<std::uint32_t, 4> arguments{};
    std::function<void(std::uint32_t)> on_return;
};

class Kernel {
public:
    void reset();
    void install(Runtime &runtime, std::uint32_t gp, std::uint32_t image_end);
    [[nodiscard]] bool installed() const noexcept { return runtime_ != nullptr; }
    [[nodiscard]] Runtime &runtime() noexcept { return *runtime_; }

    // Clock & pacing ------------------------------------------------------
    [[nodiscard]] std::uint64_t now_us() const noexcept { return now_us_; }
    [[nodiscard]] std::uint64_t vblank_count() const noexcept { return vblank_count_; }
    [[nodiscard]] std::uint64_t last_vblank_us() const noexcept { return next_vblank_us_ - kVBlankPeriodUs; }
    void set_pacing_enabled(bool enabled) noexcept {
        pacing_enabled_ = enabled;
        if (!enabled) pacing_started_ = false;
    }
    [[nodiscard]] bool pacing_enabled() const noexcept { return pacing_enabled_; }
    void resync_real_time() noexcept { pacing_started_ = false; }
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> real_time_of(
        std::uint64_t virtual_us) const noexcept {
        if (!pacing_started_ || pacing_speed_ != 1.0) return std::nullopt;
        return pacing_real_base_ +
            std::chrono::microseconds(
                static_cast<std::int64_t>(virtual_us) - static_cast<std::int64_t>(pacing_virtual_base_));
    }

    using IdleHook = std::function<void(std::chrono::steady_clock::time_point wake)>;
    using PollHook = std::function<void()>;
    void set_idle_hook(IdleHook hook) { idle_hook_ = std::move(hook); }
    void set_poll_hook(PollHook hook) { poll_hook_ = std::move(hook); }

    // Threads -------------------------------------------------------------
    [[nodiscard]] SceUID allocate_uid() noexcept { return next_uid_++; }
    [[nodiscard]] Thread *find_thread(SceUID uid) noexcept;
    [[nodiscard]] Thread *current_thread() noexcept { return find_thread(current_uid_); }
    [[nodiscard]] SceUID current_uid() const noexcept { return current_uid_; }
    void start_loader_thread(AllegrexContext &ctx, std::uint32_t entry, std::uint32_t stack_top);
    std::int32_t create_thread(const std::string &name, std::uint32_t entry, std::uint32_t priority,
        std::uint32_t stack_size, std::uint32_t attributes, std::uint32_t gp);
    std::int32_t start_thread(
        AllegrexContext &ctx, SceUID uid, std::uint32_t argument_size, std::uint32_t argument_address);
    void exit_current_thread(AllegrexContext &ctx, std::int32_t status, bool delete_thread);
    std::int32_t terminate_thread(AllegrexContext &ctx, SceUID uid, bool delete_thread);
    std::int32_t delete_thread(SceUID uid);
    std::int32_t change_priority(AllegrexContext &ctx, SceUID uid, std::uint32_t priority);

    // HLE completion ------------------------------------------------------
    void finish(AllegrexContext &ctx, std::uint32_t result);
    void finish64(AllegrexContext &ctx, std::uint64_t result);
    void block(AllegrexContext &ctx, const WaitState &wait, std::uint32_t result = 0u);
    void wake(Thread &thread, std::uint32_t result);
    void delay_current(AllegrexContext &ctx, std::uint64_t microseconds, std::uint32_t result = 0u);
    void wait_host(AllegrexContext &ctx, std::optional<std::uint64_t> timeout_us, HostWaitPoll poll);
    using GuestCallReturn = std::function<void(AllegrexContext &, std::uint32_t)>;
    void call_guest(AllegrexContext &ctx, std::uint32_t function, const std::array<std::uint32_t, 4> &arguments,
        GuestCallReturn on_return);
    void set_dispatch_enabled(bool enabled) noexcept { dispatch_enabled_ = enabled; }
    [[nodiscard]] bool dispatch_enabled() const noexcept { return dispatch_enabled_; }

    // Synchronization objects ---------------------------------------------
    std::map<SceUID, Semaphore> semaphores;
    std::map<SceUID, EventFlag> event_flags;
    std::map<SceUID, Mutex> mutexes;
    std::map<SceUID, Callback> callbacks;
    std::map<SceUID, VTimer> vtimers;
    void release_semaphore_waiters(SceUID uid);
    void release_event_flag_waiters(SceUID uid);
    void release_mutex_waiters(SceUID uid);
    void cancel_waiters(std::deque<SceUID> &waiters, std::uint32_t result);
    [[nodiscard]] static bool event_flag_matches(
        std::uint32_t pattern, std::uint32_t bits, std::uint32_t mode) noexcept;
    [[nodiscard]] std::uint64_t vtimer_value(const VTimer &timer) const noexcept;

    // Memory --------------------------------------------------------------
    std::int32_t allocate_block(
        const std::string &name, std::uint32_t type, std::uint32_t size, std::uint32_t address_or_alignment);
    std::int32_t free_block(SceUID uid);
    [[nodiscard]] const MemoryBlock *find_block(SceUID uid) const;
    [[nodiscard]] std::uint32_t free_memory() const noexcept;

    // Interrupts ----------------------------------------------------------
    std::map<std::uint32_t, std::map<std::uint32_t, SubInterruptHandler>> sub_interrupts;
    void queue_interrupt(InterruptCall call);
    void notify_callback(SceUID callback, std::uint32_t argument);
    bool deliver_callbacks();
    [[nodiscard]] bool interrupts_enabled() const noexcept { return interrupts_enabled_; }
    void set_interrupts_enabled(bool enabled) noexcept { interrupts_enabled_ = enabled; }
    [[nodiscard]] bool in_interrupt() const noexcept { return interrupt_active_; }
    void on_vblank();
    void add_vblank_hook(std::function<void()> hook) { vblank_hooks_.push_back(std::move(hook)); }

    [[nodiscard]] std::string describe_threads() const;
    void on_starvation(AllegrexContext &ctx);

    // Guest entry stubs.
    void thread_exit_stub(AllegrexContext &ctx);
    void interrupt_return_stub(AllegrexContext &ctx);
    void idle_stub(AllegrexContext &ctx);
    void guest_call_return_stub(AllegrexContext &ctx);

private:
    struct FreeRange {
        std::uint32_t address{};
        std::uint32_t size{};
    };

    std::uint32_t prepare_thread_stack(Thread &thread);
    void make_ready(Thread &thread);
    void save_current(const AllegrexContext &ctx, ThreadStatus status);
    void switch_to(AllegrexContext &ctx, Thread &thread);
    void schedule(AllegrexContext &ctx);
    [[nodiscard]] Thread *best_ready_thread() noexcept;
    void advance_clock(std::uint64_t target_us);
    bool pace_to_real_time();
    [[nodiscard]] std::optional<std::uint64_t> next_event_us() const;
    void process_timers();
    bool begin_pending_interrupt(AllegrexContext &ctx);
    void finish_wait_timeout(Thread &thread);
    void remove_waiter(Thread &thread);

    Runtime *runtime_{};
    std::uint32_t gp_{};
    AllegrexContext pristine_context_{};
    std::uint64_t idle_vblanks_{};
    SceUID next_uid_{0x100};
    SceUID current_uid_{};
    std::uint64_t next_ready_sequence_{1u};
    std::map<SceUID, std::unique_ptr<Thread>> threads_;
    std::uint64_t now_us_{};
    bool pacing_enabled_{false};
    bool pacing_started_{false};
    double pacing_speed_{1.0};
    std::chrono::steady_clock::time_point pacing_real_base_{};
    std::uint64_t pacing_virtual_base_{};
    IdleHook idle_hook_;
    PollHook poll_hook_;
    std::uint64_t next_vblank_us_{kVBlankPeriodUs};
    std::uint64_t vblank_count_{};
    bool dispatch_enabled_{true};
    bool interrupts_enabled_{true};

    std::map<SceUID, MemoryBlock> blocks_;
    std::vector<FreeRange> free_ranges_;

    struct GuestCall {
        std::uint32_t return_address{};
        GuestCallReturn on_return;
    };
    std::map<SceUID, std::vector<GuestCall>> guest_calls_;

    std::vector<std::function<void()>> vblank_hooks_;
    std::deque<InterruptCall> pending_interrupts_;
    bool interrupt_active_{};
    bool interrupted_idle_{};
    AllegrexContext interrupted_context_{};
    std::function<void(std::uint32_t)> interrupt_on_return_;
};

[[nodiscard]] Kernel &kernel();

} // namespace pw::kernel
