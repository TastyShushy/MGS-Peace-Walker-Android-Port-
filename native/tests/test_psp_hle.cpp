#include "graphics/ge/ge_pipeline_state.hpp"
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/hle/utility_dialog.hpp"

#include "psprecomp/runtime.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

void register_test_nids(psprecomp::NidRegistry &nids) {
    // Minimal subset matching configs/nids.csv for Part 06 HLE modules.
    nids.register_symbol("SysMemUserForUser", 0xF77D77CB, "sceKernelSetCompilerVersion");
    nids.register_symbol("SysMemUserForUser", 0x7591C7DB, "sceKernelSetCompiledSdkVersion");
    nids.register_symbol("SysMemUserForUser", 0x1B4217BC, "sceKernelSetCompiledSdkVersion603_605");
    nids.register_symbol("SysMemUserForUser", 0x13A5ABEF, "sceKernelPrintf");
    nids.register_symbol("sceSuspendForUser", 0x090CCB3F, "sceKernelPowerTick");
    nids.register_symbol("sceSuspendForUser", 0x3E0271D3, "sceKernelVolatileMemLock");
    nids.register_symbol("sceSuspendForUser", 0xA569E425, "sceKernelVolatileMemUnlock");
    nids.register_symbol("sceDmac", 0x617F3FE6, "sceDmacMemcpy");
    nids.register_symbol("UtilsForUser", 0x79D1C3FA, "sceKernelDcacheWritebackAll");
    nids.register_symbol("UtilsForUser", 0xB435DEC5, "sceKernelDcacheWritebackInvalidateAll");
    nids.register_symbol("UtilsForUser", 0xBFA98062, "sceKernelDcacheInvalidateRange");
    nids.register_symbol("UtilsForUser", 0x3EE30821, "sceKernelDcacheWritebackRange");
    nids.register_symbol("UtilsForUser", 0x6AD345D7, "sceKernelSetGPO");
    nids.register_symbol("UtilsForUser", 0x920F104A, "sceKernelIcacheInvalidateAll");
    nids.register_symbol("UtilsForUser", 0xC2DF770E, "sceKernelIcacheInvalidateRange");
    nids.register_symbol("UtilsForUser", 0x27CC57F0, "sceKernelLibcTime");
    nids.register_symbol("UtilsForUser", 0x71EC4271, "sceKernelLibcGettimeofday");
    nids.register_symbol("UtilsForUser", 0x91E4F6A7, "sceKernelLibcClock");
    nids.register_symbol("LoadExecForUser", 0x4AC57943, "sceKernelRegisterExitCallback");
    nids.register_symbol("LoadExecForUser", 0x05572A5F, "sceKernelExitGame");
    nids.register_symbol("StdioForUser", 0x172D316E, "sceKernelStdin");
    nids.register_symbol("StdioForUser", 0xA6BAB2E9, "sceKernelStdout");
    nids.register_symbol("StdioForUser", 0xF78BA90A, "sceKernelStderr");
    nids.register_symbol("scePower", 0x469989AD, "scePowerSetClockFrequency630");
    nids.register_symbol("scePower", 0xA85880D0, "scePowerCheckWlanCoexistenceClock");
    nids.register_symbol("sceRtc", 0xE7C27D1B, "sceRtcGetCurrentClockLocalTime");
    nids.register_symbol("sceImpose", 0x36AA6E91, "sceImposeSetLanguageMode");
    nids.register_symbol("sceOpenPSID", 0xC69BEBCE, "sceOpenPSIDGetOpenPSID");
    nids.register_symbol("sceUtility", 0xA5DA2406, "sceUtilityGetSystemParamInt");
    nids.register_symbol("sceUtility", 0x34B78343, "sceUtilityGetSystemParamString");
    nids.register_symbol("sceUtility", 0x2A2B3DE0, "sceUtilityLoadModule");
    nids.register_symbol("sceUtility", 0xE49BFE92, "sceUtilityUnloadModule");
    nids.register_symbol("sceUtility", 0xF6269B82, "sceUtilityOskInitStart");
    nids.register_symbol("sceUtility", 0x4B85C861, "sceUtilityOskUpdate");
    nids.register_symbol("sceUtility", 0xF3F76017, "sceUtilityOskGetStatus");
    nids.register_symbol("sceUtility", 0x3DFAEBA9, "sceUtilityOskShutdownStart");
    nids.register_symbol("sceUtility", 0x2AD8E239, "sceUtilityMsgDialogInitStart");
    nids.register_symbol("sceUtility", 0x95FC253B, "sceUtilityMsgDialogUpdate");
    nids.register_symbol("sceUtility", 0x9A1C91D7, "sceUtilityMsgDialogGetStatus");
    nids.register_symbol("sceUtility", 0x67AF3428, "sceUtilityMsgDialogShutdownStart");
    nids.register_symbol("sceUtility", 0x4DB1E739, "sceUtilityNetconfInitStart");
    nids.register_symbol("sceUtility", 0x91E70E35, "sceUtilityNetconfUpdate");
    nids.register_symbol("sceUtility", 0x6332AA39, "sceUtilityNetconfGetStatus");
    nids.register_symbol("sceUtility", 0xF88155F6, "sceUtilityNetconfShutdownStart");
    nids.register_symbol("sceWlanDrv", 0xD7763699, "sceWlanGetSwitchState");
    nids.register_symbol("sceWlanDrv", 0x0C622081, "sceWlanGetEtherAddr");
    nids.register_symbol("sceNet", 0x39AF39A6, "sceNetInit");
    nids.register_symbol("sceNet", 0x281928A9, "sceNetTerm");
    nids.register_symbol("sceNet", 0x50647530, "sceNetFreeThreadinfo");
    nids.register_symbol("sceNet", 0x0BF0A3AE, "sceNetGetLocalEtherAddr");
    nids.register_symbol("sceLibFont", 0x67F17ED7, "sceFontNewLib");
    nids.register_symbol("sceLibFont", 0x574B6FBC, "sceFontDoneLib");
    nids.register_symbol("sceLibFont", 0x27F6E642, "sceFontGetNumFontList");
    nids.register_symbol("sceLibFont", 0x099EF33C, "sceFontFindOptimumFont");
    nids.register_symbol("sceLibFont", 0xA834319D, "sceFontOpen");
    nids.register_symbol("sceLibFont", 0x3AEA8CB6, "sceFontClose");
    nids.register_symbol("sceLibFont", 0x0DA7535E, "sceFontGetFontInfo");
    nids.register_symbol("sceLibFont", 0xDCC80C2F, "sceFontGetCharInfo");
    nids.register_symbol("sceLibFont", 0x980F4895, "sceFontGetCharGlyphImage");
    nids.register_symbol("sceAtrac3plus", 0x7A20E7AF, "sceAtracSetDataAndGetID");
    nids.register_symbol("sceAtrac3plus", 0x61EB33F5, "sceAtracReleaseAtracID");
    nids.register_symbol("sceAtrac3plus", 0x6A8C3CD5, "sceAtracDecodeData");
    nids.register_symbol("sceAtrac3plus", 0x9AE849A7, "sceAtracGetRemainFrame");
    nids.register_symbol("sceAtrac3plus", 0xA2BBA8BE, "sceAtracGetSoundSample");
    nids.register_symbol("sceAtrac3plus", 0xA554A158, "sceAtracGetBitrate");
    nids.register_symbol("sceAtrac3plus", 0x868120B5, "sceAtracSetLoopNum");
    nids.register_symbol("sceAtrac3plus", 0xFAA4F89B, "sceAtracGetLoopStatus");
    nids.register_symbol("sceAtrac3plus", 0xE23E3A35, "sceAtracGetNextDecodePosition");
    nids.register_symbol("sceAtrac3plus", 0x5D268707, "sceAtracGetStreamDataInfo");
    nids.register_symbol("sceAtrac3plus", 0x2DD3E298, "sceAtracGetBufferInfoForResetting");
    nids.register_symbol("sceAtrac3plus", 0x644E5607, "sceAtracResetPlayPosition");
}

