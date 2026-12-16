#include "world/WaterSurface.h"
#include <algorithm>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <cmath>

namespace fits {

std::optional<WaterReflectionView> makeWaterReflectionView(const glm::mat4& viewProjection,
    glm::dvec3 cameraPosition, glm::dvec3 surfacePosition, glm::dvec3 surfaceUp) {
    const double upLength = glm::length(surfaceUp);
    if (!std::isfinite(upLength) || upLength < 0.5) return std::nullopt;
    const glm::dvec3 up = surfaceUp / upLength;
    const double height = glm::dot(cameraPosition - surfacePosition, up);
    if (!std::isfinite(height) || height < 0.03) return std::nullopt;
    const glm::dvec4 plane(up, height);
    glm::dmat4 mirror(1.0);
    for (int column = 0; column < 3; ++column)
        for (int row = 0; row < 3; ++row) mirror[column][row] -= 2.0 * up[column] * up[row];
    mirror[3] = glm::dvec4(-2.0 * height * up, 1.0);
    const glm::dmat4 originalVP(viewProjection);
    glm::dmat4 reflectedVP = originalVP * mirror;
    const glm::dmat4 inverse = glm::inverse(reflectedVP);
    const glm::dvec4 clipPlane = glm::transpose(inverse) * plane;
    const glm::dvec4 corner = inverse * glm::dvec4(clipPlane.x >= 0.0 ? 1.0 : -1.0,
        clipPlane.y >= 0.0 ? 1.0 : -1.0, 0.0, 1.0);
    const double denominator = glm::dot(plane, corner);
    if (!std::isfinite(denominator) || denominator <= 1e-8) return std::nullopt;
    const glm::dvec4 scaledPlane = plane / denominator;
    for (int column = 0; column < 4; ++column)
        reflectedVP[column][2] = reflectedVP[column][3] - scaledPlane[column];
    mirror[3] = glm::dvec4(0.0, 0.0, 0.0, 1.0);
    return WaterReflectionView{glm::mat4(reflectedVP), glm::mat4(mirror * glm::inverse(originalVP)), glm::vec4(plane)};
}

WaterSurfacePolygon clipGeneratedWaterSurface(const std::array<WaterSurfaceVertex, 3>& triangle) {
    WaterSurfacePolygon result;
    auto previous = triangle.back();
    for (const auto& current : triangle) {
        const bool inside = current.depth > 0.0;
        const bool previousInside = previous.depth > 0.0;
        if (inside != previousInside) {
            const auto& wet = inside ? current : previous;
            const auto& dry = inside ? previous : current;
            const double dryDepth = std::min(dry.depth, wet.position.y - dry.position.y);
            const double t = std::clamp(wet.depth / (wet.depth - dryDepth), 0.0, 1.0);
            auto shoreline = dry.position;
            shoreline.y = wet.position.y;
            result.vertices[result.count++] = {glm::mix(wet.position, shoreline, t), 0.0};
        }
        if (inside) result.vertices[result.count++] = current;
        previous = current;
    }
    if (result.count >= 3) {
        const auto normal = glm::cross(result.vertices[1].position - result.vertices[0].position,
            result.vertices[2].position - result.vertices[0].position);
        constexpr double maximumSlope = 0.25;
        if (normal.x * normal.x + normal.z * normal.z > normal.y * normal.y * maximumSlope * maximumSlope) return {};
    }
    return result;
}

WaterSurfacePolygon clipWaterSurface(const std::array<WaterSurfaceVertex, 3>& triangle) {
    WaterSurfacePolygon result;
    auto previous = triangle.back();
    for (const auto& current : triangle) {
        const bool inside = current.depth > 0.0;
        const bool previousInside = previous.depth > 0.0;
        if (inside != previousInside) {
            const double t = std::clamp(previous.depth / (previous.depth - current.depth), 0.0, 1.0);
            result.vertices[result.count++] = {glm::mix(previous.position, current.position, t), 0.0};
        }
        if (inside) result.vertices[result.count++] = current;
        previous = current;
    }
    return result;
}

}
