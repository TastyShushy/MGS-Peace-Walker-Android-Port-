// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace pw::movie {

struct Picture {
    std::uint32_t width{};
    std::uint32_t height{};
    bool full_range{};
    std::vector<std::uint8_t> y;
    std::vector<std::uint8_t> cb;
    std::vector<std::uint8_t> cr;
};

// H.264 decoder backed by FFmpeg libavcodec when PW_HAS_FFMPEG is enabled,
// with a graceful unavailable fallback otherwise.
class AvcDecoder {
public:
    AvcDecoder();
    ~AvcDecoder();
    AvcDecoder(const AvcDecoder &) = delete;
    AvcDecoder &operator=(const AvcDecoder &) = delete;

    [[nodiscard]] static bool available() noexcept;

    bool open();
    void close();
    [[nodiscard]] bool is_open() const noexcept;

    bool decode(std::span<const std::uint8_t> unit, Picture &picture);
    bool drain(Picture &picture);
    void reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace pw::movie
