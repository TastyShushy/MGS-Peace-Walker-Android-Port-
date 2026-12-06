// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include "graphics/ge/alpha_test.hpp"
#include "graphics/ge/coarse_shading.hpp"
#include "graphics/ge/ge_state.hpp"
#include "graphics/ge/opaque_alpha.hpp"
#include "graphics/ge/triangle_indices.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Pure, platform-independent PSP GE -> Vulkan pipeline state, shader uniform
// block, vertex expansion, UV clamping, and framebuffer writeback translation.
// Compiles cleanly in pw_core without <vulkan/vulkan.h>; enum values match
// Vulkan's VkBlendFactor / VkBlendOp / VkCompareOp / VkColorComponentFlagBits
// 1:1 so the Android Vulkan backend can cast them directly.
namespace pw::gpu {

inline constexpr std::uint32_t kPspWidth = 480u;
inline constexpr std::uint32_t kPspHeight = 272u;

inline constexpr float kPushFog = 1.0f;
inline constexpr float kPushLighting = 2.0f;
inline constexpr float kNoClamp = 1e30f;

// Matches VK_COLOR_COMPONENT_*_BIT values 1:1.
inline constexpr std::uint32_t kColorMaskR = 0x00000001u;
inline constexpr std::uint32_t kColorMaskG = 0x00000002u;
inline constexpr std::uint32_t kColorMaskB = 0x00000004u;
inline constexpr std::uint32_t kColorMaskA = 0x00000008u;
inline constexpr std::uint32_t kColorMaskRgb = kColorMaskR | kColorMaskG | kColorMaskB;
inline constexpr std::uint32_t kColorMaskAll = kColorMaskRgb | kColorMaskA;

// Synthetic GE blend factor values resolved from GU_FIX colour registers.
inline constexpr std::uint32_t kFactorFixed = 10u;
inline constexpr std::uint32_t kFactorOne = 16u;
inline constexpr std::uint32_t kFactorZero = 17u;
inline constexpr std::uint32_t kFactorInverseConstant = 18u;

// Matches VkBlendFactor values 1:1.
enum class BlendFactor : std::uint32_t {
    Zero = 0,
    One = 1,
    SrcColor = 2,
    OneMinusSrcColor = 3,
    DstColor = 4,
    OneMinusDstColor = 5,
    SrcAlpha = 6,
    OneMinusSrcAlpha = 7,
    DstAlpha = 8,
    OneMinusDstAlpha = 9,
    ConstantColor = 10,
    OneMinusConstantColor = 11,
};

// Matches VkBlendOp values 1:1.
enum class BlendOp : std::uint32_t {
    Add = 0,
    Subtract = 1,
    ReverseSubtract = 2,
    Min = 3,
    Max = 4,
};

// Matches VkCompareOp values 1:1.
enum class CompareOp : std::uint32_t {
    Never = 0,
    Less = 1,
    Equal = 2,
    LessOrEqual = 3,
    Greater = 4,
    NotEqual = 5,
    GreaterOrEqual = 6,
    Always = 7,
};

// 128-byte push constant block matching ge.vert and ge.frag.
struct PushConstants {
    std::array<float, 16> transform{};
    std::array<float, 4> viewport{};       // x,y: target size; z: through flag; w: 1 fog + 2 lighting
    std::array<float, 4> texture_params{}; // x: enabled (2 = sharp bilinear), y: func, z: alpha ref, w: alpha func
    std::array<float, 4> uv_transform{1.0f, 1.0f, 0.0f, 0.0f};
    std::array<float, 4> view_z{}; // row of view * world giving view-space z, for fog
};
static_assert(sizeof(PushConstants) == 128u, "PushConstants must fit the guaranteed Vulkan push constant size");

// 40-byte GPU vertex matching ge.vert vertex input locations 0..3.
struct GpuVertex {
    float x{}, y{}, z{}, w{1.0f};
    float u{}, v{};
    std::uint32_t color{};
    float nx{}, ny{}, nz{};
};
static_assert(sizeof(GpuVertex) == 40u, "GpuVertex must remain tightly packed at 40 bytes");

// std140 Environment uniform block (set 1, binding 0) in ge.vert / ge.frag.
struct EnvironmentBlock {
    std::array<float, 4> ambient{};
    std::array<float, 4> fog{};
    std::array<float, 4> fog_color{};
    std::array<std::array<float, 4>, 4> light_position{};
    std::array<std::array<float, 4>, 4> light_direction{};
    std::array<std::array<float, 4>, 4> light_attenuation{};
    std::array<std::array<float, 4>, 4> light_spot{};
    std::array<std::array<float, 4>, 4> light_ambient{};
    std::array<std::array<float, 4>, 4> light_diffuse{};
    std::array<std::array<float, 4>, 4> light_specular{};
};
static_assert(sizeof(EnvironmentBlock) == 496u, "EnvironmentBlock must match the std140 layout in ge.vert");

// std140 Object uniform block (set 1, binding 1) in ge.vert.
struct ObjectBlock {
    std::array<float, 16> world{};
    std::array<float, 4> flags{};             // x: 1, y: has vertex colour, w: material update mask
    std::array<float, 4> emissive{};          // rgb; w: specular power
    std::array<float, 4> material_ambient{};  // rgba
    std::array<float, 4> material_diffuse{};  // rgb; w: separate specular mode
    std::array<float, 4> material_specular{}; // rgb; w: reverse normals
};
static_assert(sizeof(ObjectBlock) == 144u, "ObjectBlock must match the std140 layout in ge.vert");

// std140 Raw uniform block (set 1, binding 2) for GPU vertex decode in ge.vert.
inline constexpr std::uint32_t kRawNoField = 0xFFu;
inline constexpr std::size_t kRawHeaderBytes = 32u;
inline constexpr std::size_t kRawBoneBytes = 64u;
struct RawBlock {
    std::array<std::uint32_t, 4> format{}; // stride, vertex type, packed field offsets, position offset
    std::array<std::uint32_t, 4> extra{};  // default colour (0xAABBGGRR), check slot
    std::array<float, 8u * 16u> bones{};   // four vec4 rows per bone
};
static_assert(sizeof(RawBlock) == 544u, "RawBlock must match the std140 layout in ge.vert");

// Graphics pipeline state key derived from a GE DrawCall.
struct PipelineKey {
    bool blend{};
    std::uint32_t source_factor{};
    std::uint32_t destination_factor{};
    std::uint32_t equation{};
    bool depth_test{};
    bool depth_write{};
    std::uint32_t depth_function{};
    bool cull{};
    bool cull_clockwise{};
    std::uint32_t color_mask{kColorMaskAll};
    bool alpha_test{true};
    bool raw{};
    bool coarse{};

