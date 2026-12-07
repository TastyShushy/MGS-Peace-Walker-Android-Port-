#pragma once

#include "graphics/ge/ge_state.hpp"
#include "psprecomp/guest_memory.hpp"

#include <cstdint>
#include <list>
#include <string>
#include <unordered_map>
#include <vector>

namespace pw::gpu {

// Lightweight software rasterizer that executes decoded PSP GE DrawCalls
// directly into guest EDRAM (VRAM) so sceDisplaySetFrameBuf and VRAM readbacks
// observe real rendered pixels.
class GeSoftwareRasterizer {
public:
    GeSoftwareRasterizer() = default;

    // Rasterizes `draw` into `memory` at `draw.target.color_address` (and depth
    // at `draw.target.depth_address` when enabled). Returns true if the draw
    // was processed (even if fully clipped), or false if target parameters or
    // VRAM bounds were invalid (populating `outError` if provided).
    bool rasterize(const DrawCall &draw, psprecomp::GuestMemory &memory, std::string *outError = nullptr);

    void clearCache();

    [[nodiscard]] std::uint64_t pixelsWritten() const noexcept { return pixelsWritten_; }
    [[nodiscard]] std::uint64_t drawsRasterized() const noexcept { return drawsRasterized_; }

private:
    struct CachedTexture {
        std::uint64_t key{};
        std::uint16_t width{};
        std::uint16_t height{};
        std::vector<std::uint32_t> texels;
    };

    const CachedTexture *fetchTexture(const psprecomp::GuestMemory &memory, const TextureState &tex);

    static constexpr std::size_t kMaxCachedTextures = 64u;
    std::list<CachedTexture> textureLru_;
    std::unordered_map<std::uint64_t, std::list<CachedTexture>::iterator> textureMap_;

    std::vector<std::uint16_t> triangleIndexScratch_;
    std::uint64_t pixelsWritten_{0u};
    std::uint64_t drawsRasterized_{0u};
};

} // namespace pw::gpu
