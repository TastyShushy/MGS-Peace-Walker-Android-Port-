// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

// Life cycle shared by the sceUtility dialogs.
//
//   InitStart -> INIT -> VISIBLE -> QUIT -> ShutdownStart -> FINISHED -> NONE
//
// The guest polls GetStatus (and, for some dialogs, Update) until the dialog
// reports QUIT, then calls ShutdownStart and waits for NONE.
#include <cstdint>

namespace pw::hle {

namespace dialog_status {
inline constexpr std::uint32_t kNone = 0u;
inline constexpr std::uint32_t kInit = 1u;
inline constexpr std::uint32_t kVisible = 2u;
inline constexpr std::uint32_t kQuit = 3u;
inline constexpr std::uint32_t kFinished = 4u;
} // namespace dialog_status

// Common header at the start of every sceUtility dialog's parameter block.
namespace dialog_common {
inline constexpr std::uint32_t kSizeOffset = 0x00u;
inline constexpr std::uint32_t kLanguageOffset = 0x04u;
inline constexpr std::uint32_t kButtonSwapOffset = 0x08u;
inline constexpr std::uint32_t kResultOffset = 0x1Cu;
} // namespace dialog_common

// sceUtility*InitStart while another dialog of the same kind is active.
inline constexpr std::uint32_t kErrorUtilityInvalidStatus = 0x80110001u;

class DialogLifecycle {
public:
    [[nodiscard]] bool active() const noexcept { return status_ != dialog_status::kNone; }
    [[nodiscard]] std::uint32_t status() const noexcept { return status_; }

    void start() noexcept { status_ = dialog_status::kInit; }
    void reset() noexcept { status_ = dialog_status::kNone; }

    // Returns the status to report for this poll, then advances it.
    std::uint32_t poll() noexcept {
        const std::uint32_t reported = status_;
        if (status_ == dialog_status::kInit) {
            status_ = dialog_status::kVisible;
        } else if (status_ == dialog_status::kVisible) {
            status_ = dialog_status::kQuit;
        } else if (status_ == dialog_status::kFinished) {
            status_ = dialog_status::kNone;
        }
        return reported;
    }

    // ShutdownStart. Returns false when the dialog had not reached QUIT yet;
    // still transitions to FINISHED so the guest never hangs waiting.
    bool shutdown() noexcept {
        const bool quit = status_ == dialog_status::kQuit;
        if (status_ != dialog_status::kNone) status_ = dialog_status::kFinished;
        return quit;
    }

private:
    std::uint32_t status_{dialog_status::kNone};
};

} // namespace pw::hle
