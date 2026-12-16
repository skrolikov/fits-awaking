#include "ui/VisorMenu.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <string_view>
#include <utility>

namespace fits {
namespace {

float smooth(float edge0, float edge1, float value) {
    const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float approach(float current, float target, float step) {
    if (current < target) return std::min(target, current + step);
    return std::max(target, current - step);
}

double wrapHours(double hours) {
    double wrapped = std::fmod(hours, 24.0);
    if (wrapped < 0.0) wrapped += 24.0;
    return wrapped;
}

const char* lightName(double hours) {
    const double clock = wrapHours(hours);
    if (clock >= 5.0 && clock < 8.0) return "рассвет";
    if (clock >= 8.0 && clock < 16.0) return "день";
    if (clock >= 16.0 && clock < 20.5) return "закат";
    return "ночь";
}

const char* tierName(GraphicsTier tier) {
    switch (tier) {
    case GraphicsTier::Low: return "Низко";
    case GraphicsTier::Medium: return "Средне";
    case GraphicsTier::Ultra: return "Ультра";
    case GraphicsTier::Cinematic: return "Кино";
    default: return "Высоко";
    }
}

const char* qualityName(const GraphicsSettings& graphics) {
    return graphics.uniform() ? tierName(graphics.textures) : "Своё";
}

GraphicsTier stepTier(GraphicsTier tier, int direction) {
    int next = int(tier) + (direction > 0 ? 1 : -1);
    next = std::clamp(next, int(GraphicsTier::Low), int(GraphicsTier::Cinematic));
    return GraphicsTier(next);
}

const char* stageName(int stage) {
    switch (stage) {
    case 1: return "Геометрия";
    case 2: return "Материал";
    case 3: return "Свет";
    default: return "Полный";
    }
}

std::string formatScale(double value) {
    if (value >= 1.0) return std::format("x{:.2f}", value);
    return std::format("x{:.3f}", value);
}

std::string formatHoursShort(double hours) {
    const double clock = wrapHours(hours);
    int hour = int(std::floor(clock));
    int minutes = int(std::lround((clock - hour) * 60.0));
    if (minutes >= 60) {
        minutes = 0;
        hour = (hour + 1) % 24;
    }
    return std::format("{:02}:{:02}", hour, minutes);
}

std::string formatSolar(double hours) {
    return formatHoursShort(hours) + " | " + lightName(hours);
}

std::string formatClock(double seconds) {
    const int total = std::clamp(int(std::floor(seconds)), 0, 359999);
    return std::format("{:02}:{:02}:{:02}", total / 3600, (total / 60) % 60, total % 60);
}

std::string formatAltitude(double meters) {
    const double magnitude = std::abs(meters);
    if (magnitude >= 100000.0) return std::format("{:.1f} км", meters / 1000.0);
    if (magnitude >= 10000.0) return std::format("{:.2f} км", meters / 1000.0);
    return std::format("{:.0f} м", meters);
}

std::string clipText(std::string_view text, std::size_t maxChars) {
    std::size_t count = 0;
    std::size_t end = 0;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        std::size_t length = 1;
        if ((lead & 0xE0) == 0xC0) length = 2;
        else if ((lead & 0xF0) == 0xE0) length = 3;
        else if ((lead & 0xF8) == 0xF0) length = 4;
        if (i + length > text.size()) break;
        if (count == maxChars) return std::string(text.substr(0, end)) + "...";
        ++count;
        i += length;
        end = i;
    }
    return std::string(text);
}

std::string shown(std::string_view text) {
    return text.empty() ? std::string("-") : std::string(text);
}

double stepTo(double value, const double* steps, int count, int direction) {
    if (direction > 0) {
        for (int i = 0; i < count; ++i) if (steps[i] > value + 1e-4) return steps[i];
        return steps[count - 1];
    }
    for (int i = count - 1; i >= 0; --i) if (steps[i] < value - 1e-4) return steps[i];
    return steps[0];
}

constexpr double kFocal[]{18, 21, 24, 28, 35, 50, 70, 85, 105, 135, 200};
constexpr double kLook[]{0.25, 0.5, 0.75, 1, 1.25, 1.5, 2, 2.5, 3};
constexpr double kFly[]{0.03125, 0.0625, 0.125, 0.25, 0.5, 1, 2, 4, 8, 16, 32};

struct Ink {
    float r, g, b, a;
};

constexpr Ink kPaper{0.93f, 0.95f, 0.97f, 1.0f};
constexpr Ink kDim{0.68f, 0.74f, 0.78f, 1.0f};
constexpr Ink kBlue{0.47f, 0.76f, 1.0f, 1.0f};
constexpr Ink kAmber{1.0f, 0.74f, 0.38f, 1.0f};
constexpr Ink kRed{1.0f, 0.46f, 0.40f, 1.0f};
constexpr Ink kGlass{0.015f, 0.018f, 0.024f, 0.62f};

}

void VisorMenu::armBoot() {
    if (mode_ != Mode::Hidden) return;
    mode_ = Mode::Boot;
    page_ = VisorPage::Root;
    selection_[0] = 0;
    bootTime_ = 0;
    visibility_ = 0;
    veil_ = 1;
    calib_ = 0;
    banner_ = 0;
    interactive_ = false;
}

void VisorMenu::skipBoot() {
    if (mode_ != Mode::Boot) return;
    bootTime_ = 3.2;
    visibility_ = 1;
    veil_ = 0;
    calib_ = 0;
    banner_ = 0;
    if (!interactive_) {
        interactive_ = true;
        pullControls();
    }
}

void VisorMenu::open() {
    if (mode_ == Mode::Boot) {
        skipBoot();
        return;
    }
    if (mode_ == Mode::Closing) {
        mode_ = Mode::Menu;
        page_ = VisorPage::Root;
        selection_[0] = 0;
        interactive_ = true;
        return;
    }
    if (mode_ != Mode::Hidden) return;
    pullControls();
    mode_ = Mode::Menu;
    page_ = VisorPage::Root;
    selection_[0] = 0;
    interactive_ = true;
    visibility_ = 0;
    veil_ = 0;
    calib_ = 0;
    banner_ = 0;
}

void VisorMenu::observe(const VisorWorldState& world) { world_ = world; }

void VisorMenu::tick(double seconds) {
    time_ += std::clamp(seconds, 0.0, 0.1);
    const float dt = float(std::clamp(seconds, 0.0, 0.1));
    if (mode_ == Mode::Hidden) return;
    if (mode_ == Mode::Boot) {
        bootTime_ += dt;
        const float t = float(bootTime_);
        veil_ = 1.0f - smooth(0.12f, 1.15f, t);
        calib_ = smooth(0.28f, 0.95f, t) * (1.0f - smooth(2.2f, 3.05f, t));
        banner_ = smooth(0.95f, 1.4f, t) * (1.0f - smooth(2.05f, 2.8f, t));
        visibility_ = smooth(1.55f, 2.5f, t);
        if (!interactive_ && bootTime_ >= 2.2) {
            interactive_ = true;
            pullControls();
        }
        return;
    }
    veil_ = 0;
    calib_ = 0;
    banner_ = 0;
    if (mode_ == Mode::Menu) {
        visibility_ = approach(visibility_, 1.0f, dt / 0.28f);
        return;
    }
    visibility_ = approach(visibility_, 0.0f, dt / 0.22f);
    if (visibility_ <= 0.001f) {
        visibility_ = 0;
        mode_ = Mode::Hidden;
        interactive_ = false;
    }
}

void VisorMenu::hover(float x, float y, float width, float height) {
    if (!interactive_) return;
    if (pointerValid_ && std::abs(x - pointerX_) < 1.5f && std::abs(y - pointerY_) < 1.5f) return;
    pointerX_ = x;
    pointerY_ = y;
    pointerValid_ = true;
    const int row = hit(x, y, width, height);
    if (row >= 0) selection_[int(page_)] = row;
}

void VisorMenu::click(float x, float y, float width, float height) {
    pointerX_ = x;
    pointerY_ = y;
    pointerValid_ = true;
    if (!interactive_) {
        if (mode_ == Mode::Boot) skipBoot();
        return;
    }
    const int row = hit(x, y, width, height);
    if (row < 0) return;
    selection_[int(page_)] = row;
    const auto kind = rowKind(page_, row);
    if (kind == RowKind::Slider) {
        const auto rect = itemRect(row, width, height);
        adjust(x < rect.x + rect.w * 0.5f ? -1 : 1);
    } else activate();
}

void VisorMenu::wheel(float delta) {
    if (!interactive_ || delta == 0.0f) return;
    adjust(delta > 0.0f ? 1 : -1);
}

void VisorMenu::key(VisorKey input) {
    if (mode_ == Mode::Hidden) return;
    if (!interactive_) {
        if (mode_ == Mode::Boot) skipBoot();
        return;
    }
    const int count = rowCount(page_);
    int& selected = selection_[int(page_)];
    selected = std::clamp(selected, 0, std::max(count - 1, 0));
    switch (input) {
    case VisorKey::Up: selected = (selected + count - 1) % count; break;
    case VisorKey::Down: selected = (selected + 1) % count; break;
    case VisorKey::Left: adjust(-1); break;
    case VisorKey::Right: adjust(1); break;
    case VisorKey::Confirm: activate(); break;
    case VisorKey::Back:
        if (page_ == VisorPage::Root) resume();
        else page_ = VisorPage::Root;
        break;
    case VisorKey::Other: break;
    }
}

bool VisorMenu::blocksPlay() const { return mode_ != Mode::Hidden; }
bool VisorMenu::interactive() const { return interactive_; }
VisorPage VisorMenu::page() const { return page_; }
double VisorMenu::lookScale() const { return controls_.lookScale; }

VisorRect VisorMenu::itemRect(int index, float width, float height) const {
    const Layout layout = makeLayout(width, height);
    if (index < 0 || index >= int(layout.rows.size())) return {};
    return layout.rows[std::size_t(index)];
}

std::vector<VisorCommand> VisorMenu::drain() { return std::exchange(commands_, {}); }

void VisorMenu::pullControls() {
    controls_.focalMm = world_.focalMm;
    controls_.solarHours = wrapHours(world_.solarHours);
    controls_.flyScale = world_.flyScale;
    controls_.renderStage = std::clamp(world_.renderStage, 1, 4);
    controls_.lodDebug = world_.lodDebug;
    controls_.fullscreen = world_.fullscreen;
    controls_.graphics = world_.graphics;
}

void VisorMenu::resume() {
    entered_ = true;
    mode_ = Mode::Closing;
    interactive_ = false;
}

void VisorMenu::activate() {
    const int selected = std::clamp(selection_[int(page_)], 0, rowCount(page_) - 1);
    const auto kind = rowKind(page_, selected);
    if (page_ == VisorPage::Root) {
        switch (selected) {
        case 0: resume(); break;
        case 1: page_ = VisorPage::Config; break;
        case 2: page_ = VisorPage::Graphics; break;
        case 3: page_ = VisorPage::Identity; break;
        case 4: page_ = VisorPage::Archive; break;
        default:
            page_ = VisorPage::Confirm;
            selection_[int(VisorPage::Confirm)] = 1;
            break;
        }
        return;
    }
    if (page_ == VisorPage::Confirm) {
        if (selected == 0) commands_.push_back({VisorCommandKind::Quit});
        else page_ = VisorPage::Root;
        return;
    }
    if (kind == RowKind::Back) {
        page_ = VisorPage::Root;
        return;
    }
    if (kind == RowKind::Toggle) adjust(1);
}

void VisorMenu::adjustGraphics(int direction) {
    const int selected = std::clamp(selection_[int(page_)], 0, rowCount(page_) - 1);
    if (rowKind(page_, selected) != RowKind::Slider) return;
    auto& graphics = controls_.graphics;
    if (selected == 0) {
        if (!graphics.uniform()) graphics.setAll(direction > 0 ? GraphicsTier::High : GraphicsTier::Low);
        else {
            const auto next = stepTier(graphics.textures, direction);
            if (next == graphics.textures) return;
            graphics.setAll(next);
        }
    } else {
        GraphicsTier* field = nullptr;
        switch (selected) {
        case 1: field = &graphics.textures; break;
        case 2: field = &graphics.shadows; break;
        case 3: field = &graphics.vegetation; break;
        case 4: field = &graphics.clouds; break;
        case 5: field = &graphics.fog; break;
        case 6: field = &graphics.terrain; break;
        case 7: field = &graphics.water; break;
        default: break;
        }
        if (!field) return;
        const auto next = stepTier(*field, direction);
        if (next == *field) return;
        *field = next;
    }
    commands_.push_back({VisorCommandKind::SetGraphics, 0, 0, false, graphics});
}

void VisorMenu::adjust(int direction) {
    if (direction == 0) return;
    if (page_ == VisorPage::Graphics) {
        adjustGraphics(direction);
        return;
    }
    if (page_ != VisorPage::Config) return;
    const int selected = std::clamp(selection_[int(page_)], 0, rowCount(page_) - 1);
    const auto kind = rowKind(page_, selected);
    if (kind != RowKind::Slider && kind != RowKind::Toggle) return;
    switch (selected) {
    case 0:
        controls_.fullscreen = !controls_.fullscreen;
        commands_.push_back({VisorCommandKind::SetFullscreen, 0, 0, controls_.fullscreen});
        break;
    case 1: {
        const double next = stepTo(controls_.focalMm, kFocal, int(std::size(kFocal)), direction);
        if (std::abs(next - controls_.focalMm) < 1e-4) return;
        controls_.focalMm = next;
        commands_.push_back({VisorCommandKind::SetFocal, next});
        break;
    }
    case 2:
        controls_.lookScale = stepTo(controls_.lookScale, kLook, int(std::size(kLook)), direction);
        break;
    case 3: {
        const double next = stepTo(controls_.flyScale, kFly, int(std::size(kFly)), direction);
        if (std::abs(next - controls_.flyScale) < 1e-6) return;
        controls_.flyScale = next;
        commands_.push_back({VisorCommandKind::SetFly, next});
        break;
    }
    case 4: {
        controls_.solarHours = wrapHours(controls_.solarHours + direction * 0.25);
        commands_.push_back({VisorCommandKind::SetSolar, controls_.solarHours});
        break;
    }
    case 5: {
        int next = controls_.renderStage + direction;
        if (next > 4) next = 1;
        if (next < 1) next = 4;
        controls_.renderStage = next;
        commands_.push_back({VisorCommandKind::SetStage, 0, next, false});
        break;
    }
    case 6:
        controls_.lodDebug = !controls_.lodDebug;
        commands_.push_back({VisorCommandKind::SetLod, 0, 0, controls_.lodDebug});
        break;
    default: break;
    }
}

int VisorMenu::rowCount(VisorPage page) const {
    switch (page) {
    case VisorPage::Root: return 6;
    case VisorPage::Config: return 8;
    case VisorPage::Graphics: return 9;
    case VisorPage::Confirm: return 2;
    default: return 1;
    }
}

VisorMenu::RowKind VisorMenu::rowKind(VisorPage page, int index) const {
    if (page == VisorPage::Config) {
        if (index == 7) return RowKind::Back;
        if (index == 0 || index == 6) return RowKind::Toggle;
        return RowKind::Slider;
    }
    if (page == VisorPage::Graphics) return index == 8 ? RowKind::Back : RowKind::Slider;
    if (page == VisorPage::Identity || page == VisorPage::Archive) return RowKind::Back;
    return RowKind::Action;
}

VisorMenu::Layout VisorMenu::makeLayout(float width, float height) const {
    Layout layout;
    if (mode_ == Mode::Hidden || width < 2.0f || height < 2.0f) return layout;
    layout.s = std::clamp(std::min(width / 1280.0f, height / 800.0f), 0.62f, 1.5f);
    const float s = layout.s;
    const float margin = std::max(16.0f, 32.0f * s);
    const float panelW = std::min(368.0f * s, std::max(188.0f, (width - margin * 2.0f - 18.0f * s) * 0.46f));
    const float slide = (1.0f - std::clamp(visibility_, 0.0f, 1.0f)) * 46.0f * s;
    layout.leftX = margin - slide;
    layout.leftY = std::max(22.0f, 48.0f * s);
    layout.leftW = panelW;
    layout.rightW = panelW;
    layout.rightX = width - margin - panelW + slide;
    layout.rightY = layout.leftY;
    layout.header = 86.0f * s;
    layout.rowH = 40.0f * s;
    layout.gap = 4.0f * s;
    const float pitch = 22.0f * s;
    if (page_ == VisorPage::Identity) layout.info = 6.0f * pitch + 8.0f * s;
    else if (page_ == VisorPage::Archive) layout.info = 7.0f * pitch + 8.0f * s;
    else if (page_ == VisorPage::Confirm) layout.info = 34.0f * s;
    const int rows = rowCount(page_);
    const float rowsH = layout.info + rows * layout.rowH + std::max(0, rows - 1) * layout.gap;
    layout.leftH = layout.header + rowsH + 16.0f * s;
    const float rightNeed = 34.0f * s + 10.0f * 20.0f * s + 36.0f * s;
    layout.rightH = std::max(layout.leftH, rightNeed);
    const float maxH = std::max(140.0f, height - layout.leftY - 40.0f * s);
    layout.leftH = std::min(layout.leftH, maxH);
    layout.rightH = std::min(layout.rightH, maxH);
    layout.rows.resize(std::size_t(rows));
    float y = layout.leftY + layout.header + layout.info;
    for (int i = 0; i < rows; ++i) {
        auto& row = layout.rows[std::size_t(i)];
        row.x = layout.leftX + 10.0f * s;
        row.y = y;
        row.w = layout.leftW - 20.0f * s;
        row.h = layout.rowH;
        row.valid = true;
        y += layout.rowH + layout.gap;
    }
    return layout;
}

int VisorMenu::hit(float x, float y, float width, float height) const {
    const Layout layout = makeLayout(width, height);
    for (int i = 0; i < int(layout.rows.size()); ++i) {
        const auto& row = layout.rows[std::size_t(i)];
        if (x >= row.x && y >= row.y && x <= row.x + row.w && y <= row.y + row.h) return i;
    }
    return -1;
}

const char* VisorMenu::subtitle() const {
    switch (page_) {
    case VisorPage::Config: return "Изображение, камера и управление";
    case VisorPage::Graphics: return "Качество изображения";
    case VisorPage::Identity: return "Текущий сеанс";
    case VisorPage::Archive: return "Текущее место";
    case VisorPage::Confirm: return "Сеанс будет закрыт";
    default: return entered_ ? "Сеанс на паузе" : "Мир уже в поле зрения";
    }
}

VisorFrame VisorMenu::build(float width, float height) const {
    VisorFrame frame;
    if (mode_ == Mode::Hidden || width < 2.0f || height < 2.0f) return frame;
    const Layout layout = makeLayout(width, height);
    const float s = layout.s;
    const float opacity = std::clamp(visibility_, 0.0f, 1.0f);
    auto rect = [&](float x, float y, float w, float h, float r, float g, float b, float a) {
        if (a < 0.004f || w < 0.5f || h < 0.5f) return;
        VisorDraw draw;
        draw.kind = VisorDrawKind::Rect;
        draw.x = std::round(x);
        draw.y = std::round(y);
        draw.w = std::max(1.0f, std::round(w));
        draw.h = std::max(1.0f, std::round(h));
        draw.r = r;
        draw.g = g;
        draw.b = b;
        draw.a = a;
        frame.draws.push_back(std::move(draw));
    };
    auto text = [&](float x, float y, float w, float size, std::string value, Ink ink, std::uint8_t align = 0, float tracking = 0) {
        if (ink.a < 0.004f || value.empty() || size < 1.0f) return;
        VisorDraw draw;
        draw.kind = VisorDrawKind::Text;
        draw.x = std::round(x);
        draw.y = std::round(y);
        draw.w = w;
        draw.h = size;
        draw.r = ink.r;
        draw.g = ink.g;
        draw.b = ink.b;
        draw.a = ink.a;
        draw.tracking = tracking;
        draw.align = align;
        draw.text = std::move(value);
        frame.draws.push_back(std::move(draw));
    };
    auto ink = [](Ink color, float alpha) {
        color.a *= alpha;
        return color;
    };
    auto plate = [&](float x, float y, float w, float h, float alpha) {
        rect(x, y, w, h, kGlass.r, kGlass.g, kGlass.b, kGlass.a * alpha);
        rect(x, y, w, 1, 0.85f, 0.92f, 1.0f, 0.28f * alpha);
        rect(x, y + h - 1, w, 1, 0.85f, 0.92f, 1.0f, 0.16f * alpha);
        rect(x, y, 1, h, 0.85f, 0.92f, 1.0f, 0.20f * alpha);
        rect(x + w - 1, y, 1, h, 0.85f, 0.92f, 1.0f, 0.20f * alpha);
        const float mark = 12.0f * s;
        rect(x, y, mark, 1, kBlue.r, kBlue.g, kBlue.b, 0.85f * alpha);
        rect(x, y, 1, mark, kBlue.r, kBlue.g, kBlue.b, 0.85f * alpha);
        rect(x + w - mark, y, mark, 1, kBlue.r, kBlue.g, kBlue.b, 0.55f * alpha);
        rect(x + w - 1, y + h - mark, 1, mark, kBlue.r, kBlue.g, kBlue.b, 0.55f * alpha);
    };

    if (veil_ > 0.004f) rect(0, 0, width, height, 0, 0, 0, veil_);
    float dim = 0.30f;
    if (page_ == VisorPage::Config || page_ == VisorPage::Graphics) dim = 0.40f;
    if (page_ == VisorPage::Confirm) dim = 0.48f;
    if (opacity > 0.004f) rect(0, 0, width, height, 0, 0, 0, dim * opacity);

    const float bracket = std::clamp(calib_ * 0.95f + opacity * 0.42f, 0.0f, 0.9f);
    if (bracket > 0.02f) {
        const float inset = std::max(12.0f, 18.0f * s);
        const float arm = 24.0f * s;
        const Ink line = ink(kPaper, bracket);
        rect(inset, inset, arm, 1, line.r, line.g, line.b, line.a);
        rect(inset, inset, 1, arm, line.r, line.g, line.b, line.a);
        rect(width - inset - arm, inset, arm, 1, line.r, line.g, line.b, line.a);
        rect(width - inset - 1, inset, 1, arm, line.r, line.g, line.b, line.a);
        rect(inset, height - inset - 1, arm, 1, line.r, line.g, line.b, line.a);
        rect(inset, height - inset - arm, 1, arm, line.r, line.g, line.b, line.a);
        rect(width - inset - arm, height - inset - 1, arm, 1, line.r, line.g, line.b, line.a);
        rect(width - inset - 1, height - inset - arm, 1, arm, line.r, line.g, line.b, line.a);
    }
    if (calib_ > 0.04f) {
        const float cx = width * 0.5f;
        const float cy = height * 0.5f;
        const float gap = 7.0f * s;
        const float arm = 16.0f * s;
        const float alpha = calib_ * 0.75f;
        rect(cx - gap - arm, cy, arm, 1, kBlue.r, kBlue.g, kBlue.b, alpha);
        rect(cx + gap, cy, arm, 1, kBlue.r, kBlue.g, kBlue.b, alpha);
        rect(cx, cy - gap - arm, 1, arm, kBlue.r, kBlue.g, kBlue.b, alpha);
        rect(cx, cy + gap, 1, arm, kBlue.r, kBlue.g, kBlue.b, alpha);
        for (int i = 0; i < 4; ++i) {
            const float y = height * (0.36f + 0.08f * float(i));
            rect(14.0f, y, 9.0f * s, 1, kPaper.r, kPaper.g, kPaper.b, calib_ * 0.45f);
            rect(width - 14.0f - 9.0f * s, y, 9.0f * s, 1, kPaper.r, kPaper.g, kPaper.b, calib_ * 0.45f);
        }
    }
    if (banner_ > 0.02f) {
        rect(width * 0.5f - 210.0f * s, height * 0.70f, 420.0f * s, 28.0f * s, kGlass.r, kGlass.g, kGlass.b, 0.72f * banner_);
        text(0, height * 0.70f + 6.0f * s, width, 13.0f * s, "FITS / VISOR INITIALIZED", ink(kPaper, banner_), 1, 1.2f * s);
    }

    if (opacity < 0.02f) return frame;
    plate(layout.leftX, layout.leftY, layout.leftW, layout.leftH, opacity);
    plate(layout.rightX, layout.rightY, layout.rightW, layout.rightH, opacity);
    const float scanY = std::fmod(float(time_) * 36.0f, std::max(height, 1.0f));
    rect(layout.leftX, scanY, layout.leftW, 1, kBlue.r, kBlue.g, kBlue.b, 0.10f * opacity);
    rect(layout.rightX, scanY, layout.rightW, 1, kBlue.r, kBlue.g, kBlue.b, 0.08f * opacity);

    text(layout.leftX + 18.0f * s, layout.leftY + 14.0f * s, layout.leftW, 14.0f * s, "FITS", ink(kBlue, opacity), 0, 0.6f * s);
    text(layout.leftX + 18.0f * s, layout.leftY + 30.0f * s, layout.leftW, 22.0f * s, "VISOR", ink(kPaper, opacity));
    text(layout.leftX + 18.0f * s, layout.leftY + 58.0f * s, layout.leftW - 28.0f * s, 13.0f * s, subtitle(), ink(kDim, opacity));
    rect(layout.leftX + 18.0f * s, layout.leftY + 78.0f * s, layout.leftW - 36.0f * s, 1, kPaper.r, kPaper.g, kPaper.b, 0.18f * opacity);

    const int selected = std::clamp(selection_[int(page_)], 0, std::max(rowCount(page_) - 1, 0));
    const float itemSize = 16.0f * s;
    for (int i = 0; i < int(layout.rows.size()); ++i) {
        const auto& row = layout.rows[std::size_t(i)];
        const bool hot = i == selected;
        const bool danger = (page_ == VisorPage::Confirm && i == 0) || (page_ == VisorPage::Root && i == 5);
        if (hot) rect(row.x, row.y, row.w, row.h, kBlue.r, kBlue.g, kBlue.b, 0.14f * opacity);
        rect(row.x, row.y, 2, row.h, hot ? kBlue.r : (danger ? kRed.r : kPaper.r), hot ? kBlue.g : (danger ? kRed.g : kPaper.g), hot ? kBlue.b : (danger ? kRed.b : kPaper.b), (hot ? 0.95f : 0.28f) * opacity);
        std::string caption;
        std::string value;
        if (page_ == VisorPage::Root) {
            switch (i) {
            case 0: caption = entered_ ? "Продолжить" : "Войти в мир"; break;
            case 1: caption = "Конфигурация"; break;
            case 2: caption = "Графика"; break;
            case 3: caption = "Идентификация"; break;
            case 4: caption = "Архив"; break;
            default: caption = "Завершение сеанса"; break;
            }
        } else if (page_ == VisorPage::Config) {
            switch (i) {
            case 0: caption = "Полный экран"; value = controls_.fullscreen ? "Вкл" : "Выкл"; break;
            case 1: caption = "Фокус"; value = std::format("{:.0f} мм", controls_.focalMm); break;
            case 2: caption = "Чувствительность"; value = formatScale(controls_.lookScale); break;
            case 3: caption = "Скорость полёта"; value = formatScale(controls_.flyScale); break;
            case 4: caption = "Солнце"; value = formatHoursShort(controls_.solarHours); break;
            case 5: caption = "Режим кадра"; value = stageName(controls_.renderStage); break;
            case 6: caption = "Цвета LOD"; value = controls_.lodDebug ? "Вкл" : "Выкл"; break;
            default: caption = "Назад"; break;
            }
        } else if (page_ == VisorPage::Graphics) {
            switch (i) {
            case 0: caption = "Качество"; value = qualityName(controls_.graphics); break;
            case 1: caption = "Текстуры"; value = tierName(controls_.graphics.textures); break;
            case 2: caption = "Тени"; value = tierName(controls_.graphics.shadows); break;
            case 3: caption = "Растительность"; value = tierName(controls_.graphics.vegetation); break;
            case 4: caption = "Облака"; value = tierName(controls_.graphics.clouds); break;
            case 5: caption = "Туман"; value = tierName(controls_.graphics.fog); break;
            case 6: caption = "Рельеф"; value = tierName(controls_.graphics.terrain); break;
            case 7: caption = "Вода"; value = tierName(controls_.graphics.water); break;
            default: caption = "Назад"; break;
            }
        } else if (page_ == VisorPage::Confirm) caption = i == 0 ? "Завершить" : "Отмена";
        else caption = "Назад";
        const auto kind = rowKind(page_, i);
        if (hot && (kind == RowKind::Slider || kind == RowKind::Toggle) && !value.empty()) value = "<  " + value + "  >";
        Ink captionInk = hot ? kPaper : kDim;
        if (danger) captionInk = hot ? kRed : Ink{0.86f, 0.62f, 0.56f, 1};
        const float textY = row.y + (row.h - itemSize) * 0.5f;
        text(row.x + 12.0f * s, textY, 0, 12.0f * s, std::format("{:02}", i + 1), ink(hot ? kBlue : kDim, opacity));
        text(row.x + 40.0f * s, textY, row.w - 52.0f * s, itemSize, caption, ink(captionInk, opacity));
        if (!value.empty()) text(row.x, textY, row.w - 12.0f * s, 13.5f * s, value, ink(hot ? kBlue : kDim, opacity), 2);
        if (hot) {
            const float sweep = std::fmod(float(time_) * 0.55f, 1.0f);
            rect(row.x + sweep * std::max(0.0f, row.w - 28.0f * s), row.y + row.h - 2.0f, 28.0f * s, 1, kBlue.r, kBlue.g, kBlue.b, 0.65f * opacity);
        }
    }

    if (page_ == VisorPage::Confirm) {
        text(layout.leftX + 18.0f * s, layout.leftY + layout.header, layout.leftW - 36.0f * s, 14.0f * s,
            "Закрыть окно и выйти?", ink(kPaper, opacity));
    } else if (page_ == VisorPage::Identity || page_ == VisorPage::Archive) {
        const float x = layout.leftX + 18.0f * s;
        float y = layout.leftY + layout.header;
        const float pitch = 22.0f * s;
        const float box = layout.leftW - 36.0f * s;
        auto line = [&](std::string value, Ink color) {
            text(x, y, box, 13.5f * s, std::move(value), ink(color, opacity));
            y += pitch;
        };
        if (page_ == VisorPage::Identity) {
            line("Устройство", kDim);
            line(clipText(shown(world_.device), 34), kPaper);
            line(std::format("Режим  {}", shown(world_.mode)), kPaper);
            line(std::format("Место  {}", clipText(shown(world_.place), 28)), kPaper);
            line(std::format("Оптика  {:.0f} мм | {:.0f} град", world_.focalMm, world_.fovDeg), kPaper);
            const std::string gpu = world_.gpuMs < 0 ? std::string("-") : std::format("{:.2f} мс", world_.gpuMs);
            const std::string fps = world_.fps < 1 ? std::string("-") : std::format("{:.0f}", world_.fps);
            line(std::format("Сеанс  {}  |  {} к/с  |  GPU {}", formatClock(world_.sessionSeconds), fps, gpu), kPaper);
        } else {
            line(std::format("Место  {}", clipText(shown(world_.place), 28)), kPaper);
            line(std::format("Высота  {}", formatAltitude(world_.altitudeM)), kPaper);
            line(std::format("Свет  {}", formatSolar(world_.solarHours)), kPaper);
            line(std::format("Покрытие  {} чанков, уровень {}", world_.chunks, world_.maxLevel), kPaper);
            line(std::format("Растительность  {} / {}", world_.trees, world_.residentTrees), kPaper);
            line("Журнал открытий и сохранения", kDim);
            line("пока не ведутся.", kDim);
        }
    }

    text(layout.rightX + 18.0f * s, layout.rightY + 14.0f * s, layout.rightW, 14.0f * s, "СЕАНС", ink(kBlue, opacity), 0, 0.6f * s);
    rect(layout.rightX + 18.0f * s, layout.rightY + 36.0f * s, layout.rightW - 36.0f * s, 1, kPaper.r, kPaper.g, kPaper.b, 0.18f * opacity);
    const std::string gpu = world_.gpuMs < 0 ? std::string("-") : std::format("{:.2f} мс", world_.gpuMs);
    const std::string fps = world_.fps < 1 ? std::string("-") : std::format("{:.0f}", world_.fps);
    const std::pair<const char*, std::string> facts[]{
        {"Место", clipText(shown(world_.place), 28)},
        {"Режим", clipText(shown(world_.mode), 28)},
        {"Свет", formatSolar(world_.solarHours)},
        {"Высота", formatAltitude(world_.altitudeM)},
        {"Фокус", std::format("{:.0f} мм", world_.focalMm)},
        {"Чанки", std::format("{}  L{}", world_.chunks, world_.maxLevel)},
        {"Деревья", std::format("{} / {}", world_.trees, world_.residentTrees)},
        {"Кадры", fps},
        {"GPU", gpu},
        {"Время", formatClock(world_.sessionSeconds)},
    };
    float factY = layout.rightY + 48.0f * s;
    for (const auto& [label, value] : facts) {
        text(layout.rightX + 18.0f * s, factY, layout.rightW * 0.42f, 13.0f * s, label, ink(kDim, opacity));
        text(layout.rightX + 18.0f * s, factY, layout.rightW - 36.0f * s, 13.0f * s, value, ink(kPaper, opacity), 2);
        factY += 20.0f * s;
    }
    const bool measuring = world_.gpuMs < 0;
    const Ink lamp = measuring ? kAmber : kBlue;
    rect(layout.rightX + 18.0f * s, layout.rightY + layout.rightH - 24.0f * s, 6.0f * s, 6.0f * s, lamp.r, lamp.g, lamp.b, opacity);
    text(layout.rightX + 30.0f * s, layout.rightY + layout.rightH - 26.0f * s, layout.rightW, 13.0f * s,
        measuring ? "СБОР ДАННЫХ" : "В СЕТИ", ink(lamp, opacity), 0, 0.4f * s);

    rect(width * 0.5f - 150.0f * s, 14.0f * s, 300.0f * s, 18.0f * s, kGlass.r, kGlass.g, kGlass.b, 0.55f * opacity);
    text(0, 16.0f * s, width, 14.0f * s, "FITS / VISOR", ink(kPaper, opacity), 1, 0.5f * s);
    const char* hint = "ESC - назад    стрелки - выбор    ENTER - подтвердить";
    if (!interactive_ && mode_ == Mode::Boot) hint = "Любая клавиша пропускает калибровку";
    else if (page_ == VisorPage::Config || page_ == VisorPage::Graphics) hint = "ESC - назад    влево и вправо меняют значение";
    else if (page_ == VisorPage::Confirm) hint = "ESC - отмена    ENTER - подтвердить";
    rect(width * 0.5f - 250.0f * s, height - 34.0f * s, 500.0f * s, 20.0f * s, kGlass.r, kGlass.g, kGlass.b, 0.55f * opacity);
    text(0, height - 31.0f * s, width, 12.0f * s, hint, ink(kDim, opacity), 1);
    return frame;
}

}
