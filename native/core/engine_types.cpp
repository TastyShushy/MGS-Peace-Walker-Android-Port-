#include "core/engine_types.h"

#include <algorithm>
#include <cctype>

namespace pw {

namespace {
std::string toLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}
} // namespace

GpuVendor classifyGpuVendor(uint32_t pciVendorId, const std::string& rendererName) {
    switch (pciVendorId) {
        case 0x5143:
            return GpuVendor::QualcommAdreno;
        case 0x13B5:
            return GpuVendor::ArmMali;
        case 0x1002:
            return GpuVendor::SamsungXclipse;
        case 0x1010:
            return GpuVendor::ImaginationPowerVR;
        case 0x10DE:
            return GpuVendor::NvidiaTegra;
        case 0x8086:
            return GpuVendor::Intel;
        case 0x1AE0:
            return GpuVendor::GoogleSwiftShader;
        default:
            break;
    }

    const std::string lower = toLowerAscii(rendererName);
    if (lower.find("adreno") != std::string::npos || lower.find("qualcomm") != std::string::npos) {
        return GpuVendor::QualcommAdreno;
    }
    if (lower.find("mali") != std::string::npos || lower.find("immortalis") != std::string::npos) {
        return GpuVendor::ArmMali;
    }
    if (lower.find("xclipse") != std::string::npos || lower.find("amd") != std::string::npos) {
        return GpuVendor::SamsungXclipse;
    }
    if (lower.find("powervr") != std::string::npos || lower.find("imagination") != std::string::npos ||
        lower.find("rogue") != std::string::npos) {
        return GpuVendor::ImaginationPowerVR;
    }
    if (lower.find("tegra") != std::string::npos || lower.find("nvidia") != std::string::npos) {
        return GpuVendor::NvidiaTegra;
    }
    if (lower.find("swiftshader") != std::string::npos || lower.find("llvmpipe") != std::string::npos) {
        return GpuVendor::GoogleSwiftShader;
    }
    if (lower.find("intel") != std::string::npos) {
        return GpuVendor::Intel;
    }
    return GpuVendor::Unknown;
}

const char* gpuVendorToString(GpuVendor vendor) {
    switch (vendor) {
        case GpuVendor::QualcommAdreno:
            return "Qualcomm Adreno";
        case GpuVendor::ArmMali:
            return "ARM Mali / Immortalis";
        case GpuVendor::SamsungXclipse:
            return "Samsung Xclipse (RDNA)";
        case GpuVendor::ImaginationPowerVR:
            return "Imagination PowerVR";
        case GpuVendor::NvidiaTegra:
            return "NVIDIA Tegra";
        case GpuVendor::Intel:
            return "Intel";
        case GpuVendor::GoogleSwiftShader:
            return "Software (SwiftShader)";
        case GpuVendor::Unknown:
        default:
            return "Unknown / Generic GPU";
    }
}

const char* backendTypeToString(GraphicsBackendType type) {
    switch (type) {
        case GraphicsBackendType::Auto:
            return "Auto (Vulkan -> OpenGL ES)";
        case GraphicsBackendType::Vulkan:
            return "Vulkan";
        case GraphicsBackendType::OpenGLES:
            return "OpenGL ES";
        case GraphicsBackendType::None:
        default:
            return "Inactive";
    }
}

const char* resolutionTierToString(ResolutionTier tier) {
    switch (tier) {
        case ResolutionTier::PspNative:
            return "PSP Native (480x272)";
        case ResolutionTier::R480p:
            return "480p (854x480)";
        case ResolutionTier::R720p:
            return "720p (1280x720)";
        case ResolutionTier::R900p:
            return "900p (1600x900)";
        case ResolutionTier::R1080p:
            return "1080p (1920x1080)";
        case ResolutionTier::R1440p:
            return "1440p (2560x1440)";
        case ResolutionTier::R4K:
            return "4K (3840x2160)";
        default:
            return "Unknown";
    }
}

} // namespace pw
