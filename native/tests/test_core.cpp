#include "core/engine_types.h"
#include "graphics/dynamic_resolution/resolution_scaler.h"
#include "psp_runtime/psp_cpu_ops.h"
#include "psp_runtime/psp_memory_map.h"
#include "psp_runtime/psp_runtime_interface.h"

#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>

namespace {

void testGpuVendorClassification() {
    assert(pw::classifyGpuVendor(0x5143, "") == pw::GpuVendor::QualcommAdreno);
    assert(pw::classifyGpuVendor(0x13B5, "") == pw::GpuVendor::ArmMali);
    assert(pw::classifyGpuVendor(0x1002, "") == pw::GpuVendor::SamsungXclipse);
    assert(pw::classifyGpuVendor(0x1010, "") == pw::GpuVendor::ImaginationPowerVR);
    assert(pw::classifyGpuVendor(0, "Mali-G615 MC6") == pw::GpuVendor::ArmMali);
    assert(pw::classifyGpuVendor(0, "Adreno (TM) 750") == pw::GpuVendor::QualcommAdreno);
    assert(pw::classifyGpuVendor(0, "Samsung Xclipse 940") == pw::GpuVendor::SamsungXclipse);
    assert(pw::classifyGpuVendor(0, "SwiftShader Device") == pw::GpuVendor::GoogleSwiftShader);
    std::cout << "[PASS] testGpuVendorClassification\n";
}

void testResolutionTierCapabilityGating() {
    pw::GpuCapabilities flagship{};
    flagship.vulkanSupported = true;
    flagship.glesSupported = true;
    flagship.glesMajor = 3;
    flagship.maxTextureDimension2D = 16384;
    flagship.estimatedMemoryBudgetMb = 4096;
    flagship.isSoftwareRenderer = false;

    assert(pw::evaluateResolutionTierSupport(pw::ResolutionTier::PspNative, flagship).supported);
    assert(pw::evaluateResolutionTierSupport(pw::ResolutionTier::R1080p, flagship).supported);
    assert(pw::evaluateResolutionTierSupport(pw::ResolutionTier::R4K, flagship).supported);

    pw::GpuCapabilities budget{};
    budget.vulkanSupported = false;
    budget.glesSupported = true;
    budget.glesMajor = 2;
    budget.maxTextureDimension2D = 2048;
    budget.estimatedMemoryBudgetMb = 512;

    assert(pw::evaluateResolutionTierSupport(pw::ResolutionTier::PspNative, budget).supported);
    assert(pw::evaluateResolutionTierSupport(pw::ResolutionTier::R720p, budget).supported);
    assert(!pw::evaluateResolutionTierSupport(pw::ResolutionTier::R1440p, budget).supported);
    assert(!pw::evaluateResolutionTierSupport(pw::ResolutionTier::R4K, budget).supported);

    const auto dims = pw::computeInternalDimensions(pw::ResolutionTier::R1080p, 0.75f, 4096);
    assert(dims.width % 16 == 0);
    assert(dims.height % 16 == 0);
    assert(dims.width == 1440);
    assert(dims.height == 816);

    const float steppedDown = pw::updateDynamicResolutionScale(1.0f, 22.0, 16.66);
    assert(steppedDown < 1.0f);
    const float steppedUp = pw::updateDynamicResolutionScale(0.75f, 10.0, 16.66);
    assert(steppedUp > 0.75f);

    std::cout << "[PASS] testResolutionTierCapabilityGating\n";
}

void testPspMemoryMapTranslation() {
    const auto userBase = pw::translatePspAddress(0x08804000u, true);
    assert(userBase.valid);
    assert(userBase.region == pw::PspMemoryRegion::MainRam);
    assert(userBase.regionOffset == 0x00804000u);
    assert(!userBase.uncached);

    const auto uncachedRam = pw::translatePspAddress(0x49000100u, true);
    assert(uncachedRam.valid);
    assert(uncachedRam.region == pw::PspMemoryRegion::MainRam);
    assert(uncachedRam.regionOffset == 0x01000100u);
    assert(uncachedRam.uncached);

    const auto highRam64 = pw::translatePspAddress(0x0A500000u, true);
    assert(highRam64.valid);
    const auto highRam32 = pw::translatePspAddress(0x0A500000u, false);
    assert(!highRam32.valid);

    const auto vramMirror = pw::translatePspAddress(0x44200040u, true);
    assert(vramMirror.valid);
    assert(vramMirror.region == pw::PspMemoryRegion::Vram);
    assert(vramMirror.regionOffset == 0x40u);
    assert(vramMirror.uncached);

    const auto spad = pw::translatePspAddress(0x00010100u, true);
    assert(spad.valid);
    assert(spad.region == pw::PspMemoryRegion::Scratchpad);
    assert(spad.regionOffset == 0x100u);

    const auto invalid = pw::translatePspAddress(0x0F000000u, true);
    assert(!invalid.valid);
    assert(!pw::translatePspAddress(0x28800000u, true).valid);
    assert(!pw::translatePspAddress(0xC8800000u, true).valid);

    assert(pw::isPspAddressAligned(0x08804010u, 16));
    assert(!pw::isPspAddressAligned(0x08804002u, 4));
    assert(!pw::isPspAddressAligned(0x08804000u, 3));

    std::cout << "[PASS] testPspMemoryMapTranslation\n";
}

void testPspRuntimeFailClosedBoundary() {
    pw::runtime::UnimplementedPspRuntime rt;
    pw::runtime::PspCpuState cpu{};

    uint32_t word = 0;
    int32_t id = 0;
    uint64_t micros = 0;
    assert(rt.readU32(0x08804000u, word) == pw::runtime::PspStatus::kErrUnsupported);
    assert(rt.translateToHostPointer(0x08804000u, 4) == nullptr);
    assert(rt.createThread("main", 0x08804000u, 0x20, 4096, id) == pw::runtime::PspStatus::kErrUnsupported);
    assert(rt.open("disc0:/PSP_GAME/PARAM.SFO", 1, 0, id) == pw::runtime::PspStatus::kErrUnsupported);
    assert(rt.executeInstruction(0x60000000u, cpu, rt) == pw::runtime::PspStatus::kErrUnsupported);
    assert(rt.enqueueDisplayList(0x08810000u, 0, -1, id) == pw::runtime::PspStatus::kErrUnsupported);
    assert(rt.reserveChannel(-1, 256, 0, id) == pw::runtime::PspStatus::kErrUnsupported);
    assert(rt.getSystemTimeMicros(micros) == pw::runtime::PspStatus::kErrUnsupported);
    assert(rt.unsupportedCallCount() == 8);
    assert(rt.lastUnsupportedApi() == "Timing::sceKernelGetSystemTimeWide");

    std::cout << "[PASS] testPspRuntimeFailClosedBoundary\n";
}

void testAllegrexAndVfpuReferenceOps() {
    // Signed Allegrex min / max
    assert(pw::runtime::allegrexMin(0xFFFFFFFFu, 5u) == 0xFFFFFFFFu); // -1 < 5
    assert(pw::runtime::allegrexMax(0xFFFFFFFFu, 5u) == 5u);
    assert(pw::runtime::allegrexBitrev(0x80000001u) == 0x80000001u);
    assert(pw::runtime::allegrexBitrev(0x12345678u) == 0x1E6A2C48u);
    assert(pw::runtime::allegrexWsbh(0x12345678u) == 0x34127856u);
    assert(pw::runtime::allegrexWsbw(0x12345678u) == 0x78563412u);
    assert(pw::runtime::allegrexSeb(0x00000080u) == 0xFFFFFF80u);
    assert(pw::runtime::allegrexSeh(0x00008001u) == 0xFFFF8001u);
    assert(pw::runtime::allegrexRotr(0x12345678u, 4) == 0x81234567u);

    // Deterministic VFPU quad operations
    const auto sum = pw::runtime::vfpuVaddQ({1.0f, -2.0f, 3.5f, 4.0f}, {0.5f, 2.0f, -1.5f, 0.25f});
    assert(std::fabs(sum[0] - 1.5f) < 1e-6f);
    assert(std::fabs(sum[1] - 0.0f) < 1e-6f);
    assert(std::fabs(sum[2] - 2.0f) < 1e-6f);
    assert(std::fabs(sum[3] - 4.25f) < 1e-6f);

    const float dot = pw::runtime::vfpuVdotQ({1.0f, 2.0f, 3.0f, 4.0f}, {2.0f, -1.0f, 0.5f, 1.0f});
    assert(std::fabs(dot - 5.5f) < 1e-6f);

    // Allegrex vi2f / vf2iz scaling
    assert(std::fabs(pw::runtime::vfpuVi2f(256, 8) - 1.0f) < 1e-6f);
    assert(pw::runtime::vfpuVf2iz(1.75f, 2) == 7);
    assert(pw::runtime::vfpuVf2iz(-1.75f, 2) == -7);
    assert(pw::runtime::vfpuVf2iz(1e20f, 4) == std::numeric_limits<int32_t>::max());

    std::cout << "[PASS] testAllegrexAndVfpuReferenceOps\n";
}

void testPspCompatibilityTableHonesty() {
    const auto table = pw::getPspRuntimeCompatibilityTable();
    assert(!table.empty());
    // Phase 6A must never falsely claim ULUS-10509 verification without real game execution
    for (const auto& entry : table) {
        assert(entry.status != pw::ModuleSupportStatus::VerifiedAgainstUlus10509);
    }
    std::cout << "[PASS] testPspCompatibilityTableHonesty\n";
}

} // namespace

int main() {
    testGpuVendorClassification();
    testResolutionTierCapabilityGating();
    testPspMemoryMapTranslation();
    testPspRuntimeFailClosedBoundary();
    testAllegrexAndVfpuReferenceOps();
    testPspCompatibilityTableHonesty();
    std::cout << "All pw_core native C++20 unit tests passed.\n";
    return 0;
}
