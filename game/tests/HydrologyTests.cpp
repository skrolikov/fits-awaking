#include "world/Hydrology.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;

namespace {

fits::HydrologyConfig dry(int size) {
    fits::HydrologyConfig config;
    config.size = size;
    config.cellMeters = 10.0;
    config.rainMetersPerSecond = 0.0;
    config.infiltrationMetersPerSecond = 0.0;
    config.flowRate = 4.0;
    config.seaLevel = 0.0;
    return config;
}

void fillBed(fits::HydrologyField& field, float bed) {
    for (int y = 0; y < field.size(); ++y) {
        for (int x = 0; x < field.size(); ++x) field.setBed(x, y, bed);
    }
}

}

TEST_CASE("rain stays in a closed basin and then spills as a new channel") {
    fits::HydrologyField field(dry(11));
    fillBed(field, 8.0f);
    for (int y = 3; y <= 6; ++y) {
        for (int x = 2; x <= 5; ++x) field.setBed(x, y, 1.0f);
    }
    field.setBed(6, 4, 1.4f);
    field.setBed(7, 4, 1.2f);
    field.setBed(8, 4, 0.6f);
    field.sealOcean();

    REQUIRE_FALSE(field.ocean(4, 4));
    for (int y = 3; y <= 6; ++y) {
        for (int x = 2; x <= 5; ++x) field.setDepth(x, y, 0.25f);
    }
    const double poured = field.volume();
    field.step(0.5);
    REQUIRE(field.volume() == Approx(poured).margin(poured * 0.02));
    REQUIRE(field.depth(8, 4) < 0.02f);

    for (int y = 3; y <= 6; ++y) {
        for (int x = 2; x <= 5; ++x) field.setDepth(x, y, 2.4f);
    }
    for (int i = 0; i < 40; ++i) field.step(0.08);
    REQUIRE(field.depth(8, 4) > 0.05f);
    REQUIRE(field.depth(7, 4) > 0.02f);
}

TEST_CASE("water runs downhill and gathers at the foot of a slope") {
    fits::HydrologyField field(dry(10));
    for (int y = 0; y < field.size(); ++y) {
        for (int x = 0; x < field.size(); ++x) field.setBed(x, y, float(9 - x) * 1.5f + 2.0f);
    }
    field.sealOcean();
    for (int y = 0; y < field.size(); ++y) field.setDepth(0, y, 1.5f);
    const double before = field.volume();
    for (int i = 0; i < 40; ++i) field.step(0.05);
    REQUIRE(field.volume() == Approx(before).margin(before * 0.02));
    double high = 0.0;
    double low = 0.0;
    for (int y = 0; y < field.size(); ++y) {
        high += field.depth(0, y);
        low += field.depth(field.size() - 1, y);
    }
    REQUIRE(low > high);
    REQUIRE(low > 1.0);
}

TEST_CASE("an inland crater below sea level stays dry") {
    fits::HydrologyField field(dry(13));
    fillBed(field, -4.0f);
    for (int y = 3; y <= 9; ++y) {
        for (int x = 3; x <= 9; ++x) field.setBed(x, y, 12.0f);
    }
    for (int y = 5; y <= 7; ++y) {
        for (int x = 5; x <= 7; ++x) field.setBed(x, y, -25.0f);
    }
    field.sealOcean();

    REQUIRE(field.ocean(0, 6));
    REQUIRE(field.depth(0, 6) == Approx(4.0f));
    REQUIRE_FALSE(field.ocean(6, 6));
    REQUIRE(field.depth(6, 6) == Approx(0.0f));

    for (int i = 0; i < 20; ++i) field.step(0.05);
    REQUIRE(field.depth(6, 6) == Approx(0.0f));
    field.addRain(0.5);
    REQUIRE(field.depth(6, 6) == Approx(0.5f).margin(0.02));
    REQUIRE_FALSE(field.ocean(6, 6));
}

TEST_CASE("Generated water stays at equilibrium while added rainfall can flow") {
    fits::HydrologyField field(dry(9));
    fillBed(field, 2.0f);
    field.setGeneratedSurface(4, 4, 4.0f);
    REQUIRE(field.generatedWater(4, 4));
    REQUIRE(field.depth(4, 4) == Approx(2.0f));
    REQUIRE(field.mobileDepth(4, 4) == 0.0f);
    for (int i = 0; i < 12; ++i) field.step(0.1);
    REQUIRE(field.surface(4, 4) == Approx(4.0f));
    REQUIRE(field.depth(5, 4) == 0.0f);
    field.addRain(0.5);
    const double before = field.volume();
    REQUIRE(field.mobileDepth(4, 4) == Approx(0.5f));
    for (int i = 0; i < 12; ++i) field.step(0.1);
    REQUIRE(field.volume() == Approx(before).epsilon(0.0001));
    REQUIRE(field.depth(5, 4) > 0.0f);
    field.resize(9);
    REQUIRE_FALSE(field.generatedWater(4, 4));
    REQUIRE(field.depth(4, 4) == 0.0f);
}
