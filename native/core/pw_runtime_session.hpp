#pragma once

#include "platform/android_audio.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace psprecomp {
class Runtime;
} // namespace psprecomp

namespace pw {

// Defined by game/peace_walker/generated_stub.cpp (false) or by the user's
// psp_recomp-generated ULUS-10509 translation units (true).
bool hasCompiledPeaceWalkerCorpus() noexcept;

enum class RuntimeSessionState : int32_t {
    Idle = 0,
    Ready = 1,
    Running = 2,
    Stopped = 3,
    Error = 4
};

struct RuntimeSessionStatus {
    RuntimeSessionState state{RuntimeSessionState::Idle};
    bool hasCompiledCorpus{false};
    bool audioActive{false};
    std::uint32_t entryAddress{0u};
    std::uint32_t gpAddress{0u};
    std::size_t totalImports{0u};
    std::size_t implementedImports{0u};
    std::size_t stubbedImports{0u};
    std::uint64_t vblankCount{0u};
    std::uint64_t presentedFrames{0u};
    std::uint64_t geDrawCalls{0u};
    std::uint64_t dispatchCount{0u};
    std::string statusMessage{"Runtime idle"};
};

// Manages a live Peace Walker (ULUS-10509) PSP runtime session:
// - Loads decrypted EBOOT.ELF (either direct file path or from an unencrypted ISO)
// - Installs the cooperative PSP kernel and full Peace Walker HLE suite
// - Converts guest sceDisplay VRAM framebuffers to RGBA8888 for the GPU backend
// - Bridges Android touch/gamepad input and AAudio 44.1 kHz stereo playback
class PeaceWalkerRuntimeSession {
public:
    PeaceWalkerRuntimeSession();
    ~PeaceWalkerRuntimeSession();

    PeaceWalkerRuntimeSession(const PeaceWalkerRuntimeSession &) = delete;
    PeaceWalkerRuntimeSession &operator=(const PeaceWalkerRuntimeSession &) = delete;

    // Starts the Peace Walker runtime session on a background cooperative-kernel thread.
    // discFd:          POSIX file descriptor for the user-supplied ULUS-10509 .iso (-1 if none);
    //                  duplicated natively via fcntl(F_DUPFD_CLOEXEC) and read with pread().
    // discDisplayName: human-readable ISO filename for diagnostics.
    // discImagePath:   optional direct filesystem path fallback (used only when discFd < 0).
    // ebootElfPath:    optional path to a decrypted EBOOT.ELF (if empty, reads PSP_GAME/SYSDIR/EBOOT.BIN from ISO).
    // memoryStickDir:  writable directory for ms0/PSP/SAVEDATA/.
    // nidsCsvPath:     optional path to nids.csv extracted from APK assets.
    // cacheDir:        writable directory for disk-backed fallback if discFd is non-seekable.
    bool start(
        int discFd,
        const std::string &discDisplayName,
        const std::string &discImagePath,
        const std::string &ebootElfPath,
        const std::string &memoryStickDir,
        const std::string &nidsCsvPath,
        const std::string &cacheDir = {});

    void stop();

    void setControllerInput(
        std::uint32_t buttons,
        std::uint8_t analogX,
        std::uint8_t analogY,
        std::uint8_t rightX,
        std::uint8_t rightY);

    void setPaused(bool paused);

    // Copies the latest guest VRAM framebuffer (converted to RGBA8888) if at least one
    // frame has been presented via sceDisplaySetFrameBuf. Returns true if a frame is available.
    bool copyLatestFramebuffer(
        std::vector<std::uint32_t> &outRgba,
        std::uint32_t &outWidth,
        std::uint32_t &outHeight,
        std::uint64_t &outSequence) const;

    [[nodiscard]] RuntimeSessionStatus getStatus() const;

private:
    void clearFramebuffer();

    mutable std::mutex statusMutex_;
    RuntimeSessionStatus status_{};

    mutable std::mutex fbMutex_;
    std::vector<std::uint32_t> framebufferRgba_;
    std::uint32_t fbWidth_{0u};
    std::uint32_t fbHeight_{0u};
    std::uint64_t fbSequence_{0u};

    std::atomic<uint64_t> geDrawCalls_{0u};
    std::atomic<uint64_t> presentedFrames_{0u};
    std::atomic<bool> stopRequested_{false};

    std::unique_ptr<psprecomp::Runtime> runtime_;
    pw::platform::AndroidAudioOutput audioOutput_;
    std::thread guestThread_;
};

} // namespace pw
