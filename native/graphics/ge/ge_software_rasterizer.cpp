#include "graphics/ge/ge_software_rasterizer.hpp"

#include "graphics/ge/texture_decode.hpp"
#include "graphics/ge/triangle_indices.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pw::gpu {
namespace {

constexpr std::uint32_t kDefaultMaxFbHeight = 272u;
constexpr std::uint32_t kAbsoluteMaxFbHeight = 512u;

struct ScreenVertex {
    float x{};
    float y{};
    float z{};
    float invW{1.0f};
    float u{};
    float v{};
    float r{1.0f};
    float g{1.0f};
    float b{1.0f};
    float a{1.0f};
};

[[nodiscard]] inline std::uint32_t bppForFormat(std::uint32_t fmt) noexcept {
    return (fmt == 3u) ? 4u : 2u;
}

[[nodiscard]] inline std::uint32_t unpackColorToRgba8888(const std::uint8_t *ptr, std::uint32_t fmt) noexcept {
    if (fmt == 3u) {
        std::uint32_t v = 0u;
        std::memcpy(&v, ptr, sizeof(v));
        return v;
    }
    std::uint16_t p = 0u;
    std::memcpy(&p, ptr, sizeof(p));
    if (fmt == 0u) {
        const std::uint32_t r = ((p & 0x001Fu) * 255u) / 31u;
        const std::uint32_t g = (((p >> 5u) & 0x003Fu) * 255u) / 63u;
        const std::uint32_t b = (((p >> 11u) & 0x001Fu) * 255u) / 31u;
        return 0xFF000000u | (b << 16u) | (g << 8u) | r;
    }
    if (fmt == 1u) {
        const std::uint32_t r = ((p & 0x001Fu) * 255u) / 31u;
        const std::uint32_t g = (((p >> 5u) & 0x001Fu) * 255u) / 31u;
        const std::uint32_t b = (((p >> 10u) & 0x001Fu) * 255u) / 31u;
        const std::uint32_t a = (p & 0x8000u) ? 0xFFu : 0x00u;
        return (a << 24u) | (b << 16u) | (g << 8u) | r;
    }
    // fmt == 2 (RGBA4444)
    const std::uint32_t r = (p & 0x000Fu) * 17u;
    const std::uint32_t g = ((p >> 4u) & 0x000Fu) * 17u;
    const std::uint32_t b = ((p >> 8u) & 0x000Fu) * 17u;
    const std::uint32_t a = ((p >> 12u) & 0x000Fu) * 17u;
    return (a << 24u) | (b << 16u) | (g << 8u) | r;
}

inline void packRgba8888ToColor(std::uint8_t *ptr, std::uint32_t fmt, std::uint32_t rgba) noexcept {
    if (fmt == 3u) {
        std::memcpy(ptr, &rgba, sizeof(rgba));
        return;
    }
    const std::uint32_t r = rgba & 0xFFu;
    const std::uint32_t g = (rgba >> 8u) & 0xFFu;
    const std::uint32_t b = (rgba >> 16u) & 0xFFu;
    const std::uint32_t a = (rgba >> 24u) & 0xFFu;
    std::uint16_t packed = 0u;
    if (fmt == 0u) {
        packed = static_cast<std::uint16_t>(((b >> 3u) << 11u) | ((g >> 2u) << 5u) | (r >> 3u));
    } else if (fmt == 1u) {
        packed = static_cast<std::uint16_t>(((a >= 128u ? 1u : 0u) << 15u) | ((b >> 3u) << 10u) |
                                            ((g >> 3u) << 5u) | (r >> 3u));
    } else {
        packed = static_cast<std::uint16_t>(((a >> 4u) << 12u) | ((b >> 4u) << 8u) |
                                            ((g >> 4u) << 4u) | (r >> 4u));
    }
    std::memcpy(ptr, &packed, sizeof(packed));
}

[[nodiscard]] inline std::uint32_t packFloatRgba(float r, float g, float b, float a) noexcept {
    const auto cr = static_cast<std::uint32_t>(std::clamp(r, 0.0f, 1.0f) * 255.0f + 0.5f);
    const auto cg = static_cast<std::uint32_t>(std::clamp(g, 0.0f, 1.0f) * 255.0f + 0.5f);
    const auto cb = static_cast<std::uint32_t>(std::clamp(b, 0.0f, 1.0f) * 255.0f + 0.5f);
    const auto ca = static_cast<std::uint32_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (ca << 24u) | (cb << 16u) | (cg << 8u) | cr;
}

[[nodiscard]] inline bool passesCompare(std::uint32_t func, std::uint32_t incoming, std::uint32_t ref) noexcept {
    switch (func & 7u) {
    case 0u: return false;              // NEVER
    case 1u: return true;               // ALWAYS
    case 2u: return incoming == ref;    // EQUAL
    case 3u: return incoming != ref;    // NOTEQUAL
    case 4u: return incoming < ref;     // LESS
    case 5u: return incoming <= ref;    // LEQUAL
    case 6u: return incoming > ref;     // GREATER
    case 7u: return incoming >= ref;    // GEQUAL
    default: return true;
    }
}

[[nodiscard]] inline std::array<std::uint32_t, 3> computeBlendFactor(
    std::uint32_t factor,
    bool isSource,
    std::uint32_t sr, std::uint32_t sg, std::uint32_t sb, std::uint32_t sa,
    std::uint32_t dr, std::uint32_t dg, std::uint32_t db, std::uint32_t da,
    std::uint32_t fixedColor) noexcept {
    switch (factor) {
    case 0u: // DST_COLOR (for src) / SRC_COLOR (for dst)
        return isSource ? std::array<std::uint32_t, 3>{dr, dg, db} : std::array<std::uint32_t, 3>{sr, sg, sb};
    case 1u: // INV_DST_COLOR / INV_SRC_COLOR
        return isSource ? std::array<std::uint32_t, 3>{255u - dr, 255u - dg, 255u - db}
                        : std::array<std::uint32_t, 3>{255u - sr, 255u - sg, 255u - sb};
    case 2u: // SRC_ALPHA
        return {sa, sa, sa};
    case 3u: // INV_SRC_ALPHA
        return {255u - sa, 255u - sa, 255u - sa};
    case 4u: // DST_ALPHA
        return {da, da, da};
    case 5u: // INV_DST_ALPHA
        return {255u - da, 255u - da, 255u - da};
    case 6u: // 2 * SRC_ALPHA
        return {std::min(255u, sa * 2u), std::min(255u, sa * 2u), std::min(255u, sa * 2u)};
    case 7u: // 1 - 2 * SRC_ALPHA
        return {255u - std::min(255u, sa * 2u), 255u - std::min(255u, sa * 2u), 255u - std::min(255u, sa * 2u)};
    case 8u: // 2 * DST_ALPHA
        return {std::min(255u, da * 2u), std::min(255u, da * 2u), std::min(255u, da * 2u)};
    case 9u: // 1 - 2 * DST_ALPHA
        return {255u - std::min(255u, da * 2u), 255u - std::min(255u, da * 2u), 255u - std::min(255u, da * 2u)};
    case 10u: { // FIX
        const std::uint32_t fr = fixedColor & 0xFFu;
        const std::uint32_t fg = (fixedColor >> 8u) & 0xFFu;
        const std::uint32_t fb = (fixedColor >> 16u) & 0xFFu;
        return {fr, fg, fb};
    }
    default:
        return isSource ? std::array<std::uint32_t, 3>{255u, 255u, 255u} : std::array<std::uint32_t, 3>{0u, 0u, 0u};
    }
}

[[nodiscard]] inline std::uint32_t applyBlend(std::uint32_t src, std::uint32_t dst, const BlendState &blend) noexcept {
    const std::uint32_t sr = src & 0xFFu;
    const std::uint32_t sg = (src >> 8u) & 0xFFu;
    const std::uint32_t sb = (src >> 16u) & 0xFFu;
    const std::uint32_t sa = (src >> 24u) & 0xFFu;

    const std::uint32_t dr = dst & 0xFFu;
    const std::uint32_t dg = (dst >> 8u) & 0xFFu;
    const std::uint32_t db = (dst >> 16u) & 0xFFu;
    const std::uint32_t da = (dst >> 24u) & 0xFFu;

    const auto sf = computeBlendFactor(blend.source_factor, true, sr, sg, sb, sa, dr, dg, db, da, blend.fixed_source);
    const auto df = computeBlendFactor(blend.destination_factor, false, sr, sg, sb, sa, dr, dg, db, da, blend.fixed_destination);

    auto combine = [&](std::uint32_t s, std::uint32_t d, std::uint32_t fS, std::uint32_t fD) -> std::uint32_t {
        const std::int32_t termS = static_cast<std::int32_t>((s * fS + 127u) / 255u);
        const std::int32_t termD = static_cast<std::int32_t>((d * fD + 127u) / 255u);
        switch (blend.equation) {
        case 0u: return static_cast<std::uint32_t>(std::clamp(termS + termD, 0, 255)); // ADD
        case 1u: return static_cast<std::uint32_t>(std::clamp(termS - termD, 0, 255)); // SUBTRACT
        case 2u: return static_cast<std::uint32_t>(std::clamp(termD - termS, 0, 255)); // REVERSE_SUBTRACT
        case 3u: return std::min(s, d);                                                // MIN
        case 4u: return std::max(s, d);                                                // MAX
        case 5u: return static_cast<std::uint32_t>(std::clamp(std::abs(termS - termD), 0, 255)); // ABS
        default: return static_cast<std::uint32_t>(std::clamp(termS + termD, 0, 255));
        }
    };

    const std::uint32_t outR = combine(sr, dr, sf[0], df[0]);
    const std::uint32_t outG = combine(sg, dg, sf[1], df[1]);
    const std::uint32_t outB = combine(sb, db, sf[2], df[2]);
    return (da << 24u) | (outB << 16u) | (outG << 8u) | outR;
}

[[nodiscard]] inline std::uint32_t combineTexelAndVertex(
    std::uint32_t texel,
    std::uint32_t vcol,
    const TextureState &tex) noexcept {
    const std::uint32_t tr = texel & 0xFFu;
    const std::uint32_t tg = (texel >> 8u) & 0xFFu;
    const std::uint32_t tb = (texel >> 16u) & 0xFFu;
    const std::uint32_t ta = (texel >> 24u) & 0xFFu;

    const std::uint32_t vr = vcol & 0xFFu;
    const std::uint32_t vg = (vcol >> 8u) & 0xFFu;
    const std::uint32_t vb = (vcol >> 16u) & 0xFFu;
    const std::uint32_t va = (vcol >> 24u) & 0xFFu;

    std::uint32_t r = vr;
    std::uint32_t g = vg;
    std::uint32_t b = vb;
    std::uint32_t a = va;

    switch (tex.function) {
    case 0u: // MODULATE
        r = (vr * tr + 127u) / 255u;
        g = (vg * tg + 127u) / 255u;
        b = (vb * tb + 127u) / 255u;
        a = tex.alpha_from_texture ? ((va * ta + 127u) / 255u) : va;
        break;
    case 1u: // DECAL
        if (tex.alpha_from_texture) {
            r = (vr * (255u - ta) + tr * ta + 127u) / 255u;
            g = (vg * (255u - ta) + tg * ta + 127u) / 255u;
            b = (vb * (255u - ta) + tb * ta + 127u) / 255u;
        } else {
            r = tr;
            g = tg;
            b = tb;
        }
        a = va;
        break;
    case 2u: // BLEND
        r = (vr * (255u - tr) + 255u * tr + 127u) / 255u;
        g = (vg * (255u - tg) + 255u * tg + 127u) / 255u;
        b = (vb * (255u - tb) + 255u * tb + 127u) / 255u;
        a = tex.alpha_from_texture ? ((va * ta + 127u) / 255u) : va;
        break;
    case 3u: // REPLACE
        r = tr;
        g = tg;
        b = tb;
        a = tex.alpha_from_texture ? ta : va;
        break;
    case 4u: // ADD
        r = std::min(255u, vr + tr);
        g = std::min(255u, vg + tg);
        b = std::min(255u, vb + tb);
        a = tex.alpha_from_texture ? ((va * ta + 127u) / 255u) : va;
        break;
    default:
        r = (vr * tr + 127u) / 255u;
        g = (vg * tg + 127u) / 255u;
        b = (vb * tb + 127u) / 255u;
        a = tex.alpha_from_texture ? ((va * ta + 127u) / 255u) : va;
        break;
    }
    return (a << 24u) | (b << 16u) | (g << 8u) | r;
}

[[nodiscard]] inline std::array<float, 4> mulMat4Vec4(
    const std::array<float, 16> &m,
    const std::array<float, 4> &v) noexcept {
    return {
        m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12] * v[3],
        m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13] * v[3],
        m[2] * v[0] + m[6] * v[1] + m[10] * v[2] + m[14] * v[3],
        m[3] * v[0] + m[7] * v[1] + m[11] * v[2] + m[15] * v[3],
    };
}

