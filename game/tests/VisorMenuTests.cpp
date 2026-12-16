#include "ui/VisorMenu.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <string_view>

namespace {

bool hasText(const fits::VisorFrame& frame, std::string_view needle) {
    for (const auto& draw : frame.draws) {
        if (draw.text.find(needle) != std::string::npos) return true;
    }
    return false;
}

void enterConfig(fits::VisorMenu& menu) {
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Confirm);
}

void enterGraphics(fits::VisorMenu& menu) {
    menu.open();
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Confirm);
    menu.tick(1);
    REQUIRE(menu.page() == fits::VisorPage::Graphics);
}

void requireGraphics(fits::VisorMenu& menu, const fits::GraphicsSettings& expected) {
    const auto commands = menu.drain();
    REQUIRE(commands.size() == 1);
    REQUIRE(commands.front().kind == fits::VisorCommandKind::SetGraphics);
    REQUIRE(commands.front().graphics == expected);
}

}

TEST_CASE("Visor stays out of the way until it is armed") {
    fits::VisorMenu menu;
    REQUIRE_FALSE(menu.blocksPlay());
    menu.tick(5);
    REQUIRE(menu.build(1280, 800).draws.empty());
}

TEST_CASE("Visor boot reveals the world and then offers entry") {
    fits::VisorMenu menu;
    menu.armBoot();
    REQUIRE(menu.blocksPlay());
    REQUIRE_FALSE(menu.interactive());
    menu.tick(0.05);
    const auto veiled = menu.build(1280, 800);
    bool covered = false;
    for (const auto& draw : veiled.draws) {
        if (draw.kind == fits::VisorDrawKind::Rect && draw.w > 1000.0f && draw.a > 0.8f) covered = true;
    }
    REQUIRE(covered);
    REQUIRE_FALSE(hasText(veiled, "Войти в мир"));
    menu.skipBoot();
    REQUIRE(menu.interactive());
    REQUIRE(menu.page() == fits::VisorPage::Root);
    REQUIRE(hasText(menu.build(1280, 800), "Войти в мир"));
    REQUIRE_FALSE(hasText(menu.build(1280, 800), "стабильна"));
    menu.key(fits::VisorKey::Confirm);
    for (int i = 0; i < 12; ++i) menu.tick(0.05);
    REQUIRE_FALSE(menu.blocksPlay());
    menu.open();
    menu.tick(1);
    REQUIRE(hasText(menu.build(1280, 800), "Продолжить"));
}

TEST_CASE("Visor configuration edits real camera and display controls") {
    fits::VisorWorldState world;
    world.focalMm = 18;
    world.solarHours = 23.75;
    world.flyScale = 1;
    world.renderStage = 4;
    fits::VisorMenu menu;
    menu.observe(world);
    menu.open();
    enterConfig(menu);
    REQUIRE(menu.page() == fits::VisorPage::Config);
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Left);
    REQUIRE(menu.drain().empty());
    menu.key(fits::VisorKey::Right);
    const auto focal = menu.drain();
    REQUIRE(focal.size() == 1);
    REQUIRE(focal[0].kind == fits::VisorCommandKind::SetFocal);
    REQUIRE(focal[0].number == Catch::Approx(21.0));
    for (int i = 0; i < 3; ++i) menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Right);
    const auto solar = menu.drain();
    REQUIRE(solar.size() == 1);
    REQUIRE(solar[0].kind == fits::VisorCommandKind::SetSolar);
    REQUIRE(solar[0].number == Catch::Approx(0.0).margin(1e-4));
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Right);
    const auto stage = menu.drain();
    REQUIRE(stage.size() == 1);
    REQUIRE(stage[0].kind == fits::VisorCommandKind::SetStage);
    REQUIRE(stage[0].index == 1);
    menu.key(fits::VisorKey::Back);
    REQUIRE(menu.page() == fits::VisorPage::Root);
    REQUIRE(menu.drain().empty());
}

TEST_CASE("Visor look scale stays local and session data is quoted, not invented") {
    fits::VisorWorldState world;
    world.place = "The Elderwood";
    world.mode = "Орбита";
    world.device = "AMD Radeon Graphics";
    world.chunks = 12;
    world.maxLevel = 9;
    world.solarHours = 17.35;
    fits::VisorMenu menu;
    menu.observe(world);
    menu.open();
    enterConfig(menu);
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Down);
    menu.drain();
    REQUIRE(menu.lookScale() == Catch::Approx(1.0));
    menu.key(fits::VisorKey::Right);
    REQUIRE(menu.lookScale() == Catch::Approx(1.25));
    REQUIRE(menu.drain().empty());
    menu.key(fits::VisorKey::Back);
    menu.tick(1);
    const auto archive = menu.itemRect(4, 1280, 800);
    REQUIRE(archive.valid);
    menu.click(archive.x + archive.w * 0.5f, archive.y + archive.h * 0.5f, 1280, 800);
    REQUIRE(menu.page() == fits::VisorPage::Archive);
    const auto frame = menu.build(1280, 800);
    REQUIRE(hasText(frame, "The Elderwood"));
    REQUIRE(hasText(frame, "12 чанков"));
    REQUIRE(hasText(frame, "пока не ведутся"));
    REQUIRE_FALSE(hasText(frame, "Untitled"));
    REQUIRE_FALSE(hasText(frame, "стабильна"));
    menu.key(fits::VisorKey::Confirm);
    REQUIRE(menu.page() == fits::VisorPage::Root);
    const auto identity = menu.itemRect(3, 1280, 800);
    menu.click(identity.x + identity.w * 0.5f, identity.y + identity.h * 0.5f, 1280, 800);
    REQUIRE(menu.page() == fits::VisorPage::Identity);
    REQUIRE(hasText(menu.build(1280, 800), "AMD Radeon Graphics"));
    menu.key(fits::VisorKey::Confirm);
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Confirm);
    REQUIRE(menu.page() == fits::VisorPage::Confirm);
    menu.key(fits::VisorKey::Confirm);
    REQUIRE(menu.page() == fits::VisorPage::Root);
    REQUIRE(menu.drain().empty());
    menu.key(fits::VisorKey::Confirm);
    menu.key(fits::VisorKey::Up);
    menu.key(fits::VisorKey::Confirm);
    const auto quit = menu.drain();
    REQUIRE(quit.size() == 1);
    REQUIRE(quit[0].kind == fits::VisorCommandKind::Quit);
}

