// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <fstream>
#include <mutex>
#endif

namespace pw::kernel {

// Read-only ISO9660 view of a PSP UMD image. Paths are case-insensitive and
// use '/' separators relative to the image root (e.g. "PSP_GAME/SYSDIR/EBOOT.BIN").
//
// On POSIX platforms (Android, Linux, macOS), IsoImage operates directly on an owned
// file descriptor duplicated via fcntl(F_DUPFD_CLOEXEC) and performs stateless
// random-access reads with pread()/pread64(), preserving the caller's original
// file offset and avoiding fragile /proc/self/fd pathname reopens under Android
// Scoped Storage / SELinux.
class IsoImage {
public:
    static constexpr std::uint32_t kSectorSize = 2048u;

    struct Entry {
        std::uint32_t lba{};
        std::uint32_t size{};
        bool directory{};
    };

    // Opens an ISO9660 disc image directly from a filesystem path.
    explicit IsoImage(const std::filesystem::path &path);

    // Opens an ISO9660 disc image from an existing POSIX file descriptor.
    // Duplicates the descriptor with fcntl(F_DUPFD_CLOEXEC), preserves the caller's
    // file position, and uses pread() for random access. If the descriptor is
    // non-seekable (ESPIPE) and cache_dir is non-empty, streams the input in fixed
    // 1 MiB chunks into an unlinked disk-backed cache file without loading the full
    // ISO into RAM.
    [[nodiscard]] static std::unique_ptr<IsoImage> from_fd(
        int fd,
        std::string display_name = {},
        const std::filesystem::path &cache_dir = {});

    ~IsoImage();

    IsoImage(const IsoImage &) = delete;
    IsoImage &operator=(const IsoImage &) = delete;
    IsoImage(IsoImage &&other) noexcept;
    IsoImage &operator=(IsoImage &&other) noexcept;

    [[nodiscard]] std::optional<Entry> find(std::string path) const;
    [[nodiscard]] std::uint64_t size_bytes() const noexcept { return size_bytes_; }
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] int native_fd() const noexcept;
    [[nodiscard]] bool backed_by_cache() const noexcept { return backed_by_cache_; }
    [[nodiscard]] const std::string &display_name() const noexcept { return display_name_; }

    // Reads up to output.size() bytes at an absolute image offset without modifying
    // the underlying kernel file position.
    std::size_t read(std::uint64_t offset, std::span<std::uint8_t> output) const;
    [[nodiscard]] std::vector<std::string> list(std::string directory) const;

private:
    IsoImage() = default;

    void parse_iso9660();
    void scan_directory(std::uint32_t lba, std::uint32_t size, const std::string &prefix, int depth);
    [[nodiscard]] static std::string normalize(std::string path);

#if !defined(_WIN32)
    void init_from_owned_fd(int owned_fd, std::string display_name, const std::filesystem::path &cache_dir);
    std::size_t read_raw_with_errno(std::uint64_t offset, std::span<std::uint8_t> output, int &out_errno) const;
    void close_fd() noexcept;

    int fd_{-1};
#else
    mutable std::mutex file_mutex_;
    mutable std::ifstream file_;
#endif
    std::uint64_t size_bytes_{};
    bool backed_by_cache_{false};
    std::string display_name_;
    std::map<std::string, Entry> entries_;
};

} // namespace pw::kernel
