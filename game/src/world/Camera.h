#pragma once

#include "world/Planet.h"
#include "world/Celestial.h"
#include <glm/gtc/quaternion.hpp>

namespace fits {

class Camera {
public:
    static constexpr double kSensorWidthMm = 36.0;
    static constexpr double kSensorHeightMm = 24.0;

    glm::dvec3 position{};
    glm::dquat orientation{1, 0, 0, 0};
    double speedScale = 1.0;
    double focalLengthMm = 21.0;
    double exposureEv = 0.0;
    bool inspection = false;
    bool onMoon = false;
    bool thirdPerson = false;

    explicit Camera(const PlanetConfig& config);
    void reset(const PlanetConfig& config, bool closeView = false);
    void resetOverlook(const PlanetConfig& config);
    void resetLandscape(const PlanetConfig& config, glm::dvec3 direction, bool ground = false);
    void resetCharacter(const PlanetConfig& config);
    void resetCave(const PlanetConfig& config, bool inside = false);
    void resetMoon(const PlanetConfig& earth, const CelestialState& celestial, const MoonConfig& moon = {});
    void setFocalLength(double mm);
    void cycleTelephoto();
    double verticalFovRadians() const;
    double verticalFovDegrees() const;
    static double angularDiameterRadians(double radius, double centerDistance);
    struct ThirdPersonView {
        glm::dvec3 focus{};
        glm::dvec3 up{0.0, 1.0, 0.0};
        glm::dvec3 facing{0.0, 0.0, -1.0};
        bool crouching = false;
        bool sprinting = false;
    };
    void beginThirdPerson(const ThirdPersonView& view, const PlanetConfig& config);
    void updateThirdPerson(const ThirdPersonView& view, double seconds, const PlanetConfig& config);
    void endThirdPerson() { thirdPerson = false; inspection = false; }
    void addThirdPersonPitch(double pitch);
    void adjustThirdPersonDistance(double scroll);
    void look(double yaw, double pitch);
    void move(glm::dvec3 axes, double seconds, bool boost, const PlanetConfig& config, const CelestialState* celestial = nullptr);
    glm::mat4 viewProjection(float aspect, const PlanetConfig& config, glm::vec2 jitter = glm::vec2(0.0f)) const;
    double altitude(const PlanetConfig& config) const;

private:
    double thirdPersonPitch_ = 0.22;
    double thirdPersonDistance_ = 3.7;
    glm::dvec3 thirdPersonFocus_{};
    glm::dvec3 thirdPersonFacing_{0.0, 0.0, -1.0};
};

}
