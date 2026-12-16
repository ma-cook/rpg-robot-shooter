#include "ui/HUD.hpp"

#include <algorithm>

namespace {
constexpr Color kLabelText{230, 237, 243, 230};
constexpr Color kPanelBg{0, 0, 0, 110};
constexpr Color kTrackBorder{230, 237, 243, 64};
constexpr Color kHintBg{11, 14, 20, 179};
constexpr Color kHintBorder{140, 235, 255, 102};
constexpr Color kOverlayBg{11, 14, 20, 217};
constexpr Color kOverlayBorder{230, 237, 243, 89};

constexpr Color kPartHealthy{70, 200, 100, 255};
constexpr Color kPartHurt{255, 170, 40, 255};
constexpr Color kPartCritical{255, 64, 64, 255};
constexpr Color kPartDead{25, 25, 28, 255};

constexpr Color kPlayerShield{120, 220, 255, 242};
constexpr Color kAllyShield{90, 205, 255, 242};
constexpr Color kEnemyShield{255, 190, 90, 242};
constexpr Color kJumpjetFuel{255, 170, 60, 242};
constexpr Color kDashFuel{90, 235, 200, 242};
constexpr Color kShieldTrackBg{0, 0, 0, 140};
constexpr Color kStatusBg{0, 0, 0, 150};
constexpr Color kStatusBorder{140, 235, 255, 76};

constexpr int kBarMargin = 16;
constexpr int kPartFontSize = 10;
constexpr int kLabelFontSize = 12;
constexpr int kShieldFontSize = 10;
constexpr int kStatusFontSize = 14;
constexpr int kSpectatorFontSize = 14;
constexpr float kDiagramWidth = 100.0f;
constexpr float kDiagramHeight = 76.0f;
constexpr float kShieldTextOffsetY = 14.0f;
constexpr float kShieldBarOffsetY = 27.0f;
constexpr float kPanelHeaderHeight = 34.0f;
constexpr float kShieldBarHeight = 4.0f;
constexpr float kJumpjetRowHeight = 24.0f;
constexpr float kJumpjetTextOffsetY = 3.0f;
constexpr float kJumpjetBarOffsetY = 15.0f;

Color partFillColor(const PartVitals& vital) {
    if (vital.destroyed || vital.health <= 0.0f) return kPartDead;
    const float frac = vital.max > 0.0f ? vital.health / vital.max : 0.0f;
    if (frac > 0.5f) return kPartHealthy;
    if (frac > 0.25f) return kPartHurt;
    return kPartCritical;
}

void drawShieldReadout(float x, float y, float shield, float maxShield, Color color) {
    if (maxShield <= 0.0f) return;

    const float current = std::max(0.0f, std::min(shield, maxShield));
    const char* text = TextFormat("SHIELD %d", static_cast<int>(current + 0.5f));
    const int textWidth = MeasureText(text, kShieldFontSize);
    DrawText(text, static_cast<int>(x + kDiagramWidth - static_cast<float>(textWidth)),
             static_cast<int>(y + kShieldTextOffsetY), kShieldFontSize, color);

    const Rectangle track{x, y + kShieldBarOffsetY, kDiagramWidth, kShieldBarHeight};
    DrawRectangleRec(track, kShieldTrackBg);
    DrawRectangleLinesEx(track, 1.0f, kTrackBorder);
    const float fill = track.width * (current / maxShield);
    if (fill > 0.5f) {
        DrawRectangleRec(Rectangle{track.x, track.y, fill, track.height}, color);
    }
}

void drawHpNumber(const PartVitals& vital, float x, float y, bool alignRight,
                  bool centered = false) {
    const char* text = TextFormat("%d", static_cast<int>(vital.health + 0.5f));
    const int width = MeasureText(text, kPartFontSize);
    float tx = x;
    if (alignRight) tx = x - static_cast<float>(width);
    if (centered) tx = x - static_cast<float>(width) * 0.5f;
    DrawText(text, static_cast<int>(tx), static_cast<int>(y), kPartFontSize, kLabelText);
}

void drawCenteredPanelText(const char* text, int y, int fontSize) {
    const int width = MeasureText(text, fontSize);
    const float boxWidth = static_cast<float>(width + 28);
    const Rectangle box{static_cast<float>(GetScreenWidth()) * 0.5f - boxWidth * 0.5f,
                        static_cast<float>(y), boxWidth, static_cast<float>(fontSize + 14)};
    DrawRectangleRec(box, kStatusBg);
    DrawRectangleLinesEx(box, 1.0f, kStatusBorder);
    DrawText(text, static_cast<int>(box.x + 14.0f),
             static_cast<int>(box.y + (box.height - static_cast<float>(fontSize)) * 0.5f),
             fontSize, kLabelText);
}
}  // namespace