std::uint32_t invoke_hle(
    psprecomp::Runtime &rt, const char *library, std::uint32_t nid, std::uint32_t a0 = 0u, std::uint32_t a1 = 0u,
    std::uint32_t a2 = 0u, std::uint32_t a3 = 0u, std::uint32_t t0 = 0u) {
    psprecomp::AllegrexContext ctx{};
    ctx.set_gpr(4u, a0);
    ctx.set_gpr(5u, a1);
    ctx.set_gpr(6u, a2);
    ctx.set_gpr(7u, a3);
    ctx.set_gpr(8u, t0);
    ctx.set_gpr(31u, 0x08901234u);
    const bool handled = rt.call_hle(library, nid, ctx);
    assert(handled);
    assert(ctx.pc == 0x08901234u);
    return ctx.gpr[2u];
}

void test_ge_pipeline_state() {
    using namespace pw::gpu;

    // 1. Blend factor resolution and fixed complement folding.
    assert(resolve_fixed_factor(kFactorFixed, 0x00FFFFFFu) == kFactorOne);
    assert(resolve_fixed_factor(kFactorFixed, 0x00000000u) == kFactorZero);
    assert(resolve_fixed_factor(kFactorFixed, 0x00804020u) == kFactorFixed);
    assert(to_blend_factor(kFactorInverseConstant, false) == BlendFactor::OneMinusConstantColor);
    assert(to_blend_op(2u) == BlendOp::ReverseSubtract);
    assert(to_compare_op(5u) == CompareOp::LessOrEqual);

    // 2. Through-mode sprite expansion and UV clamping.
    DrawCall sprite_call{};
    sprite_call.primitive = PrimitiveType::Sprites;
    sprite_call.through = true;
    sprite_call.texture.enabled = true;
    sprite_call.texture.width = 64u;
    sprite_call.texture.height = 64u;
    Vertex v0{};
    v0.position = {10.0f, 20.0f, 100.0f, 1.0f};
    v0.texcoord = {8.0f, 16.0f};
    v0.color = 0xFF112233u;
    Vertex v1{};
    v1.position = {26.0f, 36.0f, 500.0f, 1.0f};
    v1.texcoord = {24.0f, 32.0f};
    v1.color = 0xFFAABBCCu;
    sprite_call.vertices = {v0, v1};
    sprite_call.has_vertex_color = true;

    std::vector<GpuVertex> verts;
    assert(expand_primitive_vertices(sprite_call, verts, true));
    assert(verts.size() == 6u);
    // Flat-shaded from second vertex (color & depth).
    assert(verts[0].color == 0xFFAABBCCu);
    assert(verts[0].z == 500.0f);
    // UV rect inset by half a texel: (8 + 0.5, 16 + 0.5) .. (24 - 0.5, 32 - 0.5).
    assert(std::fabs(verts[0].nx - 8.5f) < 1e-4f);
    assert(std::fabs(verts[0].ny - 16.5f) < 1e-4f);
    assert(std::fabs(verts[0].nz - 23.5f) < 1e-4f);
    assert(std::fabs(verts[0].w - 31.5f) < 1e-4f);

    // 3. Clear-mode PipelineKey and fixed complementary blend PipelineKey.
    DrawCall clear_call{};
    clear_call.clear_mode = true;
    clear_call.clear_flags = 5u; // color + depth
    const PipelineKey clear_key = build_pipeline_key(clear_call);
    assert(!clear_key.blend);
    assert(clear_key.depth_test && clear_key.depth_write && clear_key.depth_function == 1u);
    assert(clear_key.color_mask == kColorMaskRgb);
    assert(!clear_key.alpha_test);

    DrawCall fog_blend{};
    fog_blend.blend.enabled = true;
    fog_blend.blend.source_factor = kFactorFixed;
    fog_blend.blend.destination_factor = kFactorFixed;
    fog_blend.blend.fixed_source = 0x00404040u;
    fog_blend.blend.fixed_destination = 0x00BFBFBFu;
    const PipelineKey fog_key = build_pipeline_key(fog_blend);
    assert(fog_key.source_factor == kFactorFixed);
    assert(fog_key.destination_factor == kFactorInverseConstant);

    // 4. Framebuffer row packing (RGB5650 and RGBA8888).
    std::vector<std::uint32_t> fb(kPspWidth * kPspHeight, 0xFF0000FFu); // pure red RGBA
    std::vector<std::uint8_t> out565(512u * kPspHeight * 2u, 0u);
    store_framebuffer_rows(out565.data(), 512u, 0u, fb.data());
    std::uint16_t first_pixel = 0u;
    std::memcpy(&first_pixel, out565.data(), sizeof(first_pixel));
    assert(first_pixel == 0x001Fu); // 5-bit red = 31
}