[[nodiscard]] inline std::array<float, 16> mulMat4(
    const std::array<float, 16> &a,
    const std::array<float, 16> &b) noexcept {
    std::array<float, 16> out{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
    return out;
}

[[nodiscard]] inline bool isIdentityOrZeroMatrix(const std::array<float, 16> &m) noexcept {
    return m[0] == 0.0f && m[5] == 0.0f && m[10] == 0.0f && m[15] == 0.0f;
}

[[nodiscard]] inline ScreenVertex buildScreenVertex(
    const Vertex &v,
    const DrawCall &draw,
    const std::array<float, 16> &mvp,
    bool hasValidViewport) noexcept {
    ScreenVertex sv{};
    const std::uint32_t col = draw.has_vertex_color ? v.color : draw.material_color;
    sv.r = static_cast<float>(col & 0xFFu) / 255.0f;
    sv.g = static_cast<float>((col >> 8u) & 0xFFu) / 255.0f;
    sv.b = static_cast<float>((col >> 16u) & 0xFFu) / 255.0f;
    sv.a = static_cast<float>((col >> 24u) & 0xFFu) / 255.0f;

    if (draw.through) {
        sv.x = v.position[0];
        sv.y = v.position[1];
        sv.z = std::clamp(v.position[2], 0.0f, 65535.0f);
        sv.invW = 1.0f;
        const std::uint32_t tcType = draw.vertex_type & 3u;
        const float uScale = (tcType == 1u) ? 128.0f : 1.0f;
        sv.u = v.texcoord[0] * uScale;
        sv.v = v.texcoord[1] * uScale;
    } else {
        const std::array<float, 4> pos{v.position[0], v.position[1], v.position[2], 1.0f};
        const auto clip = mulMat4Vec4(mvp, pos);
        const float w = (std::fabs(clip[3]) > 1e-6f) ? clip[3] : (clip[3] < 0.0f ? -1e-6f : 1e-6f);
        const float invW = 1.0f / w;
        const float ndcX = clip[0] * invW;
        const float ndcY = clip[1] * invW;
        const float ndcZ = clip[2] * invW;
        if (hasValidViewport) {
            sv.x = ndcX * draw.viewport.x_scale + draw.viewport.x_offset - draw.viewport.offset_x;
            sv.y = ndcY * draw.viewport.y_scale + draw.viewport.y_offset - draw.viewport.offset_y;
            sv.z = std::clamp(ndcZ * draw.viewport.z_scale + draw.viewport.z_offset, 0.0f, 65535.0f);
        } else {
            sv.x = (ndcX * 0.5f + 0.5f) * 480.0f;
            sv.y = (0.5f - ndcY * 0.5f) * 272.0f;
            sv.z = std::clamp((ndcZ * 0.5f + 0.5f) * 65535.0f, 0.0f, 65535.0f);
        }
        sv.invW = invW;
        sv.u = v.texcoord[0] * draw.texture.scale_u + draw.texture.offset_u;
        sv.v = v.texcoord[1] * draw.texture.scale_v + draw.texture.offset_v;
    }
    return sv;
}

[[nodiscard]] inline std::uint32_t sampleTexel(
    const std::vector<std::uint32_t> &texels,
    std::uint16_t texW,
    std::uint16_t texH,
    float u,
    float v,
    bool through,
    const TextureState &texState) noexcept {
    if (texW == 0u || texH == 0u || texels.empty()) return 0xFFFFFFFFu;
    const float fx = through ? u : (u * static_cast<float>(texW));
    const float fy = through ? v : (v * static_cast<float>(texH));
    int ix = static_cast<int>(std::floor(fx));
    int iy = static_cast<int>(std::floor(fy));

    if (texState.wrap_s != 0u) {
        ix = std::clamp(ix, 0, static_cast<int>(texW) - 1);
    } else {
        const int w = static_cast<int>(texW);
        ix = ((ix % w) + w) % w;
    }
    if (texState.wrap_t != 0u) {
        iy = std::clamp(iy, 0, static_cast<int>(texH) - 1);
    } else {
        const int h = static_cast<int>(texH);
        iy = ((iy % h) + h) % h;
    }
    const std::size_t idx = static_cast<std::size_t>(iy) * texW + static_cast<std::size_t>(ix);
    return idx < texels.size() ? texels[idx] : 0xFFFFFFFFu;
}

} // namespace

