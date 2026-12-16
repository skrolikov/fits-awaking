#include "world/Camera.h"
#include "world/PhysicalCharacter.h"
#include "world/TerrainDensity.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace fits {

Camera::Camera(const PlanetConfig& config) { reset(config); }

void Camera::setFocalLength(double mm) {
    if (!std::isfinite(mm)) return;
    focalLengthMm = std::clamp(mm, 18.0, 200.0);
}

void Camera::cycleTelephoto() {
    constexpr std::array<double, 6> presets{21.0, 35.0, 50.0, 85.0, 135.0, 200.0};
    for (double preset : presets) {
        if (preset > focalLengthMm + 1.0) {
            focalLengthMm = preset;
            return;
        }
    }
    focalLengthMm = presets.front();
}

double Camera::verticalFovRadians() const {
    return 2.0 * std::atan(kSensorHeightMm / (2.0 * std::clamp(focalLengthMm, 18.0, 200.0)));
}

double Camera::verticalFovDegrees() const {
    return glm::degrees(verticalFovRadians());
}

double Camera::angularDiameterRadians(double radius, double centerDistance) {
    if (radius <= 0.0 || centerDistance <= 0.0 || !std::isfinite(radius) || !std::isfinite(centerDistance)) return 0.0;
    return 2.0 * std::atan(radius / centerDistance);
}

void Camera::reset(const PlanetConfig& config, bool closeView) {
    inspection = false;
    onMoon = false;
    focalLengthMm = closeView ? 32.0 : 24.0;
    auto radial = glm::normalize(glm::dvec3(0.4, 0.35, 1.0));
    glm::dvec3 viewTangent = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), radial));
    if (closeView) {
        const auto baseSite = makeCaveSite(config).up;
        const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), baseSite));
        const auto north = glm::normalize(glm::cross(east, baseSite));
        const glm::dvec2 valleyAxis(-0.8848, 0.4659);
        const glm::dvec2 valleyPerp(-valleyAxis.y, valleyAxis.x);
        const glm::dvec2 valleyCenter = valleyAxis * 5200.0 + valleyPerp * 2600.0;
        const glm::dvec2 camLocal = valleyCenter - valleyAxis * 2100.0 + valleyPerp * 340.0;
        radial = glm::normalize(baseSite * config.radius + east * camLocal.x + north * camLocal.y);
        viewTangent = glm::normalize(east * valleyAxis.x + north * valleyAxis.y - (east * valleyPerp.x + north * valleyPerp.y) * 0.06);
    }
    position = closeView ? surfacePosition(radial, config) + radial * 300.0 : radial * config.radius * 2.8;
    const auto forward = closeView ? glm::normalize(viewTangent - radial * 0.035) : -radial;
    orientation = glm::quatLookAtRH(forward, closeView ? radial : glm::dvec3(0, 1, 0));
    speedScale = 1;
}

void Camera::resetOverlook(const PlanetConfig& config) {
    inspection = true;
    onMoon = false;
    focalLengthMm = 28.0;
    speedScale = 1.0;
    const auto baseSite = makeCaveSite(config).up;
    const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), baseSite));
    const auto north = glm::normalize(glm::cross(east, baseSite));
    const glm::dvec2 valleyAxis(-0.8848, 0.4659);
    const glm::dvec2 valleyPerp(-valleyAxis.y, valleyAxis.x);
    const glm::dvec2 valleyCenter = valleyAxis * 5200.0 + valleyPerp * 2600.0;
    const glm::dvec2 knollTop = valleyCenter - valleyAxis * 1850.0 + valleyPerp * 420.0;
    const auto radial = glm::normalize(baseSite * config.radius + east * knollTop.x + north * knollTop.y);
    const auto viewTangent = glm::normalize(east * valleyAxis.x + north * valleyAxis.y - (east * valleyPerp.x + north * valleyPerp.y) * 0.10);
    position = surfacePosition(radial, config) + radial * 4.5;
    orientation = glm::quatLookAtRH(glm::normalize(viewTangent - radial * 0.075), radial);
}

