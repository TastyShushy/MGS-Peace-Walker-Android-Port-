// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
// ThreadManForUser and Kernel_Library: threads, time, semaphores, event flags,
// mutexes, callbacks, VTimers and interrupt masking.
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/kernel/kernel.hpp"

#include "psprecomp/common.hpp"

#include <cstring>

namespace pw::hle {
namespace {

using pw::kernel::Callback;
using pw::kernel::EventFlag;
using pw::kernel::Kernel;
using pw::kernel::Mutex;
using pw::kernel::SceUID;
using pw::kernel::Semaphore;
using pw::kernel::Thread;
using pw::kernel::ThreadStatus;
using pw::kernel::VTimer;
using pw::kernel::WaitState;
using pw::kernel::WaitType;
namespace kerr = pw::kernel::error;

constexpr std::uint32_t kEventFlagWaitMulti = 0x200u;
constexpr std::uint32_t kMutexAttrRecursive = 0x200u;

std::int32_t as_signed(std::uint32_t value) {
    return static_cast<std::int32_t>(value);
}
std::uint32_t as_unsigned(std::int32_t value) {
    return static_cast<std::uint32_t>(value);
}

void register_threads(HleRegistrar &hle) {
    hle.add("ThreadManForUser", "sceKernelCreateThread", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string name = read_cstring(rt.memory(), arg(ctx, 0), 32u);
        pw::kernel::kernel().finish(ctx,
            as_unsigned(pw::kernel::kernel().create_thread(
                name, arg(ctx, 1), arg(ctx, 2), arg(ctx, 3), arg(ctx, 4), ctx.gpr[28])));
    });
    hle.add("ThreadManForUser", "sceKernelStartThread", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().finish(
            ctx, as_unsigned(pw::kernel::kernel().start_thread(ctx, as_signed(arg(ctx, 0)), arg(ctx, 1), arg(ctx, 2))));
    });
    hle.add("ThreadManForUser", "sceKernelExitThread", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().exit_current_thread(ctx, as_signed(arg(ctx, 0)), false);
    });
    hle.add("ThreadManForUser", "sceKernelExitDeleteThread", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().exit_current_thread(ctx, as_signed(arg(ctx, 0)), true);
    });
    hle.add("ThreadManForUser", "sceKernelDeleteThread", [](Runtime &, AllegrexContext &ctx) {
        const SceUID uid = as_signed(arg(ctx, 0));
        pw::kernel::kernel().finish(ctx,
            uid == pw::kernel::kernel().current_uid() ? kerr::kNotDormant
                                                      : as_unsigned(pw::kernel::kernel().delete_thread(uid)));
    });
    hle.add("ThreadManForUser", "sceKernelTerminateThread", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().finish(
            ctx, as_unsigned(pw::kernel::kernel().terminate_thread(ctx, as_signed(arg(ctx, 0)), false)));
    });
    hle.add("ThreadManForUser", "sceKernelTerminateDeleteThread", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().finish(
            ctx, as_unsigned(pw::kernel::kernel().terminate_thread(ctx, as_signed(arg(ctx, 0)), true)));
    });
    const auto get_thread_id = [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().finish(ctx, as_unsigned(pw::kernel::kernel().current_uid()));
    };
    hle.add("ThreadManForUser", "sceKernelGetThreadId", get_thread_id);
    hle.add("Kernel_Library", "sceKernelGetThreadId", get_thread_id);
    hle.add("ThreadManForUser", "sceKernelGetThreadCurrentPriority", [](Runtime &, AllegrexContext &ctx) {
        const Thread *thread = pw::kernel::kernel().current_thread();
        pw::kernel::kernel().finish(ctx, thread != nullptr ? thread->priority : 0u);
    });
    hle.add("ThreadManForUser", "sceKernelChangeThreadPriority", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().finish(
            ctx, as_unsigned(pw::kernel::kernel().change_priority(ctx, as_signed(arg(ctx, 0)), arg(ctx, 1))));
    });
    hle.add("ThreadManForUser", "sceKernelChangeCurrentThreadAttr", [](Runtime &, AllegrexContext &ctx) {
        if (Thread *thread = pw::kernel::kernel().current_thread())
            thread->attributes = (thread->attributes & ~arg(ctx, 0)) | arg(ctx, 1);
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.add("ThreadManForUser", "sceKernelGetThreadExitStatus", [](Runtime &, AllegrexContext &ctx) {
        const Thread *thread = pw::kernel::kernel().find_thread(as_signed(arg(ctx, 0)));
        if (thread == nullptr)
            pw::kernel::kernel().finish(ctx, kerr::kUnknownThid);
        else if (thread->status != ThreadStatus::Dormant)
            pw::kernel::kernel().finish(ctx, kerr::kNotDormant);
        else
            pw::kernel::kernel().finish(ctx, as_unsigned(thread->exit_status));
    });

    const auto sleep_cb = [](Runtime &, AllegrexContext &ctx) {
        Thread *thread = pw::kernel::kernel().current_thread();
        (void)pw::kernel::kernel().deliver_callbacks();
        if (thread != nullptr && thread->wakeup_count != 0u) {
            --thread->wakeup_count;
            pw::kernel::kernel().finish(ctx, 0u);
            return;
        }
        WaitState wait{};
        wait.type = WaitType::Sleep;
        pw::kernel::kernel().block(ctx, wait, 0u);
    };
    const auto sleep = [](Runtime &, AllegrexContext &ctx) {
        Thread *thread = pw::kernel::kernel().current_thread();
        if (thread != nullptr && thread->wakeup_count != 0u) {
            --thread->wakeup_count;
            pw::kernel::kernel().finish(ctx, 0u);
            return;
        }
        WaitState wait{};
        wait.type = WaitType::Sleep;
        pw::kernel::kernel().block(ctx, wait, 0u);
    };
    hle.add("ThreadManForUser", "sceKernelSleepThread", sleep);
    hle.add("ThreadManForUser", "sceKernelSleepThreadCB", sleep_cb);
    hle.add("ThreadManForUser", "sceKernelWakeupThread", [](Runtime &, AllegrexContext &ctx) {
        Thread *thread = pw::kernel::kernel().find_thread(as_signed(arg(ctx, 0)));
        if (thread == nullptr) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownThid);
            return;
        }
        if (trace_sync()) log_sync("WakeupThread " + std::to_string(thread->uid) + " " + thread->name);
        if (thread->status == ThreadStatus::Waiting && thread->wait.type == WaitType::Sleep)
            pw::kernel::kernel().wake(*thread, 0u);
        else
            ++thread->wakeup_count;
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.try_add("ThreadManForUser", "sceKernelWaitThreadEnd", [](Runtime &, AllegrexContext &ctx) {
        const SceUID uid = as_signed(arg(ctx, 0));
        Thread *thread = pw::kernel::kernel().find_thread(uid);
        if (thread == nullptr) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownThid);
            return;
        }
        if (thread->status == ThreadStatus::Dormant || thread->status == ThreadStatus::Dead) {
            pw::kernel::kernel().finish(ctx, as_unsigned(thread->exit_status));
            return;
        }
        WaitState wait{};
        wait.type = WaitType::ThreadEnd;
        wait.object = uid;
        wait.timeout_address = arg(ctx, 1);
        pw::kernel::kernel().block(ctx, wait, 0u);
    });

    const auto delay = [](Runtime &, AllegrexContext &ctx) { pw::kernel::kernel().delay_current(ctx, arg(ctx, 0)); };
    hle.add("ThreadManForUser", "sceKernelDelayThread", delay);
    hle.add("ThreadManForUser", "sceKernelDelayThreadCB", [](Runtime &, AllegrexContext &ctx) {
        (void)pw::kernel::kernel().deliver_callbacks();
        pw::kernel::kernel().delay_current(ctx, arg(ctx, 0));
    });

    hle.add("ThreadManForUser", "sceKernelSuspendDispatchThread", [](Runtime &, AllegrexContext &ctx) {
        const bool was_enabled = pw::kernel::kernel().dispatch_enabled();
        pw::kernel::kernel().set_dispatch_enabled(false);
        pw::kernel::kernel().finish(ctx, was_enabled ? 1u : 0u);
    });
    hle.add("ThreadManForUser", "sceKernelResumeDispatchThread", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().set_dispatch_enabled(arg(ctx, 0) != 0u);
        pw::kernel::kernel().finish(ctx, 0u);
    });
}

