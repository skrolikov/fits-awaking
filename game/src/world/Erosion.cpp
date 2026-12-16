#include "world/Erosion.h"
#include "world/Watershed.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace fits {

ErosionResult erodeTerrain(int size, double cellMeters, std::span<const double> heights,
    std::span<const double> rainfall, std::span<const double> hardness,
    std::span<const double> mobility, const ErosionSettings& settings) {
    const auto count = heights.size();
    if (size < 3 || size > 2049 || !std::isfinite(cellMeters) || cellMeters <= 0
        || count != std::size_t(size) * size || rainfall.size() != count || hardness.size() != count
        || (!mobility.empty() && mobility.size() != count) || settings.iterations < 0 || settings.iterations > 128)
        throw std::invalid_argument("Invalid erosion survey");
    for (double value : {settings.talusSlope, settings.thermalRate, settings.capacity, settings.incisionRate,
             settings.depositionRate, settings.maxStep})
        if (!std::isfinite(value) || value < 0) throw std::invalid_argument("Invalid erosion settings");
    if (settings.thermalRate > 0.25 || settings.incisionRate > 1 || settings.depositionRate > 1)
        throw std::invalid_argument("Unstable erosion rate");
    std::vector<double> movable(count);
    for (std::size_t i = 0; i < count; ++i) {
        const double weight = mobility.empty() ? 1.0 : mobility[i];
        if (!std::isfinite(heights[i]) || !std::isfinite(rainfall[i]) || rainfall[i] < 0
            || !std::isfinite(hardness[i]) || hardness[i] < 0 || hardness[i] > 1
            || !std::isfinite(weight) || weight < 0 || weight > 1)
            throw std::invalid_argument("Invalid erosion sample");
        const int x = int(i % size), y = int(i / size);
        movable[i] = x == 0 || y == 0 || x == size - 1 || y == size - 1 ? 0.0 : weight;
    }
    ErosionResult result;
    result.heights.assign(heights.begin(), heights.end());
    result.heightDelta.resize(count);
    result.removed.resize(count);
    result.deposited.resize(count);
    result.sediment.resize(count);
    std::vector<double> delta(count), soilDelta(count), load(count);
    std::vector<double> incoming(count);
    std::vector<std::array<double, 8>> transfers(count);
    const std::array<int, 8> offsets{-size - 1, -size, -size + 1, -1, 1, size - 1, size, size + 1};
    const double cellArea = cellMeters * cellMeters;
    for (int iteration = 0; iteration < settings.iterations; ++iteration) {
        std::fill(delta.begin(), delta.end(), 0.0);
        std::fill(soilDelta.begin(), soilDelta.end(), 0.0);
        std::fill(incoming.begin(), incoming.end(), 0.0);
        std::fill(transfers.begin(), transfers.end(), std::array<double, 8>{});
        for (int y = 1; y < size - 1; ++y) {
            for (int x = 1; x < size - 1; ++x) {
                const auto i = std::size_t(y * size + x);
                if (movable[i] == 0.0 || settings.thermalRate == 0.0) continue;
                std::array<std::size_t, 8> neighbors{};
                std::array<double, 8> weights{};
                double sum = 0, maximum = 0;
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const auto j = std::size_t((y + dy) * size + x + dx);
                        const double distance = cellMeters * (dx != 0 && dy != 0 ? std::sqrt(2.0) : 1.0);
                        const double excess = std::max(0.0, result.heights[i] - result.heights[j] - settings.talusSlope * distance);
                        neighbors[n] = j;
                        weights[n] = excess * movable[j];
                        sum += weights[n++];
                        if (movable[j] > 0.0) maximum = std::max(maximum, excess);
                    }
                }
                if (sum == 0.0) continue;
                const double amount = std::min(settings.maxStep, maximum * settings.thermalRate) * movable[i];
                for (int j = 0; j < n; ++j) {
                    const double transfer = amount * weights[j] / sum;
                    transfers[i][j] = transfer;
                    incoming[neighbors[j]] += transfer;
                }
            }
        }
        for (int y = 1; y < size - 1; ++y) {
            for (int x = 1; x < size - 1; ++x) {
                const auto i = std::size_t(y * size + x);
                double outgoing = 0;
                for (std::size_t edge = 0; edge < offsets.size(); ++edge) {
                    const auto j = std::size_t(int(i) + offsets[edge]);
                    if (incoming[j] == 0.0) continue;
                    const double transfer = transfers[i][edge] * std::min(1.0, settings.maxStep * movable[j] / incoming[j]);
                    delta[j] += transfer;
                    soilDelta[j] += transfer;
                    result.deposited[j] += transfer;
                    outgoing += transfer;
                }
                delta[i] -= outgoing;
                soilDelta[i] -= std::min(result.sediment[i], outgoing);
                result.removed[i] += outgoing;
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            result.heights[i] += delta[i];
            result.sediment[i] += soilDelta[i];
        }
        const Watershed basin(size, cellMeters, result.heights, rainfall);
        std::fill(load.begin(), load.end(), 0.0);
        const auto order = basin.downstreamFirst();
        for (auto it = order.rbegin(); it != order.rend(); ++it) {
            const auto i = std::size_t(*it);
            const auto& cell = basin.cells()[i];
            if (cell.downstream < 0) {
                result.exportedVolume += load[i] * cellArea;
                continue;
            }
            const auto next = std::size_t(cell.downstream);
            const int dx = int(i % size) - int(next % size), dy = int(i / size) - int(next / size);
            const double distance = cellMeters * (dx != 0 && dy != 0 ? std::sqrt(2.0) : 1.0);
            const double fall = std::max(0.0, cell.bed - basin.cells()[next].bed);
            const bool ponded = cell.ocean || cell.spill - cell.bed > 0.05;
            const double capacity = ponded ? 0.0 : settings.capacity * std::sqrt(cell.runoffArea / cellArea) * fall / distance;
            if (load[i] > capacity) {
                double amount = std::min(settings.maxStep, (load[i] - capacity) * settings.depositionRate) * movable[i];
                if (ponded) amount = std::min(amount, std::max(0.0, cell.spill - cell.bed));
                result.heights[i] += amount;
                result.deposited[i] += amount;
                result.sediment[i] += amount;
                load[i] -= amount;
            } else {
                const double loose = std::clamp(result.sediment[i] / std::max(settings.maxStep, 1e-6), 0.0, 1.0);
                const double resistance = 1.0 - hardness[i] * 0.8 * (1.0 - loose);
                const double amount = std::min({settings.maxStep, fall * 0.45,
                    (capacity - load[i]) * settings.incisionRate * resistance}) * movable[i];
                result.heights[i] -= amount;
                result.removed[i] += amount;
                result.sediment[i] -= std::min(result.sediment[i], amount);
                load[i] += amount;
            }
            load[next] += load[i];
        }
    }
    for (std::size_t i = 0; i < count; ++i) result.heightDelta[i] = result.heights[i] - heights[i];
    return result;
}

}