void test_dialog_lifecycle() {
    using namespace pw::hle;
    DialogLifecycle dialog;
    assert(!dialog.active());
    assert(dialog.status() == dialog_status::kNone);
    dialog.start();
    assert(dialog.active());
    assert(dialog.poll() == dialog_status::kInit);
    assert(dialog.poll() == dialog_status::kVisible);
    assert(dialog.poll() == dialog_status::kQuit);
    assert(dialog.shutdown());
    assert(dialog.poll() == dialog_status::kFinished);
    assert(dialog.poll() == dialog_status::kNone);
    assert(!dialog.active());
}

void test_hle_utility_font_sync_and_atrac() {
    using namespace pw::hle;

    psprecomp::Runtime rt;
    register_test_nids(rt.nids());
    reset_utility_state();
    reset_atrac_state();
    reset_kernel_hooks();

    HleRegistrar hle(rt);
    register_system_sync(hle);
    register_utility(hle);
    register_font(hle);
    register_atrac(hle, true);

    // 1. Peace Walker USA (ULUS-10509) system parameters.
    const std::uint32_t param_addr = 0x08900100u;
    assert(invoke_hle(rt, "sceUtility", 0xA5DA2406, 8u, param_addr) == 0u); // Language
    assert(rt.memory().load32(param_addr) == 1u);                           // English
    assert(invoke_hle(rt, "sceUtility", 0xA5DA2406, 9u, param_addr) == 0u); // Confirm button
    assert(rt.memory().load32(param_addr) == 1u);                           // Cross (USA)

    const std::uint32_t nick_addr = 0x08900120u;
    assert(invoke_hle(rt, "sceUtility", 0x34B78343, 1u, nick_addr, 32u) == 0u);
    assert(read_cstring(rt.memory(), nick_addr, 32u) == "BigBoss");

    // 2. Offline MIT sceWlanDrv returns switch OFF (0).
    assert(invoke_hle(rt, "sceWlanDrv", 0xD7763699) == 0u);

    // 3. sceUtilityOsk writes default "BigBoss" as UTF-16 into output buffer.
    const std::uint32_t osk_params = 0x08900200u;
    const std::uint32_t osk_field = 0x08900300u;
    const std::uint32_t osk_out = 0x08900400u;
    rt.memory().store32(osk_params + 0x00u, 0x3Cu);
    rt.memory().store32(osk_params + 0x30u, 1u);
    rt.memory().store32(osk_params + 0x34u, osk_field);
    rt.memory().store32(osk_field + 0x24u, 16u);
    rt.memory().store32(osk_field + 0x28u, osk_out);
    assert(invoke_hle(rt, "sceUtility", 0xF6269B82, osk_params) == 0u);
    assert(invoke_hle(rt, "sceUtility", 0xF3F76017) == dialog_status::kInit);
    assert(invoke_hle(rt, "sceUtility", 0xF3F76017) == dialog_status::kVisible);
    assert(invoke_hle(rt, "sceUtility", 0xF3F76017) == dialog_status::kQuit);
    assert(rt.memory().load16(osk_out + 0u) == static_cast<std::uint16_t>('B'));
    assert(rt.memory().load16(osk_out + 12u) == static_cast<std::uint16_t>('s'));
    assert(rt.memory().load16(osk_out + 14u) == 0u);
    assert(invoke_hle(rt, "sceUtility", 0x3DFAEBA9) == 0u);
    assert(invoke_hle(rt, "sceUtility", 0xF3F76017) == dialog_status::kFinished);
    assert(invoke_hle(rt, "sceUtility", 0xF3F76017) == dialog_status::kNone);

    // 4. sceLibFont blits ASCII 'A' in 8-bit format cleanly.
    const std::uint32_t font_lib = invoke_hle(rt, "sceLibFont", 0x67F17ED7, 0u, 0u);
    assert(font_lib != 0u);
    const std::uint32_t font_handle = invoke_hle(rt, "sceLibFont", 0xA834319D, font_lib, 0u, 0u, 0u);
    assert(font_handle != 0u);
    const std::uint32_t glyph_img = 0x08900500u;
    const std::uint32_t glyph_buf = 0x08900600u;
    rt.memory().store32(glyph_img + 0u, 2u);            // kPixelFormat8
    rt.memory().store32(glyph_img + 4u, 0u);            // x = 0.0
    rt.memory().store32(glyph_img + 8u, 13u * 64u);     // y = ascender (13.0)
    rt.memory().store16(glyph_img + 12u, 16u);          // width
    rt.memory().store16(glyph_img + 14u, 16u);          // height
    rt.memory().store16(glyph_img + 16u, 16u);          // bytes per line
    rt.memory().store32(glyph_img + 20u, glyph_buf);
    assert(invoke_hle(rt, "sceLibFont", 0x980F4895, font_handle, static_cast<std::uint32_t>('A'), glyph_img) == 0u);
    std::uint32_t lit_pixels = 0u;
    for (std::uint32_t i = 0; i < 16u * 16u; ++i) {
        if (rt.memory().load8(glyph_buf + i) == 0xFFu) ++lit_pixels;
    }
    assert(lit_pixels > 20u);

    // 5. sceDmacMemcpy & sceRtcGetCurrentClockLocalTime.
    const std::uint32_t dma_src = 0x08900800u;
    const std::uint32_t dma_dst = 0x08900900u;
    write_cstring(rt.memory(), dma_src, "ULUS-10509", 16u);
    assert(invoke_hle(rt, "sceDmac", 0x617F3FE6, dma_dst, dma_src, 11u) == 0u);
    assert(read_cstring(rt.memory(), dma_dst, 16u) == "ULUS-10509");

    const std::uint32_t rtc_addr = 0x08900A00u;
    assert(invoke_hle(rt, "sceRtc", 0xE7C27D1B, rtc_addr) == 0u);
    assert(rt.memory().load16(rtc_addr) >= 2024u);

    // 6. sceAtrac3plus RIFF WAVE header parsing & decoding (silent fallback without FFmpeg).
    const std::uint32_t wav_addr = 0x08901000u;
    std::vector<std::uint8_t> wav;
    auto push_u16 = [&](std::uint16_t v) {
        wav.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        wav.push_back(static_cast<std::uint8_t>(v >> 8u));
    };
    auto push_u32 = [&](std::uint32_t v) {
        wav.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        wav.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        wav.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
        wav.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
    };
    const std::uint32_t block_align = 384u;
    const std::uint32_t data_bytes = block_align * 4u; // 4 ATRAC3 frames = 4096 samples
    const std::uint32_t total_file_size = 12u + 8u + 32u + 8u + 8u + 8u + data_bytes;
    push_u32(0x46464952u); // "RIFF"
    push_u32(total_file_size - 8u);
    push_u32(0x45564157u); // "WAVE"
    // "fmt " chunk (32 bytes: 18 base + 14 ATRAC3 extradata)
    push_u32(0x20746D66u);
    push_u32(32u);
    push_u16(0x0270u);     // ATRAC3
    push_u16(2u);          // stereo
    push_u32(44100u);      // sample rate
    push_u32(16537u);      // avg bytes/sec
    push_u16(static_cast<std::uint16_t>(block_align));
    push_u16(0u);
    push_u16(14u);
    for (int i = 0; i < 14; ++i) wav.push_back(0u);
    // "fact" chunk (8 bytes: total samples, encoder delay)
    push_u32(0x74636166u);
    push_u32(8u);
    push_u32(2048u); // playable samples
    push_u32(1024u); // encoder delay
    // "data" chunk
    push_u32(0x61746164u);
    push_u32(data_bytes);
    wav.resize(wav.size() + data_bytes, 0u);

    rt.memory().copy_in(wav_addr, wav);
    const std::uint32_t atrac_id =
        invoke_hle(rt, "sceAtrac3plus", 0x7A20E7AF, wav_addr, static_cast<std::uint32_t>(wav.size()));
    assert(atrac_id < 6u);

    const std::uint32_t end_sample_addr = 0x08900B00u;
    const std::uint32_t loop_start_addr = 0x08900B04u;
    const std::uint32_t loop_end_addr = 0x08900B08u;
    assert(invoke_hle(rt, "sceAtrac3plus", 0xA2BBA8BE, atrac_id, end_sample_addr, loop_start_addr, loop_end_addr) ==
        0u);
    assert(static_cast<std::int32_t>(rt.memory().load32(end_sample_addr)) == 2047);
    assert(static_cast<std::int32_t>(rt.memory().load32(loop_start_addr)) == -1);

    const std::uint32_t pcm_out = 0x08904000u;
    const std::uint32_t out_count = 0x08900B10u;
    const std::uint32_t out_end = 0x08900B14u;
    const std::uint32_t out_remain = 0x08900B18u;
    assert(invoke_hle(rt, "sceAtrac3plus", 0x6A8C3CD5, atrac_id, pcm_out, out_count, out_end, out_remain) == 0u);
    assert(rt.memory().load32(out_count) > 0u);
    assert(invoke_hle(rt, "sceAtrac3plus", 0x61EB33F5, atrac_id) == 0u);
}

} // namespace

int main() {
    test_ge_pipeline_state();
    test_dialog_lifecycle();
    test_hle_utility_font_sync_and_atrac();
    std::cout << "pw_psp_hle_tests: all assertions passed.\n";
    return 0;
}
