#include "graphics/ge/alpha_test.hpp"
#include "graphics/ge/coarse_shading.hpp"
#include "graphics/ge/frame_interpolation.hpp"
#include "graphics/ge/frame_pacing.hpp"
#include "graphics/ge/ge_software_rasterizer.hpp"
#include "graphics/ge/ge_state.hpp"
#include "graphics/ge/mmpx.hpp"
#include "graphics/ge/opaque_alpha.hpp"
#include "graphics/ge/texture_decode.hpp"
#include "graphics/ge/triangle_indices.hpp"
#include "psp_runtime/hle/hle_common.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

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

void test_ge_software_rasterizer_clearmode() {
    psprecomp::GuestMemory memory;
    pw::gpu::GeSoftwareRasterizer rasterizer;

    pw::gpu::DrawCall clear{};
    clear.primitive = pw::gpu::PrimitiveType::Sprites;
    clear.through = true;
    clear.has_vertex_color = true;
    clear.clear_mode = true;
    clear.clear_flags = 0x05u; // color + depth
    clear.target.color_address = 0x04000000u;
    clear.target.color_stride = 512u;
    clear.target.color_format = 3u; // RGBA8888
    clear.target.depth_address = 0x04100000u;
    clear.target.depth_stride = 512u;
    clear.viewport.scissor_x1 = 0u;
    clear.viewport.scissor_y1 = 0u;
    clear.viewport.scissor_x2 = 479u;
    clear.viewport.scissor_y2 = 271u;

    pw::gpu::Vertex v0{};
    v0.position = {0.0f, 0.0f, 32768.0f, 1.0f};
    v0.color = 0xFF112233u; // R=0x33, G=0x22, B=0x11, A=0xFF
    pw::gpu::Vertex v1{};
    v1.position = {32.0f, 16.0f, 32768.0f, 1.0f};
    v1.color = 0xFF112233u;
    clear.vertices = {v0, v1};

    std::string err;
    check(rasterizer.rasterize(clear, memory, &err), "CLEARMODE sprite rasterizes cleanly");
    check(err.empty(), "CLEARMODE emits no error");
    check(memory.load32(0x04000000u) == 0xFF112233u, "CLEARMODE writes color pixel (0,0) to VRAM");
    check(memory.load32(0x04000000u + (15u * 512u + 31u) * 4u) == 0xFF112233u,
          "CLEARMODE writes color pixel (31,15) to VRAM");
    check(memory.load32(0x04000000u + (16u * 512u + 0u) * 4u) == 0u,
          "CLEARMODE stays within sprite bounds");
    check(memory.load16(0x04100000u + (5u * 512u + 5u) * 2u) == 32768u,
          "CLEARMODE writes 16-bit depth value to Z buffer");
}

