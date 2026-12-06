#include "graphics/ge/alpha_test.hpp"
#include "graphics/ge/coarse_shading.hpp"
#include "graphics/ge/frame_interpolation.hpp"
#include "graphics/ge/frame_pacing.hpp"
#include "graphics/ge/ge_state.hpp"
#include "graphics/ge/mmpx.hpp"
#include "graphics/ge/opaque_alpha.hpp"
#include "graphics/ge/texture_decode.hpp"
#include "graphics/ge/triangle_indices.hpp"
#include "psprecomp/guest_memory.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

int g_failures = 0;

void check(bool condition, const char *name) {
    if (!condition) {
        std::cerr << "[FAIL] " << name << "\n";
        ++g_failures;
    }
}

std::uint32_t pack_ge_cmd(std::uint32_t op, std::uint32_t data) {
    return (op << 24u) | (data & 0x00FFFFFFu);
}

void test_ge_display_list_and_vertex_decode() {
    psprecomp::GuestMemory memory;
    const std::uint32_t vaddr = 0x08800000u;
    const std::uint32_t list_addr = 0x08801000u;

    // 3 float-position vertices (VTYPE: position = float (3 << 7), through = 1 << 23)
    const float verts[9] = {
        10.0f, 20.0f, 100.0f,
        50.0f, 20.0f, 100.0f,
        30.0f, 60.0f, 100.0f,
    };
    for (std::size_t i = 0; i < 9; ++i) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &verts[i], sizeof(bits));
        memory.store32(vaddr + static_cast<std::uint32_t>(i * 4u), bits);
    }

    // Build a small PSP GE display list
    const std::uint32_t vtype = (3u << 7u) | (1u << 23u);
    const std::vector<std::uint32_t> commands = {
        pack_ge_cmd(0x10u, 0x00080000u),           // BASE = 0x08000000
        pack_ge_cmd(0x01u, vaddr & 0x00FFFFFFu),   // VADDR
        pack_ge_cmd(0x12u, vtype),                 // VTYPE
        pack_ge_cmd(0x04u, (3u << 16u) | 3u),      // PRIM: Triangles, count=3
        pack_ge_cmd(0x0Eu, 0x0042u),               // SIGNAL 0x42
        pack_ge_cmd(0x0Fu, 0x0001u),               // FINISH 0x1
        pack_ge_cmd(0x0Cu, 0x0000u),               // END
    };
    for (std::size_t i = 0; i < commands.size(); ++i) {
        memory.store32(list_addr + static_cast<std::uint32_t>(i * 4u), commands[i]);
    }

    pw::gpu::GeState ge;
    std::vector<pw::gpu::DrawCall> draws;
    std::vector<std::uint32_t> signals;
    ge.set_draw_sink([&](const pw::gpu::DrawCall &call) { draws.push_back(call); });
    ge.set_signal_sink([&](std::uint32_t sig, std::uint32_t) { signals.push_back(sig); });

    bool finished = false;
    ge.execute(memory, list_addr, 0u, finished);

    check(finished, "GE list executes to END");
    check(draws.size() == 1u, "GE list emits 1 draw call");
    check(draws[0].through, "GE draw preserves through-mode flag");
    check(draws[0].vertices.size() == 3u, "GE draw decodes 3 vertices");
    check(std::fabs(draws[0].vertices[0].position[0] - 10.0f) < 1e-4f, "GE vertex[0].x matches");
    check(std::fabs(draws[0].vertices[2].position[1] - 60.0f) < 1e-4f, "GE vertex[2].y matches");
    check(signals.size() == 2u && signals[0] == 0x0042u && signals[1] == 0x10001u,
          "GE SIGNAL and FINISH callbacks fire with expected codes");
}

