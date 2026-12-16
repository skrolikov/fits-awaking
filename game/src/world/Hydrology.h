#pragma once

#include <cstdint>
#include <vector>

namespace fits {

struct HydrologyConfig {
    int size = 128;
    double cellMeters = 40.0;
    double rainMetersPerSecond = 0.0012;
    double infiltrationMetersPerSecond = 0.00025;
    double flowRate = 2.5;
    double seaLevel = 0.0;
};

class HydrologyField {
public:
    HydrologyField();
    explicit HydrologyField(HydrologyConfig config);

    void resize(int size);
    void setBed(int x, int y, float bed);
    void setDepth(int x, int y, float depth);
    void setGeneratedSurface(int x, int y, float elevation);
    void addRain(double meters);
    void sealOcean();
    void step(double seconds);

    int size() const { return size_; }
    double cellMeters() const { return config_.cellMeters; }
    float bed(int x, int y) const { return bed_[index(x, y)]; }
    float depth(int x, int y) const { return depth_[index(x, y)]; }
    float surface(int x, int y) const;
    float mobileDepth(int x, int y) const;
    bool ocean(int x, int y) const { return ocean_[index(x, y)] != 0; }
    bool generatedWater(int x, int y) const;
    double volume() const;
    int wetCells(float minDepth) const;
    const std::vector<float>& depths() const { return depth_; }

private:
    int index(int x, int y) const { return y * size_ + x; }
    void redistribute(float dt);
    void restoreGeneratedWater();

    HydrologyConfig config_{};
    int size_ = 0;
    std::vector<float> bed_;
    std::vector<float> depth_;
    std::vector<std::uint8_t> ocean_;
    std::vector<float> next_;
    std::vector<float> generatedSurface_;
};

}
