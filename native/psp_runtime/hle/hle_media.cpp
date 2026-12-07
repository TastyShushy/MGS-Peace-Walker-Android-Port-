// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#include "graphics/ge/ge_state.hpp"
#include "psp_runtime/audio/audio_sink.hpp"
#include "psp_runtime/audio/guest_pcm.hpp"
#include "psp_runtime/audio/sas_core.hpp"
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/kernel/kernel.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace pw::hle {
namespace {

using pw::kernel::InterruptCall;
using pw::kernel::WaitState;
using pw::kernel::WaitType;
using pw::kernel::kernel;

inline constexpr std::uint32_t kEdramAddress = 0x04000000u;
inline constexpr std::uint32_t kEdramSize = 0x00200000u;
inline constexpr std::uint32_t kAudioErrorNoChannel = 0x80260005u;
inline constexpr std::uint32_t kAudioErrorInvalidChannel = 0x80260003u;
inline constexpr std::uint32_t kAudioErrorInvalidSize = 0x80260006u;
inline constexpr std::uint32_t kAudioFormatMono = 0x10u;

struct GeCallback {
    std::uint32_t signal_func{};
    std::uint32_t signal_arg{};
    std::uint32_t finish_func{};
    std::uint32_t finish_arg{};
};

struct GeList {
    std::uint32_t pc{};
    std::uint32_t stall{};
    std::int32_t callback_id{-1};
    bool finished{};
};

struct AudioChannel {
    bool reserved{};
    std::uint32_t sample_count{256u};
    bool mono{};
    std::uint32_t left_volume{0x8000u};
    std::uint32_t right_volume{0x8000u};
    std::uint64_t cursor{};
    std::vector<std::int16_t> staging;
};

struct MediaState {
    FramePresentInfo display{};
    pw::gpu::GeState ge;
    std::int32_t next_ge_callback{1};
    std::int32_t next_ge_list{1};
    std::map<std::int32_t, GeCallback> ge_callbacks;
    std::map<std::int32_t, GeList> ge_lists;
    bool display_fb_dirty{false};
    std::array<AudioChannel, 8> audio_channels{};
    AudioChannel src_channel{};
    std::vector<std::int16_t> sas_buffer;
};

MediaState &media() {
    static MediaState state;
    return state;
}

std::mutex g_input_mutex;
HostInputState g_input{};
FramePresentHook g_frame_present_hook;
GeDrawHook g_ge_draw_hook;

std::atomic<std::uint64_t> g_ge_list_submissions{0u};
std::atomic<std::uint64_t> g_ge_list_executions{0u};
std::atomic<std::uint64_t> g_ge_draw_calls{0u};
std::atomic<std::uint64_t> g_ge_block_transfers{0u};
std::atomic<std::uint64_t> g_ge_unhandled_commands{0u};
std::mutex g_ge_error_mutex;
std::string g_last_ge_error;

void set_last_ge_error_internal(std::string_view err) {
    std::lock_guard<std::mutex> lock(g_ge_error_mutex);
    g_last_ge_error.assign(err.begin(), err.end());
}

[[nodiscard]] bool targets_active_display_fb(std::uint32_t write_addr, const FramePresentInfo &display) noexcept {
    if (display.framebuffer == 0u || write_addr == 0u) return false;
    const std::uint32_t fb_canon = GuestMemory::canonical(display.framebuffer);
    const std::uint32_t wr_canon = GuestMemory::canonical(write_addr);
    const std::uint32_t bpp = (display.pixel_format == 3u) ? 4u : 2u;
    const std::uint32_t stride = std::max<std::uint32_t>(display.buffer_width, std::max<std::uint32_t>(display.width, 480u));
    const std::uint32_t height = std::max<std::uint32_t>(display.height, 272u);
    const std::uint32_t fb_bytes = stride * height * bpp;
    return wr_canon >= fb_canon && wr_canon < (fb_canon + fb_bytes);
}

void flush_dirty_display_fb(Runtime &rt) {
    auto &m = media();
    if (!m.display_fb_dirty || m.display.framebuffer == 0u || !g_frame_present_hook) return;
    m.display_fb_dirty = false;
    g_frame_present_hook(rt, m.display);
}

void apply_ge_block_transfer(GuestMemory &memory, const pw::gpu::BlockTransfer &xfer) {
    if (xfer.width == 0u || xfer.height == 0u || xfer.bytes_per_pixel == 0u) return;
    const std::size_t row_bytes = static_cast<std::size_t>(xfer.width) * xfer.bytes_per_pixel;
    bool copied_any = false;
    for (std::uint32_t row = 0u; row < xfer.height; ++row) {
        const std::uint32_t src_addr = xfer.source +
            ((xfer.source_y + row) * xfer.source_stride + xfer.source_x) * xfer.bytes_per_pixel;
        const std::uint32_t dst_addr = xfer.destination +
            ((xfer.destination_y + row) * xfer.destination_stride + xfer.destination_x) * xfer.bytes_per_pixel;
        auto *src = memory.raw_pointer(src_addr, row_bytes);
        auto *dst = memory.raw_pointer(dst_addr, row_bytes);
        if (src != nullptr && dst != nullptr) {
            std::memmove(dst, src, row_bytes);
            copied_any = true;
        }
    }
    if (copied_any) {
        g_ge_block_transfers.fetch_add(1u, std::memory_order_relaxed);
        if (targets_active_display_fb(xfer.destination, media().display)) {
            media().display_fb_dirty = true;
        }
    } else {
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "GE block transfer out of bounds (src=0x%08X dst=0x%08X %ux%u)",
                      xfer.source, xfer.destination, xfer.width, xfer.height);
        set_last_ge_error_internal(buf);
    }
}

void execute_ge_list(Runtime &rt, GeList &list) {
    if (list.finished || list.pc == 0u) return;
    if (list.stall != 0u && GuestMemory::canonical(list.pc) == GuestMemory::canonical(list.stall)) {
        return;
    }
    if (!rt.memory().contains(list.pc, 4u)) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "GE display-list PC 0x%08X outside PSP memory", list.pc);
        set_last_ge_error_internal(buf);
        list.finished = true;
        return;
    }

    auto &state = media();
    g_ge_list_executions.fetch_add(1u, std::memory_order_relaxed);

    state.ge.set_draw_sink([&rt](const pw::gpu::DrawCall &call) {
        g_ge_draw_calls.fetch_add(1u, std::memory_order_relaxed);
        if (g_ge_draw_hook) g_ge_draw_hook(call, rt.memory());
        if (targets_active_display_fb(call.target.color_address, media().display)) {
            media().display_fb_dirty = true;
        }
    });
    state.ge.set_transfer_sink([&rt](const pw::gpu::BlockTransfer &xfer) {
        apply_ge_block_transfer(rt.memory(), xfer);
    });
    state.ge.set_signal_sink([cbid = list.callback_id](std::uint32_t signal, std::uint32_t) {
        auto &m = media();
        auto it = m.ge_callbacks.find(cbid);
        if (it == m.ge_callbacks.end() || it->second.signal_func == 0u) return;
        InterruptCall call{};
        call.function = it->second.signal_func;
        call.arguments = {signal & 0xFFFFu, it->second.signal_arg, 0u, 0u};
        kernel().queue_interrupt(std::move(call));
    });

    bool finished = false;
    list.pc = state.ge.execute(rt.memory(), list.pc, list.stall, finished);
    list.finished = finished;
    g_ge_unhandled_commands.store(state.ge.unhandled_command_count(), std::memory_order_relaxed);

    if (finished) {
        auto it = state.ge_callbacks.find(list.callback_id);
        if (it != state.ge_callbacks.end() && it->second.finish_func != 0u) {
            InterruptCall call{};
            call.function = it->second.finish_func;
            call.arguments = {0u, it->second.finish_arg, 0u, 0u};
            kernel().queue_interrupt(std::move(call));
        }
    }
}