void GeSoftwareRasterizer::clearCache() {
    textureMap_.clear();
    textureLru_.clear();
    pixelsWritten_ = 0u;
    drawsRasterized_ = 0u;
}

const GeSoftwareRasterizer::CachedTexture *GeSoftwareRasterizer::fetchTexture(
    const psprecomp::GuestMemory &memory,
    const TextureState &tex) {
    if (!tex.enabled || tex.address == 0u || tex.width == 0u || tex.height == 0u) {
        return nullptr;
    }
    const std::uint64_t key = texture_key(memory, tex);
    auto it = textureMap_.find(key);
    if (it != textureMap_.end()) {
        textureLru_.splice(textureLru_.begin(), textureLru_, it->second);
        return &(*it->second);
    }

    CachedTexture entry{};
    entry.key = key;
    entry.width = tex.width;
    entry.height = tex.height;
    if (!decode_texture(memory, tex, entry.texels) || entry.texels.empty()) {
        return nullptr;
    }

    if (textureLru_.size() >= kMaxCachedTextures) {
        const auto &victim = textureLru_.back();
        textureMap_.erase(victim.key);
        textureLru_.pop_back();
    }
    textureLru_.push_front(std::move(entry));
    textureMap_[key] = textureLru_.begin();
    return &textureLru_.front();
}

