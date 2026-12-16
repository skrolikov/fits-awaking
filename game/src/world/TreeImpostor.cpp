#include "world/TreeLibrary.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>
#include <glm/common.hpp>

namespace fits {
namespace {

struct ImpostorPixel {
    glm::vec3 color{};
    glm::vec3 normal{};
    float coverage = 0.0f;
};

float srgbToLinear(std::uint8_t value) {
    static const auto table = [] {
        std::array<float, 256> result{};
        for (int i = 0; i < 256; ++i) {
            const float x = float(i) / 255.0f;
            result[std::size_t(i)] = x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
        }
        return result;
    }();
    return table[value];
}

std::uint8_t byte(float value) {
    return std::uint8_t(std::clamp(std::lround(value * 255.0f), 0l, 255l));
}

float linearToSrgb(float x) {
    return x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
}

float edge(glm::vec2 a, glm::vec2 b, glm::vec2 p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

void appendMip(std::vector<std::uint8_t>& colors, std::vector<std::uint8_t>& normals,
    const std::vector<ImpostorPixel>& pixels) {
    for (const auto& pixel : pixels) {
        colors.insert(colors.end(), {byte(linearToSrgb(pixel.color.r)), byte(linearToSrgb(pixel.color.g)),
            byte(linearToSrgb(pixel.color.b)), byte(pixel.coverage)});
        const auto n = glm::dot(pixel.normal, pixel.normal) > 1e-8f ? glm::normalize(pixel.normal) : glm::vec3(0, 0, 1);
        normals.insert(normals.end(), {byte(n.x * 0.5f + 0.5f), byte(n.y * 0.5f + 0.5f), byte(n.z * 0.5f + 0.5f), 255});
    }
}

std::vector<ImpostorPixel> reduce(const std::vector<ImpostorPixel>& source, int size) {
    const int targetSize = size / 2;
    std::vector<ImpostorPixel> target(std::size_t(targetSize) * targetSize);
    for (int y = 0; y < targetSize; ++y) {
        for (int x = 0; x < targetSize; ++x) {
            auto& result = target[std::size_t(y * targetSize + x)];
            for (int oy = 0; oy < 2; ++oy) {
                for (int ox = 0; ox < 2; ++ox) {
                    const auto& sample = source[std::size_t((y * 2 + oy) * size + x * 2 + ox)];
                    result.color += sample.color * sample.coverage;
                    result.normal += sample.normal * sample.coverage;
                    result.coverage += sample.coverage;
                }
            }
            if (result.coverage > 0.0f) {
                result.color /= result.coverage;
                result.normal /= result.coverage;
            }
            result.coverage *= 0.25f;
        }
    }
    return target;
}

}

void TreeLibrary::buildImpostors() {
    if (!impostorAlbedo_.empty()) return;
    impostorAlbedo_.clear();
    impostorNormals_.clear();
    impostorAlbedo_.reserve(std::size_t(kSpecies * kVariants) * kImpostorMipBytes);
    impostorNormals_.reserve(impostorAlbedo_.capacity());
    constexpr int bakeSize = kImpostorSize * 2;
    for (int species = 0; species < kSpecies; ++species) {
        for (int variant = 0; variant < kVariants; ++variant) {
            const auto source = meshes_[species][variant][2];
            glm::vec2 lo(std::numeric_limits<float>::max());
            glm::vec2 hi(-std::numeric_limits<float>::max());
            for (std::uint32_t i = 0; i < source.vertexCount; ++i) {
                const auto& p = vertices_[source.vertexFirst + i].position;
                lo = glm::min(lo, glm::vec2(p.x, p.y));
                hi = glm::max(hi, glm::vec2(p.x, p.y));
            }
            const auto margin = (hi - lo) * 0.02f;
            lo -= margin;
            hi += margin;
            std::vector<ImpostorPixel> pixels(std::size_t(bakeSize) * bakeSize);
            std::vector<float> depth(pixels.size(), -std::numeric_limits<float>::max());
            auto project = [&](const TreeVertex& v) {
                auto uv = (glm::vec2(v.position.x, v.position.y) - lo) / (hi - lo);
                uv.y = 1.0f - uv.y;
                return uv * float(bakeSize);
            };
            for (std::uint32_t i = 0; i + 2 < source.indexCount; i += 3) {
                const auto a = vertices_[indices_[source.indexFirst + i]];
                const auto b = vertices_[indices_[source.indexFirst + i + 1]];
                const auto c = vertices_[indices_[source.indexFirst + i + 2]];
                const auto pa = project(a), pb = project(b), pc = project(c);
                const float area = edge(pa, pb, pc);
                if (std::abs(area) < 1e-7f) continue;
                const auto minimum = glm::floor(glm::min(pa, glm::min(pb, pc)));
                const auto maximum = glm::ceil(glm::max(pa, glm::max(pb, pc)));
                const auto& texture = a.part > 0.5f ? leaf_[species] : bark_[species];
                for (int y = std::max(int(minimum.y), 0); y <= std::min(int(maximum.y), bakeSize - 1); ++y) {
                    for (int x = std::max(int(minimum.x), 0); x <= std::min(int(maximum.x), bakeSize - 1); ++x) {
                        const glm::vec2 p(float(x) + 0.5f, float(y) + 0.5f);
                        const float wa = edge(pb, pc, p) / area;
                        const float wb = edge(pc, pa, p) / area;
                        const float wc = 1.0f - wa - wb;
                        if (std::min(wa, std::min(wb, wc)) < 0.0f) continue;
                        const auto index = std::size_t(y * bakeSize + x);
                        const float z = a.position.z * wa + b.position.z * wb + c.position.z * wc;
                        if (z <= depth[index]) continue;
                        const auto uv = glm::fract(a.uv * wa + b.uv * wb + c.uv * wc);
                        const auto tx = std::min(std::uint32_t(uv.x * texture.width), texture.width - 1);
                        const auto ty = std::min(std::uint32_t(uv.y * texture.height), texture.height - 1);
                        const auto* texel = texture.rgba.data() + (std::size_t(ty) * texture.width + tx) * 4;
                        if (a.part > 0.5f && texel[3] < 123) continue;
                        depth[index] = z;
                        pixels[index] = {{srgbToLinear(texel[0]), srgbToLinear(texel[1]), srgbToLinear(texel[2])},
                            a.normal * wa + b.normal * wb + c.normal * wc, 1.0f};
                    }
                }
            }
            pixels = reduce(pixels, bakeSize);
            int size = kImpostorSize;
            for (int mip = 0; mip < kImpostorMips; ++mip) {
                appendMip(impostorAlbedo_, impostorNormals_, pixels);
                if (size > 1) { pixels = reduce(pixels, size); size /= 2; }
            }
            TreeLodMesh card;
            card.vertexFirst = std::uint32_t(vertices_.size());
            card.vertexCount = 4;
            card.indexFirst = std::uint32_t(indices_.size());
            card.indexCount = 6;
            card.height = hi.y - lo.y;
            card.radius = source.radius;
            vertices_.insert(vertices_.end(), {
                {{lo.x, lo.y, 0}, {}, {0, 1}, 2}, {{hi.x, lo.y, 0}, {}, {1, 1}, 2},
                {{hi.x, hi.y, 0}, {}, {1, 0}, 2}, {{lo.x, hi.y, 0}, {}, {0, 0}, 2}});
            const auto base = card.vertexFirst;
            indices_.insert(indices_.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            meshes_[species][variant][4] = meshes_[species][variant][5] = card;
        }
    }
}

}
