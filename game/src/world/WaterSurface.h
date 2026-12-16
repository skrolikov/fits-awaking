#pragma once

#include <array>
#include <cstddef>
#include <glm/vec3.hpp>
#include <glm/mat4x4.hpp>
#include <optional>

namespace fits {

struct WaterSurfaceVertex {
    glm::dvec3 position{};
    double depth = 0.0;
};

struct WaterSurfacePolygon {
    std::array<WaterSurfaceVertex, 4> vertices{};
    std::size_t count = 0;
};

WaterSurfacePolygon clipWaterSurface(const std::array<WaterSurfaceVertex, 3>& triangle);
WaterSurfacePolygon clipGeneratedWaterSurface(const std::array<WaterSurfaceVertex, 3>& triangle);

struct WaterReflectionView {
    glm::mat4 viewProjection;
    glm::mat4 skyInvViewProjection;
    glm::vec4 plane;
};

std::optional<WaterReflectionView> makeWaterReflectionView(const glm::mat4& viewProjection,
    glm::dvec3 cameraPosition, glm::dvec3 surfacePosition, glm::dvec3 surfaceUp);

}
