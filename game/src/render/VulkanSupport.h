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

}