void register_time(HleRegistrar &hle) {
    hle.add("ThreadManForUser", "sceKernelGetSystemTime", [](Runtime &rt, AllegrexContext &ctx) {
        store64(rt.memory(), arg(ctx, 0), pw::kernel::kernel().now_us());
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.add("ThreadManForUser", "sceKernelGetSystemTimeWide",
        [](Runtime &, AllegrexContext &ctx) { pw::kernel::kernel().finish64(ctx, pw::kernel::kernel().now_us()); });
    hle.add("ThreadManForUser", "sceKernelGetSystemTimeLow", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().finish(ctx, static_cast<std::uint32_t>(pw::kernel::kernel().now_us()));
    });
    hle.add("ThreadManForUser", "sceKernelSysClock2USecWide", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint64_t clock = arg64(ctx, 0);
        if (arg(ctx, 2) != 0u) rt.memory().store32(arg(ctx, 2), static_cast<std::uint32_t>(clock / 1'000'000u));
        if (arg(ctx, 3) != 0u) rt.memory().store32(arg(ctx, 3), static_cast<std::uint32_t>(clock % 1'000'000u));
        pw::kernel::kernel().finish(ctx, 0u);
    });
}

void register_semaphores(HleRegistrar &hle) {
    hle.add("ThreadManForUser", "sceKernelCreateSema", [](Runtime &rt, AllegrexContext &ctx) {
        const auto initial = as_signed(arg(ctx, 2));
        const auto maximum = as_signed(arg(ctx, 3));
        if (maximum <= 0 || initial < 0 || initial > maximum) {
            pw::kernel::kernel().finish(ctx, kerr::kIllegalCount);
            return;
        }
        const SceUID uid = pw::kernel::kernel().allocate_uid();
        pw::kernel::kernel().semaphores[uid] =
            Semaphore{read_cstring(rt.memory(), arg(ctx, 0), 32u), arg(ctx, 1), initial, maximum, {}};
        pw::kernel::kernel().finish(ctx, as_unsigned(uid));
    });
    hle.add("ThreadManForUser", "sceKernelDeleteSema", [](Runtime &, AllegrexContext &ctx) {
        auto found = pw::kernel::kernel().semaphores.find(as_signed(arg(ctx, 0)));
        if (found == pw::kernel::kernel().semaphores.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownSemid);
            return;
        }
        pw::kernel::kernel().cancel_waiters(found->second.waiters, kerr::kWaitDelete);
        pw::kernel::kernel().semaphores.erase(found);
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.add("ThreadManForUser", "sceKernelSignalSema", [](Runtime &, AllegrexContext &ctx) {
        const SceUID uid = as_signed(arg(ctx, 0));
        auto found = pw::kernel::kernel().semaphores.find(uid);
        if (found == pw::kernel::kernel().semaphores.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownSemid);
            return;
        }
        const auto signal = as_signed(arg(ctx, 1));
        if (found->second.count + signal - static_cast<std::int32_t>(found->second.waiters.size()) >
            found->second.max_count) {
            pw::kernel::kernel().finish(ctx, kerr::kSemaOverflow);
            return;
        }
        found->second.count += signal;
        pw::kernel::kernel().release_semaphore_waiters(uid);
        pw::kernel::kernel().finish(ctx, 0u);
    });
    const auto wait_sema = [](bool cb) {
        return [cb](Runtime &, AllegrexContext &ctx) {
            if (cb) (void)pw::kernel::kernel().deliver_callbacks();
            const SceUID uid = as_signed(arg(ctx, 0));
            auto found = pw::kernel::kernel().semaphores.find(uid);
            const auto wanted = as_signed(arg(ctx, 1));
            if (found == pw::kernel::kernel().semaphores.end()) {
                pw::kernel::kernel().finish(ctx, kerr::kUnknownSemid);
                return;
            }
            if (wanted <= 0 || wanted > found->second.max_count) {
                pw::kernel::kernel().finish(ctx, kerr::kIllegalCount);
                return;
            }
            Semaphore &sema = found->second;
            if (sema.waiters.empty() && sema.count >= wanted) {
                sema.count -= wanted;
                pw::kernel::kernel().finish(ctx, 0u);
                return;
            }
            sema.waiters.push_back(pw::kernel::kernel().current_uid());
            WaitState wait{};
            wait.type = WaitType::Semaphore;
            wait.object = uid;
            wait.value = static_cast<std::uint32_t>(wanted);
            wait.timeout_address = arg(ctx, 2);
            pw::kernel::kernel().block(ctx, wait, 0u);
        };
    };
    hle.add("ThreadManForUser", "sceKernelWaitSema", wait_sema(false));
    hle.try_add("ThreadManForUser", "sceKernelWaitSemaCB", wait_sema(true));
    hle.add("ThreadManForUser", "sceKernelPollSema", [](Runtime &, AllegrexContext &ctx) {
        auto found = pw::kernel::kernel().semaphores.find(as_signed(arg(ctx, 0)));
        const auto wanted = as_signed(arg(ctx, 1));
        if (found == pw::kernel::kernel().semaphores.end())
            pw::kernel::kernel().finish(ctx, kerr::kUnknownSemid);
        else if (wanted <= 0)
            pw::kernel::kernel().finish(ctx, kerr::kIllegalCount);
        else if (found->second.waiters.empty() && found->second.count >= wanted) {
            found->second.count -= wanted;
            pw::kernel::kernel().finish(ctx, 0u);
        } else {
            pw::kernel::kernel().finish(ctx, kerr::kSemaZero);
        }
    });
}

