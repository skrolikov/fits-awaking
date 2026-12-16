#define NOMINMAX
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <iterator>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

struct Image {
    std::uint32_t size = 0;
    std::vector<std::uint8_t> pixels;
};

struct PackHeader {
    char magic[8];
    std::uint32_t version;
    std::uint32_t layers;
    std::uint32_t baseSize;
    std::uint32_t mipLevels;
    std::uint32_t mipByteSize;
    std::uint32_t reserved[9];
};
static_assert(sizeof(PackHeader) == 64);

Image loadScaled(IWICImagingFactory* factory, const std::filesystem::path& path, std::uint32_t size) {
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf())))
        throw std::runtime_error("Missing texture: " + path.string());
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) throw std::runtime_error("Texture frame failed: " + path.string());
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf()))) throw std::runtime_error("WIC converter failed");
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        throw std::runtime_error("WIC convert failed");
    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(factory->CreateBitmapScaler(scaler.GetAddressOf()))) throw std::runtime_error("WIC scaler failed");
    if (FAILED(scaler->Initialize(converter.Get(), size, size, WICBitmapInterpolationModeHighQualityCubic)))
        throw std::runtime_error("WIC scale failed");
    Image image;
    image.size = size;
    image.pixels.resize(std::size_t(size) * size * 4);
    if (FAILED(scaler->CopyPixels(nullptr, size * 4, static_cast<UINT>(image.pixels.size()), image.pixels.data())))
        throw std::runtime_error("WIC copy failed");
    return image;
}

Image solid(std::uint32_t size, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    Image image;
    image.size = size;
    image.pixels.assign(std::size_t(size) * size * 4, 0);
    for (std::size_t i = 0; i < image.pixels.size(); i += 4) {
        image.pixels[i] = r;
        image.pixels[i + 1] = g;
        image.pixels[i + 2] = b;
        image.pixels[i + 3] = a;
    }
    return image;
}

Image loadOr(IWICImagingFactory* factory, const std::filesystem::path& path, std::uint32_t size, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    if (!std::filesystem::exists(path)) return solid(size, r, g, b, a);
    return loadScaled(factory, path, size);
}

double decodeSrgb(double value) {
    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

double encodeSrgb(double value) {
    return value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
}

Image downsample(const Image& image, bool albedo) {
    const auto size = std::max(1u, image.size / 2);
    Image next = solid(size, 0, 0, 0, 0);
    for (std::uint32_t y = 0; y < size; ++y) {
        for (std::uint32_t x = 0; x < size; ++x) {
            double sums[4]{}, normalZ = 0;
            for (int oy = 0; oy < 2; ++oy) {
                for (int ox = 0; ox < 2; ++ox) {
                    const auto* pixel = image.pixels.data() + (std::size_t(y * 2 + oy) * image.size + x * 2 + ox) * 4;
                    if (albedo) {
                        for (int channel = 0; channel < 3; ++channel) sums[channel] += decodeSrgb(pixel[channel] / 255.0);
                        sums[3] += std::pow(pixel[3] / 255.0, 2.0);
                    } else {
                        const double nx = pixel[0] / 127.5 - 1.0, ny = pixel[1] / 127.5 - 1.0;
                        sums[0] += nx; sums[1] += ny;
                        normalZ += std::sqrt(std::max(0.0, 1.0 - nx * nx - ny * ny));
                        sums[2] += pixel[2] / 255.0; sums[3] += pixel[3] / 255.0;
                    }
                }
            }
            auto* pixel = next.pixels.data() + (std::size_t(y) * size + x) * 4;
            if (albedo) {
                for (int channel = 0; channel < 3; ++channel) pixel[channel] = std::uint8_t(std::clamp(encodeSrgb(sums[channel] * 0.25), 0.0, 1.0) * 255.0);
                pixel[3] = std::uint8_t(std::sqrt(sums[3] * 0.25) * 255.0);
            } else {
                const double length = std::max(1e-8, std::sqrt(sums[0] * sums[0] + sums[1] * sums[1] + normalZ * normalZ));
                pixel[0] = std::uint8_t(std::clamp(sums[0] / length * 0.5 + 0.5, 0.0, 1.0) * 255.0);
                pixel[1] = std::uint8_t(std::clamp(sums[1] / length * 0.5 + 0.5, 0.0, 1.0) * 255.0);
                pixel[2] = std::uint8_t(sums[2] * 0.25 * 255.0);
                pixel[3] = std::uint8_t(sums[3] * 0.25 * 255.0);
            }
        }
    }
    return next;
}

void appendMips(std::vector<std::uint8_t>& payload, Image image, std::uint32_t mipLevels, bool albedo) {
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        payload.insert(payload.end(), image.pixels.begin(), image.pixels.end());
        if (image.size > 1) image = downsample(image, albedo);
    }
}

