// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#include "psp_runtime/kernel/iso_image.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace pw::kernel {
namespace {

std::uint32_t read_le32(const std::vector<std::uint8_t> &data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) | (static_cast<std::uint32_t>(data[offset + 1]) << 8u) |
        (static_cast<std::uint32_t>(data[offset + 2]) << 16u) | (static_cast<std::uint32_t>(data[offset + 3]) << 24u);
}

#if !defined(_WIN32)

// Use 64-bit POSIX offsets on all Android ABIs (including 32-bit armeabi-v7a) and desktop POSIX.
#if defined(__ANDROID__)
using PosixOffset = off64_t;
using PosixStat = struct stat64;

inline PosixOffset posix_lseek(int fd, PosixOffset offset, int whence) noexcept {
    return ::lseek64(fd, offset, whence);
}

inline int posix_fstat(int fd, PosixStat *st) noexcept {
    return ::fstat64(fd, st);
}

inline ssize_t posix_pread(int fd, void *buf, std::size_t count, PosixOffset offset) noexcept {
    return ::pread64(fd, buf, count, offset);
}
#else
using PosixOffset = off_t;
using PosixStat = struct stat;

inline PosixOffset posix_lseek(int fd, PosixOffset offset, int whence) noexcept {
    return ::lseek(fd, offset, whence);
}

inline int posix_fstat(int fd, PosixStat *st) noexcept {
    return ::fstat(fd, st);
}

inline ssize_t posix_pread(int fd, void *buf, std::size_t count, PosixOffset offset) noexcept {
    return ::pread(fd, buf, count, offset);
}
#endif

struct ScopedFd {
    int fd{-1};

    explicit ScopedFd(int f = -1) noexcept : fd(f) {}
    ~ScopedFd() { reset(); }

    ScopedFd(const ScopedFd &) = delete;
    ScopedFd &operator=(const ScopedFd &) = delete;

    int release() noexcept {
        const int out = fd;
        fd = -1;
        return out;
    }

    void reset(int next = -1) noexcept {
        if (fd >= 0) {
            ::close(fd);
        }
        fd = next;
    }
};

std::string errno_text(int err) {
    return std::strerror(err);
}

// Streams a non-seekable descriptor into a disk-backed temporary cache file using a fixed
// 1 MiB I/O buffer so multi-gigabyte PSP ISOs are never loaded into RAM.
int spill_non_seekable_to_cache_file(
    int source_fd,
    const std::filesystem::path &cache_dir,
    const std::string &display_name,
    std::uint64_t &out_size_bytes) {
    std::error_code ec;
    std::filesystem::create_directories(cache_dir, ec);
    if (ec) {
        throw psprecomp::Error(
            "ISO descriptor is not seekable and disk cache directory could not be created (" +
            display_name + "): " + ec.message());
    }

    const std::filesystem::path template_path = cache_dir / "pw_iso_cache_XXXXXX";
    std::string path_buf = template_path.string();
    std::vector<char> mutable_path(path_buf.begin(), path_buf.end());
    mutable_path.push_back('\0');

    ScopedFd cache_fd(::mkstemp(mutable_path.data()));
    if (cache_fd.fd < 0) {
        const int err = errno;
        throw psprecomp::Error(
            "ISO descriptor is not seekable and disk cache file creation failed (" +
            display_name + "): " + errno_text(err));
    }

    // Mark CLOEXEC and unlink immediately so the OS automatically reclaims disk space
    // as soon as the descriptor closes (or if the process exits unexpectedly).
    (void)::fcntl(cache_fd.fd, F_SETFD, FD_CLOEXEC);
    (void)::unlink(mutable_path.data());

    constexpr std::size_t kChunkBytes = 1024u * 1024u; // 1 MiB streaming buffer
    std::vector<std::uint8_t> buffer(kChunkBytes);
    std::uint64_t total_written = 0u;

    while (true) {
        ssize_t n_read = 0;
        do {
            n_read = ::read(source_fd, buffer.data(), buffer.size());
        } while (n_read < 0 && errno == EINTR);

        if (n_read < 0) {
            const int err = errno;
            throw psprecomp::Error(
                "ISO descriptor is not seekable and streaming read failed (" +
                display_name + "): " + errno_text(err));
        }
        if (n_read == 0) {
            break;
        }

        std::size_t written_this_chunk = 0u;
        const std::size_t to_write = static_cast<std::size_t>(n_read);
        while (written_this_chunk < to_write) {
            ssize_t n_written = 0;
            do {
                n_written = ::write(
                    cache_fd.fd,
                    buffer.data() + written_this_chunk,
                    to_write - written_this_chunk);
            } while (n_written < 0 && errno == EINTR);

            if (n_written <= 0) {
                const int err = (n_written < 0) ? errno : EIO;
                throw psprecomp::Error(
                    "ISO descriptor is not seekable and disk cache write failed (" +
                    display_name + "): " + errno_text(err));
            }
            written_this_chunk += static_cast<std::size_t>(n_written);
        }
        total_written += static_cast<std::uint64_t>(to_write);
    }

    out_size_bytes = total_written;
    return cache_fd.release();
}

