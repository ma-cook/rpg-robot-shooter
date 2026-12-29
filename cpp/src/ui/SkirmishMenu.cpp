#include "ui/SkirmishMenu.hpp"

#include "core/Input.hpp"

#include <algorithm>

namespace {
constexpr Color kMenuBg{11, 14, 20, 245};
constexpr Color kTitle{140, 235, 255, 242};
constexpr Color kSubtitle{230, 237, 243, 153};
constexpr Color kButtonText{230, 237, 243, 230};
constexpr Color kDisabledText{230, 237, 243, 85};
constexpr Color kButtonBg{20, 27, 40, 230};
constexpr Color kButtonBorder{140, 235, 255, 115};
constexpr Color kHoverBg{64, 156, 255, 56};
constexpr Color kHoverBorder{140, 235, 255, 230};
constexpr Color kSelectedBg{64, 156, 255, 72};
constexpr Color kSelectedBorder{140, 235, 255, 235};

constexpr int kTitleFontSize = 42;
constexpr int kSubtitleFontSize = 14;
constexpr int kLabelFontSize = 16;
constexpr int kButtonFontSize = 16;

void drawButtonRect(const Rectangle& rect, bool hot, bool selected, bool enabled) {
    DrawRectangleRec(rect, selected ? kSelectedBg : (hot ? kHoverBg : kButtonBg));
    DrawRectangleLinesEx(rect, 1.0f,
                         selected ? kSelectedBorder : (hot ? kHoverBorder : kButtonBorder));
    (void)enabled;
}

void drawCenteredText(const char* text, const Rectangle& rect, int fontSize, Color color) {
    const int width = MeasureText(text, fontSize);
    DrawText(text, static_cast<int>(rect.x + (rect.width - static_cast<float>(width)) * 0.5f),
             static_cast<int>(rect.y + (rect.height - static_cast<float>(fontSize)) * 0.5f),
             fontSize, color);
}

void drawCounter(const Rectangle& minus, const Rectangle& plus, int value, int minValue,
                 int maxValue, float centerX) {
    const bool minusEnabled = value > minValue;
    const bool plusEnabled = value < maxValue;
    const Vector2 mouse = GetMousePosition();
    const bool minusHot = minusEnabled && CheckCollisionPointRec(mouse, minus);
    const bool plusHot = plusEnabled && CheckCollisionPointRec(mouse, plus);

    drawButtonRect(minus, minusHot, false, minusEnabled);
    drawButtonRect(plus, plusHot, false, plusEnabled);
    drawCenteredText("-", minus, kButtonFontSize, minusEnabled ? kButtonText : kDisabledText);
    drawCenteredText("+", plus, kButtonFontSize, plusEnabled ? kButtonText : kDisabledText);

    const char* valueText = TextFormat("%d", value);
    const int valueWidth = MeasureText(valueText, kButtonFontSize);
    DrawText(valueText, static_cast<int>(centerX - static_cast<float>(valueWidth) * 0.5f),
             static_cast<int>(minus.y + (minus.height - kButtonFontSize) * 0.5f),
             kButtonFontSize, kButtonText);
}
}  // namespace

SkirmishMenu::SkirmishMenu() {
    config_.mode = MatchMode::Team;
    config_.ffaAiCount = 3;
    config_.alliedAiCount = 1;
    config_.enemyAiCount = 2;

    const float cx = static_cast<float>(GetScreenWidth()) * 0.5f;
    const float bottom = static_cast<float>(GetScreenHeight());

    modeFfa_ = Rectangle{cx - 238.0f, 172.0f, 228.0f, 46.0f};
    modeTeam_ = Rectangle{cx + 10.0f, 172.0f, 228.0f, 46.0f};

    const float controlX = cx + 128.0f;
    ffaMinus_ = Rectangle{controlX, 300.0f, 40.0f, 40.0f};
    ffaPlus_ = Rectangle{controlX + 92.0f, 300.0f, 40.0f, 40.0f};

    alliedMinus_ = Rectangle{controlX, 284.0f, 40.0f, 40.0f};
    alliedPlus_ = Rectangle{controlX + 92.0f, 284.0f, 40.0f, 40.0f};
    enemyMinus_ = Rectangle{controlX, 346.0f, 40.0f, 40.0f};
    enemyPlus_ = Rectangle{controlX + 92.0f, 346.0f, 40.0f, 40.0f};

    start_ = Rectangle{cx - 222.0f, bottom - 128.0f, 210.0f, 48.0f};
    back_ = Rectangle{cx + 12.0f, bottom - 128.0f, 210.0f, 48.0f};
}

bool SkirmishMenu::hovered(const Rectangle& rect) const {
    return CheckCollisionPointRec(GetMousePosition(), rect);
}

bool SkirmishMenu::clicked(const Rectangle& rect) const {
    return hovered(rect) && InputManager::uiConfirmReleased();
}

