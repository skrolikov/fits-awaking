#include "world/Hydrology.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <limits>

namespace fits {

HydrologyField::HydrologyField() : HydrologyField(HydrologyConfig{}) {}

HydrologyField::HydrologyField(HydrologyConfig config) : config_(config) {
    resize(std::max(config_.size, 3));
}

void HydrologyField::resize(int size) {
    size_ = std::max(size, 3);
    config_.size = size_;
    const auto cells = std::size_t(size_) * std::size_t(size_);
    bed_.assign(cells, 0.0f);
    depth_.assign(cells, 0.0f);
    ocean_.assign(cells, 0);
    next_.assign(cells, 0.0f);
    generatedSurface_.assign(cells, std::numeric_limits<float>::quiet_NaN());
}

void HydrologyField::setBed(int x, int y, float bed) { bed_[index(x, y)] = bed; }

void HydrologyField::setDepth(int x, int y, float depth) { depth_[index(x, y)] = std::max(depth, 0.0f); }

void HydrologyField::setGeneratedSurface(int x, int y, float elevation) {
    const int i = index(x, y);
    generatedSurface_[i] = elevation;
    if (std::isfinite(elevation)) depth_[i] = std::max(depth_[i], elevation - bed_[i]);
}

bool HydrologyField::generatedWater(int x, int y) const { return std::isfinite(generatedSurface_[index(x, y)]); }

float HydrologyField::mobileDepth(int x, int y) const {
    const int i = index(x, y);
    if (ocean_[i]) return 0.0f;
    const float baseline = std::isfinite(generatedSurface_[i]) ? std::max(0.0f, generatedSurface_[i] - bed_[i]) : 0.0f;
    return std::max(0.0f, depth_[i] - baseline);
}

void HydrologyField::restoreGeneratedWater() {
    for (int i = 0; i < size_ * size_; ++i) {
        if (!ocean_[i] && std::isfinite(generatedSurface_[i]))
            depth_[i] = std::max(depth_[i], generatedSurface_[i] - bed_[i]);
    }
}

void HydrologyField::addRain(double meters) {
    if (meters <= 0.0) return;
    const float add = float(meters);
    for (int i = 0; i < size_ * size_; ++i) {
        if (!ocean_[i]) depth_[i] += add;
    }
}

float HydrologyField::surface(int x, int y) const {
    const int i = index(x, y);
    if (ocean_[i]) return float(config_.seaLevel);
    return bed_[i] + depth_[i];
}

double HydrologyField::volume() const {
    double sum = 0.0;
    for (int i = 0; i < size_ * size_; ++i) {
        if (!ocean_[i]) sum += depth_[i];
    }
    return sum * config_.cellMeters * config_.cellMeters;
}

int HydrologyField::wetCells(float minDepth) const {
    int count = 0;
    for (int i = 0; i < size_ * size_; ++i) {
        if (!ocean_[i] && depth_[i] >= minDepth) ++count;
    }
    return count;
}

void HydrologyField::sealOcean() {
    std::fill(ocean_.begin(), ocean_.end(), 0);
    std::queue<int> open;
    const auto push = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= size_ || y >= size_) return;
        const int i = index(x, y);
        if (ocean_[i] || bed_[i] > float(config_.seaLevel)) return;
        ocean_[i] = 1;
        open.push(i);
    };
    for (int i = 0; i < size_; ++i) {
        push(i, 0);
        push(i, size_ - 1);
        push(0, i);
        push(size_ - 1, i);
    }
    while (!open.empty()) {
        const int i = open.front();
        open.pop();
        const int x = i % size_;
        const int y = i / size_;
        push(x + 1, y);
        push(x - 1, y);
        push(x, y + 1);
        push(x, y - 1);
    }
    for (int i = 0; i < size_ * size_; ++i) {
        if (ocean_[i]) depth_[i] = std::max(0.0f, float(config_.seaLevel) - bed_[i]);
    }
}

void HydrologyField::redistribute(float dt) {
    next_ = depth_;
    const int stepX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    const int stepY[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    const float weight[8] = {1.0f, 1.0f, 1.0f, 1.0f, 0.7071f, 0.7071f, 0.7071f, 0.7071f};
    const float rate = std::min(float(config_.flowRate) * dt, 1.0f);
    for (int y = 0; y < size_; ++y) {
        for (int x = 0; x < size_; ++x) {
            const int i = index(x, y);
            if (ocean_[i]) continue;
            const float column = mobileDepth(x, y);
            if (column <= 1.0e-5f) continue;
            const float head = bed_[i] + depth_[i];
            float proposal[8]{};
            int nx[8]{};
            int ny[8]{};
            int neighbors = 0;
            float sum = 0.0f;
            for (int dir = 0; dir < 8; ++dir) {
                const int tx = x + stepX[dir];
                const int ty = y + stepY[dir];
                if (tx < 0 || ty < 0 || tx >= size_ || ty >= size_) continue;
                const int j = index(tx, ty);
                const float neighbor = ocean_[j] ? float(config_.seaLevel) : bed_[j] + depth_[j];
                const float drop = head - neighbor;
                if (drop <= 1.0e-4f) continue;
                const float give = std::min(drop * 0.5f, column) * weight[dir] * rate;
                if (give <= 0.0f) continue;
                proposal[neighbors] = give;
                nx[neighbors] = tx;
                ny[neighbors] = ty;
                sum += give;
                ++neighbors;
            }
            if (sum <= 0.0f) continue;
            const float scale = sum > column ? column / sum : 1.0f;
            for (int n = 0; n < neighbors; ++n) {
                const float give = proposal[n] * scale;
                next_[i] -= give;
                const int j = index(nx[n], ny[n]);
                if (!ocean_[j]) next_[j] += give;
            }
        }
    }
    for (float& value : next_) value = std::max(value, 0.0f);
    depth_.swap(next_);
    for (int i = 0; i < size_ * size_; ++i) {
        if (ocean_[i]) depth_[i] = std::max(0.0f, float(config_.seaLevel) - bed_[i]);
    }
}

void HydrologyField::step(double seconds) {
    if (seconds <= 0.0) return;
    seconds = std::min(seconds, 0.25);
    if (config_.rainMetersPerSecond > 0.0) addRain(config_.rainMetersPerSecond * seconds);
    if (config_.infiltrationMetersPerSecond > 0.0) {
        const float soak = float(config_.infiltrationMetersPerSecond * seconds);
        for (int i = 0; i < size_ * size_; ++i) {
            if (!ocean_[i]) depth_[i] = std::max(0.0f, depth_[i] - soak);
        }
    }
    const int substeps = std::clamp(int(std::ceil(seconds / 0.04)), 1, 8);
    const float dt = float(seconds / substeps);
    for (int step = 0; step < substeps; ++step) {
        redistribute(dt);
        restoreGeneratedWater();
    }
}

}