#endif

} // namespace

#if !defined(_WIN32)

IsoImage::IsoImage(const std::filesystem::path &path) {
    const std::string label = path.string();
    const int opened = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (opened < 0) {
        const int err = errno;
        throw psprecomp::Error("Cannot open disc image (" + label + "): " + errno_text(err));
    }
    init_from_owned_fd(opened, label, {});
}

std::unique_ptr<IsoImage> IsoImage::from_fd(
    int fd,
    std::string display_name,
    const std::filesystem::path &cache_dir) {
    if (display_name.empty()) {
        display_name = "fd:" + std::to_string(fd);
    }
    if (fd < 0) {
        throw psprecomp::Error(
            "Failed to acquire ISO descriptor (" + display_name + "): invalid file descriptor " + std::to_string(fd));
    }

    const int dup_fd = ::fcntl(fd, F_DUPFD_CLOEXEC, 0);
    if (dup_fd < 0) {
        const int err = errno;
        throw psprecomp::Error(
            "Failed to duplicate ISO descriptor (fd=" + std::to_string(fd) + ", " + display_name + "): " +
            errno_text(err));
    }

    std::unique_ptr<IsoImage> image(new IsoImage());
    image->init_from_owned_fd(dup_fd, std::move(display_name), cache_dir);
    return image;
}