void test_ge_software_rasterizer_textured_sprite_and_blend() {
    psprecomp::GuestMemory memory;
    pw::gpu::GeSoftwareRasterizer rasterizer;

    // Pre-fill VRAM background with solid blue (0xFFFF0000 in ABGR)
    const std::uint32_t fb_addr = 0x04000000u;
    for (std::uint32_t y = 0; y < 32u; ++y) {
        for (std::uint32_t x = 0; x < 32u; ++x) {
            memory.store32(fb_addr + (y * 512u + x) * 4u, 0xFFFF0000u);
        }
    }

    // 4x4 RGBA5650 pure red texture (R=31 -> 0xFF0000FF)
    const std::uint32_t tex_addr = 0x08910000u;
    for (std::uint32_t i = 0; i < 16u; ++i) {
        memory.store16(tex_addr + i * 2u, 0x001Fu);
    }

    pw::gpu::DrawCall sprite{};
    sprite.primitive = pw::gpu::PrimitiveType::Sprites;
    sprite.through = true;
    sprite.has_vertex_color = true;
    sprite.target.color_address = fb_addr;
    sprite.target.color_stride = 512u;
    sprite.target.color_format = 3u;
    sprite.viewport.scissor_x1 = 4u;
    sprite.viewport.scissor_y1 = 4u;
    sprite.viewport.scissor_x2 = 11u;
    sprite.viewport.scissor_y2 = 11u;
    sprite.texture.enabled = true;
    sprite.texture.address = tex_addr;
    sprite.texture.buffer_width = 4u;
    sprite.texture.width = 4u;
    sprite.texture.height = 4u;
    sprite.texture.format = pw::gpu::TextureFormat::Rgba5650;
    sprite.texture.function = 0u; // Modulate
    sprite.texture.alpha_from_texture = true;
    sprite.blend.enabled = true;
    sprite.blend.equation = 0u;           // Add
    sprite.blend.source_factor = 2u;      // SrcAlpha
    sprite.blend.destination_factor = 3u; // OneMinusSrcAlpha

    // Modulate pure red texture with white @ ~50% alpha (0x80FFFFFF)
    pw::gpu::Vertex a{};
    a.position = {0.0f, 0.0f, 0.0f, 1.0f};
    a.texcoord = {0.0f, 0.0f};
    a.color = 0x80FFFFFFu;
    pw::gpu::Vertex b{};
    b.position = {16.0f, 16.0f, 0.0f, 1.0f};
    b.texcoord = {4.0f, 4.0f};
    b.color = 0x80FFFFFFu;
    sprite.vertices = {a, b};

    std::string err;
    check(rasterizer.rasterize(sprite, memory, &err), "Textured blended sprite rasterizes");
    const std::uint32_t outside = memory.load32(fb_addr + (2u * 512u + 2u) * 4u);
    const std::uint32_t inside = memory.load32(fb_addr + (6u * 512u + 6u) * 4u);
    const std::uint32_t r = inside & 0xFFu;
    const std::uint32_t blue = (inside >> 16u) & 0xFFu;
    check(outside == 0xFFFF0000u, "Scissor clips pixels outside [4..11]");
    check(r >= 120u && r <= 136u && blue >= 120u && blue <= 136u,
          "Alpha-blended textured red sprite over blue background yields ~50/50 purple");
}

void test_ge_software_rasterizer_3d_triangle_and_depth() {
    psprecomp::GuestMemory memory;
    pw::gpu::GeSoftwareRasterizer rasterizer;

    const std::uint32_t fb_addr = 0x04000000u;
    const std::uint32_t zb_addr = 0x04100000u;
    // Initialize depth buffer to max (65535)
    for (std::uint32_t y = 0; y < 64u; ++y) {
        for (std::uint32_t x = 0; x < 64u; ++x) {
            memory.store16(zb_addr + (y * 512u + x) * 2u, 0xFFFFu);
        }
    }

    const std::array<float, 16> identity = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };

    auto make_tri = [&](float z_ndc, std::uint32_t color) {
        pw::gpu::DrawCall tri{};
        tri.primitive = pw::gpu::PrimitiveType::Triangles;
        tri.through = false;
        tri.has_vertex_color = true;
        tri.world = identity;
        tri.view = identity;
        tri.projection = identity;
        tri.target.color_address = fb_addr;
        tri.target.color_stride = 512u;
        tri.target.color_format = 3u;
        tri.target.depth_address = zb_addr;
        tri.target.depth_stride = 512u;
        tri.viewport.x_scale = 32.0f;
        tri.viewport.y_scale = -32.0f;
        tri.viewport.z_scale = 32767.0f;
        tri.viewport.x_offset = 32.0f;
        tri.viewport.y_offset = 32.0f;
        tri.viewport.z_offset = 32768.0f;
        tri.viewport.scissor_x1 = 0u;
        tri.viewport.scissor_y1 = 0u;
        tri.viewport.scissor_x2 = 63u;
        tri.viewport.scissor_y2 = 63u;
        tri.viewport.offset_x = 0.0f;
        tri.viewport.offset_y = 0.0f;
        tri.depth.test_enabled = true;
        tri.depth.function = 4u; // LESS (GE depth func 4 = LESS)
        tri.depth.write_enabled = true;

        pw::gpu::Vertex v0{}, v1{}, v2{};
        v0.position = {0.0f, 0.5f, z_ndc, 1.0f};
        v1.position = {-0.5f, -0.5f, z_ndc, 1.0f};
        v2.position = {0.5f, -0.5f, z_ndc, 1.0f};
        v0.color = v1.color = v2.color = color;
        tri.vertices = {v0, v1, v2};
        return tri;
    };

    // Draw near green triangle at z_ndc = -0.5
    check(rasterizer.rasterize(make_tri(-0.5f, 0xFF00FF00u), memory),
          "Near 3D triangle rasterizes");
    const std::uint32_t center_addr = fb_addr + (32u * 512u + 32u) * 4u;
    check(memory.load32(center_addr) == 0xFF00FF00u,
          "3D triangle transforms through viewport and writes green pixel at center");

    // Draw farther red triangle at z_ndc = +0.5; depth test (LESS) must reject it
    check(rasterizer.rasterize(make_tri(0.5f, 0xFF0000FFu), memory),
          "Far 3D triangle processes cleanly");
    check(memory.load32(center_addr) == 0xFF00FF00u,
          "Depth buffer rejects farther 3D triangle over closer green pixel");
}