int SkirmishMenu::maxAlliedAi() const {
    return std::max(0, kMaxAiRobots - config_.enemyAiCount);
}

SkirmishAction SkirmishMenu::update() {
    if (clicked(modeFfa_)) config_.mode = MatchMode::FFA;
    if (clicked(modeTeam_)) config_.mode = MatchMode::Team;

    if (config_.mode == MatchMode::FFA) {
        if (clicked(ffaMinus_)) config_.ffaAiCount = std::max(1, config_.ffaAiCount - 1);
        if (clicked(ffaPlus_)) config_.ffaAiCount = std::min(kMaxAiRobots, config_.ffaAiCount + 1);
    } else {
        if (clicked(alliedMinus_)) {
            config_.alliedAiCount = std::max(0, config_.alliedAiCount - 1);
        }
        if (clicked(alliedPlus_) && config_.alliedAiCount < maxAlliedAi()) {
            ++config_.alliedAiCount;
        }
        if (clicked(enemyMinus_)) {
            config_.enemyAiCount = std::max(1, config_.enemyAiCount - 1);
        }
        if (clicked(enemyPlus_) &&
            config_.alliedAiCount + config_.enemyAiCount < kMaxAiRobots) {
            ++config_.enemyAiCount;
        }
    }

    if (clicked(start_)) return SkirmishAction::Start;
    if (clicked(back_) || InputManager::uiBackPressed()) return SkirmishAction::Back;
    return SkirmishAction::None;
}

void SkirmishMenu::draw() const {
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), kMenuBg);

    const float cx = static_cast<float>(GetScreenWidth()) * 0.5f;
    const char* title = "SKIRMISH";
    const int titleWidth = MeasureText(title, kTitleFontSize);
    DrawText(title, static_cast<int>(cx - static_cast<float>(titleWidth) * 0.5f), 92,
             kTitleFontSize, kTitle);
    const char* subtitle = "Configure your battle";
    const int subtitleWidth = MeasureText(subtitle, kSubtitleFontSize);
    DrawText(subtitle, static_cast<int>(cx - static_cast<float>(subtitleWidth) * 0.5f), 142,
             kSubtitleFontSize, kSubtitle);

    const Vector2 mouse = GetMousePosition();
    drawButtonRect(modeFfa_, CheckCollisionPointRec(mouse, modeFfa_),
                   config_.mode == MatchMode::FFA, true);
    drawButtonRect(modeTeam_, CheckCollisionPointRec(mouse, modeTeam_),
                   config_.mode == MatchMode::Team, true);
    drawCenteredText("FREE FOR ALL", modeFfa_, kButtonFontSize, kButtonText);
    drawCenteredText("TEAMS", modeTeam_, kButtonFontSize, kButtonText);

    const int labelX = static_cast<int>(cx - 220.0f);
    const float valueCenterX = ffaMinus_.x + (ffaPlus_.x + ffaPlus_.width - ffaMinus_.x) * 0.5f;

    if (config_.mode == MatchMode::FFA) {
        DrawText("AI ROBOTS", labelX, 310, kLabelFontSize, kButtonText);
        drawCounter(ffaMinus_, ffaPlus_, config_.ffaAiCount, 1, kMaxAiRobots, valueCenterX);
        DrawText("Every robot is hostile. Last robot standing wins.", labelX, 380,
                 kSubtitleFontSize, kSubtitle);
        const char* total = TextFormat("TOTAL AI: %d / %d", config_.ffaAiCount, kMaxAiRobots);
        DrawText(total, labelX, 430, kLabelFontSize, kSubtitle);
    } else {
        DrawText("ALLIED AI", labelX, 294, kLabelFontSize, kButtonText);
        drawCounter(alliedMinus_, alliedPlus_, config_.alliedAiCount, 0, maxAlliedAi(),
                    valueCenterX);
        DrawText("ENEMY AI", labelX, 356, kLabelFontSize, kButtonText);
        drawCounter(enemyMinus_, enemyPlus_, config_.enemyAiCount, 1,
                    kMaxAiRobots - config_.alliedAiCount, valueCenterX);

        const int totalAi = config_.alliedAiCount + config_.enemyAiCount;
        DrawText("You and allied AI fight the enemy team. Friendly fire is enabled.", labelX,
                 414, kSubtitleFontSize, kSubtitle);
        const char* total = TextFormat("TOTAL AI: %d / %d", totalAi, kMaxAiRobots);
        DrawText(total, labelX, 452, kLabelFontSize, kSubtitle);
    }

    drawButtonRect(start_, CheckCollisionPointRec(mouse, start_), false, true);
    drawButtonRect(back_, CheckCollisionPointRec(mouse, back_), false, true);
    drawCenteredText("START", start_, kButtonFontSize, kButtonText);
    drawCenteredText("BACK", back_, kButtonFontSize, kButtonText);
}