void IsoImage::init_from_owned_fd(
    int owned_fd,
    std::string display_name,
    const std::filesystem::path &cache_dir) {
    ScopedFd guard(owned_fd);
    display_name_ = std::move(display_name);

    // Check seekability without modifying the shared kernel file offset.
    const PosixOffset original_pos = posix_lseek(guard.fd, 0, SEEK_CUR);
    bool seekable = (original_pos != static_cast<PosixOffset>(-1));
    int seek_errno = seekable ? 0 : errno;

    std::uint64_t detected_size = 0u;
    if (seekable) {
        PosixStat st{};
        if (posix_fstat(guard.fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
            detected_size = static_cast<std::uint64_t>(st.st_size);
        } else {
            const PosixOffset end_pos = posix_lseek(guard.fd, 0, SEEK_END);
            const int end_err = (end_pos < 0) ? errno : 0;
            // Always restore the caller's original kernel file offset immediately.
            (void)posix_lseek(guard.fd, original_pos, SEEK_SET);
            if (end_pos < 0) {
                seekable = false;
                seek_errno = end_err;
            } else {
                detected_size = static_cast<std::uint64_t>(end_pos);
            }
        }
    }

    // Verify that pread() itself is supported on this descriptor (does not alter file offset).
    if (seekable && detected_size > 0u) {
        std::uint8_t probe = 0u;
        ssize_t probe_res = 0;
        do {
            probe_res = posix_pread(guard.fd, &probe, 1u, 0);
        } while (probe_res < 0 && errno == EINTR);
        if (probe_res < 0 && (errno == ESPIPE || errno == EINVAL)) {
            seekable = false;
            seek_errno = errno;
        }
    }

    if (!seekable) {
        if (seek_errno == ESPIPE && !cache_dir.empty()) {
            std::uint64_t cached_size = 0u;
            const int cache_fd = spill_non_seekable_to_cache_file(guard.fd, cache_dir, display_name_, cached_size);
            guard.reset(cache_fd);
            detected_size = cached_size;
            backed_by_cache_ = true;
        } else {
            throw psprecomp::Error(
                "ISO descriptor is not seekable (" + display_name_ + "): " +
                (seek_errno != 0 ? errno_text(seek_errno) : std::string("random access unsupported")));
        }
    }

    fd_ = guard.release();
    size_bytes_ = detected_size;

    try {
        parse_iso9660();
    } catch (...) {
        close_fd();
        throw;
    }
}

IsoImage::~IsoImage() {
    close_fd();
}

IsoImage::IsoImage(IsoImage &&other) noexcept
    : fd_(std::exchange(other.fd_, -1)),
      size_bytes_(std::exchange(other.size_bytes_, 0u)),
      backed_by_cache_(std::exchange(other.backed_by_cache_, false)),
      display_name_(std::move(other.display_name_)),
      entries_(std::move(other.entries_)) {}

IsoImage &IsoImage::operator=(IsoImage &&other) noexcept {
    if (this != &other) {
        close_fd();
        fd_ = std::exchange(other.fd_, -1);
        size_bytes_ = std::exchange(other.size_bytes_, 0u);
        backed_by_cache_ = std::exchange(other.backed_by_cache_, false);
        display_name_ = std::move(other.display_name_);
        entries_ = std::move(other.entries_);
    }
    return *this;
}

void IsoImage::close_fd() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

bool IsoImage::is_open() const noexcept {
    return fd_ >= 0;
}

int IsoImage::native_fd() const noexcept {
    return fd_;
}

std::size_t IsoImage::read_raw_with_errno(
    std::uint64_t offset,
    std::span<std::uint8_t> output,
    int &out_errno) const {
    out_errno = 0;
    if (fd_ < 0 || output.empty() || offset >= size_bytes_) {
        return 0u;
    }

    const std::size_t max_available = static_cast<std::size_t>(
        std::min<std::uint64_t>(output.size(), size_bytes_ - offset));
    std::size_t total = 0u;
    while (total < max_available) {
        const std::uint64_t cur_off = offset + total;
        if (cur_off > static_cast<std::uint64_t>(std::numeric_limits<PosixOffset>::max())) {
            out_errno = EOVERFLOW;
            break;
        }
        ssize_t got = 0;
        do {
            got = posix_pread(
                fd_,
                output.data() + total,
                max_available - total,
                static_cast<PosixOffset>(cur_off));
        } while (got < 0 && errno == EINTR);

        if (got < 0) {
            out_errno = errno;
            break;
        }
        if (got == 0) {
            break;
        }
        total += static_cast<std::size_t>(got);
    }
    return total;
}

std::size_t IsoImage::read(std::uint64_t offset, std::span<std::uint8_t> output) const {
    int ignored_errno = 0;
    return read_raw_with_errno(offset, output, ignored_errno);
}

#else // _WIN32 fallback for desktop MSVC builds

IsoImage::IsoImage(const std::filesystem::path &path)
    : file_(path, std::ios::binary), display_name_(path.string()) {
    if (!file_) throw psprecomp::Error("Cannot open disc image: " + path.string());
    size_bytes_ = std::filesystem::file_size(path);
    parse_iso9660();
}

std::unique_ptr<IsoImage> IsoImage::from_fd(
    int /*fd*/,
    std::string display_name,
    const std::filesystem::path & /*cache_dir*/) {
    throw psprecomp::Error("POSIX file-descriptor ISO opening is unsupported on Windows (" + display_name + ")");
}

IsoImage::~IsoImage() = default;

IsoImage::IsoImage(IsoImage &&other) noexcept
    : file_(std::move(other.file_)),
      size_bytes_(std::exchange(other.size_bytes_, 0u)),
      backed_by_cache_(std::exchange(other.backed_by_cache_, false)),
      display_name_(std::move(other.display_name_)),
      entries_(std::move(other.entries_)) {}

IsoImage &IsoImage::operator=(IsoImage &&other) noexcept {
    if (this != &other) {
        file_ = std::move(other.file_);
        size_bytes_ = std::exchange(other.size_bytes_, 0u);
        backed_by_cache_ = std::exchange(other.backed_by_cache_, false);
        display_name_ = std::move(other.display_name_);
        entries_ = std::move(other.entries_);
    }
    return *this;
}

bool IsoImage::is_open() const noexcept {
    return file_.is_open();
}

int IsoImage::native_fd() const noexcept {
    return -1;
}

std::size_t IsoImage::read(std::uint64_t offset, std::span<std::uint8_t> output) const {
    std::lock_guard<std::mutex> lock(file_mutex_);
    if (offset >= size_bytes_) return 0u;
    const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(output.size(), size_bytes_ - offset));
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(offset));
    file_.read(reinterpret_cast<char *>(output.data()), static_cast<std::streamsize>(count));
    return static_cast<std::size_t>(file_.gcount());
}

