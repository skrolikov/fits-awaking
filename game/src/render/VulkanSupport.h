#pragma once

#include <volk.h>
#include <cstdint>
#include <filesystem>

namespace fits::render_detail {

void check(VkResult result, const char* operation);

struct ShaderModule {
    VkDevice device;
    VkShaderModule handle = VK_NULL_HANDLE;
    ShaderModule(VkDevice owner, const std::filesystem::path& path);
    ~ShaderModule();
    ShaderModule(const ShaderModule&) = delete;
    ShaderModule& operator=(const ShaderModule&) = delete;
};

void imageBarrier(VkCommandBuffer command, VkImage image, VkImageAspectFlags aspect,
    VkImageLayout before, VkImageLayout after, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
    VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess, std::uint32_t layers = 1);

// Logs an actionable diagnosis after a device loss (VK_ERROR_DEVICE_LOST).
// VK_EXT_device_fault is not exposed by the Intel Arc driver on this machine, so
// the supported path is the LunarG crash/hang diagnostic layer. The helper does
// not render and is safe to call on the emergency path.
void logDeviceLossDiagnosis(VkDevice device);

}
