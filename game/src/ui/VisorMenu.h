#pragma once

#include "world/GraphicsSettings.h"
#include <cstdint>
#include <string>
#include <vector>

namespace fits {

enum class VisorPage { Root, Config, Identity, Archive, Confirm, Graphics };

enum class VisorKey { Up, Down, Left, Right, Confirm, Back, Other };

enum class VisorCommandKind { Quit, SetFocal, SetSolar, SetFly, SetStage, SetLod, SetFullscreen, SetGraphics };

enum class VisorDrawKind : std::uint8_t { Rect, Text };

struct VisorRect {
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
    bool valid = false;
};

struct VisorWorldState {
    std::string place;
    std::string mode;
    std::string device;
    double sessionSeconds = 0;
    double fps = 0;
    double gpuMs = -1;
    double solarHours = 17.35;
    double focalMm = 21;
    double fovDeg = 60;
    double altitudeM = 0;
    double flyScale = 1;
    int chunks = 0;
    int maxLevel = 0;
    int trees = 0;
    int residentTrees = 0;
    int renderStage = 4;
    bool playMode = false;
    bool onMoon = false;
    bool lodDebug = false;
    bool fullscreen = false;
    GraphicsSettings graphics{};
};

struct VisorCommand {
    VisorCommandKind kind = VisorCommandKind::Quit;
    double number = 0;
    int index = 0;
    bool flag = false;
    GraphicsSettings graphics{};
};

struct VisorDraw {
    VisorDrawKind kind = VisorDrawKind::Rect;
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
    float r = 1;
    float g = 1;
    float b = 1;
    float a = 1;
    float tracking = 0;
    std::uint8_t align = 0;
    std::string text;
};

struct VisorFrame {
    std::vector<VisorDraw> draws;
};

class VisorMenu {
public:
    void armBoot();
    void skipBoot();
    void open();
    void observe(const VisorWorldState& world);
    void tick(double seconds);
    void hover(float x, float y, float width, float height);
    void click(float x, float y, float width, float height);
    void wheel(float delta);
    void key(VisorKey input);
    bool blocksPlay() const;
    bool interactive() const;
    VisorPage page() const;
    double lookScale() const;
    VisorRect itemRect(int index, float width, float height) const;
    VisorFrame build(float width, float height) const;
    std::vector<VisorCommand> drain();

private:
    enum class Mode { Hidden, Boot, Menu, Closing };
    enum class RowKind { Action, Toggle, Slider, Back };

    struct Controls {
        double focalMm = 21;
        double solarHours = 17.35;
        double lookScale = 1;
        double flyScale = 1;
        int renderStage = 4;
        bool lodDebug = false;
        bool fullscreen = false;
        GraphicsSettings graphics{};
    };

    struct Layout {
        float s = 1;
        float leftX = 0;
        float leftY = 0;
        float leftW = 0;
        float leftH = 0;
        float rightX = 0;
        float rightY = 0;
        float rightW = 0;
        float rightH = 0;
        float header = 0;
        float rowH = 0;
        float gap = 0;
        float info = 0;
        std::vector<VisorRect> rows;
    };

    void pullControls();
    void resume();
    void activate();
    void adjust(int direction);
    void adjustGraphics(int direction);
    int rowCount(VisorPage page) const;
    RowKind rowKind(VisorPage page, int index) const;
    Layout makeLayout(float width, float height) const;
    int hit(float x, float y, float width, float height) const;
    const char* subtitle() const;

    Mode mode_ = Mode::Hidden;
    VisorPage page_ = VisorPage::Root;
    Controls controls_;
    VisorWorldState world_;
    std::vector<VisorCommand> commands_;
    int selection_[6]{};
    bool entered_ = false;
    bool interactive_ = false;
    double time_ = 0;
    double bootTime_ = 0;
    float visibility_ = 0;
    float veil_ = 0;
    float calib_ = 0;
    float banner_ = 0;
    float pointerX_ = 0;
    float pointerY_ = 0;
    bool pointerValid_ = false;
};

}