#endif

void IsoImage::parse_iso9660() {
    constexpr std::uint64_t kPvdOffset = 16u * static_cast<std::uint64_t>(kSectorSize);
    if (size_bytes_ < kPvdOffset + kSectorSize) {
        throw psprecomp::Error(
            "Failed to read ISO sector 16 (" + display_name_ + "): image is only " +
            std::to_string(size_bytes_) + " bytes");
    }

    std::vector<std::uint8_t> primary(kSectorSize);
#if !defined(_WIN32)
    int io_err = 0;
    const std::size_t got = read_raw_with_errno(kPvdOffset, primary, io_err);
    if (io_err != 0) {
        throw psprecomp::Error(
            "Failed to read ISO sector 16 (" + display_name_ + "): " + errno_text(io_err));
    }
#else
    const std::size_t got = read(kPvdOffset, primary);
#endif
    if (got != primary.size()) {
        throw psprecomp::Error(
            "Failed to read ISO sector 16 (" + display_name_ + "): short read (" +
            std::to_string(got) + "/" + std::to_string(kSectorSize) + " bytes)");
    }

    if (primary[0] != 0x01u || primary[1] != 'C' || primary[2] != 'D' ||
        primary[3] != '0' || primary[4] != '0' || primary[5] != '1') {
        throw psprecomp::Error(
            "Invalid ISO9660 header at sector 16 (" + display_name_ +
            "): missing Primary Volume Descriptor signature (\\x01CD001)");
    }

    const std::uint32_t root_lba = read_le32(primary, 156u + 2u);
    const std::uint32_t root_size = read_le32(primary, 156u + 10u);
    entries_[""] = Entry{root_lba, root_size, true};
    scan_directory(root_lba, root_size, "", 0);
}

std::string IsoImage::normalize(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    std::string result;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '/' && (result.empty() || result.back() == '/')) continue;
        result.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(path[i]))));
    }
    while (!result.empty() && result.back() == '/') result.pop_back();
    return result;
}

void IsoImage::scan_directory(std::uint32_t lba, std::uint32_t size, const std::string &prefix, int depth) {
    if (depth > 16) return;
    std::vector<std::uint8_t> data(size);
    if (read(static_cast<std::uint64_t>(lba) * kSectorSize, data) != data.size()) return;
    std::size_t offset = 0u;
    while (offset < data.size()) {
        const std::uint8_t length = data[offset];
        if (length == 0u) {
            offset = (offset / kSectorSize + 1u) * kSectorSize;
            continue;
        }
        if (offset + length > data.size() || length < 34u) break;
        const std::uint8_t name_length = data[offset + 32u];
        const std::uint32_t entry_lba = read_le32(data, offset + 2u);
        const std::uint32_t entry_size = read_le32(data, offset + 10u);
        const bool directory = (data[offset + 25u] & 2u) != 0u;
        std::string name(reinterpret_cast<const char *>(data.data() + offset + 33u), name_length);
        offset += length;
        if (name_length == 1u && (name[0] == '\0' || name[0] == '\1')) continue;
        if (const auto version = name.find(';'); version != std::string::npos) name.resize(version);
        const std::string full = normalize(prefix.empty() ? name : prefix + "/" + name);
        entries_[full] = Entry{entry_lba, entry_size, directory};
        if (directory) scan_directory(entry_lba, entry_size, full, depth + 1);
    }
}

std::optional<IsoImage::Entry> IsoImage::find(std::string path) const {
    const auto found = entries_.find(normalize(std::move(path)));
    if (found == entries_.end()) return std::nullopt;
    return found->second;
}

std::vector<std::string> IsoImage::list(std::string directory) const {
    const std::string prefix = normalize(std::move(directory));
    std::vector<std::string> names;
    for (const auto &[path, entry] : entries_) {
        (void)entry;
        if (path.empty() || path.size() <= prefix.size()) continue;
        if (!prefix.empty() && (path.compare(0, prefix.size(), prefix) != 0 || path[prefix.size()] != '/')) continue;
        const std::string rest = prefix.empty() ? path : path.substr(prefix.size() + 1u);
        if (rest.find('/') == std::string::npos) names.push_back(rest);
    }
    return names;
}

} // namespace pw::kernel
