#include "world/TreeLibrary.h"
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace fits {
namespace {

struct PackHeader {
    char magic[8];
    std::uint32_t version;
    std::uint32_t species;
    std::uint32_t variants;
    std::uint32_t lods;
    std::uint32_t vertexStride;
    std::uint32_t indexSize;
    std::uint32_t textureCount;
    std::uint32_t reserved[7];
};
static_assert(sizeof(PackHeader) == 64);

}

void TreeLibrary::load(const std::filesystem::path& packPath) {
    std::ifstream file(packPath, std::ios::binary);
    if (!file) throw std::runtime_error("Tree pack not found: " + packPath.string());
    PackHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (!file || std::strncmp(header.magic, "FITSTREE", 8) != 0 || header.version != 1)
        throw std::runtime_error("Invalid tree pack header");
    if (header.species != kSpecies || header.variants != kVariants || header.lods != kLods || header.vertexStride != 36 || header.indexSize != 4)
        throw std::runtime_error("Unexpected tree pack layout");

    impostorAlbedo_.clear();
    impostorNormals_.clear();
    vertices_.clear();
    indices_.clear();
    for (std::uint32_t i = 0; i < header.textureCount; ++i) {
        std::uint32_t meta[8]{};
        file.read(reinterpret_cast<char*>(meta), 32);
        TreeTextureLayer layer;
        layer.width = meta[0];
        layer.height = meta[1];
        layer.rgba.resize(meta[2]);
        file.read(reinterpret_cast<char*>(layer.rgba.data()), layer.rgba.size());
        if (!file) throw std::runtime_error("Truncated tree texture");
        const int species = int(meta[4]);
        if (species < 0 || species >= kSpecies) throw std::runtime_error("Bad tree texture species");
        if (meta[3] == 0) bark_[species] = std::move(layer);
        else leaf_[species] = std::move(layer);
    }

    const std::uint32_t meshCount = header.species * header.variants * header.lods;
    for (std::uint32_t i = 0; i < meshCount; ++i) {
        std::uint32_t meta[8]{};
        file.read(reinterpret_cast<char*>(meta), 32);
        const int species = int(meta[0]), variant = int(meta[1]), lod = int(meta[2]);
        if (species < 0 || species >= kSpecies || variant < 0 || variant >= kVariants || lod < 0 || lod >= kLods)
            throw std::runtime_error("Bad tree mesh identity");
        TreeLodMesh mesh;
        mesh.vertexFirst = std::uint32_t(vertices_.size());
        mesh.vertexCount = meta[3];
        mesh.indexFirst = std::uint32_t(indices_.size());
        mesh.indexCount = meta[4];
        mesh.radius = reinterpret_cast<float&>(meta[5]);
        mesh.height = reinterpret_cast<float&>(meta[6]);
        vertices_.resize(vertices_.size() + mesh.vertexCount);
        indices_.resize(indices_.size() + mesh.indexCount);
        file.read(reinterpret_cast<char*>(vertices_.data() + mesh.vertexFirst), mesh.vertexCount * sizeof(TreeVertex));
        file.read(reinterpret_cast<char*>(indices_.data() + mesh.indexFirst), mesh.indexCount * sizeof(std::uint32_t));
        if (!file) throw std::runtime_error("Truncated tree mesh");
        for (std::uint32_t n = 0; n < mesh.indexCount; ++n) indices_[mesh.indexFirst + n] += mesh.vertexFirst;
        meshes_[species][variant][lod] = mesh;
    }
}

const TreeLodMesh& TreeLibrary::mesh(int species, int variant, int lod) const {
    return meshes_[species][variant][lod];
}

int pickTreeLod(float pixels) {
    if (pixels >= 650) return 0;
    if (pixels >= 280) return 1;
    if (pixels >= 110) return 2;
    if (pixels >= 45) return 3;
    if (pixels >= 14) return 4;
    if (pixels >= 1.5f) return 5;
    return 6;
}

TreeSpecies pickSpecies(const ClimateSample& climate, double chance) {
    float cursor = 0;
    for (int i = 0; i < TreeLibrary::kSpecies; ++i) {
        cursor += climate.speciesWeights[i];
        if (chance <= cursor) return TreeSpecies(i);
    }
    return TreeSpecies::Pine;
}

}