void Camera::resetLandscape(const PlanetConfig& config, glm::dvec3 direction, bool ground) {
    direction = glm::normalize(direction);
    inspection = true;
    onMoon = false;
    thirdPerson = false;
    focalLengthMm = 28;
    speedScale = 1;
    const auto east = glm::normalize(glm::cross(std::abs(direction.y) < 0.95 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0), direction));
    const auto north = glm::cross(direction, east);
    const auto target = surfacePosition(direction, config);
    double best = -1e30;
    auto forward = east;
    for (int i = 0; i < 8; ++i) {
        const double angle = i * 0.7853981633974483;
        const auto axis = east * std::cos(angle) + north * std::sin(angle);
        const double height = terrainElevation(glm::normalize(target + axis * 1600.0), config);
        const double score = height - (glm::length(target) - config.radius);
        if (score > best) { best = score; forward = axis; }
    }
    const auto observer = glm::normalize(target - forward * (ground ? 75.0 : 220.0));
    position = surfacePosition(observer, config) + observer * (ground ? 2.5 : 65.0);
    orientation = glm::quatLookAtRH(glm::normalize(target + direction * (ground ? 2.2 : 12.0) - position), observer);
}

void Camera::resetCharacter(const PlanetConfig& config) {
    inspection = true;
    onMoon = false;
    focalLengthMm = 35.0;
    speedScale = 1.0;
    const glm::dvec3 charRadial = defaultCharacterSlopeDirection(config);
    const glm::dvec3 charSurface = surfacePosition(charRadial, config);
    const glm::dvec3 east = glm::normalize(glm::cross(std::abs(charRadial.y) < 0.95 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0), charRadial));
    const glm::dvec3 north = glm::normalize(glm::cross(east, charRadial));
    position = charSurface + east * 2.1 + north * 2.5 + charRadial * 1.45;
    const glm::dvec3 target = charSurface + charRadial * 1.05;
    orientation = glm::quatLookAtRH(glm::normalize(target - position), charRadial);
}

void Camera::resetCave(const PlanetConfig& config, bool inside) {
    const TerrainDensity field(config);
    inspection = true;
    onMoon = false;
    focalLengthMm = inside ? 24.0 : 32.0;
    speedScale = 1.0;
    position = inside ? field.passage().back() : field.site().surfacePoint({-46, 5.5, 14}, config);
    const auto target = inside ? field.passage()[2] : field.site().surfacePoint({-10, 2.8, -6}, config);
    orientation = glm::quatLookAtRH(glm::normalize(target - position), field.site().up);
}

void Camera::resetMoon(const PlanetConfig&, const CelestialState& celestial, const MoonConfig& moon) {
    inspection = false;
    onMoon = true;
    focalLengthMm = 85.0;
    speedScale = 1.0;
    const glm::dvec3 e1 = glm::normalize(-celestial.moonDirection);
    glm::dvec3 sunTangent = celestial.sunDirection - e1 * glm::dot(celestial.sunDirection, e1);
    if (glm::dot(sunTangent, sunTangent) < 1e-8) sunTangent = glm::cross(e1, glm::dvec3(0, 1, 0));
    sunTangent = glm::normalize(sunTangent);
    const glm::dvec3 side = glm::normalize(glm::cross(e1, sunTangent));
    const double earthAltRad = 0.082;
    const glm::dvec3 horizDir = glm::normalize(sunTangent * 0.22 + side * 0.975);
    const glm::dvec3 landingDir = glm::normalize(e1 * std::sin(earthAltRad) + horizDir * std::cos(earthAltRad));
    const glm::dvec3 surface = celestial.moonPosition + moonSurfacePosition(landingDir, moon);
    position = surface + landingDir * 95.0;
    const glm::dvec3 horizonTowardEarth = glm::normalize(e1 - landingDir * glm::dot(e1, landingDir));
    const glm::dvec3 forward = glm::normalize(horizonTowardEarth + landingDir * 0.038);
    orientation = glm::quatLookAtRH(forward, landingDir);
}

