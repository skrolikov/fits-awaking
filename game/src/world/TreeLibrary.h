#pragma once

#include "world/Climate.h"
#include <filesystem>
#include <string>
#include <vector>

namespace fits {

struct TreeVertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    float part;
};
static_assert(sizeof(TreeVertex) == 36);

struct TreeLodMesh {
    std::uint32_t vertexFirst = 0;
    std::uint32_t vertexCount = 0;
    std::uint32_t indexFirst = 0;
    std::uint32_t indexCount = 0;
    float radius = 1;
    float height = 1;
};

struct TreeTextureLayer {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

class TreeLibrary {
public:
    static constexpr int kSpecies = 7;
    static constexpr int kVariants = 6;
    static constexpr int kLods = 6;
    static constexpr int kImpostorSize = 128;
    static constexpr int kImpostorMips = 8;
    static constexpr int kImpostorMipBytes = 87380;

    void load(const std::filesystem::path& packPath);
    void buildImpostors();
    const std::vector<std::uint8_t>& impostorAlbedo() const { return impostorAlbedo_; }
    const std::vector<std::uint8_t>& impostorNormals() const { return impostorNormals_; }
    bool loaded() const { return !vertices_.empty(); }
    const TreeLodMesh& mesh(int species, int variant, int lod) const;
    const std::vector<TreeVertex>& vertices() const { return vertices_; }
    const std::vector<std::uint32_t>& indices() const { return indices_; }
    const TreeTextureLayer& bark(int species) const { return bark_[species]; }
    const TreeTextureLayer& leaf(int species) const { return leaf_[species]; }

private:
    std::vector<TreeVertex> vertices_;
    std::vector<std::uint32_t> indices_;
    TreeLodMesh meshes_[kSpecies][kVariants][kLods]{};
    TreeTextureLayer bark_[kSpecies]{};
    TreeTextureLayer leaf_[kSpecies]{};
    std::vector<std::uint8_t> impostorAlbedo_;
    std::vector<std::uint8_t> impostorNormals_;
};

int pickTreeLod(float pixels);
TreeSpecies pickSpecies(const ClimateSample& climate, double chance);

}
