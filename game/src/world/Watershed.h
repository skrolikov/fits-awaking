#pragma once

#include <span>
#include <vector>

namespace fits {

struct DrainageCell {
    double bed = 0;
    double spill = 0;
    double runoffArea = 0;
    int downstream = -1;
    bool ocean = false;
};

class Watershed {
public:
    Watershed(int size, double cellMeters, std::span<const double> heights,
        std::span<const double> rainfall = {}, double seaLevel = 0.0);

    int size() const { return size_; }
    double cellMeters() const { return cellMeters_; }
    const DrainageCell& cell(int x, int y) const { return cells_[std::size_t(y * size_ + x)]; }
    std::span<const DrainageCell> cells() const { return cells_; }
    std::span<const int> downstreamFirst() const { return order_; }

private:
    int size_;
    double cellMeters_;
    std::vector<DrainageCell> cells_;
    std::vector<int> order_;
};

}
