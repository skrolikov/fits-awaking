#pragma once

#include "ui/VisorMenu.h"
#include <volk.h>
#include <vk_mem_alloc.h>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fits {

class VisorOverlay {
public:
    VisorOverlay(VkDevice device, VmaAllocator allocator, VkQueue queue, VkCommandPool pool, const std::filesystem::path& shaders);
    ~VisorOverlay();
    VisorOverlay(const VisorOverlay&) = delete;
    VisorOverlay& operator=(const VisorOverlay&) = delete;
    void bind(VkFormat format);
    void unbind() noexcept;
    void record(VkCommandBuffer command, VkImageView target, VkExtent2D extent, const VisorFrame& frame);

private:
    struct Glyph {
        float u0 = 0;
        float v0 = 0;
        float u1 = 0;
        float v1 = 0;
        float x = 0;
        float y = 0;
        float w = 0;
        float h = 0;
        float advance = 0;
        bool drawn = false;
    };
    struct Vertex {
        float x, y, u, v, r, g, b, a;
    };

    void bakeFont();
    void uploadFont(VkQueue queue, VkCommandPool pool);
    void createPipeline();
    void destroyFont() noexcept;
    const Glyph* findGlyph(char32_t codepoint) const;
    float measureText(std::string_view text, float scale, float tracking) const;
    void appendText(std::vector<Vertex>& vertices, const VisorDraw& draw) const;
    void pushQuad(std::vector<Vertex>& vertices, float x, float y, float w, float h, float u0, float v0, float u1, float v1, float r, float g, float b, float a) const;

    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = nullptr;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkBuffer vertices_ = VK_NULL_HANDLE;
    VmaAllocation vertexMemory_ = nullptr;
    void* vertexMapped_ = nullptr;
    VkImage font_ = VK_NULL_HANDLE;
    VkImageView fontView_ = VK_NULL_HANDLE;
    VmaAllocation fontMemory_ = nullptr;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkShaderModule vertexShader_ = VK_NULL_HANDLE;
    VkShaderModule fragmentShader_ = VK_NULL_HANDLE;
    std::unordered_map<char32_t, Glyph> glyphs_;
    std::vector<std::uint8_t> fontPixels_;
    float em_ = 32;
    float whiteU_ = 0;
    float whiteV_ = 0;
    static constexpr std::uint32_t kAtlas = 1024;
    static constexpr std::uint32_t kMaxVertices = 16384;
};

}
