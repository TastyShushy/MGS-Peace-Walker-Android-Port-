#include "core/pw_runtime_session.hpp"

#include "game/peace_walker/peace_walker_profile.hpp"
#include "graphics/ge/ge_state.hpp"
#include "psp_runtime/audio/audio_sink.hpp"
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/kernel/iso_image.hpp"
#include "psp_runtime/kernel/kernel.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"

#if defined(__ANDROID__)
#include <android/log.h>
#define PW_RT_TAG "PW_Runtime"
#define PW_RT_LOGI(...) __android_log_print(ANDROID_LOG_INFO, PW_RT_TAG, __VA_ARGS__)
#define PW_RT_LOGW(...) __android_log_print(ANDROID_LOG_WARN, PW_RT_TAG, __VA_ARGS__)
#else
#include <cstdio>
#define PW_RT_LOGI(...) std::printf(__VA_ARGS__)
#define PW_RT_LOGW(...) std::printf(__VA_ARGS__)
#endif

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <limits>
#include <sstream>

namespace pw {
namespace {

[[nodiscard]] std::uint32_t convertRgb565ToRgba8888(std::uint16_t p) noexcept {
    const std::uint32_t r = ((p & 0x001Fu) * 255u) / 31u;
    const std::uint32_t g = (((p >> 5u) & 0x003Fu) * 255u) / 63u;
    const std::uint32_t b = (((p >> 11u) & 0x001Fu) * 255u) / 31u;
    return 0xFF000000u | (b << 16u) | (g << 8u) | r;
}

[[nodiscard]] std::uint32_t convertRgba5551ToRgba8888(std::uint16_t p) noexcept {
    const std::uint32_t r = ((p & 0x001Fu) * 255u) / 31u;
    const std::uint32_t g = (((p >> 5u) & 0x001Fu) * 255u) / 31u;
    const std::uint32_t b = (((p >> 10u) & 0x001Fu) * 255u) / 31u;
    const std::uint32_t a = (p & 0x8000u) ? 0xFFu : 0xFFu;
    return (a << 24u) | (b << 16u) | (g << 8u) | r;
}

[[nodiscard]] std::uint32_t convertRgba4444ToRgba8888(std::uint16_t p) noexcept {
    const std::uint32_t r = (p & 0x000Fu) * 17u;
    const std::uint32_t g = ((p >> 4u) & 0x000Fu) * 17u;
    const std::uint32_t b = ((p >> 8u) & 0x000Fu) * 17u;
    return 0xFF000000u | (b << 16u) | (g << 8u) | r;
}

[[nodiscard]] bool hasElfMagic(const std::vector<std::uint8_t> &bytes) noexcept {
    return bytes.size() >= 4u && bytes[0] == 0x7Fu && bytes[1] == 'E' && bytes[2] == 'L' && bytes[3] == 'F';
}

[[nodiscard]] bool hasEncryptedPspMagic(const std::vector<std::uint8_t> &bytes) noexcept {
    return bytes.size() >= 4u && bytes[0] == '~' && bytes[1] == 'P' && bytes[2] == 'S' && bytes[3] == 'P';
}

} // namespace

PeaceWalkerRuntimeSession::PeaceWalkerRuntimeSession() {
    status_.hasCompiledCorpus = hasCompiledPeaceWalkerCorpus();
}

PeaceWalkerRuntimeSession::~PeaceWalkerRuntimeSession() {
    stop();
}

void PeaceWalkerRuntimeSession::clearFramebuffer() {
    std::lock_guard<std::mutex> lock(fbMutex_);
    framebufferRgba_.clear();
    fbWidth_ = 0u;
    fbHeight_ = 0u;
    fbStride_ = 0u;
    fbPixelFormat_ = 0u;
    fbAddress_ = 0u;
    fbSequence_ = 0u;
}

bool PeaceWalkerRuntimeSession::start(
    int discFd,
    const std::string &discDisplayName,
    const std::string &discImagePath,
    const std::string &ebootElfPath,
    const std::string &memoryStickDir,
    const std::string &nidsCsvPath,
    const std::string &cacheDir) {
    stop();
    clearFramebuffer();
    rasterizer_.clearCache();
    geDrawCalls_.store(0u);
    presentedFrames_.store(0u);
    stopRequested_.store(false);

    auto fail = [this](const std::string &reason) -> bool {
        PW_RT_LOGW("PeaceWalkerRuntimeSession start failed: %s", reason.c_str());
        pw::hle::reset_io_state();
        pw::hle::reset_kernel_hooks();
        pw::kernel::kernel().reset();
        runtime_.reset();
        std::lock_guard<std::mutex> lock(statusMutex_);
        status_.state = RuntimeSessionState::Error;
        status_.hasCompiledCorpus = hasCompiledPeaceWalkerCorpus();
        status_.audioActive = false;
        status_.statusMessage = reason;
        return false;
    };

    if (discFd < 0 && discImagePath.empty() && ebootElfPath.empty()) {
        return fail("Select a user-supplied Peace Walker ULUS-10509 ISO or decrypted EBOOT.ELF first.");
    }

    try {
        std::shared_ptr<pw::kernel::IsoImage> discIso;
        if (discFd >= 0) {
            const std::filesystem::path cachePath =
                cacheDir.empty() ? std::filesystem::path{} : std::filesystem::path(cacheDir);
            discIso = pw::kernel::IsoImage::from_fd(discFd, discDisplayName, cachePath);
            PW_RT_LOGI(
                "Opened ISO via duplicated fd=%d (%s, %llu bytes%s)",
                discIso->native_fd(),
                discIso->display_name().c_str(),
                static_cast<unsigned long long>(discIso->size_bytes()),
                discIso->backed_by_cache() ? ", disk-cached" : ", direct pread");
        } else if (!discImagePath.empty()) {
            const std::filesystem::path isoPath(discImagePath);
            if (!std::filesystem::exists(isoPath)) {
                return fail("ISO image not found: " + discImagePath);
            }
            discIso = std::make_shared<pw::kernel::IsoImage>(isoPath);
        }

        std::unique_ptr<psprecomp::Elf32Image> elf;
        if (!ebootElfPath.empty()) {
            const std::filesystem::path elfPath(ebootElfPath);
            if (!std::filesystem::exists(elfPath)) {
                return fail("Decrypted EBOOT.ELF not found: " + ebootElfPath);
            }
            elf = std::make_unique<psprecomp::Elf32Image>(psprecomp::Elf32Image::from_file(elfPath));
        } else {
            if (!discIso) {
                return fail("Failed to acquire ISO descriptor");
            }
            const auto entry = discIso->find("PSP_GAME/SYSDIR/EBOOT.BIN");
            if (!entry || entry->directory || entry->size == 0u) {
                return fail("EBOOT.BIN not found (missing PSP_GAME/SYSDIR/EBOOT.BIN inside ISO)");
            }
            std::vector<std::uint8_t> ebootBytes(entry->size);
            const std::uint64_t offset =
                static_cast<std::uint64_t>(entry->lba) * static_cast<std::uint64_t>(pw::kernel::IsoImage::kSectorSize);
            const std::size_t got = discIso->read(offset, ebootBytes);
            ebootBytes.resize(got);
            if (ebootBytes.size() < 4u) {
                return fail("Failed to read PSP_GAME/SYSDIR/EBOOT.BIN from ISO");
            }

            if (hasEncryptedPspMagic(ebootBytes)) {
                return fail(
                    "Encrypted EBOOT.BIN requires a legally decrypted executable (EBOOT.ELF). "
                    "Select your decrypted ULUS-10509 EBOOT.ELF in Game Data, then press Launch.");
            }
            if (!hasElfMagic(ebootBytes)) {
                return fail("Invalid EBOOT.BIN header: expected decrypted MIPS ELF32 or ~PSP binary.");
            }
            elf = std::make_unique<psprecomp::Elf32Image>(
                psprecomp::Elf32Image::from_bytes(std::move(ebootBytes), "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN"));
        }

        const std::uint32_t ramBytes = std::max<std::uint32_t>(
            pw::profile::kGuestRamBytes, elf->required_ram_size(pw::profile::kLoadBase));
        runtime_ = std::make_unique<psprecomp::Runtime>(ramBytes);

        if (!nidsCsvPath.empty() && std::filesystem::exists(nidsCsvPath)) {
            runtime_->nids().load_csv(nidsCsvPath);
        }

        (void)elf->load_and_relocate(runtime_->memory(), pw::profile::kLoadBase);
        psprecomp::register_generated_functions(*runtime_);

        pw::profile::ProfilePaths paths{};
        if (discIso) {
            paths.disc_iso = std::move(discIso);
        } else if (!discImagePath.empty()) {
            paths.disc_image = std::filesystem::path(discImagePath);
        }
        if (!memoryStickDir.empty()) {
            paths.memory_stick = std::filesystem::path(memoryStickDir);
            std::error_code ec;
            std::filesystem::create_directories(paths.memory_stick, ec);
        }

        const auto summary = pw::profile::install_peace_walker_profile(*runtime_, *elf, paths);

        // Wire guest sceDisplaySetFrameBuf / dirty-VRAM hook to convert PSP VRAM -> RGBA8888 for the GPU backend.
        pw::hle::set_frame_present_hook([this](psprecomp::Runtime &rt, const pw::hle::FramePresentInfo &info) {
            if (info.framebuffer == 0u || info.width == 0u || info.height == 0u) return;
            const std::uint32_t w = std::min<std::uint32_t>(info.width, 480u);
            const std::uint32_t h = std::min<std::uint32_t>(info.height, 272u);
            const std::uint32_t stride = std::max<std::uint32_t>(info.buffer_width, w);
            const std::uint32_t bpp = (info.pixel_format == 3u) ? 4u : 2u;
            const std::size_t bytesNeeded = static_cast<std::size_t>(stride) * h * bpp;
            const std::uint8_t *src = rt.memory().raw_pointer(info.framebuffer, bytesNeeded);
            if (!src) {
                char errBuf[128];
                std::snprintf(errBuf, sizeof(errBuf),
                              "sceDisplaySetFrameBuf address 0x%08X (%ux%u stride=%u fmt=%u) outside guest VRAM",
                              info.framebuffer, w, h, stride, info.pixel_format);
                pw::hle::record_ge_error(errBuf);
                return;
            }

            std::lock_guard<std::mutex> lock(fbMutex_);
            framebufferRgba_.resize(static_cast<std::size_t>(w) * h);
            fbWidth_ = w;
            fbHeight_ = h;
            fbStride_ = stride;
            fbPixelFormat_ = info.pixel_format & 3u;
            fbAddress_ = info.framebuffer;

            for (std::uint32_t y = 0u; y < h; ++y) {
                std::uint32_t *dstRow = framebufferRgba_.data() + static_cast<std::size_t>(y) * w;
                if (info.pixel_format == 3u) {
                    const auto *srcRow = reinterpret_cast<const std::uint32_t *>(
                        src + static_cast<std::size_t>(y) * stride * 4u);
                    for (std::uint32_t x = 0u; x < w; ++x) {
                        dstRow[x] = srcRow[x] | 0xFF000000u;
                    }
                } else {
                    const auto *srcRow = reinterpret_cast<const std::uint16_t *>(
                        src + static_cast<std::size_t>(y) * stride * 2u);
                    if (info.pixel_format == 0u) {
                        for (std::uint32_t x = 0u; x < w; ++x) dstRow[x] = convertRgb565ToRgba8888(srcRow[x]);
                    } else if (info.pixel_format == 1u) {
                        for (std::uint32_t x = 0u; x < w; ++x) dstRow[x] = convertRgba5551ToRgba8888(srcRow[x]);
                    } else {
                        for (std::uint32_t x = 0u; x < w; ++x) dstRow[x] = convertRgba4444ToRgba8888(srcRow[x]);
                    }
                }
            }
            ++fbSequence_;
            presentedFrames_.fetch_add(1u, std::memory_order_relaxed);
        });

        // Wire GE display-list draw hook to execute decoded PSP GE primitives directly into guest VRAM.
        pw::hle::set_ge_draw_hook([this](const pw::gpu::DrawCall &draw, psprecomp::GuestMemory &mem) {
            geDrawCalls_.fetch_add(1u, std::memory_order_relaxed);
            std::string err;
            if (!rasterizer_.rasterize(draw, mem, &err) && !err.empty()) {
                pw::hle::record_ge_error(err);
            }
        });

        pw::kernel::kernel().set_pacing_enabled(true);
        const bool audioStarted = audioOutput_.start();

        const bool hasCorpus = hasCompiledPeaceWalkerCorpus();
        {
            std::lock_guard<std::mutex> lock(statusMutex_);
            status_.state = RuntimeSessionState::Running;
            status_.hasCompiledCorpus = hasCorpus;
            status_.audioActive = audioStarted;
            status_.entryAddress = summary.entry;
            status_.gpAddress = summary.gp;
            status_.totalImports = summary.total_imports;
            status_.implementedImports = summary.implemented_imports;
            status_.stubbedImports = summary.stubbed_imports;
            status_.vblankCount = 0u;
            status_.presentedFrames = 0u;
            status_.geDrawCalls = 0u;
            status_.dispatchCount = 0u;
            std::ostringstream msg;
            msg << "ULUS-10509 running (" << (hasCorpus ? "AOT compiled" : "interpreter fallback")
                << ", " << summary.implemented_imports << "/" << summary.total_imports << " HLE imports bound)";
            status_.statusMessage = msg.str();
        }

        const std::uint32_t entryAddress = summary.entry;
        guestThread_ = std::thread([this, entryAddress]() {
            PW_RT_LOGI("Guest cooperative kernel thread starting at 0x%08X", entryAddress);
            try {
                runtime_->run(entryAddress, std::numeric_limits<std::uint64_t>::max());
                std::lock_guard<std::mutex> lock(statusMutex_);
                if (status_.state == RuntimeSessionState::Running) {
                    status_.state = RuntimeSessionState::Stopped;
                    status_.statusMessage = runtime_->stop_reason().empty()
                        ? "Guest runtime exited cleanly"
                        : "Guest stopped: " + runtime_->stop_reason();
                }
            } catch (const std::exception &ex) {
                PW_RT_LOGW("Guest runtime exception: %s", ex.what());
                std::lock_guard<std::mutex> lock(statusMutex_);
                status_.state = RuntimeSessionState::Error;
                status_.statusMessage = std::string("Guest runtime error: ") + ex.what();
            }
        });

        return true;
    } catch (const std::exception &ex) {
        return fail(ex.what());
    }
}

void PeaceWalkerRuntimeSession::stop() {
    stopRequested_.store(true);
    if (runtime_) {
        runtime_->stop("Stopped by host");
    }
    if (guestThread_.joinable()) {
        guestThread_.join();
    }

    audioOutput_.stop();
    pw::hle::set_frame_present_hook(nullptr);
    pw::hle::set_ge_draw_hook(nullptr);
    pw::hle::reset_io_state();
    pw::hle::reset_kernel_hooks();
    pw::kernel::kernel().reset();
    runtime_.reset();

    std::lock_guard<std::mutex> lock(statusMutex_);
    if (status_.state == RuntimeSessionState::Running) {
        status_.state = RuntimeSessionState::Stopped;
        status_.statusMessage = "Runtime stopped";
    }
    status_.audioActive = false;
}

void PeaceWalkerRuntimeSession::setControllerInput(
    std::uint32_t buttons,
    std::uint8_t analogX,
    std::uint8_t analogY,
    std::uint8_t rightX,
    std::uint8_t rightY) {
    pw::hle::HostInputState state{};
    state.buttons = buttons;
    state.analog_x = analogX;
    state.analog_y = analogY;
    state.right_x = rightX;
    state.right_y = rightY;
    pw::hle::set_host_input(state);
}

void PeaceWalkerRuntimeSession::setPaused(bool paused) {
    audioOutput_.setPaused(paused);
}

bool PeaceWalkerRuntimeSession::copyLatestFramebuffer(
    std::vector<std::uint32_t> &outRgba,
    std::uint32_t &outWidth,
    std::uint32_t &outHeight,
    std::uint64_t &outSequence) const {
    std::lock_guard<std::mutex> lock(fbMutex_);
    if (fbSequence_ == 0u || framebufferRgba_.empty() || fbWidth_ == 0u || fbHeight_ == 0u) {
        return false;
    }
    if (outSequence != fbSequence_ || outRgba.size() != framebufferRgba_.size()) {
        outRgba = framebufferRgba_;
    }
    outWidth = fbWidth_;
    outHeight = fbHeight_;
    outSequence = fbSequence_;
    return true;
}

bool PeaceWalkerRuntimeSession::isActive() const {
    std::lock_guard<std::mutex> lock(statusMutex_);
    return status_.state == RuntimeSessionState::Running || status_.state == RuntimeSessionState::Ready;
}

RuntimeSessionStatus PeaceWalkerRuntimeSession::getStatus() const {
    std::lock_guard<std::mutex> lock(statusMutex_);
    RuntimeSessionStatus snapshot = status_;
    const auto geMetrics = pw::hle::get_ge_runtime_metrics();
    snapshot.geListExecutions = geMetrics.ge_list_executions;
    snapshot.geBlockTransfers = geMetrics.ge_block_transfers;
    snapshot.geUnhandledCommands = geMetrics.ge_unhandled_commands;
    snapshot.lastGeError = geMetrics.last_ge_error;

    const std::uint64_t produced = presentedFrames_.load(std::memory_order_relaxed);
    snapshot.presentedFrames = produced;
    snapshot.pspFramesProduced = produced;
    snapshot.geDrawCalls = std::max(geDrawCalls_.load(std::memory_order_relaxed), geMetrics.ge_draw_calls);

    {
        std::lock_guard<std::mutex> fbLock(fbMutex_);
        snapshot.fbWidth = fbWidth_;
        snapshot.fbHeight = fbHeight_;
        snapshot.fbStride = fbStride_;
        snapshot.fbPixelFormat = fbPixelFormat_;
        snapshot.fbAddress = fbAddress_;
    }

    if (snapshot.state == RuntimeSessionState::Running) {
        snapshot.vblankCount = pw::kernel::kernel().vblank_count();
        if (runtime_) {
            snapshot.dispatchCount = runtime_->dispatch_work_count();
        }
    }
    return snapshot;
}

} // namespace pw