void register_event_flags(HleRegistrar &hle) {
    hle.add("ThreadManForUser", "sceKernelCreateEventFlag", [](Runtime &rt, AllegrexContext &ctx) {
        const SceUID uid = pw::kernel::kernel().allocate_uid();
        pw::kernel::kernel().event_flags[uid] =
            EventFlag{read_cstring(rt.memory(), arg(ctx, 0), 32u), arg(ctx, 1), arg(ctx, 2), {}};
        if (trace_sync())
            log_sync("CreateEventFlag " + std::to_string(uid) + " " + pw::kernel::kernel().event_flags[uid].name);
        pw::kernel::kernel().finish(ctx, as_unsigned(uid));
    });
    hle.add("ThreadManForUser", "sceKernelDeleteEventFlag", [](Runtime &, AllegrexContext &ctx) {
        auto found = pw::kernel::kernel().event_flags.find(as_signed(arg(ctx, 0)));
        if (found == pw::kernel::kernel().event_flags.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownEvfid);
            return;
        }
        pw::kernel::kernel().cancel_waiters(found->second.waiters, kerr::kWaitDelete);
        pw::kernel::kernel().event_flags.erase(found);
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.add("ThreadManForUser", "sceKernelSetEventFlag", [](Runtime &, AllegrexContext &ctx) {
        const SceUID uid = as_signed(arg(ctx, 0));
        auto found = pw::kernel::kernel().event_flags.find(uid);
        if (found == pw::kernel::kernel().event_flags.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownEvfid);
            return;
        }
        found->second.pattern |= arg(ctx, 1);
        if (trace_sync())
            log_sync("SetEventFlag " + std::to_string(uid) + " " + found->second.name +
                " bits=" + psprecomp::hex32(arg(ctx, 1)) + " -> " + psprecomp::hex32(found->second.pattern));
        pw::kernel::kernel().release_event_flag_waiters(uid);
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.add("ThreadManForUser", "sceKernelClearEventFlag", [](Runtime &, AllegrexContext &ctx) {
        auto found = pw::kernel::kernel().event_flags.find(as_signed(arg(ctx, 0)));
        if (found == pw::kernel::kernel().event_flags.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownEvfid);
            return;
        }
        found->second.pattern &= arg(ctx, 1);
        pw::kernel::kernel().finish(ctx, 0u);
    });

    const auto try_match = [](Runtime &rt, AllegrexContext &ctx, bool poll) -> bool {
        const SceUID uid = as_signed(arg(ctx, 0));
        const std::uint32_t bits = arg(ctx, 1);
        const std::uint32_t mode = arg(ctx, 2);
        const std::uint32_t out = arg(ctx, 3);
        auto found = pw::kernel::kernel().event_flags.find(uid);
        if (found == pw::kernel::kernel().event_flags.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownEvfid);
            return true;
        }
        if ((mode & ~0x31u) != 0u || (mode & 0x30u) == 0x30u) {
            pw::kernel::kernel().finish(ctx, kerr::kIllegalMode);
            return true;
        }
        if (bits == 0u) {
            pw::kernel::kernel().finish(ctx, kerr::kEvfIllegalPattern);
            return true;
        }
        EventFlag &flag = found->second;
        if (Kernel::event_flag_matches(flag.pattern, bits, mode)) {
            if (out != 0u) rt.memory().store32(out, flag.pattern);
            if ((mode & 0x10u) != 0u)
                flag.pattern = 0u;
            else if ((mode & 0x20u) != 0u)
                flag.pattern &= ~bits;
            pw::kernel::kernel().finish(ctx, 0u);
            return true;
        }
        if (poll) {
            if (out != 0u) rt.memory().store32(out, flag.pattern);
            pw::kernel::kernel().finish(ctx, kerr::kEvfCond);
            return true;
        }
        if ((flag.attributes & kEventFlagWaitMulti) == 0u && !flag.waiters.empty()) {
            pw::kernel::kernel().finish(ctx, kerr::kEvfMulti);
            return true;
        }
        return false;
    };
    hle.add("ThreadManForUser", "sceKernelPollEventFlag",
        [try_match](Runtime &rt, AllegrexContext &ctx) { (void)try_match(rt, ctx, true); });
    const auto wait_evf = [try_match](bool cb) {
        return [try_match, cb](Runtime &rt, AllegrexContext &ctx) {
            if (cb) (void)pw::kernel::kernel().deliver_callbacks();
            if (try_match(rt, ctx, false)) return;
            const SceUID uid = as_signed(arg(ctx, 0));
            if (trace_sync())
                log_sync("WaitEventFlag " + std::to_string(uid) + " " + pw::kernel::kernel().event_flags[uid].name +
                    " bits=" + psprecomp::hex32(arg(ctx, 1)) +
                    " pattern=" + psprecomp::hex32(pw::kernel::kernel().event_flags[uid].pattern));
            pw::kernel::kernel().event_flags[uid].waiters.push_back(pw::kernel::kernel().current_uid());
            WaitState wait{};
            wait.type = WaitType::EventFlag;
            wait.object = uid;
            wait.value = arg(ctx, 1);
            wait.mode = arg(ctx, 2);
            wait.out_address = arg(ctx, 3);
            wait.timeout_address = arg(ctx, 4);
            pw::kernel::kernel().block(ctx, wait, 0u);
        };
    };
    hle.add("ThreadManForUser", "sceKernelWaitEventFlag", wait_evf(false));
    hle.try_add("ThreadManForUser", "sceKernelWaitEventFlagCB", wait_evf(true));
}

