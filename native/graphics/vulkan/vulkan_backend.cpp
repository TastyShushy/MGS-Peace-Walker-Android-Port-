#include "graphics/vulkan/vulkan_backend.h"

#include <android/log.h>
#include <android/native_window.h>
#include <dlfcn.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>
#include <sstream>

#define PW_LOG_TAG "PW_Vulkan"
#define PW_LOGI(...) __android_log_print(ANDROID_LOG_INFO, PW_LOG_TAG, __VA_ARGS__)
#define PW_LOGW(...) __android_log_print(ANDROID_LOG_WARN, PW_LOG_TAG, __VA_ARGS__)
#define PW_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, PW_LOG_TAG, __VA_ARGS__)

namespace pw {

namespace {
template <typename T>
T loadInstanceProc(PFN_vkGetInstanceProcAddr loader, VkInstance instance, const char* name) {
    return reinterpret_cast<T>(loader(instance, name));
}

template <typename T>
T loadDeviceProc(PFN_vkGetDeviceProcAddr loader, VkDevice device, const char* name) {
    return reinterpret_cast<T>(loader(device, name));
}

std::string getSystemPropertyLower(const char* name) {
    char buf[PROP_VALUE_MAX] = {};
    const int len = __system_property_get(name, buf);
    if (len <= 0) {
        return {};
    }
    std::string value(buf, static_cast<size_t>(len));
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

bool hasDrmRenderNode() {
    static constexpr const char* kNodes[] = {
        "/dev/dri/renderD128",
        "/dev/dri/renderD129",
        "/dev/dri/renderD130",
        "/dev/dri/renderD131"
    };
    for (const char* path : kNodes) {
        if (access(path, F_OK) == 0) {
            return true;
        }
    }
    return false;
}

bool isEmulatorMissingDrmRenderNode(std::string& outReason) {
    const std::string kernelQemu = getSystemPropertyLower("ro.kernel.qemu");
    const std::string bootQemu = getSystemPropertyLower("ro.boot.qemu");
    const std::string hw = getSystemPropertyLower("ro.hardware");
    const std::string vkHw = getSystemPropertyLower("ro.hardware.vulkan");

    const bool isEmulatorEnv =
        (kernelQemu == "1") ||
        (bootQemu == "1") ||
        (hw.find("ranchu") != std::string::npos) ||
        (hw.find("goldfish") != std::string::npos) ||
        (hw.find("cutf") != std::string::npos) ||
        (hw.find("vsoc") != std::string::npos) ||
        (vkHw.find("ranchu") != std::string::npos) ||
        (vkHw.find("goldfish") != std::string::npos) ||
        (vkHw.find("gfxstream") != std::string::npos) ||
        (vkHw.find("virtio") != std::string::npos);

    if (isEmulatorEnv && !hasDrmRenderNode()) {
        outReason = "Emulator DRM render node (/dev/dri/renderD128) unavailable; skipping Vulkan ICD in favor of OpenGL ES";
        return true;
    }
    return false;
}

// Keep libvulkan.so loaded for process lifetime on Android; calling dlclose() on
// Android's Vulkan loader / vendor ICDs can corrupt driver state or re-trigger ICD probes.
PFN_vkGetInstanceProcAddr acquireProcessVulkanProcAddr(std::string& outError) {
    static std::mutex sMutex;
    static void* sLib = nullptr;
    static PFN_vkGetInstanceProcAddr sProc = nullptr;
    static bool sAttempted = false;

    std::lock_guard<std::mutex> lock(sMutex);
    if (sAttempted) {
        if (!sProc) {
            outError = "libvulkan.so unavailable on device";
        }
        return sProc;
    }
    sAttempted = true;

    sLib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!sLib) {
        sLib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    }
    if (!sLib) {
        outError = "libvulkan.so not present on device";
        return nullptr;
    }

    sProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(sLib, "vkGetInstanceProcAddr"));
    if (!sProc) {
        outError = "vkGetInstanceProcAddr symbol missing in libvulkan.so";
        return nullptr;
    }
    return sProc;
}
} // namespace

VulkanBackend::VulkanBackend() = default;

VulkanBackend::~VulkanBackend() {
    shutdown();
}

bool VulkanBackend::loadVulkanLibrary() {
    if (vkGetInstanceProcAddr_ != nullptr && vkCreateInstance_ != nullptr) {
        return true;
    }

    std::string guardReason;
    if (isEmulatorMissingDrmRenderNode(guardReason)) {
        lastError_ = guardReason;
        return false;
    }

    vkGetInstanceProcAddr_ = acquireProcessVulkanProcAddr(lastError_);
    if (!vkGetInstanceProcAddr_) {
        return false;
    }

    vkCreateInstance_ = loadInstanceProc<PFN_vkCreateInstance>(
        vkGetInstanceProcAddr_, VK_NULL_HANDLE, "vkCreateInstance"
    );
    vkEnumerateInstanceVersion_ = loadInstanceProc<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr_, VK_NULL_HANDLE, "vkEnumerateInstanceVersion"
    );

    if (!vkCreateInstance_) {
        lastError_ = "vkCreateInstance unavailable";
        return false;
    }
    return true;
}

