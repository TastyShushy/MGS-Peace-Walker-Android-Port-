// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

// Descriptor sets of one layout, taken from as many descriptor pools as they
// need. Strict counting prevents VK_ERROR_OUT_OF_POOL_MEMORY on mobile drivers
// (Adreno, Mali, PowerVR) and grows pool headroom dynamically when needed.
//
// Uses VK_NO_PROTOTYPES and dynamically resolved function pointers so Android
// builds never statically link libvulkan.so.

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace pw::gpu {

class DescriptorPools {
public:
    struct VulkanFunctions {
        PFN_vkCreateDescriptorPool create_descriptor_pool{};
        PFN_vkDestroyDescriptorPool destroy_descriptor_pool{};
        PFN_vkAllocateDescriptorSets allocate_descriptor_sets{};
        PFN_vkFreeDescriptorSets free_descriptor_sets{};
    };

    // The Vulkan calls, replaceable so tests can emulate a strict mobile driver.
    struct Driver {
        std::function<VkResult(const VkDescriptorPoolCreateInfo &, VkDescriptorPool &)> create_pool;
        std::function<void(VkDescriptorPool)> destroy_pool;
        std::function<VkResult(VkDescriptorPool, VkDescriptorSet &)> allocate;
        std::function<void(VkDescriptorPool, VkDescriptorSet)> free;
    };

    [[nodiscard]] static Driver vulkan(VkDevice device, VkDescriptorSetLayout layout, const VulkanFunctions &fns);

    struct Options {
        std::string name;                          // e.g. "texture sets"
        std::vector<VkDescriptorPoolSize> per_set; // what one set of the layout holds
        std::uint32_t sets_per_pool{};
        std::uint32_t max_pools{};
    };

    // Applies PW_DESCRIPTOR_POOL_SETS and PW_DESCRIPTOR_POOL_LIMIT overrides.
    [[nodiscard]] static Options from_environment(Options options);

    bool create(Driver driver, Options options, std::string &error);
    [[nodiscard]] VkDescriptorSet allocate(std::string &error);
    void free(VkDescriptorSet &set);
    void destroy();

    [[nodiscard]] bool ready() const noexcept { return !pools_.empty(); }
    [[nodiscard]] std::size_t live() const noexcept { return owner_.size(); }
    [[nodiscard]] std::size_t peak() const noexcept { return peak_; }
    [[nodiscard]] std::size_t pool_count() const noexcept { return pools_.size(); }
    [[nodiscard]] std::size_t capacity() const noexcept;
    [[nodiscard]] std::string summary() const;

private:
    struct Pool {
        VkDescriptorPool handle{};
        std::uint32_t sets{};
        std::uint32_t used{};
        bool refused{};
    };
    bool add_pool(std::uint32_t sets, std::string &error);

    Driver driver_;
    Options options_;
    std::vector<Pool> pools_;
    std::unordered_map<VkDescriptorSet, std::size_t> owner_;
    std::size_t current_{};
    std::size_t peak_{};
    std::uint32_t headroom_{1u};
};

[[nodiscard]] std::string describe_result(VkResult result);

} // namespace pw::gpu