void Camera::look(double yaw, double pitch) {
    const double zoomSensitivity = std::clamp(verticalFovRadians() / glm::radians(60.0), 0.15, 1.2);
    orientation = glm::normalize(orientation
        * glm::angleAxis(yaw * zoomSensitivity, glm::dvec3(0, 1, 0))
        * glm::angleAxis(pitch * zoomSensitivity, glm::dvec3(1, 0, 0)));
}

void Camera::move(glm::dvec3 axes, double seconds, bool boost, const PlanetConfig& config, const CelestialState* celestial) {
    const double length = glm::length(axes);
    if (length < 1e-9 || seconds <= 0) return;
    axes /= std::max(1.0, length);
    double clearance = glm::length(position) - glm::length(surfacePosition(position, config));
    if (celestial && glm::length(position - celestial->moonPosition) < celestial->moonRadius * 8.0) {
        const glm::dvec3 moonRel = position - celestial->moonPosition;
        clearance = glm::length(moonRel) - glm::length(moonSurfacePosition(moonRel, MoonConfig{celestial->moonRadius}));
    }
    const double speed = (inspection ? 6.0 : std::clamp(std::abs(clearance) * 0.5, 50.0, 600'000.0)) * speedScale * (boost ? 4.0 : 1.0);
    position += orientation * glm::dvec3(axes.x, axes.y, -axes.z) * speed * std::min(seconds, 0.05);
    if (celestial && glm::length(position - celestial->moonPosition) < celestial->moonRadius * 8.0) {
        const glm::dvec3 moonRel = position - celestial->moonPosition;
        const double r = glm::length(moonRel);
        if (r > 1e-6) {
            const double minR = glm::length(moonSurfacePosition(moonRel / r, MoonConfig{celestial->moonRadius})) + 15.0;
            if (r < minR) position = celestial->moonPosition + (moonRel / r) * minR;
        }
        return;
    }
    if (celestial && celestial->companionRadius > 0.0) {
        const glm::dvec3 companionRel = position - celestial->companionPosition;
        const double companionDistance = glm::length(companionRel);
        if (companionDistance < celestial->companionRadius * 6.0 && companionDistance > 1e-6) {
            const double minR = celestial->companionRadius + 8000.0;
            if (companionDistance < minR) position = celestial->companionPosition + (companionRel / companionDistance) * minR;
        }
    }
    const double radius = glm::length(position);
    if (radius < 1e-6) {
        reset(config, true);
        return;
    }
    const double minimum = inspection ? config.radius - 500.0 : glm::length(surfacePosition(position, config)) + 50.0;
    position *= std::clamp(radius, minimum, config.radius * 20.0) / radius;
}

void Camera::beginThirdPerson(const ThirdPersonView& view, const PlanetConfig& config) {
    thirdPerson = true;
    inspection = true;
    onMoon = false;
    thirdPersonPitch_ = 0.28;
    thirdPersonDistance_ = 3.7;
    focalLengthMm = 32.0;
    updateThirdPerson(view, 0.0, config);
}

void Camera::addThirdPersonPitch(double pitch) {
    if (!std::isfinite(pitch)) return;
    thirdPersonPitch_ = std::clamp(thirdPersonPitch_ + pitch, -0.45, 1.15);
}

void Camera::adjustThirdPersonDistance(double scroll) {
    if (!std::isfinite(scroll) || scroll == 0.0) return;
    thirdPersonDistance_ = std::clamp(thirdPersonDistance_ * std::pow(0.88, scroll), 1.7, 8.5);
}

void Camera::updateThirdPerson(const ThirdPersonView& view, double seconds, const PlanetConfig& config) {
    if (!thirdPerson) return;
    glm::dvec3 up = view.up;
    glm::dvec3 facing = view.facing;
    if (glm::dot(up, up) < 1e-8) up = glm::dvec3(0.0, 1.0, 0.0);
    if (glm::dot(facing, facing) < 1e-8) facing = glm::dvec3(0.0, 0.0, -1.0);
    up = glm::normalize(up);
    facing = glm::normalize(facing);
    facing -= up * glm::dot(facing, up);
    if (glm::dot(facing, facing) < 1e-8) return;
    facing = glm::normalize(facing);
    const double follow = seconds <= 0.0 ? 1.0 : 1.0 - std::exp(-8.0 * std::min(seconds, 0.05));
    if (seconds <= 0.0 || glm::dot(thirdPersonFacing_, thirdPersonFacing_) < 1e-8) {
        thirdPersonFocus_ = view.focus;
        thirdPersonFacing_ = facing;
    } else {
        thirdPersonFocus_ = glm::mix(thirdPersonFocus_, view.focus, follow);
        thirdPersonFacing_ = glm::normalize(glm::mix(thirdPersonFacing_, facing, follow));
        thirdPersonFacing_ -= up * glm::dot(thirdPersonFacing_, up);
        if (glm::dot(thirdPersonFacing_, thirdPersonFacing_) < 1e-8) thirdPersonFacing_ = facing;
        else thirdPersonFacing_ = glm::normalize(thirdPersonFacing_);
    }
    facing = thirdPersonFacing_;
    const glm::dvec3 focus = thirdPersonFocus_;
    const glm::dvec3 right = glm::normalize(glm::cross(facing, up));
    const glm::dvec3 back = -facing * std::cos(thirdPersonPitch_) + up * std::sin(thirdPersonPitch_);
    const double shoulder = view.crouching ? 0.28 : 0.45;
    const double lift = view.crouching ? 0.02 : 0.16;
    glm::dvec3 desired = focus + back * thirdPersonDistance_ + right * shoulder + up * lift;
    const glm::dvec3 arm = desired - focus;
    if (glm::length(desired) < glm::length(surfacePosition(desired, config)) + 0.45) {
        double near = 0.2;
        double far = 1.0;
        for (int i = 0; i < 6; ++i) {
            const double mid = (near + far) * 0.5;
            const glm::dvec3 sample = focus + arm * mid;
            if (glm::length(sample) < glm::length(surfacePosition(sample, config)) + 0.4) far = mid;
            else near = mid;
        }
        desired = focus + arm * near;
    }
    if (seconds <= 0.0) position = desired;
    else position = glm::mix(position, desired, 1.0 - std::exp(-10.0 * std::min(seconds, 0.05)));
    glm::dvec3 lookTarget = focus + up * (view.crouching ? 0.04 : 0.12) + right * shoulder * 0.35;
    glm::dvec3 viewDir = lookTarget - position;
    if (glm::dot(viewDir, viewDir) < 1e-8) viewDir = facing;
    orientation = glm::quatLookAtRH(glm::normalize(viewDir), up);
    const double targetFocal = view.sprinting ? 22.0 : (view.crouching ? 40.0 : 32.0);
    const double focalT = seconds <= 0.0 ? 1.0 : 1.0 - std::exp(-5.0 * std::min(seconds, 0.05));
    focalLengthMm = std::lerp(focalLengthMm, targetFocal, focalT);
}

double Camera::altitude(const PlanetConfig& config) const {
    return glm::length(position) - config.radius;
}

glm::mat4 Camera::viewProjection(float aspect, const PlanetConfig& config, glm::vec2 jitter) const {
    float nearPlane = 0.1f;
    if (!inspection && !onMoon) {
        const double radial = std::abs(altitude(config));
        if (radial > 40000.0) nearPlane = float(std::clamp(radial * 0.001, 1.0, 1000.0));
        else {
            const double clearance = std::abs(glm::length(position) - glm::length(surfacePosition(position, config)));
            nearPlane = float(std::clamp(clearance * 0.008, 0.08, 6.0));
        }
    }
    auto projection = glm::perspectiveRH_ZO(float(verticalFovRadians()), aspect, 60'000'000.0f, nearPlane);
    projection[1][1] *= -1.0f;
    projection[2][0] += jitter.x;
    projection[2][1] += jitter.y;
    return projection * glm::mat4_cast(glm::quat(glm::conjugate(orientation)));
}

}
