#define NOMINMAX
#include "world/GrassLibrary.h"

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace fits {
namespace {

using Microsoft::WRL::ComPtr;

struct Rgba {
    std::vector<std::uint8_t> pixels;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

void comInit() {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) throw std::runtime_error("COM init failed");
}

Rgba loadPng(const std::filesystem::path& path) {
    comInit();
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()))))
        throw std::runtime_error("WIC factory failed");
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf())))
        throw std::runtime_error("Grass texture missing: " + path.string());
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) throw std::runtime_error("Grass texture frame failed");
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf()))) throw std::runtime_error("WIC converter failed");
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        throw std::runtime_error("WIC convert failed");
    UINT width = 0, height = 0;
    converter->GetSize(&width, &height);
    Rgba image;
    image.width = width;
    image.height = height;
    image.pixels.resize(std::size_t(width) * height * 4);
    if (FAILED(converter->CopyPixels(nullptr, width * 4, UINT(image.pixels.size()), image.pixels.data())))
        throw std::runtime_error("WIC copy failed");
    return image;
}

Rgba downscale(const Rgba& src, std::uint32_t size) {
    if (src.width == size && src.height == size) return src;
    Rgba dst;
    dst.width = dst.height = size;
    dst.pixels.assign(std::size_t(size) * size * 4, 0);
    for (std::uint32_t y = 0; y < size; ++y) {
        for (std::uint32_t x = 0; x < size; ++x) {
            const std::uint32_t x0 = x * src.width / size;
            const std::uint32_t x1 = std::max(x0 + 1, (x + 1) * src.width / size);
            const std::uint32_t y0 = y * src.height / size;
            const std::uint32_t y1 = std::max(y0 + 1, (y + 1) * src.height / size);
            float r = 0, g = 0, b = 0, a = 0, w = 0;
            for (std::uint32_t yy = y0; yy < y1; ++yy) {
                for (std::uint32_t xx = x0; xx < x1; ++xx) {
                    const auto* p = src.pixels.data() + (std::size_t(yy) * src.width + xx) * 4;
                    const float alpha = p[3] / 255.0f;
                    r += p[0] * alpha;
                    g += p[1] * alpha;
                    b += p[2] * alpha;
                    a += alpha;
                    w += 1;
                }
            }
            auto* o = dst.pixels.data() + (std::size_t(y) * size + x) * 4;
            o[0] = a > 0 ? std::uint8_t(std::min(255.0f, r / a)) : 0;
            o[1] = a > 0 ? std::uint8_t(std::min(255.0f, g / a)) : 0;
            o[2] = a > 0 ? std::uint8_t(std::min(255.0f, b / a)) : 0;
            o[3] = std::uint8_t(std::min(255.0f, a / w * 255.0f));
        }
    }
    return dst;
}

void appendMips(std::vector<std::uint8_t>& payload, Rgba image) {
    payload.insert(payload.end(), image.pixels.begin(), image.pixels.end());
    while (image.width > 8) {
        const std::uint32_t size = image.width / 2;
        Rgba next;
        next.width = next.height = size;
        next.pixels.resize(std::size_t(size) * size * 4);
        for (std::uint32_t y = 0; y < size; ++y) {
            for (std::uint32_t x = 0; x < size; ++x) {
                float r = 0, g = 0, b = 0, a = 0;
                for (int oy = 0; oy < 2; ++oy) {
                    for (int ox = 0; ox < 2; ++ox) {
                        const auto* p = image.pixels.data() + (std::size_t(y * 2 + oy) * image.width + x * 2 + ox) * 4;
                        const float alpha = p[3] / 255.0f;
                        r += p[0] * alpha;
                        g += p[1] * alpha;
                        b += p[2] * alpha;
                        a += alpha;
                    }
                }
                auto* o = next.pixels.data() + (std::size_t(y) * size + x) * 4;
                o[0] = a > 0 ? std::uint8_t(std::min(255.0f, r / a)) : 0;
                o[1] = a > 0 ? std::uint8_t(std::min(255.0f, g / a)) : 0;
                o[2] = a > 0 ? std::uint8_t(std::min(255.0f, b / a)) : 0;
                o[3] = std::uint8_t(std::min(255.0f, a * 0.25f * 255.0f));
            }
        }
        payload.insert(payload.end(), next.pixels.begin(), next.pixels.end());
        image = std::move(next);
    }
}

}

const GrassMesh& GrassLibrary::mesh(int species, int variant, int lod) const {
    return meshes_[species][variant][lod];
}

void GrassLibrary::load(const std::filesystem::path& packPath, const std::filesystem::path& modelsRoot) {
    std::ifstream file(packPath, std::ios::binary);
    if (!file) throw std::runtime_error("Grass pack missing: " + packPath.string());
    char magic[8]{};
    file.read(magic, 8);
    if (std::string(magic, 8) != "FITSGRS1") throw std::runtime_error("Unexpected grass pack");
    std::uint32_t species = 0, variants = 0, lods = 0, vertexCount = 0, indexCount = 0;
    file.read(reinterpret_cast<char*>(&species), 4);
    file.read(reinterpret_cast<char*>(&variants), 4);
    file.read(reinterpret_cast<char*>(&lods), 4);
    file.read(reinterpret_cast<char*>(&vertexCount), 4);
    file.read(reinterpret_cast<char*>(&indexCount), 4);
    if (species != kSpecies || variants != kVariants || lods != kLods)
        throw std::runtime_error("Unexpected grass pack layout");
    for (int s = 0; s < kSpecies; ++s)
        for (int v = 0; v < kVariants; ++v)
            for (int l = 0; l < kLods; ++l)
                file.read(reinterpret_cast<char*>(&meshes_[s][v][l]), sizeof(GrassMesh));
    vertices_.resize(vertexCount);
    indices_.resize(indexCount);
    file.read(reinterpret_cast<char*>(vertices_.data()), vertexCount * sizeof(GrassVertex));
    file.read(reinterpret_cast<char*>(indices_.data()), indexCount * sizeof(std::uint32_t));
    if (!file) throw std::runtime_error("Truncated grass pack");

    const std::array<std::pair<const char*, const char*>, kSpecies> sources{{
        {"kikuyu_grass_wiljearqx_ue_mid", "wiljearqx"},
        {"wild_grass_vlkhcbxia_ue_mid", "vlkhcbxia"},
        {"ribbon_grass_tbdpec3r_ue_mid", "tbdpec3r"},
        {"wild_grass_vczndjqja_ue_mid", "vczndjqja"},
        {"dry_grass_tbbqejqr_ue_mid", "tbbqejqr"},
    }};
    std::uint32_t w = kTextureSize;
    layerMipBytes_ = 0;
    for (std::uint32_t mip = 0; mip < kMipLevels; ++mip) {
        layerMipBytes_ += w * w * 4;
        w = std::max(1u, w >> 1);
    }
    albedo_.clear();
    albedo_.reserve(std::size_t(layerMipBytes_) * kTextureLayers);
    for (const auto& [dir, id] : sources) {
        const auto folder = modelsRoot / dir / "Textures";
        const auto mesh = folder / ("T_" + std::string(id) + "_2K_B-O.png");
        const auto board = folder / ("T_" + std::string(id) + "_2K_Billboard_B-O.png");
        appendMips(albedo_, downscale(loadPng(mesh), kTextureSize));
        appendMips(albedo_, downscale(loadPng(board), kTextureSize));
    }
    if (albedo_.size() != std::size_t(layerMipBytes_) * kTextureLayers)
        throw std::runtime_error("Grass albedo mip chain has the wrong size");
}

}