void register_mutexes(HleRegistrar &hle) {
    hle.add("ThreadManForUser", "sceKernelCreateMutex", [](Runtime &rt, AllegrexContext &ctx) {
        const SceUID uid = pw::kernel::kernel().allocate_uid();
        Mutex mutex{read_cstring(rt.memory(), arg(ctx, 0), 32u), arg(ctx, 1), 0, as_signed(arg(ctx, 2)), {}};
        if (mutex.lock_count > 0) mutex.owner = pw::kernel::kernel().current_uid();
        pw::kernel::kernel().mutexes[uid] = std::move(mutex);
        pw::kernel::kernel().finish(ctx, as_unsigned(uid));
    });
    hle.add("ThreadManForUser", "sceKernelDeleteMutex", [](Runtime &, AllegrexContext &ctx) {
        auto found = pw::kernel::kernel().mutexes.find(as_signed(arg(ctx, 0)));
        if (found == pw::kernel::kernel().mutexes.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kMutexNotFound);
            return;
        }
        pw::kernel::kernel().cancel_waiters(found->second.waiters, kerr::kWaitDelete);
        pw::kernel::kernel().mutexes.erase(found);
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.add("ThreadManForUser", "sceKernelLockMutex", [](Runtime &, AllegrexContext &ctx) {
        const SceUID uid = as_signed(arg(ctx, 0));
        const auto count = as_signed(arg(ctx, 1));
        auto found = pw::kernel::kernel().mutexes.find(uid);
        if (found == pw::kernel::kernel().mutexes.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kMutexNotFound);
            return;
        }
        if (count <= 0) {
            pw::kernel::kernel().finish(ctx, kerr::kIllegalCount);
            return;
        }
        Mutex &mutex = found->second;
        if (mutex.lock_count == 0) {
            mutex.owner = pw::kernel::kernel().current_uid();
            mutex.lock_count = count;
            pw::kernel::kernel().finish(ctx, 0u);
            return;
        }
        if (mutex.owner == pw::kernel::kernel().current_uid()) {
            if ((mutex.attributes & kMutexAttrRecursive) == 0u) {
                pw::kernel::kernel().finish(ctx, kerr::kMutexRecursiveNotAllowed);
                return;
            }
            mutex.lock_count += count;
            pw::kernel::kernel().finish(ctx, 0u);
            return;
        }
        mutex.waiters.push_back(pw::kernel::kernel().current_uid());
        WaitState wait{};
        wait.type = WaitType::Mutex;
        wait.object = uid;
        wait.value = static_cast<std::uint32_t>(count);
        wait.timeout_address = arg(ctx, 2);
        pw::kernel::kernel().block(ctx, wait, 0u);
    });
    hle.add("ThreadManForUser", "sceKernelUnlockMutex", [](Runtime &, AllegrexContext &ctx) {
        const SceUID uid = as_signed(arg(ctx, 0));
        const auto count = as_signed(arg(ctx, 1));
        auto found = pw::kernel::kernel().mutexes.find(uid);
        if (found == pw::kernel::kernel().mutexes.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kMutexNotFound);
            return;
        }
        Mutex &mutex = found->second;
        if (count <= 0)
            pw::kernel::kernel().finish(ctx, kerr::kIllegalCount);
        else if (mutex.lock_count == 0 || mutex.owner != pw::kernel::kernel().current_uid())
            pw::kernel::kernel().finish(ctx, kerr::kMutexUnlocked);
        else if (count > mutex.lock_count)
            pw::kernel::kernel().finish(ctx, kerr::kMutexUnlockUnderflow);
        else {
            mutex.lock_count -= count;
            if (mutex.lock_count == 0) {
                mutex.owner = 0;
                pw::kernel::kernel().release_mutex_waiters(uid);
            }
            pw::kernel::kernel().finish(ctx, 0u);
        }
    });
}