void HUD::update(const PartVitals* playerParts, float playerShield, float playerMaxShield,
                 const HudTarget& target) {
    for (int i = 0; i < static_cast<int>(RobotPart::Count); i++) {
        playerParts_[i] = playerParts[i];
    }
    playerShield_ = playerShield;
    playerMaxShield_ = playerMaxShield;
    target_ = target;
}

void HUD::setMatchStatus(bool visible, bool teamMode, int alliesAlive, int alliesTotal,
                         int enemiesAlive, int enemiesTotal, int ffaAlive, int ffaTotal) {
    matchStatusVisible_ = visible;
    teamMode_ = teamMode;
    alliesAlive_ = alliesAlive;
    alliesTotal_ = alliesTotal;
    enemiesAlive_ = enemiesAlive;
    enemiesTotal_ = enemiesTotal;
    ffaAlive_ = ffaAlive;
    ffaTotal_ = ffaTotal;
}

void HUD::setSpectator(bool active, int allyNumber) {
    spectating_ = active;
    spectatorNumber_ = allyNumber;
}

void HUD::setJumpjetFuel(float fuel, float maxFuel, bool regenerating) {
    jumpjetFuel_ = fuel;
    jumpjetMaxFuel_ = maxFuel;
    jumpjetRegenerating_ = regenerating;
}

void HUD::setDashFuel(float fuel, float maxFuel, bool regenerating) {
    dashFuel_ = fuel;
    dashMaxFuel_ = maxFuel;
    dashRegenerating_ = regenerating;
}

void HUD::setPointerLocked(bool locked) { pointerLocked_ = locked; }

void HUD::showGameOver(const char* winnerText) {
    if (gameOver_) return;
    gameOver_ = true;
    winnerText_ = winnerText;
    gameOverAction_ = HudGameOverAction::None;
}

void HUD::drawRobotDiagram(float x, float y, const PartVitals* parts) const {
    const int iTorso = static_cast<int>(RobotPart::Torso);
    const int iHead = static_cast<int>(RobotPart::Head);
    const int iArmL = static_cast<int>(RobotPart::ArmL);
    const int iArmR = static_cast<int>(RobotPart::ArmR);
    const int iLegL = static_cast<int>(RobotPart::LegL);
    const int iLegR = static_cast<int>(RobotPart::LegR);

    const Rectangle backing{x, y, kDiagramWidth, kDiagramHeight};
    DrawRectangleRec(backing, kPanelBg);
    DrawRectangleLinesEx(backing, 1.0f, kTrackBorder);

    const float cx = x + kDiagramWidth * 0.5f;
    const Rectangle head{cx - 9.0f, y + 2.0f, 18.0f, 15.0f};
    const Rectangle torso{cx - 18.0f, y + 19.0f, 36.0f, 27.0f};
    const Rectangle armL{cx - 31.0f, y + 19.0f, 11.0f, 29.0f};
    const Rectangle armR{cx + 20.0f, y + 19.0f, 11.0f, 29.0f};
    const Rectangle legL{cx - 16.0f, y + 48.0f, 14.0f, 26.0f};
    const Rectangle legR{cx + 2.0f, y + 48.0f, 14.0f, 26.0f};

    auto drawBox = [&backing](const Rectangle& rect, const PartVitals& vital) {
        (void)backing;
        DrawRectangleRec(rect, partFillColor(vital));
        DrawRectangleLinesEx(rect, 1.0f, kTrackBorder);
    };

    drawBox(head, parts[iHead]);
    drawHpNumber(parts[iHead], head.x + head.width + 4.0f, head.y + 2.0f, false);

    drawBox(armL, parts[iArmL]);
    drawHpNumber(parts[iArmL], armL.x - 4.0f, armL.y + 9.0f, true);
    drawBox(torso, parts[iTorso]);
    drawHpNumber(parts[iTorso], torso.x + torso.width * 0.5f, torso.y + 9.0f, false, true);
    drawBox(armR, parts[iArmR]);
    drawHpNumber(parts[iArmR], armR.x + armR.width + 4.0f, armR.y + 9.0f, false);

    drawBox(legL, parts[iLegL]);
    drawHpNumber(parts[iLegL], legL.x - 4.0f, legL.y + 8.0f, true);
    drawBox(legR, parts[iLegR]);
    drawHpNumber(parts[iLegR], legR.x + legR.width + 4.0f, legR.y + 8.0f, false);
}

