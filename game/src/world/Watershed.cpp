#include "world/Watershed.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <stdexcept>
#include <utility>

namespace fits {

Watershed::Watershed(int size, double cellMeters, std::span<const double> heights,
    std::span<const double> rainfall, double seaLevel) : size_(size), cellMeters_(cellMeters) {
    if (size < 3 || size > 2049 || !std::isfinite(cellMeters) || cellMeters <= 0.0 || !std::isfinite(seaLevel)
        || heights.size() != std::size_t(size) * size || (!rainfall.empty() && rainfall.size() != heights.size()))
        throw std::invalid_argument("Invalid watershed grid");
    cells_.resize(heights.size());
    for (std::size_t i = 0; i < heights.size(); ++i) {
        const double rain = rainfall.empty() ? 1.0 : rainfall[i];
        if (!std::isfinite(heights[i]) || !std::isfinite(rain) || rain < 0.0)
            throw std::invalid_argument("Invalid watershed sample");
        cells_[i] = {heights[i], heights[i], rain * cellMeters * cellMeters, -1, false};
    }
    using Entry = std::pair<double, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
    std::vector<bool> visited(heights.size(), false);
    const auto boundary = [&](int x, int y) {
        const int i = y * size + x;
        if (visited[std::size_t(i)]) return;
        visited[std::size_t(i)] = true;
        auto& cell = cells_[std::size_t(i)];
        cell.spill = std::max(cell.bed, seaLevel);
        open.emplace(cell.spill, i);
    };
    for (int i = 0; i < size; ++i) {
        boundary(i, 0);
        boundary(i, size - 1);
        boundary(0, i);
        boundary(size - 1, i);
    }
    order_.reserve(heights.size());
    while (!open.empty()) {
        const auto [level, i] = open.top();
        open.pop();
        order_.push_back(i);
        cells_[std::size_t(i)].ocean = level <= seaLevel && cells_[std::size_t(i)].bed <= seaLevel;
        const int x = i % size, y = i / size;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int nx = x + dx, ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= size || ny >= size) continue;
                const int n = ny * size + nx;
                if (visited[std::size_t(n)]) continue;
                visited[std::size_t(n)] = true;
                auto& cell = cells_[std::size_t(n)];
                cell.downstream = i;
                cell.spill = std::max(cell.bed, level);
                open.emplace(cell.spill, n);
            }
        }
    }
    for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
        const auto& cell = cells_[std::size_t(*it)];
        if (cell.downstream >= 0) cells_[std::size_t(cell.downstream)].runoffArea += cell.runoffArea;
    }
}

}