Image packAlbedo(const Image& color, const Image& roughness) {
    Image packed = color;
    for (std::size_t i = 0; i < packed.pixels.size(); i += 4)
        packed.pixels[i + 3] = roughness.pixels[i];
    return packed;
}

Image packNormal(const Image& normal, const Image& height, const Image& ao) {
    Image packed = normal;
    for (std::size_t i = 0; i < packed.pixels.size(); i += 4) {
        packed.pixels[i + 2] = height.pixels[i];
        packed.pixels[i + 3] = ao.pixels[i];
    }
    return packed;
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: bake_terrain_pack <textures root> <terrain.pack>\n";
        return 2;
    }
    const std::filesystem::path root = argv[1];
    const std::filesystem::path output = argv[2];
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) throw std::runtime_error("COM init failed");
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()))))
        throw std::runtime_error("WIC factory failed");

    const char* sets[] = {
#define FITS_MATERIAL(id, path, tile, relief, directional, role) path,
#include "../../src/world/TerrainMaterials.inc"
#undef FITS_MATERIAL
    };
    constexpr std::uint32_t baseSize = 512;
    constexpr std::uint32_t mipLevels = 10;
    std::uint32_t mipBytes = 0;
    for (std::uint32_t size = baseSize, mip = 0; mip < mipLevels; ++mip, size = std::max(1u, size >> 1))
        mipBytes += size * size * 4;

    std::vector<std::uint8_t> albedo;
    std::vector<std::uint8_t> normal;
    albedo.reserve(std::size_t(mipBytes) * std::size(sets));
    normal.reserve(albedo.capacity());
    for (const char* set : sets) {
        const auto folder = root / set;
        const auto name = folder.filename().string();
        std::cout << name << "\n";
        const auto color = loadScaled(factory.Get(), folder / (name + "_Color.png"), baseSize);
        const auto rough = loadOr(factory.Get(), folder / (name + "_Roughness.png"), baseSize, 200, 200, 200, 255);
        const auto nrm = loadOr(factory.Get(), folder / (name + "_NormalGL.png"), baseSize, 128, 128, 255, 255);
        const auto height = loadOr(factory.Get(), folder / (name + "_Displacement.png"), baseSize, 128, 128, 128, 255);
        const auto ao = loadOr(factory.Get(), folder / (name + "_AmbientOcclusion.png"), baseSize, 255, 255, 255, 255);
        appendMips(albedo, packAlbedo(color, rough), mipLevels, true);
        appendMips(normal, packNormal(nrm, height, ao), mipLevels, false);
    }

    PackHeader header{};
    std::memcpy(header.magic, "FITSTERR", 8);
    header.version = 2;
    header.layers = static_cast<std::uint32_t>(std::size(sets));
    header.baseSize = baseSize;
    header.mipLevels = mipLevels;
    header.mipByteSize = mipBytes;
    std::filesystem::create_directories(output.parent_path());
    std::ofstream file(output, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot write " + output.string());
    file.write(reinterpret_cast<const char*>(&header), sizeof(header));
    file.write(reinterpret_cast<const char*>(albedo.data()), albedo.size());
    file.write(reinterpret_cast<const char*>(normal.data()), normal.size());
    if (!file) throw std::runtime_error("Pack write failed");
    std::cout << "layers " << header.layers << " bytes " << (sizeof(header) + albedo.size() + normal.size()) << "\n";
    return 0;
}