void test_texture_decode() {
    psprecomp::GuestMemory memory;
    const std::uint32_t tex_addr = 0x08900000u;
    const std::uint32_t clut_addr = 0x08901000u;

    // 4x4 RGBA5650 red/green pixels (PSP 5650 has R in low 5 bits)
    const std::uint16_t pure_red = 0x001Fu;
    for (std::uint32_t i = 0; i < 16u; ++i) {
        memory.store16(tex_addr + i * 2u, pure_red);
    }
    pw::gpu::TextureState state{};
    state.address = tex_addr;
    state.buffer_width = 4u;
    state.width = 4u;
    state.height = 4u;
    state.format = pw::gpu::TextureFormat::Rgba5650;

    std::vector<std::uint32_t> rgba;
    check(pw::gpu::decode_texture(memory, state, rgba), "RGBA5650 texture decodes");
    check(rgba.size() == 16u && rgba[0] == 0xFF0000FFu, "RGBA5650 pure red expands to 0xFF0000FF");
    check(pw::gpu::opaque_pixels(rgba.data(), rgba.size()), "RGBA5650 decoded image is opaque");

    const std::uint64_t key_a = pw::gpu::texture_key(memory, state);
    memory.store16(tex_addr, 0x07E0u); // pure green
    const std::uint64_t key_b = pw::gpu::texture_key(memory, state);
    check(key_a != key_b, "texture_key detects in-place texel modification");

    // 4x4 CLUT8 texture referencing an RGBA8888 palette
    memory.store32(clut_addr + 4u * 3u, 0x80112233u);
    for (std::uint32_t i = 0; i < 16u; ++i) memory.store8(tex_addr + 0x100u + i, 3u);
    pw::gpu::TextureState clut_tex{};
    clut_tex.address = tex_addr + 0x100u;
    clut_tex.buffer_width = 4u;
    clut_tex.width = 4u;
    clut_tex.height = 4u;
    clut_tex.format = pw::gpu::TextureFormat::Clut8;
    clut_tex.clut_address = clut_addr;
    clut_tex.clut_format = 3u;
    clut_tex.clut_mask = 0xFFu;
    check(pw::gpu::decode_texture(memory, clut_tex, rgba), "CLUT8 texture decodes");
    check(rgba[0] == 0x80112233u, "CLUT8 texel reads RGBA8888 palette entry");

    // 4x4 PSP-layout DXT1 block: 4 index bytes first, then color0/color1 endpoints
    const std::uint32_t dxt_addr = 0x08902000u;
    memory.store32(dxt_addr, 0x00000000u);        // all selector 0 (color0)
    memory.store16(dxt_addr + 4u, 0xF800u);       // color0 = red in RGB565 (R in top 5 bits)
    memory.store16(dxt_addr + 6u, 0x001Fu);       // color1 = blue (color0 > color1 => opaque)
    pw::gpu::TextureState dxt_tex{};
    dxt_tex.address = dxt_addr;
    dxt_tex.width = 4u;
    dxt_tex.height = 4u;
    dxt_tex.format = pw::gpu::TextureFormat::Dxt1;
    check(pw::gpu::decode_texture(memory, dxt_tex, rgba), "PSP-layout DXT1 texture decodes");
    check(rgba[0] == 0xFF0000FFu, "PSP-layout DXT1 endpoint0 decodes red with alpha 255");
}

void test_helpers_mmpx_interpolation_and_pacing() {
    std::vector<std::uint16_t> out_idx;
    check(pw::gpu::triangle_indices(pw::gpu::PrimitiveType::TriangleStrip, 4u, {}, 4u, out_idx),
          "triangle_indices expands TriangleStrip");
    check(out_idx == std::vector<std::uint16_t>({0, 1, 2, 1, 3, 2}), "TriangleStrip winding alternates properly");

    check(!pw::gpu::requires_alpha_test(true, 7u, 0u, 0xFFu), "GEQUAL 0 with full mask needs no alpha test");
    check(pw::gpu::requires_alpha_test(true, 6u, 128u, 0xFFu), "GREATER 128 requires alpha test");
    check(pw::gpu::coarse_effect_draw(false, false, true, false, true, false, 1088u),
          "4x PSP height translucent textured draw qualifies for 2x2 coarse shading");

    const std::uint32_t src[4] = {0xFF000000u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFF000000u};
    std::vector<std::uint32_t> upscaled;
    pw::gpu::ui::mmpx_2x(src, 2u, 2u, upscaled);
    check(upscaled.size() == 16u, "MMPX 2x scales 2x2 image to 4x4");

    pw::gpu::interpolation::Matrix a{}, b{};
    a[0] = a[5] = a[10] = a[15] = 1.0f;
    b = a;
    b[12] = 10.0f;
    const auto mid = pw::gpu::interpolation::blend_affine(a, b, 0.5f);
    check(std::fabs(mid[12] - 5.0f) < 1e-4f, "blend_affine interpolates translation halfway");

    pw::gpu::pacing::PresentClock clock;
    clock.set_presents_per_frame(pw::gpu::pacing::presents_per_frame(60.0));
    clock.flip(0, 2000);
    clock.flip(pw::gpu::pacing::kGameFrameUs, pw::gpu::pacing::kGameFrameUs + 2000);
    check(clock.next_due().has_value(), "PresentClock schedules next present at 60Hz");

    pw::gpu::pacing::RateGovernor gov;
    gov.set_requested(pw::gpu::pacing::requested_rate(pw::gpu::pacing::FrameRate::Fps60, 60.0));
    check(std::fabs(gov.rate() - 60.0) < 1e-3, "RateGovernor starts at requested 60fps");
}

} // namespace

int main() {
    test_ge_display_list_and_vertex_decode();
    test_texture_decode();
    test_helpers_mmpx_interpolation_and_pacing();
    if (g_failures != 0) {
        std::cerr << g_failures << " PSP GE tests failed.\n";
        return 1;
    }
    std::cout << "All PSP GE unit tests passed.\n";
    return 0;
}