void test_hle_ge_to_vram_and_present_pipeline() {
    pw::hle::reset_media_state();
    psprecomp::Runtime runtime;
    auto &nids = runtime.nids();
    nids.add("sceGe_user", 0xAB49E76Au, "sceGeListEnQueue");
    nids.add("sceGe_user", 0xE0D68148u, "sceGeListUpdateStallAddr");
    nids.add("sceGe_user", 0xB287BD61u, "sceGeDrawSync");
    nids.add("sceDisplay", 0x289D82FEu, "sceDisplaySetFrameBuf");

    pw::hle::HleRegistrar hle(runtime);
    pw::hle::register_media(hle);

    pw::gpu::GeSoftwareRasterizer rasterizer;
    pw::hle::set_ge_draw_hook([&](const pw::gpu::DrawCall &draw, psprecomp::GuestMemory &mem) {
        std::string err;
        if (!rasterizer.rasterize(draw, mem, &err) && !err.empty()) {
            pw::hle::record_ge_error(err);
        }
    });

    std::uint64_t present_callbacks = 0u;
    std::uint32_t observed_pixel = 0u;
    pw::hle::set_frame_present_hook([&](psprecomp::Runtime &rt, const pw::hle::FramePresentInfo &info) {
        ++present_callbacks;
        observed_pixel = rt.memory().load32(info.framebuffer + (10u * info.buffer_width + 10u) * 4u);
    });

    auto invoke = [&](const char *library,
                      std::uint32_t nid,
                      std::uint32_t a0 = 0u,
                      std::uint32_t a1 = 0u,
                      std::uint32_t a2 = 0u,
                      std::uint32_t a3 = 0u) -> std::uint32_t {
        psprecomp::AllegrexContext ctx{};
        ctx.set_gpr(4u, a0);
        ctx.set_gpr(5u, a1);
        ctx.set_gpr(6u, a2);
        ctx.set_gpr(7u, a3);
        ctx.set_gpr(31u, 0x08800004u);
        runtime.invoke_import(library, nid, ctx);
        check(!runtime.stopped(), "HLE syscall does not halt runtime");
        return ctx.gpr[2u];
    };

    // Configure active display framebuffer at VRAM 0x04000000 (stride 512, RGBA8888)
    invoke("sceDisplay", 0x289D82FEu, 0x04000000u, 512u, 3u, 1u);

    // Prepare a 2-vertex through-mode CLEARMODE sprite in guest RAM
    const std::uint32_t vaddr = 0x08802000u;
    // Vertex format: color 8888 (7 << 2), position float (3 << 7), through (1 << 23)
    const std::uint32_t vtype = (7u << 2u) | (3u << 7u) | (1u << 23u);
    auto store_float = [&](std::uint32_t addr, float value) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &value, sizeof(bits));
        runtime.memory().store32(addr, bits);
    };
    // Vertex 0: color + (0, 0, 0)
    runtime.memory().store32(vaddr + 0u, 0xFF00AAFFu);
    store_float(vaddr + 4u, 0.0f);
    store_float(vaddr + 8u, 0.0f);
    store_float(vaddr + 12u, 0.0f);
    // Vertex 1: color + (32, 32, 0)
    runtime.memory().store32(vaddr + 16u, 0xFF00AAFFu);
    store_float(vaddr + 20u, 32.0f);
    store_float(vaddr + 24u, 32.0f);
    store_float(vaddr + 28u, 0.0f);

    const std::uint32_t list_addr = 0x08803000u;
    const std::vector<std::uint32_t> cmds = {
        pack_ge_cmd(0x9Cu, 0x000000u),             // FBP = 0x04000000
        pack_ge_cmd(0x9Du, (0x04u << 16u) | 512u), // FBW = 512, upper=0x04
        pack_ge_cmd(0xD2u, 3u),                    // PSM = RGBA8888
        pack_ge_cmd(0xD4u, 0u),                    // SCISSOR1 (0,0)
        pack_ge_cmd(0xD5u, (271u << 10u) | 479u),  // SCISSOR2 (479,271)
        pack_ge_cmd(0xD3u, (0x01u << 8u) | 1u),    // CLEARMODE: enable + color bit
        pack_ge_cmd(0x10u, 0x00080000u),           // BASE = 0x08000000
        pack_ge_cmd(0x01u, vaddr & 0x00FFFFFFu),   // VADDR
        pack_ge_cmd(0x12u, vtype),                 // VTYPE
        pack_ge_cmd(0x04u, (6u << 16u) | 2u),      // PRIM: Sprites, count=2
        pack_ge_cmd(0xD3u, 0u),                    // CLEARMODE off
        pack_ge_cmd(0x0Fu, 0u),                    // FINISH
        pack_ge_cmd(0x0Cu, 0u),                    // END
    };
    for (std::size_t i = 0; i < cmds.size(); ++i) {
        runtime.memory().store32(list_addr + static_cast<std::uint32_t>(i * 4u), cmds[i]);
    }

    // Enqueue with an uncached stall address halfway through to also verify canonical stall matching
    const std::uint32_t uncached_stall = 0x40000000u | (list_addr + 5u * 4u);
    const std::uint32_t qid = invoke("sceGe_user", 0xAB49E76Au, list_addr, uncached_stall, 0xFFFFFFFFu, 0u);
    check(static_cast<std::int32_t>(qid) > 0, "sceGeListEnQueue returns positive list ID");
    check(rasterizer.drawsRasterized() == 0u, "GE list stalls at uncached stall pointer before PRIM");

    // Release stall address -> executes remaining commands including PRIM + END
    invoke("sceGe_user", 0xE0D68148u, qid, 0u, 0u, 0u);
    // Sync GE -> flushes dirty active framebuffer to FramePresentHook
    invoke("sceGe_user", 0xB287BD61u, 0u, 0u, 0u, 0u);

    const auto metrics = pw::hle::get_ge_runtime_metrics();
    check(metrics.ge_list_executions >= 1u, "HLE records GE display-list execution");
    check(metrics.ge_draw_calls == 1u, "HLE records 1 GE draw call");
    check(rasterizer.drawsRasterized() == 1u && rasterizer.pixelsWritten() == 32u * 32u,
          "GeSoftwareRasterizer writes 32x32 pixels into guest VRAM");
    check(observed_pixel == 0xFF00AAFFu,
          "FramePresentHook observes actual rasterized VRAM pixel after sceGeDrawSync");
    check(present_callbacks >= 2u,
          "FramePresentHook fired for sceDisplaySetFrameBuf and dirty VRAM sync flush");

    pw::hle::set_ge_draw_hook({});
    pw::hle::set_frame_present_hook({});
    pw::hle::reset_media_state();
}

} // namespace

int main() {
    test_ge_display_list_and_vertex_decode();
    test_texture_decode();
    test_helpers_mmpx_interpolation_and_pacing();
    test_ge_software_rasterizer_clearmode();
    test_ge_software_rasterizer_textured_sprite_and_blend();
    test_ge_software_rasterizer_3d_triangle_and_depth();
    test_hle_ge_to_vram_and_present_pipeline();
    if (g_failures != 0) {
        std::cerr << g_failures << " PSP GE tests failed.\n";
        return 1;
    }
    std::cout << "All PSP GE unit tests passed.\n";
    return 0;
}