    auto operator<=>(const PipelineKey &) const = default;
};

struct PipelineKeyOptions {
    bool raw{false};
    bool coarse_effects{false};
    bool rendered_texture{false};
    std::uint32_t target_height{kPspHeight};
    bool track_opaque{true};
    bool vertices_opaque{false};
    bool texture_opaque{false};
    bool force_alpha_test{false};
    bool disable_cull{false};
    bool disable_depth{false};
};

// Unpacks a GE colour register (0x00BBGGRR) to 0..1 RGBA floats.
[[nodiscard]] std::array<float, 4> unpack_color(std::uint32_t color, float alpha = 1.0f) noexcept;

// Multiplies two column-major 4x4 matrices (a * b).
[[nodiscard]] std::array<float, 16> multiply_mat4(
    const std::array<float, 16> &a, const std::array<float, 16> &b) noexcept;

// Resolves GU_FIX against its colour register: white -> ONE, black -> ZERO.
[[nodiscard]] std::uint32_t resolve_fixed_factor(std::uint32_t factor, std::uint32_t color) noexcept;
[[nodiscard]] BlendFactor to_blend_factor(std::uint32_t factor, bool source) noexcept;
[[nodiscard]] BlendOp to_blend_op(std::uint32_t equation) noexcept;
[[nodiscard]] CompareOp to_compare_op(std::uint32_t function) noexcept;

// Encodes the through-mode UV clamp rectangle into a GpuVertex's unused normal & w fields.
void set_uv_rect(GpuVertex &vertex, float u_min, float v_min, float u_max, float v_max) noexcept;

// Clamps a 6-vertex axis-aligned through-mode tile to the texel range sampled
// at 480x272 so upscaled bilinear filtering cannot bleed neighbouring atlas texels.
void clamp_through_quad(
    std::vector<GpuVertex> &vertices, std::size_t first, float texture_width, float texture_height) noexcept;

// Converts a decoded GE Vertex into a GpuVertex (applying material_color when
// unlit without per-vertex colours).
[[nodiscard]] GpuVertex to_gpu_vertex(
    const Vertex &vertex, bool use_material_color, std::uint32_t material_color) noexcept;

// Expands a GE DrawCall (Triangles, TriangleStrip, TriangleFan, Sprites) into
// triangle-list GpuVertex entries in `out`. Applies through-mode UV clamping
// when `clamp_sprites` is true. Returns false for unsupported primitives (points/lines).
bool expand_primitive_vertices(const DrawCall &call, std::vector<GpuVertex> &out, bool clamp_sprites = true);

// Populates the std140 uniform blocks and push constants from a GE DrawCall.
[[nodiscard]] EnvironmentBlock build_environment_block(const DrawCall &call) noexcept;
[[nodiscard]] ObjectBlock build_object_block(const DrawCall &call) noexcept;
[[nodiscard]] std::size_t build_raw_block(const DrawCall &call, bool use_material_color, RawBlock &out) noexcept;
[[nodiscard]] PushConstants build_push_constants(
    const DrawCall &call, const std::array<float, 16> &view_world, bool lit, bool fogged,
    bool sharp_bilinear = false) noexcept;

// Builds the PipelineKey for a GE DrawCall, applying clear-mode overrides,
// fixed-blend folding, opaque alpha-test/blend elimination, and coarse-shading tagging.
[[nodiscard]] PipelineKey build_pipeline_key(const DrawCall &call, const PipelineKeyOptions &options = {}) noexcept;

// Packs 480x272 RGBA8888 host pixels (red in low byte) into guest framebuffer
// rows of `stride` pixels in GE format (0: 5650, 1: 5551, 2: 4444, 3: 8888).
void store_framebuffer_rows(
    std::uint8_t *out, std::uint32_t stride, std::uint32_t format, const std::uint32_t *pixels) noexcept;

} // namespace pw::gpu