void write_ctrl_buffers(GuestMemory &memory, std::uint32_t address, std::uint32_t count, bool invert_buttons) {
    const HostInputState snap = host_input();
    const std::uint32_t timestamp = static_cast<std::uint32_t>(now_us());
    const std::uint32_t buttons = invert_buttons ? ~snap.buttons : snap.buttons;
    for (std::uint32_t i = 0u; i < count; ++i) {
        const std::uint32_t entry = address + i * 16u;
        memory.store32(entry + 0u, timestamp);
        memory.store32(entry + 4u, buttons);
        memory.store8(entry + 8u, snap.analog_x);
        memory.store8(entry + 9u, snap.analog_y);
        memory.store8(entry + 10u, snap.right_x);
        memory.store8(entry + 11u, snap.right_y);
        memory.store32(entry + 12u, 0u);
    }
}

void output_audio_channel(Runtime &rt, AllegrexContext &ctx, AudioChannel &ch, std::uint32_t left_vol,
    std::uint32_t right_vol, std::uint32_t buffer_addr, bool blocking) {
    if (buffer_addr != 0u && ch.sample_count > 0u) {
        if (pw::audio::stage_guest_pcm(rt.memory(), buffer_addr, ch.sample_count, ch.mono, ch.staging)) {
            pw::audio::AudioSink::instance().mix(
                ch.cursor, ch.staging.data(), ch.sample_count, left_vol, right_vol);
        }
    }
    if (blocking && ch.sample_count > 0u) {
        const std::uint64_t duration_us =
            (static_cast<std::uint64_t>(ch.sample_count) * 1'000'000ull) / pw::audio::kSampleRate;
        kernel().delay_current(ctx, std::max<std::uint64_t>(duration_us, 100u), 0u);
    } else {
        finish_hle(ctx, 0u);
    }
}

} // namespace