TEST_CASE("Visor graphics preset drives every category and a single change becomes custom") {
    fits::VisorMenu menu;
    enterGraphics(menu);
    REQUIRE(hasText(menu.build(1280, 800), "Текстуры"));
    REQUIRE(hasText(menu.build(1280, 800), "Растительность"));
    REQUIRE(hasText(menu.build(1280, 800), "Облака"));
    REQUIRE(hasText(menu.build(1280, 800), "Туман"));
    menu.key(fits::VisorKey::Left);
    const auto preset = menu.drain();
    REQUIRE(preset.size() == 1);
    REQUIRE(preset[0].kind == fits::VisorCommandKind::SetGraphics);
    REQUIRE(preset[0].graphics.uniform());
    REQUIRE(preset[0].graphics.textures == fits::GraphicsTier::Medium);
    REQUIRE(preset[0].graphics.shadows == fits::GraphicsTier::Medium);
    REQUIRE(preset[0].graphics.vegetation == fits::GraphicsTier::Medium);
    REQUIRE(preset[0].graphics.water == fits::GraphicsTier::Medium);
    menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Left);
    const auto textures = menu.drain();
    REQUIRE(textures.size() == 1);
    REQUIRE(textures[0].graphics.textures == fits::GraphicsTier::Low);
    REQUIRE(textures[0].graphics.shadows == fits::GraphicsTier::Medium);
    REQUIRE_FALSE(textures[0].graphics.uniform());
    REQUIRE(hasText(menu.build(1280, 800), "Своё"));
    menu.key(fits::VisorKey::Back);
    REQUIRE(menu.page() == fits::VisorPage::Root);
    REQUIRE(menu.drain().empty());
}

TEST_CASE("Visor steps through five graphics presets and stops at both ends") {
    using fits::GraphicsTier;
    fits::VisorMenu menu;
    enterGraphics(menu);
    REQUIRE(hasText(menu.build(1280, 800), "Высоко"));
    fits::GraphicsSettings expected;
    menu.key(fits::VisorKey::Right);
    expected.setAll(GraphicsTier::Ultra);
    requireGraphics(menu, expected);
    REQUIRE(hasText(menu.build(1280, 800), "Ультра"));

    const auto row = menu.itemRect(0, 1280, 800);
    REQUIRE(row.valid);
    menu.click(row.x + row.w * 0.75f, row.y + row.h * 0.5f, 1280, 800);
    expected.setAll(GraphicsTier::Cinematic);
    requireGraphics(menu, expected);
    REQUIRE(hasText(menu.build(1280, 800), "Кино"));
    menu.key(fits::VisorKey::Right);
    REQUIRE(menu.drain().empty());

    for (const auto tier : {GraphicsTier::Ultra, GraphicsTier::High, GraphicsTier::Medium, GraphicsTier::Low}) {
        menu.wheel(-1);
        expected.setAll(tier);
        requireGraphics(menu, expected);
    }
    menu.key(fits::VisorKey::Left);
    REQUIRE(menu.drain().empty());
}

TEST_CASE("Visor edits each Cinematic category independently and restores the preset") {
    using fits::GraphicsSettings;
    using fits::GraphicsTier;
    fits::VisorWorldState world;
    world.graphics.setAll(GraphicsTier::Cinematic);
    fits::VisorMenu menu;
    menu.observe(world);
    enterGraphics(menu);
    REQUIRE(hasText(menu.build(1280, 800), "Кино"));
    REQUIRE(menu.drain().empty());
    for (const auto field : {&GraphicsSettings::textures, &GraphicsSettings::shadows, &GraphicsSettings::vegetation,
            &GraphicsSettings::clouds, &GraphicsSettings::fog, &GraphicsSettings::terrain, &GraphicsSettings::water}) {
        menu.key(fits::VisorKey::Down);
        menu.key(fits::VisorKey::Right);
        REQUIRE(menu.drain().empty());
        menu.key(fits::VisorKey::Left);
        auto expected = world.graphics;
        expected.*field = GraphicsTier::Ultra;
        requireGraphics(menu, expected);
        const auto mixed = menu.build(1280, 800);
        REQUIRE(hasText(mixed, "Своё"));
        REQUIRE(hasText(mixed, "Ультра"));
        menu.key(fits::VisorKey::Right);
        requireGraphics(menu, world.graphics);
        REQUIRE_FALSE(hasText(menu.build(1280, 800), "Своё"));
    }
}

TEST_CASE("Visor keyboard wraps the root list") {
    fits::VisorMenu menu;
    menu.open();
    for (int i = 0; i < 6; ++i) menu.key(fits::VisorKey::Down);
    menu.key(fits::VisorKey::Confirm);
    for (int i = 0; i < 12; ++i) menu.tick(0.05);
    REQUIRE_FALSE(menu.blocksPlay());
}
