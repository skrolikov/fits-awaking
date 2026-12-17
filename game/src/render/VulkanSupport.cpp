#include "render/VulkanSupport.h"
#include <spdlog/spdlog.h>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fits::render_detail {

void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) throw std::runtime_error(std::string(operation) + " failed: VkResult " + std::to_string(result));
}

ShaderModule::ShaderModule(VkDevice owner, const std::filesystem::path& path) : device(owner) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Shader not found: " + path.string());
    const auto size = file.tellg();
    if (size <= 0 || size % 4 != 0) throw std::runtime_error("Invalid SPIR-V: " + path.string());
    std::vector<std::uint32_t> code(std::size_t(size) / 4);
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(code.data()), size)) throw std::runtime_error("Could not read shader");
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = std::size_t(size);
    info.pCode = code.data();
    check(vkCreateShaderModule(device, &info, nullptr, &handle), "Create shader");
}

ShaderModule::~ShaderModule() { if (handle) vkDestroyShaderModule(device, handle, nullptr); }

void imageBarrier(VkCommandBuffer command, VkImage image, VkImageAspectFlags aspect,
    VkImageLayout before, VkImageLayout after, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
    VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess, std::uint32_t layers) {
    VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = srcStage;
    barrier.srcAccessMask = srcAccess;
    barrier.dstStageMask = dstStage;
    barrier.dstAccessMask = dstAccess;
    barrier.oldLayout = before;
    barrier.newLayout = after;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {aspect, 0, 1, 0, layers};
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command, &dependency);
}

void logDeviceLossDiagnosis(VkDevice device) {
    spdlog::warn("DEVICE LOSS diagnostic:");
    spdlog::warn("  VK_EXT_device_fault is NOT exposed by this Intel Arc driver, so no in-driver");
    spdlog::warn("  GPU hang/halt dump (VkDeviceFaultInfoEXT) is available.");
    spdlog::warn("  Supported alternative: VK_LAYER_LUNARG_crash_diagnostic (LunarG crash/hang debug).");
    spdlog::warn("  Re-run the failing scenario under that layer, e.g.:");
    spdlog::warn("    set VK_LAYER_LUNARG_crash_diagnostic=1");
    spdlog::warn("    fits.exe --smoke-test --pbr   (or the exact command that lost the device)");
    spdlog::warn("  It emits a GPU progress trace that names the stuck command buffer/queue index.");
    if (device) {
        spdlog::warn("  Logical device handle still alive: {:p}", static_cast<void*>(device));
        spdlog::warn("  If vkGetDeviceFaultInfoEXT were callable it would run here, but the");
        spdlog::warn("  extension is absent, so we stop at driver-level reporting.");
    }
}

}