void set_host_input(const HostInputState &input) {
    std::lock_guard<std::mutex> lock(g_input_mutex);
    g_input = input;
}

HostInputState host_input() {
    std::lock_guard<std::mutex> lock(g_input_mutex);
    return g_input;
}

void set_frame_present_hook(FramePresentHook hook) {
    g_frame_present_hook = std::move(hook);
}

void set_ge_draw_hook(GeDrawHook hook) {
    g_ge_draw_hook = std::move(hook);
}

void record_ge_error(std::string_view error) {
    set_last_ge_error_internal(error);
}

GeRuntimeMetrics get_ge_runtime_metrics() {
    GeRuntimeMetrics out{};
    out.ge_list_submissions = g_ge_list_submissions.load(std::memory_order_relaxed);
    out.ge_list_executions = g_ge_list_executions.load(std::memory_order_relaxed);
    out.ge_draw_calls = g_ge_draw_calls.load(std::memory_order_relaxed);
    out.ge_block_transfers = g_ge_block_transfers.load(std::memory_order_relaxed);
    out.ge_unhandled_commands = g_ge_unhandled_commands.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(g_ge_error_mutex);
        out.last_ge_error = g_last_ge_error;
    }
    return out;
}

void reset_media_state() {
    media() = MediaState{};
    g_frame_present_hook = {};
    g_ge_draw_hook = {};
    g_ge_list_submissions.store(0u, std::memory_order_relaxed);
    g_ge_list_executions.store(0u, std::memory_order_relaxed);
    g_ge_draw_calls.store(0u, std::memory_order_relaxed);
    g_ge_block_transfers.store(0u, std::memory_order_relaxed);
    g_ge_unhandled_commands.store(0u, std::memory_order_relaxed);
    set_last_ge_error_internal({});
    set_host_input(HostInputState{});
}

