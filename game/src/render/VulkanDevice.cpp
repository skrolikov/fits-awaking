#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include "render/VisorOverlay.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>
#include <cstdint>

namespace fits {

using render_detail::PushConstants;
using render_detail::FoliagePushConstants;
using render_detail::CharacterPushConstants;
using render_detail::check;

namespace {

VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    auto& diagnostics = *static_cast<VulkanDiagnostics*>(user);
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        ++diagnostics.errors;
        spdlog::error("Vulkan: {}", data->pMessage);
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        ++diagnostics.warnings;
        spdlog::warn("Vulkan: {}", data->pMessage);
    }
    return VK_FALSE;
}

}

void VulkanRenderer::createInstance(bool validation) {
    std::uint32_t extensionCount = 0;
    const auto sdlExtensions = SDL_Vulkan_GetInstanceExtensions(&extensionCount);
    if (!sdlExtensions) throw std::runtime_error(SDL_GetError());
    std::vector<const char*> extensions(sdlExtensions, sdlExtensions + extensionCount);
    const char* validationLayer = "VK_LAYER_KHRONOS_validation";
    if (validation) {
        std::uint32_t count = 0;
        check(vkEnumerateInstanceLayerProperties(&count, nullptr), "Enumerate validation layers");
        std::vector<VkLayerProperties> layers(count);
        check(vkEnumerateInstanceLayerProperties(&count, layers.data()), "Read validation layers");
        if (std::none_of(layers.begin(), layers.end(), [&](const auto& layer) { return std::strcmp(layer.layerName, validationLayer) == 0; }))
            throw std::runtime_error("Vulkan validation layer is missing. Install Vulkan SDK, or use --no-validation for a normal run.");
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Fire In The Sky";
    app.applicationVersion = VK_MAKE_API_VERSION(0, 0, 3, 0);
    app.pEngineName = "FITS Engine";
    app.engineVersion = app.applicationVersion;
    app.apiVersion = VK_API_VERSION_1_3;
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug.pfnUserCallback = debugCallback;
    debug.pUserData = &diagnostics_;
    VkValidationFeatureEnableEXT syncValidation = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    features.enabledValidationFeatureCount = 1;
    features.pEnabledValidationFeatures = &syncValidation;
    features.pNext = &debug;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = std::uint32_t(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    if (validation) {
        info.enabledLayerCount = 1;
        info.ppEnabledLayerNames = &validationLayer;
        info.pNext = &features;
    }
    check(vkCreateInstance(&info, nullptr, &instance_), "Create Vulkan 1.3 instance");
    volkLoadInstance(instance_);
    if (validation) check(vkCreateDebugUtilsMessengerEXT(instance_, &debug, nullptr, &messenger_), "Create validation messenger");
}

void VulkanRenderer::createDevice() {
    std::uint32_t count = 0;
    check(vkEnumeratePhysicalDevices(instance_, &count, nullptr), "Enumerate GPUs");
    std::vector<VkPhysicalDevice> devices(count);
    check(vkEnumeratePhysicalDevices(instance_, &count, devices.data()), "Read GPUs");
    int bestScore = -1;
    for (const auto candidate : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(candidate, &properties);
        VkPhysicalDeviceVulkan13Features supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        features.pNext = &supported;
        vkGetPhysicalDeviceFeatures2(candidate, &features);
        if (properties.apiVersion < VK_API_VERSION_1_3 || !supported.dynamicRendering || !supported.synchronization2 ||
            !supported.shaderDemoteToHelperInvocation) continue;
        VkFormatProperties depthProperties{};
        vkGetPhysicalDeviceFormatProperties(candidate, VK_FORMAT_D32_SFLOAT, &depthProperties);
        if (!(depthProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) continue;
        std::uint32_t extensionCount = 0;
        check(vkEnumerateDeviceExtensionProperties(candidate, nullptr, &extensionCount, nullptr), "Enumerate GPU extensions");
        std::vector<VkExtensionProperties> extensions(extensionCount);
        check(vkEnumerateDeviceExtensionProperties(candidate, nullptr, &extensionCount, extensions.data()), "Read GPU extensions");
        if (std::none_of(extensions.begin(), extensions.end(), [](const auto& e) { return std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0; })) continue;
        std::uint32_t familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());
        for (std::uint32_t i = 0; i < familyCount; ++i) {
            VkBool32 present = VK_FALSE;
            check(vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface_, &present), "Check presentation support");
            if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !present) continue;
            const int score = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 1000 : 100;
            if (score > bestScore) {
                bestScore = score;
                physicalDevice_ = candidate;
                queueFamily_ = i;
                deviceName_ = properties.deviceName;
                timestampBits_ = families[i].timestampValidBits;
                timestampPeriod_ = properties.limits.timestampPeriod;
            }
        }
    }
    if (!physicalDevice_) throw std::runtime_error("A Vulkan 1.3 GPU with dynamic rendering, synchronization2, shader demote and presentation support is required.");
    const float priority = 1;
    VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queueInfo.queueFamilyIndex = queueFamily_;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physicalDevice_, &supported);
    VkPhysicalDeviceFeatures enabled{};
    wireframeSupported_ = supported.fillModeNonSolid == VK_TRUE;
    enabled.fillModeNonSolid = supported.fillModeNonSolid;
    if (supported.samplerAnisotropy) enabled.samplerAnisotropy = VK_TRUE;
    if (supported.shaderSampledImageArrayDynamicIndexing) enabled.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
    if (supported.shaderUniformBufferArrayDynamicIndexing) enabled.shaderUniformBufferArrayDynamicIndexing = VK_TRUE;
    VkPhysicalDeviceVulkan13Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    features.dynamicRendering = VK_TRUE;
    features.synchronization2 = VK_TRUE;
    features.shaderDemoteToHelperInvocation = VK_TRUE;
    const char* extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.pNext = &features;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queueInfo;
    info.enabledExtensionCount = 1;
    info.ppEnabledExtensionNames = &extension;
    info.pEnabledFeatures = &enabled;
    check(vkCreateDevice(physicalDevice_, &info, nullptr, &device_), "Create logical GPU");
    volkLoadDevice(device_);
    vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);
    spdlog::info("GPU: {} | Vulkan 1.3 | dynamic rendering | reversed Z", deviceName_);
}