bool GeSoftwareRasterizer::rasterize(
    const DrawCall &draw,
    psprecomp::GuestMemory &memory,
    std::string *outError) {
    if (draw.vertices.empty()) {
        return true;
    }
    if (draw.target.color_address == 0u || draw.target.color_stride == 0u) {
        if (outError) {
            char buf[128];
            std::snprintf(buf, sizeof(buf),
                          "GE draw skipped: invalid render target (addr=0x%08X, stride=%u)",
                          draw.target.color_address, draw.target.color_stride);
            *outError = buf;
        }
        return false;
    }

    const std::uint32_t colorFmt = draw.target.color_format & 3u;
    const std::uint32_t colorBpp = bppForFormat(colorFmt);
    const std::uint32_t colorStride = draw.target.color_stride;
    const std::uint32_t colorRowBytes = colorStride * colorBpp;

    // Determine scissor clip bounds safely within VRAM / target bounds.
    const int clipX0 = static_cast<int>(std::min<std::uint32_t>(draw.viewport.scissor_x1, colorStride));
    const int clipY0 = static_cast<int>(std::min<std::uint32_t>(draw.viewport.scissor_y1, kAbsoluteMaxFbHeight));
    const std::uint32_t rawScissorX2 = (draw.viewport.scissor_x2 >= draw.viewport.scissor_x1)
        ? (draw.viewport.scissor_x2 + 1u)
        : colorStride;
    const std::uint32_t rawScissorY2 = (draw.viewport.scissor_y2 >= draw.viewport.scissor_y1)
        ? (draw.viewport.scissor_y2 + 1u)
        : kDefaultMaxFbHeight;
    const int clipX1 = static_cast<int>(std::min<std::uint32_t>(rawScissorX2, colorStride));
    const int clipY1 = static_cast<int>(std::min<std::uint32_t>(rawScissorY2, kAbsoluteMaxFbHeight));
    if (clipX1 <= clipX0 || clipY1 <= clipY0) {
        return true;
    }

    // Validate at least the first row of the color target is addressable in guest memory.
    if (!memory.contains(draw.target.color_address, colorRowBytes)) {
        if (outError) {
            char buf[128];
            std::snprintf(buf, sizeof(buf),
                          "GE draw target 0x%08X (rowBytes=%u) outside guest memory",
                          draw.target.color_address, colorRowBytes);
            *outError = buf;
        }
        return false;
    }

    const bool hasDepthBuffer = (draw.target.depth_address != 0u && draw.target.depth_stride != 0u &&
                                 memory.contains(draw.target.depth_address, draw.target.depth_stride * 2u));

    auto colorRowPtr = [&](int y) -> std::uint8_t * {
        if (y < 0) return nullptr;
        const std::uint32_t addr = draw.target.color_address + static_cast<std::uint32_t>(y) * colorRowBytes;
        return memory.raw_pointer(addr, colorRowBytes);
    };

    auto depthRowPtr = [&](int y) -> std::uint16_t * {
        if (!hasDepthBuffer || y < 0) return nullptr;
        const std::uint32_t rowBytes = draw.target.depth_stride * 2u;
        const std::uint32_t addr = draw.target.depth_address + static_cast<std::uint32_t>(y) * rowBytes;
        return reinterpret_cast<std::uint16_t *>(memory.raw_pointer(addr, rowBytes));
    };

    // Prepare MVP matrix for non-through 3D vertices.
    std::array<float, 16> mvp{};
    const bool hasValidViewport = (std::fabs(draw.viewport.x_scale) > 1e-4f &&
                                   std::fabs(draw.viewport.y_scale) > 1e-4f);
    if (!draw.through) {
        auto safeMat = [](const std::array<float, 16> &m) -> std::array<float, 16> {
            if (!isIdentityOrZeroMatrix(m)) return m;
            std::array<float, 16> id{};
            id[0] = id[5] = id[10] = id[15] = 1.0f;
            return id;
        };
        const auto w = safeMat(draw.world);
        const auto v = safeMat(draw.view);
        const auto p = safeMat(draw.projection);
        mvp = mulMat4(p, mulMat4(v, w));
    }

    const CachedTexture *activeTex = (!draw.clear_mode && draw.texture.enabled)
        ? fetchTexture(memory, draw.texture)
        : nullptr;

    auto writeFragment = [&](int x, int y, float zFloat, std::uint32_t fragColor) {
        if (x < clipX0 || x >= clipX1 || y < clipY0 || y >= clipY1) return;
        std::uint8_t *cRow = colorRowPtr(y);
        if (!cRow) return;

        if (!draw.clear_mode) {
            if (draw.alpha_test.enabled) {
                const std::uint32_t a = ((fragColor >> 24u) & 0xFFu) & draw.alpha_test.mask;
                const std::uint32_t ref = draw.alpha_test.reference & draw.alpha_test.mask;
                if (!passesCompare(draw.alpha_test.function, a, ref)) return;
            }
            const auto zVal = static_cast<std::uint16_t>(std::clamp(zFloat, 0.0f, 65535.0f));
            if (draw.depth.test_enabled && hasDepthBuffer) {
                std::uint16_t *dRow = depthRowPtr(y);
                if (dRow && static_cast<std::uint32_t>(x) < draw.target.depth_stride) {
                    if (!passesCompare(draw.depth.function, zVal, dRow[x])) return;
                    if (draw.depth.write_enabled) {
                        dRow[x] = zVal;
                    }
                }
            }
            std::uint8_t *dstPtr = cRow + static_cast<std::size_t>(x) * colorBpp;
            if (draw.blend.enabled) {
                const std::uint32_t dstCol = unpackColorToRgba8888(dstPtr, colorFmt);
                fragColor = applyBlend(fragColor, dstCol, draw.blend);
            }
            packRgba8888ToColor(dstPtr, colorFmt, fragColor);
            ++pixelsWritten_;
        } else {
            const bool clearColor = (draw.clear_flags == 0u) || ((draw.clear_flags & 1u) != 0u);
            const bool clearDepth = (draw.clear_flags & 4u) != 0u;
            if (clearColor) {
                packRgba8888ToColor(cRow + static_cast<std::size_t>(x) * colorBpp, colorFmt, fragColor);
                ++pixelsWritten_;
            }
            if (clearDepth && hasDepthBuffer) {
                std::uint16_t *dRow = depthRowPtr(y);
                if (dRow && static_cast<std::uint32_t>(x) < draw.target.depth_stride) {
                    dRow[x] = static_cast<std::uint16_t>(std::clamp(zFloat, 0.0f, 65535.0f));
                }
            }
        }
    };

    const std::size_t primCount = draw.indices.empty() ? draw.vertices.size() : draw.indices.size();
    auto fetchVertex = [&](std::size_t idx) -> ScreenVertex {
        const std::uint16_t vi = primitive_vertex(draw.indices, draw.vertices.size(), idx);
        return buildScreenVertex(draw.vertices[vi], draw, mvp, hasValidViewport);
    };

    switch (draw.primitive) {
    case PrimitiveType::Sprites: {
        for (std::size_t i = 0u; i + 1u < primCount; i += 2u) {
            const ScreenVertex v0 = fetchVertex(i);
            const ScreenVertex v1 = fetchVertex(i + 1u);

            const float minX = std::min(v0.x, v1.x);
            const float maxX = std::max(v0.x, v1.x);
            const float minY = std::min(v0.y, v1.y);
            const float maxY = std::max(v0.y, v1.y);

            const int xStart = std::max(clipX0, static_cast<int>(std::floor(minX)));
            const int xEnd = std::min(clipX1, static_cast<int>(std::ceil(maxX)));
            const int yStart = std::max(clipY0, static_cast<int>(std::floor(minY)));
            const int yEnd = std::min(clipY1, static_cast<int>(std::ceil(maxY)));
            if (xStart >= xEnd || yStart >= yEnd) continue;

            // PSP sprites use v1's color and Z across the rectangle.
            const std::uint32_t spriteCol = packFloatRgba(v1.r, v1.g, v1.b, v1.a);
            const float zVal = v1.z;
            const float invDx = (v1.x != v0.x) ? (1.0f / (v1.x - v0.x)) : 0.0f;
            const float invDy = (v1.y != v0.y) ? (1.0f / (v1.y - v0.y)) : 0.0f;

            // Fast path for untextured opaque/clear rectangles.
            if (!activeTex && (draw.clear_mode || (!draw.blend.enabled && !draw.alpha_test.enabled && !draw.depth.test_enabled))) {
                const bool clearColor = !draw.clear_mode || (draw.clear_flags == 0u) || ((draw.clear_flags & 1u) != 0u);
                const bool clearDepth = draw.clear_mode && ((draw.clear_flags & 4u) != 0u) && hasDepthBuffer;
                const auto z16 = static_cast<std::uint16_t>(std::clamp(zVal, 0.0f, 65535.0f));
                for (int y = yStart; y < yEnd; ++y) {
                    if (clearColor) {
                        std::uint8_t *cRow = colorRowPtr(y);
                        if (cRow) {
                            for (int x = xStart; x < xEnd; ++x) {
                                packRgba8888ToColor(cRow + static_cast<std::size_t>(x) * colorBpp, colorFmt, spriteCol);
                            }
                            pixelsWritten_ += static_cast<std::uint64_t>(xEnd - xStart);
                        }
                    }
                    if (clearDepth) {
                        std::uint16_t *dRow = depthRowPtr(y);
                        if (dRow) {
                            const int dEnd = std::min<int>(xEnd, static_cast<int>(draw.target.depth_stride));
                            for (int x = xStart; x < dEnd; ++x) {
                                dRow[x] = z16;
                            }
                        }
                    }
                }
                continue;
            }

            for (int y = yStart; y < yEnd; ++y) {
                const float ty = (static_cast<float>(y) + 0.5f - v0.y) * invDy;
                const float curV = v0.v + (v1.v - v0.v) * ty;
                for (int x = xStart; x < xEnd; ++x) {
                    std::uint32_t col = spriteCol;
                    if (activeTex) {
                        const float tx = (static_cast<float>(x) + 0.5f - v0.x) * invDx;
                        const float curU = v0.u + (v1.u - v0.u) * tx;
                        const std::uint32_t texel = sampleTexel(
                            activeTex->texels, activeTex->width, activeTex->height,
                            curU, curV, draw.through, draw.texture);
                        col = combineTexelAndVertex(texel, spriteCol, draw.texture);
                    }
                    writeFragment(x, y, zVal, col);
                }
            }
        }
        break;
    }

    case PrimitiveType::Triangles:
    case PrimitiveType::TriangleStrip:
    case PrimitiveType::TriangleFan: {
        triangle_indices(draw.primitive, primCount, draw.indices, draw.vertices.size(), triangleIndexScratch_);
        for (std::size_t i = 0u; i + 2u < triangleIndexScratch_.size(); i += 3u) {
            const ScreenVertex v0 = buildScreenVertex(draw.vertices[triangleIndexScratch_[i]], draw, mvp, hasValidViewport);
            const ScreenVertex v1 = buildScreenVertex(draw.vertices[triangleIndexScratch_[i + 1u]], draw, mvp, hasValidViewport);
            const ScreenVertex v2 = buildScreenVertex(draw.vertices[triangleIndexScratch_[i + 2u]], draw, mvp, hasValidViewport);

            const float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
            if (std::fabs(area) < 1e-4f) continue;

            if (draw.culling_enabled && !draw.through && !draw.clear_mode) {
                const bool isCw = area < 0.0f;
                if (draw.cull_clockwise ? isCw : !isCw) continue;
            }

            const int minX = std::max(clipX0, static_cast<int>(std::floor(std::min({v0.x, v1.x, v2.x}))));
            const int maxX = std::min(clipX1, static_cast<int>(std::ceil(std::max({v0.x, v1.x, v2.x}))));
            const int minY = std::max(clipY0, static_cast<int>(std::floor(std::min({v0.y, v1.y, v2.y}))));
            const int maxY = std::min(clipY1, static_cast<int>(std::ceil(std::max({v0.y, v1.y, v2.y}))));
            if (minX >= maxX || minY >= maxY) continue;

            const float invArea = 1.0f / area;
            for (int y = minY; y < maxY; ++y) {
                const float py = static_cast<float>(y) + 0.5f;
                for (int x = minX; x < maxX; ++x) {
                    const float px = static_cast<float>(x) + 0.5f;
                    const float w0 = ((v1.x - px) * (v2.y - py) - (v1.y - py) * (v2.x - px)) * invArea;
                    const float w1 = ((v2.x - px) * (v0.y - py) - (v2.y - py) * (v0.x - px)) * invArea;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

                    const float z = w0 * v0.z + w1 * v1.z + w2 * v2.z;
                    const float r = w0 * v0.r + w1 * v1.r + w2 * v2.r;
                    const float g = w0 * v0.g + w1 * v1.g + w2 * v2.g;
                    const float b = w0 * v0.b + w1 * v1.b + w2 * v2.b;
                    const float a = w0 * v0.a + w1 * v1.a + w2 * v2.a;
                    std::uint32_t col = packFloatRgba(r, g, b, a);

                    if (activeTex) {
                        float u = w0 * v0.u + w1 * v1.u + w2 * v2.u;
                        float v = w0 * v0.v + w1 * v1.v + w2 * v2.v;
                        if (!draw.through) {
                            const float denom = w0 * v0.invW + w1 * v1.invW + w2 * v2.invW;
                            if (std::fabs(denom) > 1e-6f) {
                                u = (w0 * v0.u * v0.invW + w1 * v1.u * v1.invW + w2 * v2.u * v2.invW) / denom;
                                v = (w0 * v0.v * v0.invW + w1 * v1.v * v1.invW + w2 * v2.v * v2.invW) / denom;
                            }
                        }
                        const std::uint32_t texel = sampleTexel(
                            activeTex->texels, activeTex->width, activeTex->height,
                            u, v, draw.through, draw.texture);
                        col = combineTexelAndVertex(texel, col, draw.texture);
                    }
                    writeFragment(x, y, z, col);
                }
            }
        }
        break;
    }

    case PrimitiveType::Lines:
    case PrimitiveType::LineStrip: {
        const std::size_t step = (draw.primitive == PrimitiveType::Lines) ? 2u : 1u;
        for (std::size_t i = 0u; i + 1u < primCount; i += step) {
            const ScreenVertex v0 = fetchVertex(i);
            const ScreenVertex v1 = fetchVertex(i + 1u);
            const float dx = v1.x - v0.x;
            const float dy = v1.y - v0.y;
            const int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)))));
            const int clampedSteps = std::min(steps, 2048);
            for (int s = 0; s <= clampedSteps; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(clampedSteps);
                const int px = static_cast<int>(std::floor(v0.x + dx * t));
                const int py = static_cast<int>(std::floor(v0.y + dy * t));
                const float z = v0.z + (v1.z - v0.z) * t;
                const std::uint32_t col = packFloatRgba(
                    v0.r + (v1.r - v0.r) * t,
                    v0.g + (v1.g - v0.g) * t,
                    v0.b + (v1.b - v0.b) * t,
                    v0.a + (v1.a - v0.a) * t);
                writeFragment(px, py, z, col);
            }
        }
        break;
    }

    case PrimitiveType::Points: {
        for (std::size_t i = 0u; i < primCount; ++i) {
            const ScreenVertex v0 = fetchVertex(i);
            const std::uint32_t col = packFloatRgba(v0.r, v0.g, v0.b, v0.a);
            writeFragment(static_cast<int>(std::floor(v0.x)), static_cast<int>(std::floor(v0.y)), v0.z, col);
        }
        break;
    }
    }

    ++drawsRasterized_;
    return true;
}

} // namespace pw::gpu