bool VulkanBackend::createInstance(bool enableSurfaceExtensions) {
    if (instance_ != VK_NULL_HANDLE) {
        return true;
    }

    uint32_t targetApiVersion = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion_) {
        uint32_t loaderVersion = VK_API_VERSION_1_0;
        if (vkEnumerateInstanceVersion_(&loaderVersion) == VK_SUCCESS) {
            if (VK_VERSION_MAJOR(loaderVersion) >= 1 && VK_VERSION_MINOR(loaderVersion) >= 1) {
                targetApiVersion = VK_API_VERSION_1_1;
            }
        }
    }

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "PeaceWalkerAndroid";
    appInfo.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    appInfo.pEngineName = "PW_Native_Foundation";
    appInfo.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    appInfo.apiVersion = targetApiVersion;

    const char* extensions[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_ANDROID_SURFACE_EXTENSION_NAME
    };

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    if (enableSurfaceExtensions) {
        createInfo.enabledExtensionCount = 2;
        createInfo.ppEnabledExtensionNames = extensions;
    } else {
        createInfo.enabledExtensionCount = 0;
        createInfo.ppEnabledExtensionNames = nullptr;
    }

    VkResult res = vkCreateInstance_(&createInfo, nullptr, &instance_);
    if (res != VK_SUCCESS) {
        // Retry with Vulkan 1.0 if 1.1 creation was rejected
        appInfo.apiVersion = VK_API_VERSION_1_0;
        res = vkCreateInstance_(&createInfo, nullptr, &instance_);
    }
    if (res != VK_SUCCESS) {
        lastError_ = "vkCreateInstance failed with VkResult=" + std::to_string(static_cast<int>(res));
        return false;
    }

    vkDestroyInstance_ = loadInstanceProc<PFN_vkDestroyInstance>(vkGetInstanceProcAddr_, instance_, "vkDestroyInstance");
    vkEnumeratePhysicalDevices_ = loadInstanceProc<PFN_vkEnumeratePhysicalDevices>(vkGetInstanceProcAddr_, instance_, "vkEnumeratePhysicalDevices");
    vkGetPhysicalDeviceProperties_ = loadInstanceProc<PFN_vkGetPhysicalDeviceProperties>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceProperties");
    vkGetPhysicalDeviceFeatures_ = loadInstanceProc<PFN_vkGetPhysicalDeviceFeatures>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceFeatures");
    vkGetPhysicalDeviceMemoryProperties_ = loadInstanceProc<PFN_vkGetPhysicalDeviceMemoryProperties>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceMemoryProperties");
    vkGetPhysicalDeviceFormatProperties_ = loadInstanceProc<PFN_vkGetPhysicalDeviceFormatProperties>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceFormatProperties");
    vkGetPhysicalDeviceQueueFamilyProperties_ = loadInstanceProc<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceQueueFamilyProperties");
    vkEnumerateDeviceExtensionProperties_ = loadInstanceProc<PFN_vkEnumerateDeviceExtensionProperties>(vkGetInstanceProcAddr_, instance_, "vkEnumerateDeviceExtensionProperties");
    vkCreateDevice_ = loadInstanceProc<PFN_vkCreateDevice>(vkGetInstanceProcAddr_, instance_, "vkCreateDevice");
    vkGetDeviceProcAddr_ = loadInstanceProc<PFN_vkGetDeviceProcAddr>(vkGetInstanceProcAddr_, instance_, "vkGetDeviceProcAddr");

    if (enableSurfaceExtensions) {
        vkCreateAndroidSurfaceKHR_ = loadInstanceProc<PFN_vkCreateAndroidSurfaceKHR>(vkGetInstanceProcAddr_, instance_, "vkCreateAndroidSurfaceKHR");
        vkDestroySurfaceKHR_ = loadInstanceProc<PFN_vkDestroySurfaceKHR>(vkGetInstanceProcAddr_, instance_, "vkDestroySurfaceKHR");
        vkGetPhysicalDeviceSurfaceSupportKHR_ = loadInstanceProc<PFN_vkGetPhysicalDeviceSurfaceSupportKHR>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceSurfaceSupportKHR");
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR_ = loadInstanceProc<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        vkGetPhysicalDeviceSurfaceFormatsKHR_ = loadInstanceProc<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceSurfaceFormatsKHR");
        vkGetPhysicalDeviceSurfacePresentModesKHR_ = loadInstanceProc<PFN_vkGetPhysicalDeviceSurfacePresentModesKHR>(vkGetInstanceProcAddr_, instance_, "vkGetPhysicalDeviceSurfacePresentModesKHR");
    }

    if (!vkEnumeratePhysicalDevices_ || !vkGetPhysicalDeviceProperties_ || !vkCreateDevice_ ||
        !vkGetDeviceProcAddr_ || (enableSurfaceExtensions && !vkCreateAndroidSurfaceKHR_)) {
        lastError_ = "Required Vulkan instance functions missing";
        return false;
    }

    return true;
}

