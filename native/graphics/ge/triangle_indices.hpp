// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include "graphics/ge/ge_state.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pw::gpu {

// The vertex of a draw at position `index` of its primitive: through the
// index list when there is one, clamped to the vertices decoded.
inline std::uint16_t primitive_vertex(
    const std::vector<std::uint16_t> &indices, std::size_t vertex_count, std::size_t index) {
    const std::size_t last = vertex_count - 1u;
    const std::size_t mapped = indices.empty() ? index : indices[index];
    return static_cast<std::uint16_t>(std::min(mapped, last));
}

// Fills `out` with the triangle list a triangle, strip or fan primitive
// becomes, as indices into its decoded vertices.
inline bool triangle_indices(PrimitiveType primitive, std::size_t count, const std::vector<std::uint16_t> &indices,
    std::size_t vertex_count, std::vector<std::uint16_t> &out) {
    out.clear();
    if (vertex_count == 0u)
        return primitive == PrimitiveType::Triangles || primitive == PrimitiveType::TriangleStrip ||
            primitive == PrimitiveType::TriangleFan;
    const auto at = [&](std::size_t index) { return primitive_vertex(indices, vertex_count, index); };
    switch (primitive) {
    case PrimitiveType::Triangles:
        out.reserve(count / 3u * 3u);
        for (std::size_t i = 0; i + 2u < count; i += 3u) {
            out.push_back(at(i));
            out.push_back(at(i + 1u));
            out.push_back(at(i + 2u));
        }
        return true;
    case PrimitiveType::TriangleStrip:
        if (count >= 3u) out.reserve((count - 2u) * 3u);
        for (std::size_t i = 0; i + 2u < count; ++i) {
            const bool odd = (i & 1u) != 0u;
            out.push_back(at(i));
            out.push_back(at(odd ? i + 2u : i + 1u));
            out.push_back(at(odd ? i + 1u : i + 2u));
        }
        return true;
    case PrimitiveType::TriangleFan:
        if (count >= 3u) out.reserve((count - 2u) * 3u);
        for (std::size_t i = 1u; i + 1u < count; ++i) {
            out.push_back(at(0));
            out.push_back(at(i));
            out.push_back(at(i + 1u));
        }
        return true;
    default:
        return false;
    }
}

} // namespace pw::gpu