void register_media(HleRegistrar &hle) {
    // sceDisplay --------------------------------------------------------------
    hle.try_add("sceDisplay", "sceDisplaySetMode", [](Runtime &, AllegrexContext &ctx) {
        auto &d = media().display;
        const std::uint32_t width = arg(ctx, 1);
        const std::uint32_t height = arg(ctx, 2);
        if (width != 0u) d.width = width;
        if (height != 0u) d.height = height;
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceDisplay", "sceDisplaySetFrameBuf", [](Runtime &rt, AllegrexContext &ctx) {
        auto &m = media();
        auto &d = m.display;
        d.framebuffer = arg(ctx, 0);
        const std::uint32_t bw = arg(ctx, 1);
        if (bw != 0u) d.buffer_width = bw;
        d.pixel_format = arg(ctx, 2);
        m.display_fb_dirty = false;
        if (d.framebuffer != 0u && g_frame_present_hook) {
            g_frame_present_hook(rt, d);
        }
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceDisplay", "sceDisplayGetFrameBuf", [](Runtime &rt, AllegrexContext &ctx) {
        const auto &d = media().display;
        if (const std::uint32_t p = arg(ctx, 0); p != 0u) rt.memory().store32(p, d.framebuffer);
        if (const std::uint32_t p = arg(ctx, 1); p != 0u) rt.memory().store32(p, d.buffer_width);
        if (const std::uint32_t p = arg(ctx, 2); p != 0u) rt.memory().store32(p, d.pixel_format);
        finish_hle(ctx, 0u);
    });

    auto wait_vblank = [](Runtime &rt, AllegrexContext &ctx) {
        flush_dirty_display_fb(rt);
        WaitState wait{};
        wait.type = WaitType::VBlank;
        kernel().block(ctx, wait, 0u);
    };
    hle.try_add("sceDisplay", "sceDisplayWaitVblankStart", wait_vblank);
    hle.try_add("sceDisplay", "sceDisplayWaitVblankStartCB", wait_vblank);
    hle.try_add("sceDisplay", "sceDisplayWaitVblank", wait_vblank);
    hle.try_add("sceDisplay", "sceDisplayWaitVblankCB", wait_vblank);

    hle.try_add("sceDisplay", "sceDisplayGetVcount", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, static_cast<std::uint32_t>(kernel().vblank_count()));
    });

    hle.try_add("sceDisplay", "sceDisplayGetCurrentHcount", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    // sceCtrl -----------------------------------------------------------------
    hle.try_add("sceCtrl", "sceCtrlSetSamplingCycle", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceCtrl", "sceCtrlSetSamplingMode", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    auto ctrl_read = [](bool blocking, bool invert) {
        return [blocking, invert](Runtime &rt, AllegrexContext &ctx) {
            const std::uint32_t buf = arg(ctx, 0);
            const std::uint32_t count = std::clamp<std::uint32_t>(arg(ctx, 1), 1u, 64u);
            if (buf != 0u) write_ctrl_buffers(rt.memory(), buf, count, invert);
            if (blocking) {
                WaitState wait{};
                wait.type = WaitType::VBlank;
                kernel().block(ctx, wait, count);
            } else {
                finish_hle(ctx, count);
            }
        };
    };
    hle.try_add("sceCtrl", "sceCtrlReadBufferPositive", ctrl_read(true, false));
    hle.try_add("sceCtrl", "sceCtrlReadBufferNegative", ctrl_read(true, true));
    hle.try_add("sceCtrl", "sceCtrlPeekBufferPositive", ctrl_read(false, false));
    hle.try_add("sceCtrl", "sceCtrlPeekBufferNegative", ctrl_read(false, true));

    // sceGe_user --------------------------------------------------------------
    hle.try_add("sceGe_user", "sceGeEdramGetAddr", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, kEdramAddress);
    });

    hle.try_add("sceGe_user", "sceGeEdramGetSize", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, kEdramSize);
    });

    hle.try_add("sceGe_user", "sceGeEdramSetAddrTranslation", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceGe_user", "sceGeSetCallback", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t cb_addr = arg(ctx, 0);
        GeCallback cb{};
        if (cb_addr != 0u) {
            cb.signal_func = rt.memory().load32(cb_addr + 0u);
            cb.signal_arg = rt.memory().load32(cb_addr + 4u);
            cb.finish_func = rt.memory().load32(cb_addr + 8u);
            cb.finish_arg = rt.memory().load32(cb_addr + 12u);
        }
        auto &m = media();
        const std::int32_t id = m.next_ge_callback++;
        m.ge_callbacks[id] = cb;
        finish_hle(ctx, static_cast<std::uint32_t>(id));
    });

    hle.try_add("sceGe_user", "sceGeUnsetCallback", [](Runtime &, AllegrexContext &ctx) {
        media().ge_callbacks.erase(static_cast<std::int32_t>(arg(ctx, 0)));
        finish_hle(ctx, 0u);
    });

    auto enqueue_list = [](Runtime &rt, AllegrexContext &ctx) {
        auto &m = media();
        g_ge_list_submissions.fetch_add(1u, std::memory_order_relaxed);
        const std::int32_t id = m.next_ge_list++;
        GeList list{};
        list.pc = arg(ctx, 0);
        list.stall = arg(ctx, 1);
        list.callback_id = static_cast<std::int32_t>(arg(ctx, 2));
        auto &stored = m.ge_lists[id];
        stored = list;
        execute_ge_list(rt, stored);
        finish_hle(ctx, static_cast<std::uint32_t>(id));
    };
    hle.try_add("sceGe_user", "sceGeListEnQueue", enqueue_list);
    hle.try_add("sceGe_user", "sceGeListEnQueueHead", enqueue_list);

    hle.try_add("sceGe_user", "sceGeListUpdateStallAddr", [](Runtime &rt, AllegrexContext &ctx) {
        const auto id = static_cast<std::int32_t>(arg(ctx, 0));
        const std::uint32_t stall = arg(ctx, 1);
        auto &m = media();
        auto it = m.ge_lists.find(id);
        if (it != m.ge_lists.end()) {
            it->second.stall = stall;
            execute_ge_list(rt, it->second);
        }
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceGe_user", "sceGeListSync", [](Runtime &rt, AllegrexContext &ctx) {
        const auto id = static_cast<std::int32_t>(arg(ctx, 0));
        auto &m = media();
        auto it = m.ge_lists.find(id);
        if (it != m.ge_lists.end() && !it->second.finished) {
            it->second.stall = 0u;
            execute_ge_list(rt, it->second);
        }
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceGe_user", "sceGeDrawSync", [](Runtime &rt, AllegrexContext &ctx) {
        auto &m = media();
        for (auto &[id, list] : m.ge_lists) {
            if (!list.finished) {
                list.stall = 0u;
                execute_ge_list(rt, list);
            }
        }
        m.ge_lists.clear();
        flush_dirty_display_fb(rt);
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceGe_user", "sceGeBreak", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceGe_user", "sceGeContinue", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    // sceAudio ----------------------------------------------------------------
    hle.try_add("sceAudio", "sceAudioChReserve", [](Runtime &, AllegrexContext &ctx) {
        auto &m = media();
        std::int32_t channel = static_cast<std::int32_t>(arg(ctx, 0));
        const std::uint32_t sample_count = arg(ctx, 1);
        const std::uint32_t format = arg(ctx, 2);
        if (sample_count == 0u || (sample_count & 63u) != 0u) {
            finish_hle(ctx, kAudioErrorInvalidSize);
            return;
        }
        if (channel < 0) {
            for (std::size_t i = 0u; i < m.audio_channels.size(); ++i) {
                if (!m.audio_channels[i].reserved) {
                    channel = static_cast<std::int32_t>(i);
                    break;
                }
            }
        }
        if (channel < 0 || static_cast<std::size_t>(channel) >= m.audio_channels.size() ||
            m.audio_channels[static_cast<std::size_t>(channel)].reserved) {
            finish_hle(ctx, kAudioErrorNoChannel);
            return;
        }
        auto &ch = m.audio_channels[static_cast<std::size_t>(channel)];
        ch = AudioChannel{};
        ch.reserved = true;
        ch.sample_count = sample_count;
        ch.mono = (format == kAudioFormatMono);
        finish_hle(ctx, static_cast<std::uint32_t>(channel));
    });

    hle.try_add("sceAudio", "sceAudioChRelease", [](Runtime &, AllegrexContext &ctx) {
        const auto ch_id = static_cast<std::int32_t>(arg(ctx, 0));
        auto &m = media();
        if (ch_id < 0 || static_cast<std::size_t>(ch_id) >= m.audio_channels.size() ||
            !m.audio_channels[static_cast<std::size_t>(ch_id)].reserved) {
            finish_hle(ctx, kAudioErrorInvalidChannel);
            return;
        }
        m.audio_channels[static_cast<std::size_t>(ch_id)].reserved = false;
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceAudio", "sceAudioSetChannelDataLen", [](Runtime &, AllegrexContext &ctx) {
        const auto ch_id = static_cast<std::int32_t>(arg(ctx, 0));
        const std::uint32_t count = arg(ctx, 1);
        auto &m = media();
        if (ch_id < 0 || static_cast<std::size_t>(ch_id) >= m.audio_channels.size() ||
            !m.audio_channels[static_cast<std::size_t>(ch_id)].reserved) {
            finish_hle(ctx, kAudioErrorInvalidChannel);
            return;
        }
        m.audio_channels[static_cast<std::size_t>(ch_id)].sample_count = count;
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceAudio", "sceAudioChangeChannelConfig", [](Runtime &, AllegrexContext &ctx) {
        const auto ch_id = static_cast<std::int32_t>(arg(ctx, 0));
        const std::uint32_t format = arg(ctx, 1);
        auto &m = media();
        if (ch_id < 0 || static_cast<std::size_t>(ch_id) >= m.audio_channels.size() ||
            !m.audio_channels[static_cast<std::size_t>(ch_id)].reserved) {
            finish_hle(ctx, kAudioErrorInvalidChannel);
            return;
        }
        m.audio_channels[static_cast<std::size_t>(ch_id)].mono = (format == kAudioFormatMono);
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceAudio", "sceAudioChangeChannelVolume", [](Runtime &, AllegrexContext &ctx) {
        const auto ch_id = static_cast<std::int32_t>(arg(ctx, 0));
        auto &m = media();
        if (ch_id < 0 || static_cast<std::size_t>(ch_id) >= m.audio_channels.size() ||
            !m.audio_channels[static_cast<std::size_t>(ch_id)].reserved) {
            finish_hle(ctx, kAudioErrorInvalidChannel);
            return;
        }
        auto &ch = m.audio_channels[static_cast<std::size_t>(ch_id)];
        ch.left_volume = arg(ctx, 1);
        ch.right_volume = arg(ctx, 2);
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceAudio", "sceAudioGetChannelRestLength", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u);
    });

    auto audio_panned = [](bool blocking) {
        return [blocking](Runtime &rt, AllegrexContext &ctx) {
            const auto ch_id = static_cast<std::int32_t>(arg(ctx, 0));
            auto &m = media();
            if (ch_id < 0 || static_cast<std::size_t>(ch_id) >= m.audio_channels.size() ||
                !m.audio_channels[static_cast<std::size_t>(ch_id)].reserved) {
                finish_hle(ctx, kAudioErrorInvalidChannel);
                return;
            }
            auto &ch = m.audio_channels[static_cast<std::size_t>(ch_id)];
            const std::uint32_t lvol = arg(ctx, 1);
            const std::uint32_t rvol = arg(ctx, 2);
            const std::uint32_t buf = arg(ctx, 3);
            ch.left_volume = lvol;
            ch.right_volume = rvol;
            output_audio_channel(rt, ctx, ch, lvol, rvol, buf, blocking);
        };
    };
    hle.try_add("sceAudio", "sceAudioOutputPannedBlocking", audio_panned(true));
    hle.try_add("sceAudio", "sceAudioOutputPanned", audio_panned(false));

    auto audio_simple = [](bool blocking) {
        return [blocking](Runtime &rt, AllegrexContext &ctx) {
            const auto ch_id = static_cast<std::int32_t>(arg(ctx, 0));
            auto &m = media();
            if (ch_id < 0 || static_cast<std::size_t>(ch_id) >= m.audio_channels.size() ||
                !m.audio_channels[static_cast<std::size_t>(ch_id)].reserved) {
                finish_hle(ctx, kAudioErrorInvalidChannel);
                return;
            }
            auto &ch = m.audio_channels[static_cast<std::size_t>(ch_id)];
            const std::uint32_t vol = arg(ctx, 1);
            const std::uint32_t buf = arg(ctx, 2);
            ch.left_volume = vol;
            ch.right_volume = vol;
            output_audio_channel(rt, ctx, ch, vol, vol, buf, blocking);
        };
    };
    hle.try_add("sceAudio", "sceAudioOutputBlocking", audio_simple(true));
    hle.try_add("sceAudio", "sceAudioOutput", audio_simple(false));

    hle.try_add("sceAudio", "sceAudioSRCChReserve", [](Runtime &, AllegrexContext &ctx) {
        auto &src = media().src_channel;
        src = AudioChannel{};
        src.reserved = true;
        src.sample_count = std::max<std::uint32_t>(arg(ctx, 0), 64u);
        src.mono = (arg(ctx, 2) == 1u);
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceAudio", "sceAudioSRCChRelease", [](Runtime &, AllegrexContext &ctx) {
        media().src_channel.reserved = false;
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceAudio", "sceAudioSRCOutputBlocking", [](Runtime &rt, AllegrexContext &ctx) {
        auto &src = media().src_channel;
        const std::uint32_t vol = arg(ctx, 0);
        const std::uint32_t buf = arg(ctx, 1);
        output_audio_channel(rt, ctx, src, vol, vol, buf, true);
    });

    // sceSasCore --------------------------------------------------------------
    hle.try_add("sceSasCore", "__sceSasInit", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0)).init(arg(ctx, 1), arg(ctx, 2), arg(ctx, 3));
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasSetVoice", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0)).set_voice(arg(ctx, 1), arg(ctx, 2), arg(ctx, 3), arg(ctx, 4) != 0u);
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasSetVoicePCM", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0))
            .set_voice_pcm(arg(ctx, 1), arg(ctx, 2), arg(ctx, 3), static_cast<std::int32_t>(arg(ctx, 4)));
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasSetPitch", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0)).set_pitch(arg(ctx, 1), arg(ctx, 2));
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasSetVolume", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0))
            .set_volume(arg(ctx, 1), static_cast<std::int32_t>(arg(ctx, 2)), static_cast<std::int32_t>(arg(ctx, 3)));
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasSetSimpleADSR", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0)).set_simple_adsr(arg(ctx, 1), arg(ctx, 2), arg(ctx, 3));
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasSetKeyOn", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0)).key_on(arg(ctx, 1));
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasSetKeyOff", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0)).key_off(arg(ctx, 1));
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasSetPause", [](Runtime &, AllegrexContext &ctx) {
        pw::audio::sas_core(arg(ctx, 0)).set_pause(arg(ctx, 1), arg(ctx, 2) != 0u);
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceSasCore", "__sceSasGetEnvelopeHeight", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, static_cast<std::uint32_t>(pw::audio::sas_core(arg(ctx, 0)).envelope_height(arg(ctx, 1))));
    });

    hle.try_add("sceSasCore", "__sceSasGetOutputmode", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, pw::audio::sas_core(arg(ctx, 0)).output_mode());
    });

    hle.try_add("sceSasCore", "__sceSasGetEndFlag", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, pw::audio::sas_core(arg(ctx, 0)).end_flag());
    });

    auto noop_zero = [](Runtime &, AllegrexContext &ctx) { finish_hle(ctx, 0u); };
    hle.try_add("sceSasCore", "__sceSasRevType", noop_zero);
    hle.try_add("sceSasCore", "__sceSasRevParam", noop_zero);
    hle.try_add("sceSasCore", "__sceSasRevEVOL", noop_zero);
    hle.try_add("sceSasCore", "__sceSasRevVON", noop_zero);
    hle.try_add("sceSasCore", "__sceSasSetOutputmode", noop_zero);
    hle.try_add("sceSasCore", "__sceSasSetADSR", noop_zero);

    auto sas_core_render = [](bool mix) {
        return [mix](Runtime &rt, AllegrexContext &ctx) {
            auto &core = pw::audio::sas_core(arg(ctx, 0));
            const std::uint32_t out_addr = arg(ctx, 1);
            const std::uint32_t frames = core.grain();
            auto &buf = media().sas_buffer;
            buf.resize(static_cast<std::size_t>(frames) * 2u);
            core.render(rt.memory(), buf.data(), frames);
            if (out_addr != 0u) {
                const std::int32_t left_gain = mix ? static_cast<std::int32_t>(arg(ctx, 2)) : 0x1000;
                const std::int32_t right_gain = mix ? static_cast<std::int32_t>(arg(ctx, 3)) : 0x1000;
                for (std::size_t i = 0u; i < frames; ++i) {
                    const std::uint32_t addr = out_addr + static_cast<std::uint32_t>(i * 4u);
                    if (mix) {
                        const auto prev_l = static_cast<std::int16_t>(rt.memory().load16(addr));
                        const auto prev_r = static_cast<std::int16_t>(rt.memory().load16(addr + 2u));
                        const std::int32_t l = std::clamp<std::int32_t>(
                            prev_l + ((static_cast<std::int32_t>(buf[i * 2u]) * left_gain) >> 12), -32768, 32767);
                        const std::int32_t r = std::clamp<std::int32_t>(
                            prev_r + ((static_cast<std::int32_t>(buf[i * 2u + 1u]) * right_gain) >> 12), -32768, 32767);
                        rt.memory().store16(addr, static_cast<std::uint16_t>(l));
                        rt.memory().store16(addr + 2u, static_cast<std::uint16_t>(r));
                    } else {
                        rt.memory().store16(addr, static_cast<std::uint16_t>(buf[i * 2u]));
                        rt.memory().store16(addr + 2u, static_cast<std::uint16_t>(buf[i * 2u + 1u]));
                    }
                }
            }
            finish_hle(ctx, 0u);
        };
    };
    hle.try_add("sceSasCore", "__sceSasCore", sas_core_render(false));
    hle.try_add("sceSasCore", "__sceSasCoreWithMix", sas_core_render(true));
}

} // namespace pw::hle