void VulkanRenderer::createCommands() {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = queueFamily_;
    check(vkCreateCommandPool(device_, &pool, nullptr, &commandPool_), "Create command pool");
    VkCommandBufferAllocateInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    command.commandPool = commandPool_;
    command.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(device_, &command, &commandBuffer_), "Allocate command buffer");
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    check(vkCreateFence(device_, &fence, nullptr, &frameFence_), "Create frame fence");
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    check(vkCreateSemaphore(device_, &semaphore, nullptr, &acquireSemaphore_), "Create acquire semaphore");
    const VkDescriptorSetLayoutBinding cloudBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {9, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {11, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {12, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {13, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo cloudLayout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    cloudLayout.bindingCount = std::uint32_t(std::size(cloudBindings));
    cloudLayout.pBindings = cloudBindings;
    check(vkCreateDescriptorSetLayout(device_, &cloudLayout, nullptr, &cloudSetLayout_), "Create cloud set layout");
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(PushConstants)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &cloudSetLayout_;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &range;
    check(vkCreatePipelineLayout(device_, &layout, nullptr, &pipelineLayout_), "Create pipeline layout");
    createCloudCover();

    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo setLayout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setLayout.bindingCount = 8;
    setLayout.pBindings = bindings;
    check(vkCreateDescriptorSetLayout(device_, &setLayout, nullptr, &foliageSetLayout_), "Create foliage set layout");
    VkPushConstantRange foliageRange{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(FoliagePushConstants)};
    VkPipelineLayoutCreateInfo foliageLayout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    foliageLayout.setLayoutCount = 1;
    foliageLayout.pSetLayouts = &foliageSetLayout_;
    foliageLayout.pushConstantRangeCount = 1;
    foliageLayout.pPushConstantRanges = &foliageRange;
    check(vkCreatePipelineLayout(device_, &foliageLayout, nullptr, &foliagePipelineLayout_), "Create foliage pipeline layout");
    VkPushConstantRange grassRange{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(FoliagePushConstants)};
    VkPipelineLayoutCreateInfo grassLayout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    grassLayout.setLayoutCount = 1;
    grassLayout.pSetLayouts = &cloudSetLayout_;
    grassLayout.pushConstantRangeCount = 1;
    grassLayout.pPushConstantRanges = &grassRange;
    check(vkCreatePipelineLayout(device_, &grassLayout, nullptr, &grassPipelineLayout_), "Create grass pipeline layout");
    VkPushConstantRange skyRange{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::mat4) + sizeof(glm::vec4) * 4};
    VkPipelineLayoutCreateInfo skyLayout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    skyLayout.setLayoutCount = 1;
    skyLayout.pSetLayouts = &cloudSetLayout_;
    skyLayout.pushConstantRangeCount = 1;
    skyLayout.pPushConstantRanges = &skyRange;
    check(vkCreatePipelineLayout(device_, &skyLayout, nullptr, &skyPipelineLayout_), "Create sky pipeline layout");
    const VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 7},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
    };
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = poolSizes;
    check(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &foliagePool_), "Create foliage descriptor pool");
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = foliagePool_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &foliageSetLayout_;
    check(vkAllocateDescriptorSets(device_, &alloc, &foliageSet_), "Allocate foliage descriptors");
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.maxLod = float(TreeLibrary::kImpostorMips - 1);
    check(vkCreateSampler(device_, &sampler, nullptr, &foliageSampler_), "Create foliage sampler");

    if (timestampBits_ > 0) {
        VkQueryPoolCreateInfo query{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        query.queryType = VK_QUERY_TYPE_TIMESTAMP;
        query.queryCount = 6;
        check(vkCreateQueryPool(device_, &query, nullptr, &timestamps_), "Create GPU timer");
    }

    VkQueryPoolCreateInfo waterQuery{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    waterQuery.queryType = VK_QUERY_TYPE_OCCLUSION;
    waterQuery.queryCount = 1;
    check(vkCreateQueryPool(device_, &waterQuery, nullptr, &waterOcclusionQuery_), "Create water visibility query");

    const VkDescriptorSetLayoutBinding charBinding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo charSetInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    charSetInfo.bindingCount = 1;
    charSetInfo.pBindings = &charBinding;
    check(vkCreateDescriptorSetLayout(device_, &charSetInfo, nullptr, &characterSetLayout_), "Create character set layout");
    const VkDescriptorSetLayout charSetLayouts[]{cloudSetLayout_, characterSetLayout_};
    VkPushConstantRange charPushRange{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(CharacterPushConstants)};
    VkPipelineLayoutCreateInfo charLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    charLayoutInfo.setLayoutCount = 2;
    charLayoutInfo.pSetLayouts = charSetLayouts;
    charLayoutInfo.pushConstantRangeCount = 1;
    charLayoutInfo.pPushConstantRanges = &charPushRange;
    check(vkCreatePipelineLayout(device_, &charLayoutInfo, nullptr, &characterPipelineLayout_), "Create character pipeline layout");
    const VkDescriptorPoolSize charPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1};
    VkDescriptorPoolCreateInfo charPoolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    charPoolInfo.maxSets = 1;
    charPoolInfo.poolSizeCount = 1;
    charPoolInfo.pPoolSizes = &charPoolSize;
    check(vkCreateDescriptorPool(device_, &charPoolInfo, nullptr, &characterPool_), "Create character descriptor pool");
    VkDescriptorSetAllocateInfo charAlloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    charAlloc.descriptorPool = characterPool_;
    charAlloc.descriptorSetCount = 1;
    charAlloc.pSetLayouts = &characterSetLayout_;
    check(vkAllocateDescriptorSets(device_, &charAlloc, &characterSet_), "Allocate character descriptor set");
    characterBoneUbo_ = createBuffer(sizeof(glm::mat4) * kMaxCharacterBones, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    std::vector<glm::mat4> identBones(kMaxCharacterBones, glm::mat4(1.0f));
    std::memcpy(characterBoneUbo_.mapped, identBones.data(), sizeof(glm::mat4) * kMaxCharacterBones);
    check(vmaFlushAllocation(allocator_, characterBoneUbo_.allocation, 0, VK_WHOLE_SIZE), "Flush character bone UBO");
    VkDescriptorBufferInfo charBoneInfo{characterBoneUbo_.handle, 0, sizeof(glm::mat4) * kMaxCharacterBones};
    VkWriteDescriptorSet charWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    charWrite.dstSet = characterSet_;
    charWrite.dstBinding = 0;
    charWrite.descriptorCount = 1;
    charWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    charWrite.pBufferInfo = &charBoneInfo;
    vkUpdateDescriptorSets(device_, 1, &charWrite, 0, nullptr);
}

bool VulkanRenderer::createSwapchain() {
    int width = 0, height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &width, &height)) throw std::runtime_error(SDL_GetError());
    if (width <= 0 || height <= 0 || (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED)) return false;
    check(vkDeviceWaitIdle(device_), "Wait before swapchain rebuild");
    destroySwapchain();
    VkSurfaceCapabilitiesKHR capabilities{};
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &capabilities), "Read surface capabilities");
    std::uint32_t count = 0;
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &count, nullptr), "Enumerate surface formats");
    std::vector<VkSurfaceFormatKHR> formats(count);
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &count, formats.data()), "Read surface formats");
    const auto format = std::find_if(formats.begin(), formats.end(), [](const auto& f) {
        return (f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    if (format == formats.end()) throw std::runtime_error("No supported 8-bit sRGB swapchain format");
    colorFormat_ = format->format;
    extent_ = capabilities.currentExtent;
    if (extent_.width == std::numeric_limits<std::uint32_t>::max()) {
        extent_.width = std::clamp(std::uint32_t(width), capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
        extent_.height = std::clamp(std::uint32_t(height), capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
    }
    if (extent_.width == 0 || extent_.height == 0) return false;
    std::uint32_t imageCount = std::max(capabilities.minImageCount + 1, 3u);
    if (capabilities.maxImageCount) imageCount = std::min(imageCount, capabilities.maxImageCount);
    imageCount = std::max(imageCount, capabilities.minImageCount);
    std::uint32_t presentModeCount = 0;
    check(vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, nullptr), "Count surface present modes");
    std::vector<VkPresentModeKHR> presentModes(presentModeCount);
    check(vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, presentModes.data()), "Read surface present modes");
    const auto supportsPresentMode = [&](VkPresentModeKHR mode) {
        return std::find(presentModes.begin(), presentModes.end(), mode) != presentModes.end();
    };
    const auto presentMode = supportsPresentMode(VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR
        : supportsPresentMode(VK_PRESENT_MODE_IMMEDIATE_KHR) ? VK_PRESENT_MODE_IMMEDIATE_KHR
        : VK_PRESENT_MODE_FIFO_KHR;
    const char* presentModeName = presentMode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX"
        : presentMode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE" : "FIFO";
    spdlog::info("Swapchain present mode: {}", presentModeName);
    captureSupported_ = (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = surface_;
    info.minImageCount = imageCount;
    info.imageFormat = colorFormat_;
    info.imageColorSpace = format->colorSpace;
    info.imageExtent = extent_;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (captureSupported_ ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = capabilities.currentTransform;
    for (const auto alpha : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR}) {
        if (capabilities.supportedCompositeAlpha & alpha) { info.compositeAlpha = alpha; break; }
    }
    info.presentMode = presentMode;
    info.clipped = VK_TRUE;
    check(vkCreateSwapchainKHR(device_, &info, nullptr, &swapchain_), "Create swapchain");
    check(vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr), "Count swapchain images");
    images_.resize(count);
    check(vkGetSwapchainImagesKHR(device_, swapchain_, &count, images_.data()), "Read swapchain images");
    imageViews_.resize(count);
    presentSemaphores_.resize(count);
    imageInitialized_.assign(count, false);
    for (std::uint32_t i = 0; i < count; ++i) {
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = images_[i];
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = colorFormat_;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        check(vkCreateImageView(device_, &view, nullptr, &imageViews_[i]), "Create swapchain view");
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        check(vkCreateSemaphore(device_, &semaphore, nullptr, &presentSemaphores_[i]), "Create presentation semaphore");
    }
    VkImageCreateInfo depthInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    depthInfo.imageType = VK_IMAGE_TYPE_2D;
    depthInfo.format = VK_FORMAT_D32_SFLOAT;
    depthInfo.extent = {extent_.width, extent_.height, 1};
    depthInfo.mipLevels = 1;
    depthInfo.arrayLayers = 1;
    depthInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    depthInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    depthInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    check(vmaCreateImage(allocator_, &depthInfo, &allocation, &depth_, &depthAllocation_, nullptr), "Create depth buffer");
    VkImageViewCreateInfo depthView{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    depthView.image = depth_;
    depthView.viewType = VK_IMAGE_VIEW_TYPE_2D;
    depthView.format = depthInfo.format;
    depthView.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device_, &depthView, nullptr, &depthView_), "Create depth view");
    waterOcclusionKnown_ = false;
    waterOcclusionPending_ = false;
    createPipeline(false);
    createPipeline(false, false, false, false, true);
    if (wireframeSupported_) createPipeline(false, false, false, true);
    createPipeline(false, false, true);
    createWaterPipeline();
    createPipeline(true);
    createPipeline(false, true);
    createGrassPipeline();
    createSkyPipeline();
    createCharacterPipeline();
    createShadowPipelines();
    createFrameTargets();
    if (visorOverlay_) visorOverlay_->bind(colorFormat_);
    ++swapchainGeneration_;
    spdlog::info("Swapchain #{}: {} x {}, {} images", swapchainGeneration_, extent_.width, extent_.height, count);
    return true;
}

void VulkanRenderer::destroySwapchain() {
    if (wirePipeline_) vkDestroyPipeline(device_, wirePipeline_, nullptr);
    wirePipeline_ = VK_NULL_HANDLE;
    if (detailedPipeline_) vkDestroyPipeline(device_, detailedPipeline_, nullptr);
    detailedPipeline_ = VK_NULL_HANDLE;
    if (rockPipeline_) vkDestroyPipeline(device_, rockPipeline_, nullptr);
    rockPipeline_ = VK_NULL_HANDLE;
    if (orbitPipeline_) vkDestroyPipeline(device_, orbitPipeline_, nullptr);
    orbitPipeline_ = VK_NULL_HANDLE;
    if (shadowRockPipeline_) vkDestroyPipeline(device_, shadowRockPipeline_, nullptr);
    shadowRockPipeline_ = VK_NULL_HANDLE;
    if (visorOverlay_) visorOverlay_->unbind();
    destroyFrameTargets();
    if (pipeline_) vkDestroyPipeline(device_, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
    if (waterPipeline_) vkDestroyPipeline(device_, waterPipeline_, nullptr);
    waterPipeline_ = VK_NULL_HANDLE;
    if (companionPipeline_) vkDestroyPipeline(device_, companionPipeline_, nullptr);
    companionPipeline_ = VK_NULL_HANDLE;
    if (foliagePipeline_) vkDestroyPipeline(device_, foliagePipeline_, nullptr);
    foliagePipeline_ = VK_NULL_HANDLE;
    if (grassPipeline_) vkDestroyPipeline(device_, grassPipeline_, nullptr);
    grassPipeline_ = VK_NULL_HANDLE;
    if (skyPipeline_) vkDestroyPipeline(device_, skyPipeline_, nullptr);
    skyPipeline_ = VK_NULL_HANDLE;
    if (shadowTerrainPipeline_) vkDestroyPipeline(device_, shadowTerrainPipeline_, nullptr);
    shadowTerrainPipeline_ = VK_NULL_HANDLE;
    if (shadowFoliagePipeline_) vkDestroyPipeline(device_, shadowFoliagePipeline_, nullptr);
    shadowFoliagePipeline_ = VK_NULL_HANDLE;
    if (characterPipeline_) vkDestroyPipeline(device_, characterPipeline_, nullptr);
    characterPipeline_ = VK_NULL_HANDLE;
    if (shadowCharacterPipeline_) vkDestroyPipeline(device_, shadowCharacterPipeline_, nullptr);
    shadowCharacterPipeline_ = VK_NULL_HANDLE;
    if (depthView_) vkDestroyImageView(device_, depthView_, nullptr);
    depthView_ = VK_NULL_HANDLE;
    if (depth_) vmaDestroyImage(allocator_, depth_, depthAllocation_);
    depth_ = VK_NULL_HANDLE;
    depthAllocation_ = nullptr;
    depthInitialized_ = false;
    for (const auto view : imageViews_) if (view) vkDestroyImageView(device_, view, nullptr);
    for (const auto semaphore : presentSemaphores_) if (semaphore) vkDestroySemaphore(device_, semaphore, nullptr);
    imageViews_.clear();
    presentSemaphores_.clear();
    images_.clear();
    imageInitialized_.clear();
    if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
}

void VulkanRenderer::saveCapture(const std::filesystem::path& path) {
    check(vmaInvalidateAllocation(allocator_, capture_.allocation, 0, VK_WHOLE_SIZE), "Read screenshot memory");
    const auto format = colorFormat_ == VK_FORMAT_B8G8R8A8_SRGB ? SDL_PIXELFORMAT_BGRA32 : SDL_PIXELFORMAT_RGBA32;
    SDL_Surface* surface = SDL_CreateSurfaceFrom(int(extent_.width), int(extent_.height), format, capture_.mapped, int(extent_.width * 4));
    if (!surface) throw std::runtime_error(SDL_GetError());
    const bool saved = SDL_SaveBMP(surface, path.string().c_str());
    SDL_DestroySurface(surface);
    if (!saved) throw std::runtime_error(SDL_GetError());
    spdlog::info("Screenshot: {}", path.string());
}

namespace {

// Reports the support status of one extension name.
void reportExtension(const char* name, bool have) {
    spdlog::info("  {:44s} {}", name, have ? "SUPPORTED" : "-");
}

} // namespace

// Static capability enumeration: instance + physical device + layers only.
// No logical device is created and no work is submitted, so this is safe to run
// headless and cannot trigger a device loss. Closes audit items 3 & 5.
// (Free function; does not touch VulkanRenderer state.)
void listVulkanCapabilities() {
    check(volkInitialize(), "Load Vulkan");
    std::vector<std::string> wantExt = {
        "VK_EXT_device_fault", "VK_EXT_debug_marker", "VK_EXT_validation_features",
        "VK_EXT_tooling_info", "VK_EXT_swapchain", "VK_EXT_dynamic_rendering_local_read",
        "VK_KHR_swapchain", "VK_KHR_dynamic_rendering", "VK_EXT_synchronization2",
    };

    std::uint32_t count = 0;
    check(vkEnumerateInstanceLayerProperties(&count, nullptr), "Enumerate instance layers");
    std::vector<VkLayerProperties> layers(count);
    check(vkEnumerateInstanceLayerProperties(&count, layers.data()), "Read instance layers");

    std::uint32_t instExtCount = 0;
    check(vkEnumerateInstanceExtensionProperties(nullptr, &instExtCount, nullptr), "Enumerate instance extensions");
    std::vector<VkExtensionProperties> instExt(instExtCount);
    check(vkEnumerateInstanceExtensionProperties(nullptr, &instExtCount, instExt.data()), "Read instance extensions");
    const auto haveInst = [&](const char* name) {
        return std::any_of(instExt.begin(), instExt.end(), [&](const auto& e) { return std::strcmp(e.extensionName, name) == 0; });
    };

    VkInstance instance{};
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "FITS capability probe";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    check(vkCreateInstance(&info, nullptr, &instance), "Create probe instance");
    volkLoadInstance(instance);

    std::uint32_t devCount = 0;
    check(vkEnumeratePhysicalDevices(instance, &devCount, nullptr), "Enumerate GPUs");
    std::vector<VkPhysicalDevice> devices(devCount);
    check(vkEnumeratePhysicalDevices(instance, &devCount, devices.data()), "Read GPUs");

    spdlog::info("=== VULKAN CAPABILITIES (instance/device enumeration, NO logical device, NO render) ===");
    spdlog::info("instance layers:");
    if (layers.empty()) spdlog::info("  (none)");
    for (const auto& l : layers)
        spdlog::info("  {:44s} api v{}.{} {}", l.layerName, l.specVersion / 10000, (l.specVersion / 100) % 100, l.description ? l.description : "");
    spdlog::info("instance extensions of interest:");
    for (const auto& name : wantExt) reportExtension(name.c_str(), haveInst(name.c_str()));
    for (std::uint32_t i = 0; i < devCount; ++i) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(devices[i], &props);
        spdlog::info("GPU[{}]: {} (type {})", i, props.deviceName, int(props.deviceType));
        std::uint32_t dExtCount = 0;
        check(vkEnumerateDeviceExtensionProperties(devices[i], nullptr, &dExtCount, nullptr), "Enumerate GPU extensions");
        std::vector<VkExtensionProperties> dExt(dExtCount);
        check(vkEnumerateDeviceExtensionProperties(devices[i], nullptr, &dExtCount, dExt.data()), "Read GPU extensions");
        const auto haveDev = [&](const char* name) {
            return std::any_of(dExt.begin(), dExt.end(), [&](const auto& e) { return std::strcmp(e.extensionName, name) == 0; });
        };
        spdlog::info("  device extensions of interest:");
        for (const auto& name : wantExt) reportExtension(name.c_str(), haveDev(name.c_str()));
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        features.pNext = &f13;
        vkGetPhysicalDeviceFeatures2(devices[i], &features);
        spdlog::info("  features: dynamicRendering={} sync2={} demote={}",
            f13.dynamicRendering ? "y" : "n", f13.synchronization2 ? "y" : "n", f13.shaderDemoteToHelperInvocation ? "y" : "n");
    }
    spdlog::info("validation layer present: {}",
        std::any_of(layers.begin(), layers.end(), [](const auto& l) { return std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0; }) ? "yes" : "NO");
    spdlog::info("=== END ===");
    vkDestroyInstance(instance, nullptr);
}

}