void register_callbacks_and_timers(HleRegistrar &hle) {
    hle.add("ThreadManForUser", "sceKernelCreateCallback", [](Runtime &rt, AllegrexContext &ctx) {
        const SceUID uid = pw::kernel::kernel().allocate_uid();
        pw::kernel::kernel().callbacks[uid] = Callback{
            read_cstring(rt.memory(), arg(ctx, 0), 32u), arg(ctx, 1), arg(ctx, 2), pw::kernel::kernel().current_uid()};
        pw::kernel::kernel().finish(ctx, as_unsigned(uid));
    });
    hle.add("ThreadManForUser", "sceKernelDeleteCallback", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().finish(
            ctx, pw::kernel::kernel().callbacks.erase(as_signed(arg(ctx, 0))) != 0u ? 0u : kerr::kUnknownCbid);
    });
    hle.try_add("ThreadManForUser", "sceKernelCheckCallback", [](Runtime &, AllegrexContext &ctx) {
        const bool delivered = pw::kernel::kernel().deliver_callbacks();
        pw::kernel::kernel().finish(ctx, delivered ? 1u : 0u);
    });

    hle.add("ThreadManForUser", "sceKernelCreateVTimer", [](Runtime &rt, AllegrexContext &ctx) {
        const SceUID uid = pw::kernel::kernel().allocate_uid();
        VTimer timer{};
        timer.name = read_cstring(rt.memory(), arg(ctx, 0), 32u);
        pw::kernel::kernel().vtimers[uid] = timer;
        pw::kernel::kernel().finish(ctx, as_unsigned(uid));
    });
    hle.add("ThreadManForUser", "sceKernelStartVTimer", [](Runtime &, AllegrexContext &ctx) {
        auto found = pw::kernel::kernel().vtimers.find(as_signed(arg(ctx, 0)));
        if (found == pw::kernel::kernel().vtimers.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownVtid);
            return;
        }
        if (found->second.active) {
            pw::kernel::kernel().finish(ctx, 1u);
            return;
        }
        found->second.active = true;
        found->second.base_us = pw::kernel::kernel().now_us();
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.add("ThreadManForUser", "sceKernelSetVTimerHandlerWide", [](Runtime &, AllegrexContext &ctx) {
        auto found = pw::kernel::kernel().vtimers.find(as_signed(arg(ctx, 0)));
        if (found == pw::kernel::kernel().vtimers.end()) {
            pw::kernel::kernel().finish(ctx, kerr::kUnknownVtid);
            return;
        }
        found->second.schedule_us = arg64(ctx, 2);
        found->second.handler = arg(ctx, 4);
        found->second.common = arg(ctx, 5);
        pw::kernel::kernel().finish(ctx, 0u);
    });
}

