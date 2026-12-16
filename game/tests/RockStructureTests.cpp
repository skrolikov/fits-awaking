#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>

namespace doubleStructure {
#define FITS_ROCK_REAL double
#define FITS_ROCK_INLINE inline
#define FITS_ROCK_FLOOR(value) std::floor(value)
#include "world/RockStructure.inc"
#undef FITS_ROCK_FLOOR
#undef FITS_ROCK_INLINE
#undef FITS_ROCK_REAL
}

namespace floatStructure {
#define FITS_ROCK_REAL float
#define FITS_ROCK_INLINE inline
#define FITS_ROCK_FLOOR(value) std::floor(value)
#include "world/RockStructure.inc"
#undef FITS_ROCK_FLOOR
#undef FITS_ROCK_INLINE
#undef FITS_ROCK_REAL
}

TEST_CASE("Geological ledges and fracture recesses stay bounded and continuous across their periods") {
    for (double sedimentary : {0.0, 0.5, 1.0}) {
        for (double hardness : {0.0, 0.5, 1.0}) {
            double low = 0, high = 0;
            for (int i = -2000; i <= 2000; ++i) {
                const double x = i * 0.37;
                const auto a = doubleStructure::rockStructure(x, x * 0.23, x * 0.41, x * 0.73, sedimentary, hardness, 2.5);
                const auto b = doubleStructure::rockStructure(x + 1e-6, x * 0.23, x * 0.41, x * 0.73 + 1e-6, sedimentary, hardness, 2.5);
                REQUIRE(a.relief >= -30);
                REQUIRE(a.relief <= 12.5);
                REQUIRE(a.joint >= 0);
                REQUIRE(a.joint <= 1);
                REQUIRE(std::abs(a.relief - b.relief) < 1e-4);
                low = std::min(low, a.relief); high = std::max(high, a.relief);
            }
            REQUIRE(low < -2);
            REQUIRE(high > 1);
        }
    }
    for (int period = -10; period <= 10; ++period) {
        const auto a = doubleStructure::rockStructure(0, 0, 0, period * 28.0 - 1e-6, 1, 1, 0);
        const auto b = doubleStructure::rockStructure(0, 0, 0, period * 28.0 + 1e-6, 1, 1, 0);
        REQUIRE(std::abs(a.relief - b.relief) < 1e-4);
    }
}

TEST_CASE("Shared rock structure keeps float material fractures aligned with double terrain at planetary coordinates") {
    for (int i = 0; i < 2000; ++i) {
        const double x = 640000.0 * std::sin(i * 0.17);
        const double y = 640000.0 * std::cos(i * 0.31);
        const double z = 640000.0 * std::sin(i * 0.23);
        const double elevation = 180.0 + i * 3.17;
        const auto precise = doubleStructure::rockStructure(x, y, z, elevation, 0.35, 0.8, 9.17);
        const auto material = floatStructure::rockStructure(float(x), float(y), float(z), float(elevation), 0.35f, 0.8f, 9.17f);
        REQUIRE(std::abs(precise.relief - material.relief) < 0.35);
        REQUIRE(std::abs(precise.joint - material.joint) < 0.015);
    }
}