void VulkanBackend::populateCapabilities(VkPhysicalDevice physDevice, GpuCapabilities& outCaps) {
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties_(physDevice, &props);

    VkPhysicalDeviceFeatures features{};
    if (vkGetPhysicalDeviceFeatures_) {
        vkGetPhysicalDeviceFeatures_(physDevice, &features);
    }

    outCaps.vulkanSupported = true;
    outCaps.vendorId = props.vendorID;
    outCaps.deviceId = props.deviceID;
    outCaps.deviceName = props.deviceName;
    outCaps.vendor = classifyGpuVendor(props.vendorID, props.deviceName);
    outCaps.isSoftwareRenderer =
        (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) ||
        (outCaps.vendor == GpuVendor::GoogleSwiftShader);

    outCaps.vulkanApiMajor = VK_VERSION_MAJOR(props.apiVersion);
    outCaps.vulkanApiMinor = VK_VERSION_MINOR(props.apiVersion);
    outCaps.vulkanApiPatch = VK_VERSION_PATCH(props.apiVersion);

    std::ostringstream drv;
    drv << "driverVersion=0x" << std::hex << props.driverVersion << std::dec;
    outCaps.driverInfo = drv.str();

    outCaps.maxTextureDimension2D = props.limits.maxImageDimension2D;
    outCaps.supportsAnisotropy = (features.samplerAnisotropy == VK_TRUE);
    outCaps.supportsAstc = (features.textureCompressionASTC_LDR == VK_TRUE);
    outCaps.supportsEtc2 = (features.textureCompressionETC2 == VK_TRUE);

    if (vkGetPhysicalDeviceMemoryProperties_) {
        VkPhysicalDeviceMemoryProperties memProps{};
        vkGetPhysicalDeviceMemoryProperties_(physDevice, &memProps);
        uint64_t deviceLocalBytes = 0;
        for (uint32_t i = 0; i < memProps.memoryHeapCount; ++i) {
            if ((memProps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
                deviceLocalBytes += memProps.memoryHeaps[i].size;
            }
        }
        outCaps.estimatedMemoryBudgetMb = deviceLocalBytes / (1024ULL * 1024ULL);
    }

    outCaps.vulkanExtensions.clear();
    if (vkEnumerateDeviceExtensionProperties_) {
        uint32_t extCount = 0;
        if (vkEnumerateDeviceExtensionProperties_(physDevice, nullptr, &extCount, nullptr) == VK_SUCCESS && extCount > 0) {
            std::vector<VkExtensionProperties> exts(extCount);
            if (vkEnumerateDeviceExtensionProperties_(physDevice, nullptr, &extCount, exts.data()) == VK_SUCCESS) {
                const uint32_t cap = std::min<uint32_t>(extCount, 48);
                outCaps.vulkanExtensions.reserve(cap);
                for (uint32_t i = 0; i < cap; ++i) {
                    outCaps.vulkanExtensions.emplace_back(exts[i].extensionName);
                }
            }
        }
    }
}

bool VulkanBackend::pickPhysicalDevice(bool requireSurfaceSupport) {
    uint32_t deviceCount = 0;
    if (vkEnumeratePhysicalDevices_(instance_, &deviceCount, nullptr) != VK_SUCCESS || deviceCount == 0) {
        lastError_ = "No Vulkan physical devices enumerated";
        return false;
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    if (vkEnumeratePhysicalDevices_(instance_, &deviceCount, devices.data()) != VK_SUCCESS) {
        lastError_ = "Failed to enumerate Vulkan physical devices";
        return false;
    }

    VkPhysicalDevice bestDevice = VK_NULL_HANDLE;
    uint32_t bestQueueFamily = 0;
    int bestScore = -1;

    for (VkPhysicalDevice dev : devices) {
        uint32_t qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties_(dev, &qCount, nullptr);
        if (qCount == 0) continue;
        std::vector<VkQueueFamilyProperties> qProps(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties_(dev, &qCount, qProps.data());

        int chosenFamily = -1;
        for (uint32_t i = 0; i < qCount; ++i) {
            if ((qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) continue;
            if (requireSurfaceSupport && surface_ != VK_NULL_HANDLE && vkGetPhysicalDeviceSurfaceSupportKHR_) {
                VkBool32 presentSupport = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR_(dev, i, surface_, &presentSupport);
                if (!presentSupport) continue;
            }
            chosenFamily = static_cast<int>(i);
            break;
        }
        if (chosenFamily < 0) continue;

        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties_(dev, &props);
        int score = 10;
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 100;
        else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 80;
        else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) score = 40;
        else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) score = 15;

        if (score > bestScore) {
            bestScore = score;
            bestDevice = dev;
            bestQueueFamily = static_cast<uint32_t>(chosenFamily);
        }
    }

    if (bestDevice == VK_NULL_HANDLE) {
        lastError_ = "No Vulkan device with graphics + present queue found";
        return false;
    }

    physicalDevice_ = bestDevice;
    graphicsQueueFamily_ = bestQueueFamily;
    return true;
}

bool VulkanBackend::probeCapabilities(GpuCapabilities& outCaps) {
    if (!loadVulkanLibrary()) {
        outCaps.vulkanSupported = false;
        return false;
    }

    const bool hadInstance = (instance_ != VK_NULL_HANDLE);
    if (!hadInstance && !createInstance(/*enableSurfaceExtensions=*/false)) {
        outCaps.vulkanSupported = false;
        return false;
    }

    if (!pickPhysicalDevice(false)) {
        outCaps.vulkanSupported = false;
        if (!hadInstance && instance_ != VK_NULL_HANDLE && vkDestroyInstance_) {
            vkDestroyInstance_(instance_, nullptr);
            instance_ = VK_NULL_HANDLE;
        }
        return false;
    }

    populateCapabilities(physicalDevice_, outCaps);
    capabilities_ = outCaps;

    if (!hadInstance && instance_ != VK_NULL_HANDLE && vkDestroyInstance_) {
        vkDestroyInstance_(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
        physicalDevice_ = VK_NULL_HANDLE;
    }
    return true;
}

void VulkanBackend::loadDeviceFunctions() {
    vkDestroyDevice_ = loadDeviceProc<PFN_vkDestroyDevice>(vkGetDeviceProcAddr_, device_, "vkDestroyDevice");
    vkGetDeviceQueue_ = loadDeviceProc<PFN_vkGetDeviceQueue>(vkGetDeviceProcAddr_, device_, "vkGetDeviceQueue");
    vkDeviceWaitIdle_ = loadDeviceProc<PFN_vkDeviceWaitIdle>(vkGetDeviceProcAddr_, device_, "vkDeviceWaitIdle");
    vkCreateSwapchainKHR_ = loadDeviceProc<PFN_vkCreateSwapchainKHR>(vkGetDeviceProcAddr_, device_, "vkCreateSwapchainKHR");
    vkDestroySwapchainKHR_ = loadDeviceProc<PFN_vkDestroySwapchainKHR>(vkGetDeviceProcAddr_, device_, "vkDestroySwapchainKHR");
    vkGetSwapchainImagesKHR_ = loadDeviceProc<PFN_vkGetSwapchainImagesKHR>(vkGetDeviceProcAddr_, device_, "vkGetSwapchainImagesKHR");
    vkAcquireNextImageKHR_ = loadDeviceProc<PFN_vkAcquireNextImageKHR>(vkGetDeviceProcAddr_, device_, "vkAcquireNextImageKHR");
    vkQueuePresentKHR_ = loadDeviceProc<PFN_vkQueuePresentKHR>(vkGetDeviceProcAddr_, device_, "vkQueuePresentKHR");
    vkCreateImageView_ = loadDeviceProc<PFN_vkCreateImageView>(vkGetDeviceProcAddr_, device_, "vkCreateImageView");
    vkDestroyImageView_ = loadDeviceProc<PFN_vkDestroyImageView>(vkGetDeviceProcAddr_, device_, "vkDestroyImageView");
    vkCreateRenderPass_ = loadDeviceProc<PFN_vkCreateRenderPass>(vkGetDeviceProcAddr_, device_, "vkCreateRenderPass");
    vkDestroyRenderPass_ = loadDeviceProc<PFN_vkDestroyRenderPass>(vkGetDeviceProcAddr_, device_, "vkDestroyRenderPass");
    vkCreateFramebuffer_ = loadDeviceProc<PFN_vkCreateFramebuffer>(vkGetDeviceProcAddr_, device_, "vkCreateFramebuffer");
    vkDestroyFramebuffer_ = loadDeviceProc<PFN_vkDestroyFramebuffer>(vkGetDeviceProcAddr_, device_, "vkDestroyFramebuffer");
    vkCreateCommandPool_ = loadDeviceProc<PFN_vkCreateCommandPool>(vkGetDeviceProcAddr_, device_, "vkCreateCommandPool");
    vkDestroyCommandPool_ = loadDeviceProc<PFN_vkDestroyCommandPool>(vkGetDeviceProcAddr_, device_, "vkDestroyCommandPool");
    vkAllocateCommandBuffers_ = loadDeviceProc<PFN_vkAllocateCommandBuffers>(vkGetDeviceProcAddr_, device_, "vkAllocateCommandBuffers");
    vkFreeCommandBuffers_ = loadDeviceProc<PFN_vkFreeCommandBuffers>(vkGetDeviceProcAddr_, device_, "vkFreeCommandBuffers");
    vkResetCommandBuffer_ = loadDeviceProc<PFN_vkResetCommandBuffer>(vkGetDeviceProcAddr_, device_, "vkResetCommandBuffer");
    vkBeginCommandBuffer_ = loadDeviceProc<PFN_vkBeginCommandBuffer>(vkGetDeviceProcAddr_, device_, "vkBeginCommandBuffer");
    vkEndCommandBuffer_ = loadDeviceProc<PFN_vkEndCommandBuffer>(vkGetDeviceProcAddr_, device_, "vkEndCommandBuffer");
    vkCmdBeginRenderPass_ = loadDeviceProc<PFN_vkCmdBeginRenderPass>(vkGetDeviceProcAddr_, device_, "vkCmdBeginRenderPass");
    vkCmdClearAttachments_ = loadDeviceProc<PFN_vkCmdClearAttachments>(vkGetDeviceProcAddr_, device_, "vkCmdClearAttachments");
    vkCmdEndRenderPass_ = loadDeviceProc<PFN_vkCmdEndRenderPass>(vkGetDeviceProcAddr_, device_, "vkCmdEndRenderPass");
    vkCreateSemaphore_ = loadDeviceProc<PFN_vkCreateSemaphore>(vkGetDeviceProcAddr_, device_, "vkCreateSemaphore");
    vkDestroySemaphore_ = loadDeviceProc<PFN_vkDestroySemaphore>(vkGetDeviceProcAddr_, device_, "vkDestroySemaphore");
    vkCreateFence_ = loadDeviceProc<PFN_vkCreateFence>(vkGetDeviceProcAddr_, device_, "vkCreateFence");
    vkDestroyFence_ = loadDeviceProc<PFN_vkDestroyFence>(vkGetDeviceProcAddr_, device_, "vkDestroyFence");
    vkWaitForFences_ = loadDeviceProc<PFN_vkWaitForFences>(vkGetDeviceProcAddr_, device_, "vkWaitForFences");
    vkResetFences_ = loadDeviceProc<PFN_vkResetFences>(vkGetDeviceProcAddr_, device_, "vkResetFences");
    vkQueueSubmit_ = loadDeviceProc<PFN_vkQueueSubmit>(vkGetDeviceProcAddr_, device_, "vkQueueSubmit");

    vkCreateBuffer_ = loadDeviceProc<PFN_vkCreateBuffer>(vkGetDeviceProcAddr_, device_, "vkCreateBuffer");
    vkDestroyBuffer_ = loadDeviceProc<PFN_vkDestroyBuffer>(vkGetDeviceProcAddr_, device_, "vkDestroyBuffer");
    vkGetBufferMemoryRequirements_ = loadDeviceProc<PFN_vkGetBufferMemoryRequirements>(vkGetDeviceProcAddr_, device_, "vkGetBufferMemoryRequirements");
    vkAllocateMemory_ = loadDeviceProc<PFN_vkAllocateMemory>(vkGetDeviceProcAddr_, device_, "vkAllocateMemory");
    vkFreeMemory_ = loadDeviceProc<PFN_vkFreeMemory>(vkGetDeviceProcAddr_, device_, "vkFreeMemory");
    vkBindBufferMemory_ = loadDeviceProc<PFN_vkBindBufferMemory>(vkGetDeviceProcAddr_, device_, "vkBindBufferMemory");
    vkMapMemory_ = loadDeviceProc<PFN_vkMapMemory>(vkGetDeviceProcAddr_, device_, "vkMapMemory");
    vkUnmapMemory_ = loadDeviceProc<PFN_vkUnmapMemory>(vkGetDeviceProcAddr_, device_, "vkUnmapMemory");
    vkCreateImage_ = loadDeviceProc<PFN_vkCreateImage>(vkGetDeviceProcAddr_, device_, "vkCreateImage");
    vkDestroyImage_ = loadDeviceProc<PFN_vkDestroyImage>(vkGetDeviceProcAddr_, device_, "vkDestroyImage");
    vkGetImageMemoryRequirements_ = loadDeviceProc<PFN_vkGetImageMemoryRequirements>(vkGetDeviceProcAddr_, device_, "vkGetImageMemoryRequirements");
    vkBindImageMemory_ = loadDeviceProc<PFN_vkBindImageMemory>(vkGetDeviceProcAddr_, device_, "vkBindImageMemory");
    vkCmdPipelineBarrier_ = loadDeviceProc<PFN_vkCmdPipelineBarrier>(vkGetDeviceProcAddr_, device_, "vkCmdPipelineBarrier");
    vkCmdCopyBufferToImage_ = loadDeviceProc<PFN_vkCmdCopyBufferToImage>(vkGetDeviceProcAddr_, device_, "vkCmdCopyBufferToImage");
    vkCmdBlitImage_ = loadDeviceProc<PFN_vkCmdBlitImage>(vkGetDeviceProcAddr_, device_, "vkCmdBlitImage");
    vkCmdClearColorImage_ = loadDeviceProc<PFN_vkCmdClearColorImage>(vkGetDeviceProcAddr_, device_, "vkCmdClearColorImage");
}

bool VulkanBackend::createLogicalDevice() {
    float queuePriority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{};
    queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueInfo.queueFamilyIndex = graphicsQueueFamily_;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &queuePriority;

    const char* deviceExtensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};

    VkDeviceCreateInfo devInfo{};
    devInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    devInfo.queueCreateInfoCount = 1;
    devInfo.pQueueCreateInfos = &queueInfo;
    devInfo.enabledExtensionCount = 1;
    devInfo.ppEnabledExtensionNames = deviceExtensions;

    VkResult res = vkCreateDevice_(physicalDevice_, &devInfo, nullptr, &device_);
    if (res != VK_SUCCESS) {
        lastError_ = "vkCreateDevice failed with VkResult=" + std::to_string(static_cast<int>(res));
        return false;
    }

    loadDeviceFunctions();
    if (!vkGetDeviceQueue_ || !vkCreateSwapchainKHR_ || !vkCreateRenderPass_ ||
        !vkCmdClearAttachments_ || !vkQueueSubmit_ || !vkQueuePresentKHR_) {
        lastError_ = "Required Vulkan device functions could not be resolved";
        return false;
    }

    vkGetDeviceQueue_(device_, graphicsQueueFamily_, 0, &graphicsQueue_);
    return true;
}

bool VulkanBackend::createSwapchainAndTargets(int32_t width, int32_t height) {
    VkSurfaceCapabilitiesKHR surfCaps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR_(physicalDevice_, surface_, &surfCaps) != VK_SUCCESS) {
        lastError_ = "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed";
        return false;
    }

    uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR_(physicalDevice_, surface_, &fmtCount, nullptr);
    if (fmtCount == 0) {
        lastError_ = "No Vulkan surface formats available";
        return false;
    }
    std::vector<VkSurfaceFormatKHR> formats(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR_(physicalDevice_, surface_, &fmtCount, formats.data());

    VkSurfaceFormatKHR chosenFormat = formats[0];
    for (const auto& f : formats) {
        if (f.format == VK_FORMAT_R8G8B8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosenFormat = f;
            break;
        }
    }
    swapchainFormat_ = chosenFormat.format;

    if (surfCaps.currentExtent.width != UINT32_MAX && surfCaps.currentExtent.width > 0) {
        swapchainExtent_ = surfCaps.currentExtent;
    } else {
        swapchainExtent_.width = std::clamp(
            static_cast<uint32_t>(std::max(width, 1)),
            surfCaps.minImageExtent.width,
            surfCaps.maxImageExtent.width
        );
        swapchainExtent_.height = std::clamp(
            static_cast<uint32_t>(std::max(height, 1)),
            surfCaps.minImageExtent.height,
            surfCaps.maxImageExtent.height
        );
    }

    uint32_t imageCount = surfCaps.minImageCount + 1;
    if (surfCaps.maxImageCount > 0 && imageCount > surfCaps.maxImageCount) {
        imageCount = surfCaps.maxImageCount;
    }

    VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if ((surfCaps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0) {
        if (surfCaps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) {
            compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
        }
    }

    VkSwapchainCreateInfoKHR scInfo{};
    scInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    scInfo.surface = surface_;
    scInfo.minImageCount = imageCount;
    scInfo.imageFormat = chosenFormat.format;
    scInfo.imageColorSpace = chosenFormat.colorSpace;
    scInfo.imageExtent = swapchainExtent_;
    scInfo.imageArrayLayers = 1;
    swapchainSupportsTransferDst_ = (surfCaps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0;
    supportsLinearBlit_ = true;
    if (vkGetPhysicalDeviceFormatProperties_ && physicalDevice_ != VK_NULL_HANDLE) {
        VkFormatProperties srcProps{};
        VkFormatProperties dstProps{};
        vkGetPhysicalDeviceFormatProperties_(physicalDevice_, VK_FORMAT_R8G8B8A8_UNORM, &srcProps);
        vkGetPhysicalDeviceFormatProperties_(physicalDevice_, swapchainFormat_, &dstProps);
        const bool srcBlitOk = (srcProps.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) != 0;
        const bool dstBlitOk = (dstProps.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0;
        if (!srcBlitOk || !dstBlitOk) {
            swapchainSupportsTransferDst_ = false;
            lastError_ = "Vulkan format does not support optimal-tiling blit to swapchain";
        }
        supportsLinearBlit_ = (srcProps.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
    }
    scInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        (swapchainSupportsTransferDst_ ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : 0u);
    scInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    scInfo.preTransform = (surfCaps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
        ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
        : surfCaps.currentTransform;
    scInfo.compositeAlpha = compositeAlpha;
    scInfo.presentMode = VK_PRESENT_MODE_FIFO_KHR; // Guaranteed universal VSync present mode
    scInfo.clipped = VK_TRUE;
    scInfo.oldSwapchain = VK_NULL_HANDLE;

    VkResult res = vkCreateSwapchainKHR_(device_, &scInfo, nullptr, &swapchain_);
    if (res != VK_SUCCESS) {
        lastError_ = "vkCreateSwapchainKHR failed with VkResult=" + std::to_string(static_cast<int>(res));
        return false;
    }

    uint32_t actualImgCount = 0;
    vkGetSwapchainImagesKHR_(device_, swapchain_, &actualImgCount, nullptr);
    swapchainImages_.resize(actualImgCount);
    vkGetSwapchainImagesKHR_(device_, swapchain_, &actualImgCount, swapchainImages_.data());

    // Render pass
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = swapchainFormat_;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference colorRef{};
    colorRef.attachment = 0;
    colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;

    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo rpInfo{};
    rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpInfo.attachmentCount = 1;
    rpInfo.pAttachments = &colorAttachment;
    rpInfo.subpassCount = 1;
    rpInfo.pSubpasses = &subpass;
    rpInfo.dependencyCount = 1;
    rpInfo.pDependencies = &dep;

    if (vkCreateRenderPass_(device_, &rpInfo, nullptr, &renderPass_) != VK_SUCCESS) {
        lastError_ = "vkCreateRenderPass failed";
        return false;
    }

    swapchainImageViews_.resize(actualImgCount, VK_NULL_HANDLE);
    framebuffers_.resize(actualImgCount, VK_NULL_HANDLE);

    for (uint32_t i = 0; i < actualImgCount; ++i) {
        VkImageViewCreateInfo ivInfo{};
        ivInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivInfo.image = swapchainImages_[i];
        ivInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivInfo.format = swapchainFormat_;
        ivInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivInfo.subresourceRange.baseMipLevel = 0;
        ivInfo.subresourceRange.levelCount = 1;
        ivInfo.subresourceRange.baseArrayLayer = 0;
        ivInfo.subresourceRange.layerCount = 1;

        if (vkCreateImageView_(device_, &ivInfo, nullptr, &swapchainImageViews_[i]) != VK_SUCCESS) {
            lastError_ = "vkCreateImageView failed";
            return false;
        }

        VkFramebufferCreateInfo fbInfo{};
        fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbInfo.renderPass = renderPass_;
        fbInfo.attachmentCount = 1;
        fbInfo.pAttachments = &swapchainImageViews_[i];
        fbInfo.width = swapchainExtent_.width;
        fbInfo.height = swapchainExtent_.height;
        fbInfo.layers = 1;

        if (vkCreateFramebuffer_(device_, &fbInfo, nullptr, &framebuffers_[i]) != VK_SUCCESS) {
            lastError_ = "vkCreateFramebuffer failed";
            return false;
        }
    }

    commandBuffers_.resize(actualImgCount, VK_NULL_HANDLE);
    VkCommandBufferAllocateInfo cbAlloc{};
    cbAlloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbAlloc.commandPool = commandPool_;
    cbAlloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbAlloc.commandBufferCount = actualImgCount;

    if (vkAllocateCommandBuffers_(device_, &cbAlloc, commandBuffers_.data()) != VK_SUCCESS) {
        lastError_ = "vkAllocateCommandBuffers failed";
        return false;
    }

    return true;
}

void VulkanBackend::destroySwapchainAndTargets() {
    if (device_ == VK_NULL_HANDLE) return;
    if (vkDeviceWaitIdle_) {
        vkDeviceWaitIdle_(device_);
    }

    if (!commandBuffers_.empty() && commandPool_ != VK_NULL_HANDLE && vkFreeCommandBuffers_) {
        vkFreeCommandBuffers_(device_, commandPool_, static_cast<uint32_t>(commandBuffers_.size()), commandBuffers_.data());
        commandBuffers_.clear();
    }
    for (auto fb : framebuffers_) {
        if (fb != VK_NULL_HANDLE && vkDestroyFramebuffer_) vkDestroyFramebuffer_(device_, fb, nullptr);
    }
    framebuffers_.clear();

    for (auto iv : swapchainImageViews_) {
        if (iv != VK_NULL_HANDLE && vkDestroyImageView_) vkDestroyImageView_(device_, iv, nullptr);
    }
    swapchainImageViews_.clear();
    swapchainImages_.clear();

    if (renderPass_ != VK_NULL_HANDLE && vkDestroyRenderPass_) {
        vkDestroyRenderPass_(device_, renderPass_, nullptr);
        renderPass_ = VK_NULL_HANDLE;
    }
    if (swapchain_ != VK_NULL_HANDLE && vkDestroySwapchainKHR_) {
        vkDestroySwapchainKHR_(device_, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

bool VulkanBackend::initialize(ANativeWindow* window, int32_t width, int32_t height) {
    shutdown();
    window_ = window;
    if (!window_) {
        lastError_ = "ANativeWindow is null";
        return false;
    }

    if (!loadVulkanLibrary() || !createInstance(/*enableSurfaceExtensions=*/true)) {
        return false;
    }

    VkAndroidSurfaceCreateInfoKHR surfInfo{};
    surfInfo.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    surfInfo.window = window_;
    VkResult res = vkCreateAndroidSurfaceKHR_(instance_, &surfInfo, nullptr, &surface_);
    if (res != VK_SUCCESS) {
        lastError_ = "vkCreateAndroidSurfaceKHR failed with VkResult=" + std::to_string(static_cast<int>(res));
        shutdown();
        return false;
    }

    if (!pickPhysicalDevice(true)) {
        shutdown();
        return false;
    }
    populateCapabilities(physicalDevice_, capabilities_);

    if (!createLogicalDevice()) {
        shutdown();
        return false;
    }

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = graphicsQueueFamily_;
    if (vkCreateCommandPool_(device_, &poolInfo, nullptr, &commandPool_) != VK_SUCCESS) {
        lastError_ = "vkCreateCommandPool failed";
        shutdown();
        return false;
    }

    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    if (vkCreateSemaphore_(device_, &semInfo, nullptr, &imageAvailableSem_) != VK_SUCCESS ||
        vkCreateSemaphore_(device_, &semInfo, nullptr, &renderFinishedSem_) != VK_SUCCESS ||
        vkCreateFence_(device_, &fenceInfo, nullptr, &inFlightFence_) != VK_SUCCESS) {
        lastError_ = "Failed to create Vulkan sync primitives";
        shutdown();
        return false;
    }

    if (!createSwapchainAndTargets(width, height)) {
        shutdown();
        return false;
    }

    initialized_ = true;
    PW_LOGI("Vulkan initialized on %s (API %u.%u.%u, %ux%u)",
            capabilities_.deviceName.c_str(),
            capabilities_.vulkanApiMajor,
            capabilities_.vulkanApiMinor,
            capabilities_.vulkanApiPatch,
            swapchainExtent_.width,
            swapchainExtent_.height);
    return true;
}

bool VulkanBackend::resize(int32_t width, int32_t height) {
    if (!initialized_ || width <= 0 || height <= 0) {
        return false;
    }
    destroySwapchainAndTargets();
    return createSwapchainAndTargets(width, height);
}

bool VulkanBackend::renderTestFrame(
    double elapsedSeconds,
    const RenderConfig& config,
    FrameTelemetry& telemetry
) {
    if (!initialized_ || swapchain_ == VK_NULL_HANDLE) {
        return false;
    }

    vkWaitForFences_(device_, 1, &inFlightFence_, VK_TRUE, UINT64_MAX);

    uint32_t imageIndex = 0;
    VkResult acquireRes = vkAcquireNextImageKHR_(
        device_, swapchain_, UINT64_MAX, imageAvailableSem_, VK_NULL_HANDLE, &imageIndex
    );
    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) {
        resize(static_cast<int32_t>(swapchainExtent_.width), static_cast<int32_t>(swapchainExtent_.height));
        return true;
    }
    if (acquireRes != VK_SUCCESS && acquireRes != VK_SUBOPTIMAL_KHR) {
        lastError_ = "vkAcquireNextImageKHR failed";
        return false;
    }

    vkResetFences_(device_, 1, &inFlightFence_);
    VkCommandBuffer cmd = commandBuffers_[imageIndex];
    vkResetCommandBuffer_(cmd, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer_(cmd, &beginInfo);

    // Tactical deep olive-obsidian clear color with subtle pulse proving active swapchain
    const float pulse = 0.5f + 0.5f * static_cast<float>(std::sin(elapsedSeconds * 2.2));
    VkClearValue clearVal{};
    clearVal.color.float32[0] = 0.045f + 0.015f * pulse;
    clearVal.color.float32[1] = 0.062f + 0.018f * pulse;
    clearVal.color.float32[2] = 0.052f + 0.012f * pulse;
    clearVal.color.float32[3] = 1.0f;

    VkRenderPassBeginInfo rpBegin{};
    rpBegin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpBegin.renderPass = renderPass_;
    rpBegin.framebuffer = framebuffers_[imageIndex];
    rpBegin.renderArea.offset = {0, 0};
    rpBegin.renderArea.extent = swapchainExtent_;
    rpBegin.clearValueCount = 1;
    rpBegin.pClearValues = &clearVal;

    vkCmdBeginRenderPass_(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

    // Draw tactical calibration pattern using spec-compliant vkCmdClearAttachments
    const uint32_t W = swapchainExtent_.width;
    const uint32_t H = swapchainExtent_.height;
    if (W >= 64 && H >= 64) {
        // 1. Tactical grid hairlines
        VkClearAttachment gridAtt{};
        gridAtt.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        gridAtt.colorAttachment = 0;
        gridAtt.clearValue.color.float32[0] = 0.13f;
        gridAtt.clearValue.color.float32[1] = 0.18f;
        gridAtt.clearValue.color.float32[2] = 0.15f;
        gridAtt.clearValue.color.float32[3] = 1.0f;

        std::vector<VkClearRect> gridRects;
        for (int i = 1; i < 6; ++i) {
            uint32_t x = (W * i) / 6;
            uint32_t y = (H * i) / 6;
            gridRects.push_back({{{static_cast<int32_t>(x), 0}, {2, H}}, 0, 1});
            gridRects.push_back({{{0, static_cast<int32_t>(y)}, {W, 2}}, 0, 1});
        }
        vkCmdClearAttachments_(cmd, 1, &gridAtt, static_cast<uint32_t>(gridRects.size()), gridRects.data());

        // 2. Animated horizontal radar sweep bar (phosphor amber)
        const uint32_t sweepY = static_cast<uint32_t>(std::fmod(elapsedSeconds * 0.35, 1.0) * (H - 8));
        VkClearAttachment sweepAtt{};
        sweepAtt.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        sweepAtt.colorAttachment = 0;
        sweepAtt.clearValue.color.float32[0] = 0.91f;
        sweepAtt.clearValue.color.float32[1] = 0.66f;
        sweepAtt.clearValue.color.float32[2] = 0.22f;
        sweepAtt.clearValue.color.float32[3] = 1.0f;

        VkClearRect sweepRect{{{0, static_cast<int32_t>(sweepY)}, {W, 4}}, 0, 1};
        vkCmdClearAttachments_(cmd, 1, &sweepAtt, 1, &sweepRect);

        // 3. Orbiting tactical target reticle + center crosshair
        const float angle = static_cast<float>(elapsedSeconds * 1.4);
        const uint32_t minDim = std::min(W, H);
        const float radius = static_cast<float>(minDim) * 0.24f;
        const int32_t cx = static_cast<int32_t>(W / 2 + std::cos(angle) * radius);
        const int32_t cy = static_cast<int32_t>(H / 2 + std::sin(angle) * radius);
        const int32_t arm = std::max<int32_t>(14, static_cast<int32_t>(minDim / 18));

        VkClearAttachment reticleAtt{};
        reticleAtt.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        reticleAtt.colorAttachment = 0;
        reticleAtt.clearValue.color.float32[0] = 0.29f;
        reticleAtt.clearValue.color.float32[1] = 0.87f;
        reticleAtt.clearValue.color.float32[2] = 0.50f;
        reticleAtt.clearValue.color.float32[3] = 1.0f;

        auto clampRect = [&](int32_t x, int32_t y, int32_t rw, int32_t rh) -> VkClearRect {
            int32_t x0 = std::clamp<int32_t>(x, 0, static_cast<int32_t>(W) - 1);
            int32_t y0 = std::clamp<int32_t>(y, 0, static_cast<int32_t>(H) - 1);
            uint32_t cw = static_cast<uint32_t>(std::clamp<int32_t>(rw, 1, static_cast<int32_t>(W) - x0));
            uint32_t ch = static_cast<uint32_t>(std::clamp<int32_t>(rh, 1, static_cast<int32_t>(H) - y0));
            return {{{x0, y0}, {cw, ch}}, 0, 1};
        };

        VkClearRect reticleRects[4] = {
            clampRect(cx - arm, cy - 2, arm * 2, 4),
            clampRect(cx - 2, cy - arm, 4, arm * 2),
            clampRect(static_cast<int32_t>(W / 2) - 20, static_cast<int32_t>(H / 2) - 1, 40, 2),
            clampRect(static_cast<int32_t>(W / 2) - 1, static_cast<int32_t>(H / 2) - 20, 2, 40)
        };
        vkCmdClearAttachments_(cmd, 1, &reticleAtt, 4, reticleRects);
    }

    vkCmdEndRenderPass_(cmd);
    vkEndCommandBuffer_(cmd);

    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &imageAvailableSem_;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &renderFinishedSem_;

    if (vkQueueSubmit_(graphicsQueue_, 1, &submitInfo, inFlightFence_) != VK_SUCCESS) {
        lastError_ = "vkQueueSubmit failed";
        return false;
    }

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderFinishedSem_;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &imageIndex;

    VkResult presentRes = vkQueuePresentKHR_(graphicsQueue_, &presentInfo);
    if (presentRes == VK_ERROR_OUT_OF_DATE_KHR || presentRes == VK_SUBOPTIMAL_KHR) {
        resize(static_cast<int32_t>(swapchainExtent_.width), static_cast<int32_t>(swapchainExtent_.height));
    }

    telemetry.outputWidth = static_cast<int32_t>(swapchainExtent_.width);
    telemetry.outputHeight = static_cast<int32_t>(swapchainExtent_.height);
    telemetry.gpuTimingAvailable = false; // Honest: VK timestamp queries not enabled
    return true;
}

bool VulkanBackend::presentWaitingFrame(
    const RenderConfig& /*config*/,
    FrameTelemetry& telemetry
) {
    if (!initialized_ || swapchain_ == VK_NULL_HANDLE) {
        lastError_ = "Vulkan swapchain not initialized";
        return false;
    }

    vkWaitForFences_(device_, 1, &inFlightFence_, VK_TRUE, UINT64_MAX);

    uint32_t imageIndex = 0;
    VkResult acquireRes = vkAcquireNextImageKHR_(
        device_, swapchain_, UINT64_MAX, imageAvailableSem_, VK_NULL_HANDLE, &imageIndex
    );
    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) {
        resize(static_cast<int32_t>(swapchainExtent_.width), static_cast<int32_t>(swapchainExtent_.height));
        return true;
    }
    if (acquireRes != VK_SUCCESS && acquireRes != VK_SUBOPTIMAL_KHR) {
        lastError_ = "vkAcquireNextImageKHR failed during waiting frame";
        return false;
    }

    vkResetFences_(device_, 1, &inFlightFence_);
    VkCommandBuffer cmd = commandBuffers_[imageIndex];
    vkResetCommandBuffer_(cmd, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer_(cmd, &beginInfo);

    VkClearValue clearVal{};
    clearVal.color.float32[0] = 0.0f;
    clearVal.color.float32[1] = 0.0f;
    clearVal.color.float32[2] = 0.0f;
    clearVal.color.float32[3] = 1.0f;

    VkRenderPassBeginInfo rpBegin{};
    rpBegin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpBegin.renderPass = renderPass_;
    rpBegin.framebuffer = framebuffers_[imageIndex];
    rpBegin.renderArea.offset = {0, 0};
    rpBegin.renderArea.extent = swapchainExtent_;
    rpBegin.clearValueCount = 1;
    rpBegin.pClearValues = &clearVal;

    vkCmdBeginRenderPass_(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdEndRenderPass_(cmd);
    vkEndCommandBuffer_(cmd);

    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &imageAvailableSem_;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &renderFinishedSem_;

    if (vkQueueSubmit_(graphicsQueue_, 1, &submitInfo, inFlightFence_) != VK_SUCCESS) {
        lastError_ = "vkQueueSubmit failed during waiting frame";
        return false;
    }

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderFinishedSem_;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &imageIndex;

    VkResult presentRes = vkQueuePresentKHR_(graphicsQueue_, &presentInfo);
    if (presentRes == VK_ERROR_OUT_OF_DATE_KHR || presentRes == VK_SUBOPTIMAL_KHR) {
        resize(static_cast<int32_t>(swapchainExtent_.width), static_cast<int32_t>(swapchainExtent_.height));
    }

    telemetry.outputWidth = static_cast<int32_t>(swapchainExtent_.width);
    telemetry.outputHeight = static_cast<int32_t>(swapchainExtent_.height);
    telemetry.gpuTimingAvailable = false;
    return true;
}

uint32_t VulkanBackend::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    if (!vkGetPhysicalDeviceMemoryProperties_ || physicalDevice_ == VK_NULL_HANDLE) {
        return UINT32_MAX;
    }
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties_(physicalDevice_, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) != 0u &&
            (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    return UINT32_MAX;
}

void VulkanBackend::destroyStagingResources() {
    if (device_ == VK_NULL_HANDLE) return;
    if (stagingMapped_ && stagingBufferMem_ != VK_NULL_HANDLE && vkUnmapMemory_) {
        vkUnmapMemory_(device_, stagingBufferMem_);
        stagingMapped_ = nullptr;
    }
    if (stagingImage_ != VK_NULL_HANDLE && vkDestroyImage_) {
        vkDestroyImage_(device_, stagingImage_, nullptr);
        stagingImage_ = VK_NULL_HANDLE;
    }
    if (stagingImageMem_ != VK_NULL_HANDLE && vkFreeMemory_) {
        vkFreeMemory_(device_, stagingImageMem_, nullptr);
        stagingImageMem_ = VK_NULL_HANDLE;
    }
    if (stagingBuffer_ != VK_NULL_HANDLE && vkDestroyBuffer_) {
        vkDestroyBuffer_(device_, stagingBuffer_, nullptr);
        stagingBuffer_ = VK_NULL_HANDLE;
    }
    if (stagingBufferMem_ != VK_NULL_HANDLE && vkFreeMemory_) {
        vkFreeMemory_(device_, stagingBufferMem_, nullptr);
        stagingBufferMem_ = VK_NULL_HANDLE;
    }
    stagingWidth_ = 0;
    stagingHeight_ = 0;
    stagingImageInitialized_ = false;
    lastUploadedSequence_ = 0;
}

bool VulkanBackend::ensureStagingResources(int32_t width, int32_t height) {
    if (stagingBuffer_ != VK_NULL_HANDLE && stagingImage_ != VK_NULL_HANDLE &&
        stagingWidth_ == width && stagingHeight_ == height) {
        return true;
    }
    if (!vkCreateBuffer_ || !vkGetBufferMemoryRequirements_ || !vkAllocateMemory_ ||
        !vkBindBufferMemory_ || !vkMapMemory_ || !vkCreateImage_ ||
        !vkGetImageMemoryRequirements_ || !vkBindImageMemory_ || !vkCmdPipelineBarrier_ ||
        !vkCmdCopyBufferToImage_ || !vkCmdBlitImage_ || !vkCmdClearColorImage_) {
        lastError_ = "Missing required Vulkan transfer/blit function pointers";
        return false;
    }
    if (vkDeviceWaitIdle_) vkDeviceWaitIdle_(device_);
    destroyStagingResources();

    const VkDeviceSize byteSize = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4u;
    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = byteSize;
    bufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer_(device_, &bufInfo, nullptr, &stagingBuffer_) != VK_SUCCESS) {
        lastError_ = "vkCreateBuffer failed for PSP framebuffer staging buffer";
        destroyStagingResources();
        return false;
    }

    VkMemoryRequirements bufReqs{};
    vkGetBufferMemoryRequirements_(device_, stagingBuffer_, &bufReqs);
    const uint32_t hostMemIdx = findMemoryType(
        bufReqs.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (hostMemIdx == UINT32_MAX) {
        lastError_ = "No host-visible coherent Vulkan memory type for staging buffer";
        destroyStagingResources();
        return false;
    }

    VkMemoryAllocateInfo bufAlloc{};
    bufAlloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    bufAlloc.allocationSize = bufReqs.size;
    bufAlloc.memoryTypeIndex = hostMemIdx;
    if (vkAllocateMemory_(device_, &bufAlloc, nullptr, &stagingBufferMem_) != VK_SUCCESS ||
        vkBindBufferMemory_(device_, stagingBuffer_, stagingBufferMem_, 0) != VK_SUCCESS ||
        vkMapMemory_(device_, stagingBufferMem_, 0, byteSize, 0, &stagingMapped_) != VK_SUCCESS) {
        lastError_ = "Failed to allocate/bind/map Vulkan staging buffer memory";
        destroyStagingResources();
        return false;
    }

    VkImageCreateInfo imgInfo{};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    imgInfo.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1u};
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage_(device_, &imgInfo, nullptr, &stagingImage_) != VK_SUCCESS) {
        lastError_ = "vkCreateImage failed for PSP framebuffer staging image";
        destroyStagingResources();
        return false;
    }

    VkMemoryRequirements imgReqs{};
    vkGetImageMemoryRequirements_(device_, stagingImage_, &imgReqs);
    uint32_t devMemIdx = findMemoryType(imgReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (devMemIdx == UINT32_MAX) {
        devMemIdx = findMemoryType(imgReqs.memoryTypeBits, 0);
    }
    if (devMemIdx == UINT32_MAX) {
        lastError_ = "No compatible Vulkan memory type for staging image";
        destroyStagingResources();
        return false;
    }

    VkMemoryAllocateInfo imgAlloc{};
    imgAlloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    imgAlloc.allocationSize = imgReqs.size;
    imgAlloc.memoryTypeIndex = devMemIdx;
    if (vkAllocateMemory_(device_, &imgAlloc, nullptr, &stagingImageMem_) != VK_SUCCESS ||
        vkBindImageMemory_(device_, stagingImage_, stagingImageMem_, 0) != VK_SUCCESS) {
        lastError_ = "Failed to allocate/bind Vulkan staging image memory";
        destroyStagingResources();
        return false;
    }

    stagingWidth_ = width;
    stagingHeight_ = height;
    stagingImageInitialized_ = false;
    lastUploadedSequence_ = 0;
    return true;
}

bool VulkanBackend::presentRgbaFrame(
    const uint32_t* rgbaPixels,
    int32_t width,
    int32_t height,
    uint64_t frameSequence,
    const RenderConfig& /*config*/,
    FrameTelemetry& telemetry
) {
    if (!initialized_ || swapchain_ == VK_NULL_HANDLE) {
        lastError_ = "Vulkan swapchain not initialized";
        return false;
    }
    if (!swapchainSupportsTransferDst_) {
        if (lastError_.empty()) {
            lastError_ = "Vulkan swapchain lacks VK_IMAGE_USAGE_TRANSFER_DST_BIT / blit support";
        }
        return false;
    }
    if (!rgbaPixels || width <= 0 || height <= 0) {
        lastError_ = "Invalid PSP framebuffer dimensions or pixel buffer";
        return false;
    }
    if (!ensureStagingResources(width, height)) {
        return false;
    }

    vkWaitForFences_(device_, 1, &inFlightFence_, VK_TRUE, UINT64_MAX);

    const bool needsUpload = !stagingImageInitialized_ || frameSequence == 0 || frameSequence != lastUploadedSequence_;
    if (needsUpload) {
        std::memcpy(stagingMapped_, rgbaPixels, static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    }

    uint32_t imageIndex = 0;
    VkResult acquireRes = vkAcquireNextImageKHR_(
        device_, swapchain_, UINT64_MAX, imageAvailableSem_, VK_NULL_HANDLE, &imageIndex);
    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) {
        resize(static_cast<int32_t>(swapchainExtent_.width), static_cast<int32_t>(swapchainExtent_.height));
        lastError_ = "Vulkan swapchain out of date; resized";
        return false;
    }
    if (acquireRes != VK_SUCCESS && acquireRes != VK_SUBOPTIMAL_KHR) {
        lastError_ = "vkAcquireNextImageKHR failed during guest frame blit (VkResult=" +
            std::to_string(static_cast<int>(acquireRes)) + ")";
        return false;
    }

    vkResetFences_(device_, 1, &inFlightFence_);
    VkCommandBuffer cmd = commandBuffers_[imageIndex];
    vkResetCommandBuffer_(cmd, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer_(cmd, &beginInfo);

    VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    auto barrier = [&](VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                       VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                       VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldLayout;
        b.newLayout = newLayout;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = colorRange;
        b.srcAccessMask = srcAccess;
        b.dstAccessMask = dstAccess;
        vkCmdPipelineBarrier_(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    };

    // 1. Copy staging buffer -> stagingImage_ when a new guest framebuffer arrived.
    if (needsUpload) {
        const VkImageLayout prevLayout = stagingImageInitialized_
            ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
            : VK_IMAGE_LAYOUT_UNDEFINED;
        const VkAccessFlags prevAccess = stagingImageInitialized_ ? VK_ACCESS_TRANSFER_READ_BIT : 0;
        const VkPipelineStageFlags prevStage = stagingImageInitialized_
            ? VK_PIPELINE_STAGE_TRANSFER_BIT
            : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;

        barrier(stagingImage_, prevLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                prevAccess, VK_ACCESS_TRANSFER_WRITE_BIT,
                prevStage, VK_PIPELINE_STAGE_TRANSFER_BIT);

        VkBufferImageCopy copyRegion{};
        copyRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyRegion.imageExtent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1u};
        vkCmdCopyBufferToImage_(cmd, stagingBuffer_, stagingImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

        barrier(stagingImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    }

    // 2. Transition swapchain image to TRANSFER_DST, clear letterbox bars, and blit
    VkImage swapImg = swapchainImages_[imageIndex];
    barrier(swapImg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkClearColorValue blackClear{{0.0f, 0.0f, 0.0f, 1.0f}};
    vkCmdClearColorImage_(cmd, swapImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &blackClear, 1, &colorRange);

    const int32_t dstW = static_cast<int32_t>(swapchainExtent_.width);
    const int32_t dstH = static_cast<int32_t>(swapchainExtent_.height);
    const float srcAspect = static_cast<float>(width) / static_cast<float>(height);
    const float dstAspect = static_cast<float>(dstW) / static_cast<float>(std::max(dstH, 1));
    int32_t blitW = dstW;
    int32_t blitH = dstH;
    int32_t blitX = 0;
    int32_t blitY = 0;
    if (dstAspect > srcAspect) {
        blitW = std::max(1, static_cast<int32_t>(static_cast<float>(dstH) * srcAspect));
        blitX = (dstW - blitW) / 2;
    } else {
        blitH = std::max(1, static_cast<int32_t>(static_cast<float>(dstW) / srcAspect));
        blitY = (dstH - blitH) / 2;
    }

    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {0, 0, 0};
    blit.srcOffsets[1] = {width, height, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[0] = {blitX, blitY, 0};
    blit.dstOffsets[1] = {blitX + blitW, blitY + blitH, 1};
    vkCmdBlitImage_(cmd, stagingImage_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    swapImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                    supportsLinearBlit_ ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);

    barrier(swapImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_ACCESS_TRANSFER_WRITE_BIT, 0,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);

    vkEndCommandBuffer_(cmd);

    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_TRANSFER_BIT};
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &imageAvailableSem_;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &renderFinishedSem_;

    VkResult submitRes = vkQueueSubmit_(graphicsQueue_, 1, &submitInfo, inFlightFence_);
    if (submitRes != VK_SUCCESS) {
        lastError_ = "vkQueueSubmit failed during guest frame blit (VkResult=" +
            std::to_string(static_cast<int>(submitRes)) + ")";
        return false;
    }

    if (needsUpload) {
        stagingImageInitialized_ = true;
        lastUploadedSequence_ = frameSequence;
    }

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderFinishedSem_;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &imageIndex;

    VkResult presentRes = vkQueuePresentKHR_(graphicsQueue_, &presentInfo);
    if (presentRes == VK_ERROR_OUT_OF_DATE_KHR || presentRes == VK_SUBOPTIMAL_KHR) {
        resize(static_cast<int32_t>(swapchainExtent_.width), static_cast<int32_t>(swapchainExtent_.height));
    }

    lastError_.clear();
    telemetry.outputWidth = dstW;
    telemetry.outputHeight = dstH;
    telemetry.internalWidth = width;
    telemetry.internalHeight = height;
    telemetry.gpuTimingAvailable = false;
    telemetry.textureUploadStatus = std::string(needsUpload ? "Vulkan uploaded " : "Vulkan blitted cached ") +
        std::to_string(width) + "x" + std::to_string(height) + " RGBA8 (seq #" +
        std::to_string(frameSequence) + ")";
    return true;
}

void VulkanBackend::shutdown() {
    initialized_ = false;
    destroySwapchainAndTargets();
    destroyStagingResources();

    if (device_ != VK_NULL_HANDLE) {
        if (inFlightFence_ != VK_NULL_HANDLE && vkDestroyFence_) {
            vkDestroyFence_(device_, inFlightFence_, nullptr);
            inFlightFence_ = VK_NULL_HANDLE;
        }
        if (imageAvailableSem_ != VK_NULL_HANDLE && vkDestroySemaphore_) {
            vkDestroySemaphore_(device_, imageAvailableSem_, nullptr);
            imageAvailableSem_ = VK_NULL_HANDLE;
        }
        if (renderFinishedSem_ != VK_NULL_HANDLE && vkDestroySemaphore_) {
            vkDestroySemaphore_(device_, renderFinishedSem_, nullptr);
            renderFinishedSem_ = VK_NULL_HANDLE;
        }
        if (commandPool_ != VK_NULL_HANDLE && vkDestroyCommandPool_) {
            vkDestroyCommandPool_(device_, commandPool_, nullptr);
            commandPool_ = VK_NULL_HANDLE;
        }
        if (vkDestroyDevice_) {
            vkDestroyDevice_(device_, nullptr);
        }
        device_ = VK_NULL_HANDLE;
    }

    if (surface_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE && vkDestroySurfaceKHR_) {
        vkDestroySurfaceKHR_(instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }
    if (instance_ != VK_NULL_HANDLE && vkDestroyInstance_) {
        vkDestroyInstance_(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
    physicalDevice_ = VK_NULL_HANDLE;
    window_ = nullptr;
}

} // namespace pw