void register_kernel_library(HleRegistrar &hle) {
    hle.add("Kernel_Library", "sceKernelCpuSuspendIntr", [](Runtime &, AllegrexContext &ctx) {
        const bool was_enabled = pw::kernel::kernel().interrupts_enabled();
        pw::kernel::kernel().set_interrupts_enabled(false);
        pw::kernel::kernel().finish(ctx, was_enabled ? 1u : 0u);
    });
    hle.add("Kernel_Library", "sceKernelCpuResumeIntr", [](Runtime &, AllegrexContext &ctx) {
        pw::kernel::kernel().set_interrupts_enabled(arg(ctx, 0) != 0u);
        pw::kernel::kernel().finish(ctx, 0u);
    });
    hle.add("Kernel_Library", "sceKernelMemset", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t address = arg(ctx, 0);
        const auto value = static_cast<std::uint8_t>(arg(ctx, 1));
        const std::uint32_t size = arg(ctx, 2);
        for (std::uint32_t i = 0; i < size; ++i) rt.memory().store8(address + i, value);
        pw::kernel::kernel().finish(ctx, address);
    });
}

} // namespace

void register_threadman(HleRegistrar &hle) {
    register_threads(hle);
    register_time(hle);
    register_semaphores(hle);
    register_event_flags(hle);
    register_mutexes(hle);
    register_callbacks_and_timers(hle);
    register_kernel_library(hle);
}

} // namespace pw::hle