void HUD::draw() {
    {
        const float panelWidth = kDiagramWidth + 24.0f;
        const int fuelRows = (jumpjetMaxFuel_ > 0.0f ? 1 : 0) +
                             (dashMaxFuel_ > 0.0f ? 1 : 0);
        const float panelHeight = kPanelHeaderHeight + kDiagramHeight +
                                  static_cast<float>(fuelRows) * kJumpjetRowHeight;
        const float x = static_cast<float>(GetScreenWidth()) - panelWidth -
                        static_cast<float>(kBarMargin);
        const float y = static_cast<float>(GetScreenHeight()) - panelHeight -
                        static_cast<float>(kBarMargin);
        DrawText("Player", static_cast<int>(x) + 12, static_cast<int>(y), kLabelFontSize,
                 kLabelText);
        drawShieldReadout(x + 12.0f, y, playerShield_, playerMaxShield_, kPlayerShield);
        drawRobotDiagram(x + 12.0f, y + kPanelHeaderHeight, playerParts_);

        const float rowsY = y + kPanelHeaderHeight + kDiagramHeight;
        auto drawFuelRow = [&](float rowY, float fuel, float maxFuel, Color color,
                               const char* label) {
            const float current = std::max(0.0f, std::min(fuel, maxFuel));
            const int percent =
                static_cast<int>(current / maxFuel * 100.0f + 0.5f);
            const char* text = TextFormat("%s %d%%", label, percent);
            const int textWidth = MeasureText(text, kShieldFontSize);
            DrawText(text, static_cast<int>(x + kDiagramWidth + 12.0f -
                                            static_cast<float>(textWidth)),
                     static_cast<int>(rowY + kJumpjetTextOffsetY), kShieldFontSize,
                     color);
            const Rectangle track{x + 12.0f, rowY + kJumpjetBarOffsetY, kDiagramWidth,
                                  kShieldBarHeight};
            DrawRectangleRec(track, kShieldTrackBg);
            DrawRectangleLinesEx(track, 1.0f, kTrackBorder);
            const float fill = track.width * (current / maxFuel);
            if (fill > 0.5f) {
                DrawRectangleRec(Rectangle{track.x, track.y, fill, track.height},
                                 color);
            }
        };

        if (jumpjetMaxFuel_ > 0.0f) {
            const Color jetColor =
                jumpjetRegenerating_ ? Fade(kJumpjetFuel, 0.42f) : kJumpjetFuel;
            drawFuelRow(rowsY, jumpjetFuel_, jumpjetMaxFuel_, jetColor, "JET");
        }
        if (dashMaxFuel_ > 0.0f) {
            const Color dashColor =
                dashRegenerating_ ? Fade(kDashFuel, 0.42f) : kDashFuel;
            drawFuelRow(rowsY + kJumpjetRowHeight, dashFuel_, dashMaxFuel_, dashColor,
                        "DASH");
        }
    }

    if (target_.visible) {
        const float panelWidth = kDiagramWidth + 24.0f;
        const float x = static_cast<float>(GetScreenWidth()) - panelWidth -
                        static_cast<float>(kBarMargin);
        const float y = static_cast<float>(kBarMargin);
        const char* label = target_.ally ? TextFormat("ALLY %d", target_.number)
                                         : TextFormat("ENEMY %d", target_.number);
        const Color shieldColor = target_.ally ? kAllyShield : kEnemyShield;
        DrawText(label, static_cast<int>(x) + 12, static_cast<int>(y), kLabelFontSize,
                 kLabelText);
        drawShieldReadout(x + 12.0f, y, target_.shield, target_.maxShield, shieldColor);
        drawRobotDiagram(x + 12.0f, y + kPanelHeaderHeight, target_.parts);
    }

    if (matchStatusVisible_ && !gameOver_) {
        if (teamMode_) {
            drawCenteredPanelText(
                TextFormat("YOUR TEAM %d/%d    ENEMY %d/%d", alliesAlive_, alliesTotal_,
                           enemiesAlive_, enemiesTotal_),
                14, kStatusFontSize);
        } else {
            drawCenteredPanelText(TextFormat("ALIVE %d/%d", ffaAlive_, ffaTotal_), 14,
                                  kStatusFontSize);
        }
        if (spectating_) {
            drawCenteredPanelText(TextFormat("SPECTATING ALLY %d", spectatorNumber_), 48,
                                  kSpectatorFontSize);
        }
    }

    if (!pointerLocked_ && !gameOver_) {
        const char* text = "CLICK TO PLAY";
        const int fontSize = 15;
        const int textWidth = MeasureText(text, fontSize);
        const float w = static_cast<float>(textWidth + 44);
        const float h = 41.0f;
        const float x = static_cast<float>(GetScreenWidth()) * 0.5f - w * 0.5f;
        const float y = static_cast<float>(GetScreenHeight()) * 0.6f - h * 0.5f;
        const Rectangle box{x, y, w, h};
        DrawRectangleRec(box, kHintBg);
        DrawRectangleLinesEx(box, 1.0f, kHintBorder);
        DrawText(text, static_cast<int>(x + (w - textWidth) * 0.5f),
                 static_cast<int>(y + (h - fontSize) * 0.5f), fontSize, kLabelText);
    }

    if (gameOver_) {
        const int fontSize = 36;
        const int textWidth = MeasureText(winnerText_, fontSize);
        const int btnFontSize = 18;
        const float btnW = 170.0f;
        const float btnH = 44.0f;
        const float gap = 14.0f;
        const float totalW = btnW * 2.0f + gap;
        const float w = std::max(static_cast<float>(textWidth + 96), totalW + 32.0f);
        const float h = 178.0f;
        const float x = static_cast<float>(GetScreenWidth()) * 0.5f - w * 0.5f;
        const float y = static_cast<float>(GetScreenHeight()) * 0.5f - h * 0.5f;
        const Rectangle box{x, y, w, h};
        DrawRectangleRec(box, kOverlayBg);
        DrawRectangleLinesEx(box, 2.0f, kOverlayBorder);
        DrawText(winnerText_, static_cast<int>(x + (w - textWidth) * 0.5f),
                 static_cast<int>(y + 24.0f), fontSize, kLabelText);

        const float btnY = y + h - btnH - 18.0f;
        const Rectangle restartRect{x + (w - totalW) * 0.5f, btnY, btnW, btnH};
        const Rectangle menuRect{restartRect.x + btnW + gap, btnY, btnW, btnH};
        const Vector2 mouse = GetMousePosition();
        const bool restartHot = CheckCollisionPointRec(mouse, restartRect);
        const bool menuHot = CheckCollisionPointRec(mouse, menuRect);

        DrawRectangleRec(restartRect, restartHot ? Color{80, 180, 80, 230}
                                                  : Color{60, 160, 60, 230});
        DrawRectangleLinesEx(restartRect, 2.0f, kLabelText);
        DrawRectangleRec(menuRect, menuHot ? Color{70, 100, 150, 230}
                                            : Color{45, 65, 95, 230});
        DrawRectangleLinesEx(menuRect, 2.0f, kLabelText);

        const char* restartText = "RESTART";
        const char* menuText = "MAIN MENU";
        const int restartW = MeasureText(restartText, btnFontSize);
        const int menuW = MeasureText(menuText, btnFontSize);
        DrawText(restartText,
                 static_cast<int>(restartRect.x + (btnW - restartW) * 0.5f),
                 static_cast<int>(btnY + (btnH - btnFontSize) * 0.5f), btnFontSize,
                 kLabelText);
        DrawText(menuText,
                 static_cast<int>(menuRect.x + (btnW - menuW) * 0.5f),
                 static_cast<int>(btnY + (btnH - btnFontSize) * 0.5f), btnFontSize,
                 kLabelText);

        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
            if (restartHot) gameOverAction_ = HudGameOverAction::Restart;
            else if (menuHot) gameOverAction_ = HudGameOverAction::MainMenu;
        }
    }
}
