#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace fits {

struct GrassVertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    float wind;
};
static_assert(sizeof(GrassVertex) == 36);

struct GrassMesh {
    std::uint32_t vertexFirst = 0;
    std::uint32_t vertexCount = 0;
    std::uint32_t indexFirst = 0;
    std::uint32_t indexCount = 0;
    float radius = 0;
    float height = 0;
};
static_assert(sizeof(GrassMesh) == 24);

class GrassLibrary {
public:
    static constexpr int kSpecies = 5;
    static constexpr int kVariants = 8;
    static constexpr int kLods = 3;
    static constexpr int kTextureLayers = kSpecies * 2;
    static constexpr std::uint32_t kTextureSize = 1024;
    static constexpr std::uint32_t kMipLevels = 8;
    static constexpr int kVariantCount[kSpecies] = {8, 8, 6, 8, 5};

    void load(const std::filesystem::path& packPath, const std::filesystem::path& modelsRoot);
    bool loaded() const { return !vertices_.empty() && !albedo_.empty(); }
    const GrassMesh& mesh(int species, int variant, int lod) const;
    const std::vector<GrassVertex>& vertices() const { return vertices_; }
    const std::vector<std::uint32_t>& indices() const { return indices_; }
    const std::vector<std::uint8_t>& albedo() const { return albedo_; }
    std::uint32_t layerMipBytes() const { return layerMipBytes_; }

private:
    std::vector<GrassVertex> vertices_;
    std::vector<std::uint32_t> indices_;
    GrassMesh meshes_[kSpecies][kVariants][kLods]{};
    std::vector<std::uint8_t> albedo_;
    std::uint32_t layerMipBytes_ = 0;
};

}
