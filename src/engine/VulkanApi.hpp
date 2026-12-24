#pragma once
// Vulkan without its SDK: the headers alone, and the loader that drivers install, opened when the program starts. Every
// function the engine calls is in the table below, filled from the loader, then from the instance, then from the device.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>

#if defined(_WIN32)
extern "C" {
__declspec(dllimport) void* __stdcall LoadLibraryA(const char*);
__declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
}
#else
#include <dlfcn.h>
#endif

#define BF_VK_GLOBAL(X) \
    X(vkCreateInstance)

#define BF_VK_INSTANCE(X) \
    X(vkDestroyInstance) \
    X(vkEnumeratePhysicalDevices) \
    X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceFeatures) \
    X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceMemoryProperties) \
    X(vkGetPhysicalDeviceFormatProperties2) \
    X(vkGetPhysicalDeviceImageFormatProperties2) \
    X(vkEnumerateDeviceExtensionProperties) \
    X(vkCreateDevice) \
    X(vkGetDeviceProcAddr)

#define BF_VK_DEVICE(X) \
    X(vkDestroyDevice) \
    X(vkGetDeviceQueue) \
    X(vkDeviceWaitIdle) \
    X(vkQueueSubmit) \
    X(vkCreateImage) \
    X(vkDestroyImage) \
    X(vkGetImageMemoryRequirements) \
    X(vkGetImageSubresourceLayout) \
    X(vkAllocateMemory) \
    X(vkFreeMemory) \
    X(vkBindImageMemory) \
    X(vkCreateImageView) \
    X(vkDestroyImageView) \
    X(vkCreateSampler) \
    X(vkDestroySampler) \
    X(vkCreateBuffer) \
    X(vkDestroyBuffer) \
    X(vkGetBufferMemoryRequirements) \
    X(vkBindBufferMemory) \
    X(vkMapMemory) \
    X(vkCreateShaderModule) \
    X(vkDestroyShaderModule) \
    X(vkCreateDescriptorSetLayout) \
    X(vkDestroyDescriptorSetLayout) \
    X(vkCreatePipelineLayout) \
    X(vkDestroyPipelineLayout) \
    X(vkCreateComputePipelines) \
    X(vkCreateGraphicsPipelines) \
    X(vkDestroyPipeline) \
    X(vkCreateRenderPass) \
    X(vkDestroyRenderPass) \
    X(vkCreateFramebuffer) \
    X(vkDestroyFramebuffer) \
    X(vkCreateDescriptorPool) \
    X(vkDestroyDescriptorPool) \
    X(vkAllocateDescriptorSets) \
    X(vkUpdateDescriptorSets) \
    X(vkCreateCommandPool) \
    X(vkDestroyCommandPool) \
    X(vkAllocateCommandBuffers) \
    X(vkBeginCommandBuffer) \
    X(vkEndCommandBuffer) \
    X(vkCmdBindPipeline) \
    X(vkCmdBindDescriptorSets) \
    X(vkCmdPushConstants) \
    X(vkCmdDispatch) \
    X(vkCmdPipelineBarrier) \
    X(vkCmdBeginRenderPass) \
    X(vkCmdEndRenderPass) \
    X(vkCmdDraw) \
    X(vkCmdSetViewport) \
    X(vkCmdSetScissor) \
    X(vkCmdCopyBufferToImage) \
    X(vkCmdCopyImageToBuffer) \
    X(vkCmdClearColorImage) \
    X(vkCreateQueryPool) \
    X(vkDestroyQueryPool) \
    X(vkCmdResetQueryPool) \
    X(vkCmdWriteTimestamp) \
    X(vkGetQueryPoolResults) \
    X(vkCreateFence) \
    X(vkDestroyFence) \
    X(vkWaitForFences) \
    X(vkResetFences)

// Only an engine that shares its images has these.
#define BF_VK_SHARING(X) \
    X(vkGetMemoryFdKHR)

struct VulkanApi {
#define BF_DECLARE(name) PFN_##name name{nullptr};
    BF_VK_GLOBAL(BF_DECLARE)
    BF_VK_INSTANCE(BF_DECLARE)
    BF_VK_DEVICE(BF_DECLARE)
    BF_VK_SHARING(BF_DECLARE)
#undef BF_DECLARE
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr{nullptr};

    /// Opens the loader. False when the machine has no Vulkan at all.
    bool open() {
#if defined(_WIN32)
        void* library = LoadLibraryA("vulkan-1.dll");
        if (library == nullptr) return false;
        void* entry = GetProcAddress(library, "vkGetInstanceProcAddr");
#else
        void* library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) library = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) return false;
        void* entry = dlsym(library, "vkGetInstanceProcAddr");
#endif
        if (entry == nullptr) return false;
        vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(entry);
#define BF_LOAD(name) name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(nullptr, #name));
        BF_VK_GLOBAL(BF_LOAD)
#undef BF_LOAD
        return vkCreateInstance != nullptr;
    }
    void instance(VkInstance from) {
#define BF_LOAD(name) name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(from, #name));
        BF_VK_INSTANCE(BF_LOAD)
#undef BF_LOAD
    }
    /// False, with the first missing name, when the device lacks a function.
    bool device(VkDevice from, const char*& missing) {
        missing = nullptr;
#define BF_LOAD(name) \
    name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(from, #name)); \
    if (name == nullptr && missing == nullptr) missing = #name;
        BF_VK_DEVICE(BF_LOAD)
#undef BF_LOAD
#define BF_LOAD(name) name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(from, #name));
        BF_VK_SHARING(BF_LOAD)
#undef BF_LOAD
        return missing == nullptr;
    }
};
