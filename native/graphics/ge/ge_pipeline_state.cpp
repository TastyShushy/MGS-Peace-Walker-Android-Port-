// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#include "graphics/ge/ge_pipeline_state.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

namespace pw::gpu {

std::array<float, 4> unpack_color(std::uint32_t color, float alpha) noexcept {
    return {
        static_cast<float>(color & 0xFFu) / 255.0f,
        static_cast<float>((color >> 8u) & 0xFFu) / 255.0f,
        static_cast<float>((color >> 16u) & 0xFFu) / 255.0f,
        alpha,
    };
}

std::array<float, 16> multiply_mat4(const std::array<float, 16> &a, const std::array<float, 16> &b) noexcept {
    std::array<float, 16> result{};
    for (std::uint32_t column = 0; column < 4u; ++column) {
        for (std::uint32_t row = 0; row < 4u; ++row) {
            float sum = 0.0f;
            for (std::uint32_t k = 0; k < 4u; ++k) sum += a[k * 4u + row] * b[column * 4u + k];
            result[column * 4u + row] = sum;
        }
    }
    return result;
}

std::uint32_t resolve_fixed_factor(std::uint32_t factor, std::uint32_t color) noexcept {
    if (factor != kFactorFixed) return factor;
    const std::uint32_t rgb = color & 0x00FFFFFFu;
    if (rgb == 0x00FFFFFFu) return kFactorOne;
    if (rgb == 0u) return kFactorZero;
    return kFactorFixed;
}

BlendFactor to_blend_factor(std::uint32_t factor, bool source) noexcept {
    switch (factor) {
    case 0u:
        return source ? BlendFactor::DstColor : BlendFactor::SrcColor;
    case 1u:
        return source ? BlendFactor::OneMinusDstColor : BlendFactor::OneMinusSrcColor;
    case 2u:
        return BlendFactor::SrcAlpha;
    case 3u:
        return BlendFactor::OneMinusSrcAlpha;
    case 4u:
        return BlendFactor::DstAlpha;
    case 5u:
        return BlendFactor::OneMinusDstAlpha;
    case 6u:
        return BlendFactor::SrcAlpha; // doubled variants
    case 7u:
        return BlendFactor::OneMinusSrcAlpha;
    case 8u:
        return BlendFactor::DstAlpha;
    case 9u:
        return BlendFactor::OneMinusDstAlpha;
    case kFactorFixed:
        return BlendFactor::ConstantColor;
    case kFactorOne:
        return BlendFactor::One;
    case kFactorZero:
        return BlendFactor::Zero;
    case kFactorInverseConstant:
        return BlendFactor::OneMinusConstantColor;
    default:
        return source ? BlendFactor::One : BlendFactor::Zero;
    }
}

BlendOp to_blend_op(std::uint32_t equation) noexcept {
    switch (equation) {
    case 1u:
        return BlendOp::Subtract;
    case 2u:
        return BlendOp::ReverseSubtract;
    case 3u:
        return BlendOp::Min;
    case 4u:
        return BlendOp::Max;
    default:
        return BlendOp::Add;
    }
}

CompareOp to_compare_op(std::uint32_t function) noexcept {
    switch (function) {
    case 0u:
        return CompareOp::Never;
    case 1u:
        return CompareOp::Always;
    case 2u:
        return CompareOp::Equal;
    case 3u:
        return CompareOp::NotEqual;
    case 4u:
        return CompareOp::Less;
    case 5u:
        return CompareOp::LessOrEqual;
    case 6u:
        return CompareOp::Greater;
    default:
        return CompareOp::GreaterOrEqual;
    }
}

void set_uv_rect(GpuVertex &vertex, float u_min, float v_min, float u_max, float v_max) noexcept {
    vertex.nx = u_min;
    vertex.ny = v_min;
    vertex.nz = u_max;
    vertex.w = v_max;
}

void clamp_through_quad(
    std::vector<GpuVertex> &vertices, std::size_t first, float texture_width, float texture_height) noexcept {
    if (first + 6u > vertices.size()) return;
    float x0 = vertices[first].x;
    float x1 = x0;
    float y0 = vertices[first].y;
    float y1 = y0;
    for (std::size_t i = first; i < first + 6u; ++i) {
        x0 = std::min(x0, vertices[i].x);
        x1 = std::max(x1, vertices[i].x);
        y0 = std::min(y0, vertices[i].y);
        y1 = std::max(y1, vertices[i].y);
    }
    if (x1 - x0 < 1.0f || y1 - y0 < 1.0f) return;

    float u_at_x0 = 0.0f;
    float u_at_x1 = 0.0f;
    float v_at_y0 = 0.0f;
    float v_at_y1 = 0.0f;
    bool seen[4]{};
    for (std::size_t i = first; i < first + 6u; ++i) {
        const GpuVertex &vertex = vertices[i];
        const bool left = vertex.x == x0;
        const bool top = vertex.y == y0;
        if (!left && vertex.x != x1) return;
        if (!top && vertex.y != y1) return;
        float &u = left ? u_at_x0 : u_at_x1;
        float &v = top ? v_at_y0 : v_at_y1;
        bool &u_seen = seen[left ? 0 : 1];
        bool &v_seen = seen[top ? 2 : 3];
        if (u_seen && u != vertex.u) return;
        if (v_seen && v != vertex.v) return;
        u = vertex.u;
        v = vertex.v;
        u_seen = true;
        v_seen = true;
    }

    const float u_min = std::min(u_at_x0, u_at_x1);
    const float u_max = std::max(u_at_x0, u_at_x1);
    const float v_min = std::min(v_at_y0, v_at_y1);
    const float v_max = std::max(v_at_y0, v_at_y1);
    if (u_min < 0.0f || v_min < 0.0f || u_max > texture_width || v_max > texture_height) return;

    const float inset_u = 0.5f * (u_max - u_min) / (x1 - x0);
    const float inset_v = 0.5f * (v_max - v_min) / (y1 - y0);
    for (std::size_t i = first; i < first + 6u; ++i)
        set_uv_rect(vertices[i], u_min + inset_u, v_min + inset_v, u_max - inset_u, v_max - inset_v);
}

GpuVertex to_gpu_vertex(const Vertex &vertex, bool use_material_color, std::uint32_t material_color) noexcept {
    GpuVertex out{};
    out.x = vertex.position[0];
    out.y = vertex.position[1];
    out.z = vertex.position[2];
    out.w = vertex.position[3];
    out.u = vertex.texcoord[0];
    out.v = vertex.texcoord[1];
    out.color = use_material_color ? material_color : vertex.color;
    out.nx = vertex.normal[0];
    out.ny = vertex.normal[1];
    out.nz = vertex.normal[2];
    return out;
}

bool expand_primitive_vertices(const DrawCall &call, std::vector<GpuVertex> &out, bool clamp_sprites) {
    out.clear();
    if (call.vertices.empty()) return false;
    const std::size_t count = call.indices.empty() ? call.vertices.size() : call.indices.size();
    const bool lit = call.lighting_enabled && !call.through && !call.clear_mode;
    const bool use_material_color = !lit && !call.has_vertex_color && !call.clear_mode;

    const auto vertex_at = [&](std::size_t i) -> const Vertex & {
        const std::size_t index = call.indices.empty() ? i : call.indices[i];
        return call.vertices[std::min(index, call.vertices.size() - 1u)];
    };
    const auto push_vertex = [&](const Vertex &vertex) {
        out.push_back(to_gpu_vertex(vertex, use_material_color, call.material_color));
    };

    switch (call.primitive) {
    case PrimitiveType::Triangles:
        for (std::size_t i = 0; i + 2u < count; i += 3u) {
            push_vertex(vertex_at(i));
            push_vertex(vertex_at(i + 1u));
            push_vertex(vertex_at(i + 2u));
        }
        break;
    case PrimitiveType::TriangleStrip:
        for (std::size_t i = 0; i + 2u < count; ++i) {
            if ((i & 1u) == 0u) {
                push_vertex(vertex_at(i));
                push_vertex(vertex_at(i + 1u));
                push_vertex(vertex_at(i + 2u));
            } else {
                push_vertex(vertex_at(i + 1u));
                push_vertex(vertex_at(i));
                push_vertex(vertex_at(i + 2u));
            }
        }
        break;
    case PrimitiveType::TriangleFan:
        for (std::size_t i = 1u; i + 1u < count; ++i) {
            push_vertex(vertex_at(0u));
            push_vertex(vertex_at(i));
            push_vertex(vertex_at(i + 1u));
        }
        break;
    case PrimitiveType::Sprites:
        for (std::size_t i = 0; i + 1u < count; i += 2u) {
            Vertex a = vertex_at(i);
            const Vertex &b = vertex_at(i + 1u);
            // The GE flat-shades sprites from the second vertex: its depth and
            // colour cover the whole rectangle (sceGuClear relies on this).
            a.position[2] = b.position[2];
            a.color = b.color;
            a.normal = b.normal;
            Vertex top_right = b;
            top_right.position[1] = a.position[1];
            top_right.texcoord[1] = a.texcoord[1];
            Vertex bottom_left = a;
            bottom_left.position[1] = b.position[1];
            bottom_left.texcoord[1] = b.texcoord[1];
            push_vertex(a);
            push_vertex(top_right);
            push_vertex(b);
            push_vertex(a);
            push_vertex(b);
            push_vertex(bottom_left);
        }
        break;
    default:
        return false;
    }

    if (out.empty()) return false;

    if (call.through) {
        for (GpuVertex &vertex : out) set_uv_rect(vertex, -kNoClamp, -kNoClamp, kNoClamp, kNoClamp);
        const bool quads = call.primitive == PrimitiveType::Sprites ||
            ((call.primitive == PrimitiveType::TriangleStrip || call.primitive == PrimitiveType::TriangleFan) &&
                count == 4u);
        if (clamp_sprites && call.texture.enabled && !call.clear_mode && quads) {
            for (std::size_t first = 0; first + 6u <= out.size(); first += 6u) {
                clamp_through_quad(out, first, static_cast<float>(call.texture.width),
                    static_cast<float>(call.texture.height));
            }
        }
    }
    return true;
}

EnvironmentBlock build_environment_block(const DrawCall &call) noexcept {
    const LightingState &state = call.lighting;
    EnvironmentBlock environment{};
    environment.ambient = unpack_color(state.ambient_color, static_cast<float>(state.ambient_alpha) / 255.0f);
    environment.fog = {call.fog.end, call.fog.scale, 0.0f, 0.0f};
    environment.fog_color = unpack_color(call.fog.color);
    for (std::size_t i = 0; i < state.lights.size(); ++i) {
        const LightState &light = state.lights[i];
        environment.light_position[i] = {
            light.position[0], light.position[1], light.position[2], light.enabled ? 1.0f : 0.0f};
        environment.light_direction[i] = {
            light.direction[0], light.direction[1], light.direction[2], static_cast<float>(light.type)};
        environment.light_attenuation[i] = {
            light.attenuation[0], light.attenuation[1], light.attenuation[2], static_cast<float>(light.kind)};
        environment.light_spot[i] = {light.spot_exponent, light.spot_cutoff, 0.0f, 0.0f};
        environment.light_ambient[i] = unpack_color(light.ambient);
        environment.light_diffuse[i] = unpack_color(light.diffuse);
        environment.light_specular[i] = unpack_color(light.specular);
    }
    return environment;
}

ObjectBlock build_object_block(const DrawCall &call) noexcept {
    const LightingState &state = call.lighting;
    ObjectBlock object{};
    object.world = call.world;
    object.flags = {1.0f, call.has_vertex_color ? 1.0f : 0.0f, 0.0f, static_cast<float>(state.material_update)};
    object.emissive = unpack_color(state.material_emissive, state.specular_power);
    object.material_ambient =
        unpack_color(call.material_color, static_cast<float>(call.material_color >> 24u) / 255.0f);
    object.material_diffuse = unpack_color(state.material_diffuse, static_cast<float>(state.mode));
    object.material_specular = unpack_color(state.material_specular, state.reverse_normals ? 1.0f : 0.0f);
    return object;
}

std::size_t build_raw_block(const DrawCall &call, bool use_material_color, RawBlock &out) noexcept {
    const VertexFormat format = vertex_format(call.vertex_type);
    const auto field = [](std::uint32_t offset) { return offset == kNoVertexField ? kRawNoField : offset; };
    out = RawBlock{};
    out.format = {
        call.raw_stride,
        call.vertex_type,
        field(format.weight_offset) | (field(format.texcoord_offset) << 8u) | (field(format.color_offset) << 16u) |
            (field(format.normal_offset) << 24u),
        format.position_offset,
    };
    out.extra = {use_material_color ? call.material_color : 0xFFFFFFFFu, 0u, 0u, 0u};
    std::size_t bytes = kRawHeaderBytes;
    if (((call.vertex_type >> 9u) & 3u) != 0u && call.bone_matrices != nullptr) {
        const std::uint32_t bones = std::min<std::uint32_t>(((call.vertex_type >> 14u) & 7u) + 1u, 8u);
        for (std::uint32_t bone = 0; bone < bones; ++bone) {
            for (std::uint32_t row = 0; row < 4u; ++row) {
                for (std::uint32_t axis = 0; axis < 3u; ++axis) {
                    out.bones[bone * 16u + row * 4u + axis] = call.bone_matrices[bone * 12u + row * 3u + axis];
                }
            }
        }
        bytes += static_cast<std::size_t>(bones) * kRawBoneBytes;
    }
    return bytes;
}

PushConstants build_push_constants(
    const DrawCall &call, const std::array<float, 16> &view_world, bool lit, bool fogged,
    bool sharp_bilinear) noexcept {
    PushConstants push{};
    push.transform = multiply_mat4(call.projection, view_world);
    push.viewport = {
        static_cast<float>(kPspWidth),
        static_cast<float>(kPspHeight),
        call.through ? 1.0f : 0.0f,
        (fogged ? kPushFog : 0.0f) + (lit ? kPushLighting : 0.0f),
    };
    push.view_z = {view_world[2], view_world[6], view_world[10], view_world[14]};
    if (call.clear_mode) {
        push.texture_params = {0.0f, 0.0f, 0.0f, 0.0f};
    } else {
        const float tex_mode = call.texture.enabled ? (sharp_bilinear && call.through ? 2.0f : 1.0f) : 0.0f;
        push.texture_params = {
            tex_mode,
            static_cast<float>(call.texture.function),
            static_cast<float>(call.alpha_test.enabled ? call.alpha_test.reference : 0u),
            static_cast<float>(call.alpha_test.enabled ? call.alpha_test.function : 0u),
        };
    }
    push.uv_transform = call.through && call.texture.width != 0u && call.texture.height != 0u
        ? std::array<float, 4>{1.0f / static_cast<float>(call.texture.width),
              1.0f / static_cast<float>(call.texture.height), 0.0f, 0.0f}
        : std::array<float, 4>{
              call.texture.scale_u, call.texture.scale_v, call.texture.offset_u, call.texture.offset_v};
    return push;
}

PipelineKey build_pipeline_key(const DrawCall &call, const PipelineKeyOptions &options) noexcept {
    PipelineKey key{};
    if (call.clear_mode) {
        key.blend = false;
        key.depth_test = true;
        key.depth_function = 1u; // GE always
        key.depth_write = (call.clear_flags & 4u) != 0u;
        key.cull = false;
        key.color_mask = ((call.clear_flags & 1u) != 0u ? kColorMaskRgb : 0u) |
            ((call.clear_flags & 2u) != 0u ? kColorMaskA : 0u);
    } else {
        key.blend = call.blend.enabled;
        key.source_factor = resolve_fixed_factor(call.blend.source_factor, call.blend.fixed_source);
        key.destination_factor = resolve_fixed_factor(call.blend.destination_factor, call.blend.fixed_destination);
        if (key.source_factor == kFactorFixed && key.destination_factor == kFactorFixed &&
            ((call.blend.fixed_source + call.blend.fixed_destination) & 0x00FFFFFFu) == 0x00FFFFFFu) {
            key.destination_factor = kFactorInverseConstant;
        }
        key.equation = call.blend.equation;
        key.depth_test = call.depth.test_enabled && !call.through;
        key.depth_write = call.depth.write_enabled;
        key.depth_function = call.depth.function;
        key.cull = call.culling_enabled && !call.through && call.primitive != PrimitiveType::Sprites;
        key.cull_clockwise = call.cull_clockwise;
    }

    key.alpha_test = options.force_alpha_test ||
        (!call.clear_mode &&
            requires_alpha_test(
                call.alpha_test.enabled, call.alpha_test.function, call.alpha_test.reference, call.alpha_test.mask));
    key.raw = options.raw;

    if (options.disable_cull) key.cull = false;
    if (options.disable_depth && !call.clear_mode) key.depth_test = false;

    const bool lit = call.lighting_enabled && !call.through && !call.clear_mode;
    const bool vertex_opaque = opaque_vertex_alpha(lit, options.vertices_opaque, call.has_vertex_color,
        call.lighting.material_update, call.lighting.ambient_alpha, call.material_color);
    if (options.track_opaque && !call.clear_mode &&
        opaque_fragment_alpha(call.texture.enabled, call.texture.function, vertex_opaque, options.texture_opaque)) {
        if (redundant_opaque_blend(key.blend, key.source_factor, key.destination_factor, key.equation)) {
            key.blend = false;
        }
        if (!options.force_alpha_test &&
            opaque_alpha_test_passes(
                call.alpha_test.enabled, call.alpha_test.function, call.alpha_test.reference, call.alpha_test.mask)) {
            key.alpha_test = false;
        }
    }

    key.coarse = options.coarse_effects &&
        coarse_effect_draw(call.through, call.clear_mode, key.blend, key.depth_write, call.texture.enabled,
            options.rendered_texture, options.target_height);
    return key;
}

void store_framebuffer_rows(
    std::uint8_t *out, std::uint32_t stride, std::uint32_t format, const std::uint32_t *pixels) noexcept {
    if (out == nullptr || pixels == nullptr || stride < kPspWidth) return;
    const std::size_t bytes_per_pixel = format == 3u ? 4u : 2u;
    std::array<std::uint16_t, kPspWidth> packed{};
    for (std::uint32_t y = 0; y < kPspHeight; ++y) {
        const std::uint32_t *row = pixels + static_cast<std::size_t>(y) * kPspWidth;
        std::uint8_t *line = out + static_cast<std::size_t>(y) * stride * bytes_per_pixel;
        if (format == 3u) {
            std::memcpy(line, row, static_cast<std::size_t>(kPspWidth) * 4u);
            continue;
        }
        if (format == 0u) {
            for (std::uint32_t x = 0; x < kPspWidth; ++x) {
                const std::uint32_t pixel = row[x];
                packed[x] = static_cast<std::uint16_t>(((pixel & 0xFFu) >> 3u) |
                    ((((pixel >> 8u) & 0xFFu) >> 2u) << 5u) | ((((pixel >> 16u) & 0xFFu) >> 3u) << 11u));
            }
        } else if (format == 1u) {
            for (std::uint32_t x = 0; x < kPspWidth; ++x) {
                const std::uint32_t pixel = row[x];
                packed[x] = static_cast<std::uint16_t>(((pixel & 0xFFu) >> 3u) |
                    ((((pixel >> 8u) & 0xFFu) >> 3u) << 5u) | ((((pixel >> 16u) & 0xFFu) >> 3u) << 10u) |
                    ((pixel >> 31u) << 15u));
            }
        } else {
            for (std::uint32_t x = 0; x < kPspWidth; ++x) {
                const std::uint32_t pixel = row[x];
                packed[x] = static_cast<std::uint16_t>(((pixel & 0xFFu) >> 4u) |
                    ((((pixel >> 8u) & 0xFFu) >> 4u) << 4u) | ((((pixel >> 16u) & 0xFFu) >> 4u) << 8u) |
                    ((pixel >> 28u) << 12u));
            }
        }
        static_assert(std::endian::native == std::endian::little);
        std::memcpy(line, packed.data(), static_cast<std::size_t>(kPspWidth) * 2u);
    }
}

} // namespace pw::gpu
