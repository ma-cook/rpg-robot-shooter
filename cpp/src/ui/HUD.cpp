#include "ui/HUD.hpp"

#include <algorithm>

namespace {
constexpr Color kLabelText{230, 237, 243, 230};     // rgba(230, 237, 243, 0.9)
constexpr Color kPanelBg{0, 0, 0, 110};             // rgba(0, 0, 0, 0.43)
constexpr Color kTrackBorder{230, 237, 243, 64};    // rgba(230, 237, 243, 0.25)
constexpr Color kHintBg{11, 14, 20, 179};           // rgba(11, 14, 20, 0.7)
constexpr Color kHintBorder{140, 235, 255, 102};    // rgba(140, 235, 255, 0.4)
constexpr Color kOverlayBg{11, 14, 20, 217};        // rgba(11, 14, 20, 0.85)
constexpr Color kOverlayBorder{230, 237, 243, 89};  // rgba(230, 237, 243, 0.35)

// Sectional health tints: green -> orange -> red -> black when destroyed.
constexpr Color kPartHealthy{70, 200, 100, 255};
constexpr Color kPartHurt{255, 170, 40, 255};
constexpr Color kPartCritical{255, 64, 64, 255};
constexpr Color kPartDead{25, 25, 28, 255};

// Shield readouts: cyan for the player, amber for the AI.
constexpr Color kPlayerShield{120, 220, 255, 242};
constexpr Color kAiShield{255, 190, 90, 242};
constexpr Color kShieldTrackBg{0, 0, 0, 140};

constexpr int kBarMargin = 16;
constexpr int kPartFontSize = 10;
constexpr int kLabelFontSize = 12;
constexpr int kShieldFontSize = 10;
// Diagram geometry: a ~100x76 blocky robot figure centered on a 100-wide box.
constexpr float kDiagramWidth = 100.0f;
constexpr float kDiagramHeight = 76.0f;
// Header has two rows so long labels cannot collide with the shield value:
// robot name on top, "SHIELD n" below it, then a thin bar and the diagram.
constexpr float kShieldTextOffsetY = 14.0f;
constexpr float kShieldBarOffsetY = 27.0f;
constexpr float kPanelHeaderHeight = 34.0f;
constexpr float kShieldBarHeight = 4.0f;

Color partFillColor(const PartVitals& vital) {
    if (vital.destroyed || vital.health <= 0.0f) return kPartDead;
    const float frac = vital.max > 0.0f ? vital.health / vital.max : 0.0f;
    if (frac > 0.5f) return kPartHealthy;
    if (frac > 0.25f) return kPartHurt;
    return kPartCritical;
}

/** "SHIELD n" right-aligned below the label; a thin bar sits under the text. */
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

/** HP number at (x, y); right-aligned into x when alignRight. */
void drawHpNumber(const PartVitals& vital, float x, float y, bool alignRight,
                  bool centered = false) {
    const char* text = TextFormat("%d", static_cast<int>(vital.health + 0.5f));
    const int width = MeasureText(text, kPartFontSize);
    float tx = x;
    if (alignRight) tx = x - static_cast<float>(width);
    if (centered) tx = x - static_cast<float>(width) * 0.5f;
    DrawText(text, static_cast<int>(tx), static_cast<int>(y), kPartFontSize, kLabelText);
}
}  // namespace

void HUD::update(const PartVitals* playerParts, float playerShield, float playerMaxShield,
                 const PartVitals* aiParts, float aiShield, float aiMaxShield,
                 bool aiTargeted) {
    for (int i = 0; i < static_cast<int>(RobotPart::Count); i++) {
        playerParts_[i] = playerParts[i];
        aiParts_[i] = aiParts[i];
    }
    playerShield_ = playerShield;
    playerMaxShield_ = playerMaxShield;
    aiShield_ = aiShield;
    aiMaxShield_ = aiMaxShield;
    aiTargeted_ = aiTargeted;
}

void HUD::setPointerLocked(bool locked) { pointerLocked_ = locked; }

void HUD::showGameOver(const char* winnerText) {
    if (gameOver_) return;
    gameOver_ = true;
    winnerText_ = winnerText;
}

void HUD::drawRobotDiagram(float x, float y, const PartVitals* parts) const {
    const int iTorso = static_cast<int>(RobotPart::Torso);
    const int iHead = static_cast<int>(RobotPart::Head);
    const int iArmL = static_cast<int>(RobotPart::ArmL);
    const int iArmR = static_cast<int>(RobotPart::ArmR);
    const int iLegL = static_cast<int>(RobotPart::LegL);
    const int iLegR = static_cast<int>(RobotPart::LegR);

    // Translucent backing panel so the diagram reads over the 3D scene.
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

void HUD::draw() const {
    // ---- Player robot diagram (bottom-right, always visible) ----
    {
        const float panelWidth = kDiagramWidth + 24.0f;
        const float panelHeight = kPanelHeaderHeight + kDiagramHeight;
        const float x = static_cast<float>(GetScreenWidth()) - panelWidth -
                        static_cast<float>(kBarMargin);
        const float y = static_cast<float>(GetScreenHeight()) - panelHeight -
                        static_cast<float>(kBarMargin);
        DrawText("Player", static_cast<int>(x) + 12, static_cast<int>(y), kLabelFontSize,
                 kLabelText);
        drawShieldReadout(x + 12.0f, y, playerShield_, playerMaxShield_, kPlayerShield);
        drawRobotDiagram(x + 12.0f, y + kPanelHeaderHeight, playerParts_);
    }

    // ---- AI robot diagram (top-right, only while targeted) ----
    if (aiTargeted_) {
        const float panelWidth = kDiagramWidth + 24.0f;
        const float x = static_cast<float>(GetScreenWidth()) - panelWidth -
                        static_cast<float>(kBarMargin);
        const float y = static_cast<float>(kBarMargin);
        DrawText("AI Enemy", static_cast<int>(x) + 12, static_cast<int>(y), kLabelFontSize,
                 kLabelText);
        drawShieldReadout(x + 12.0f, y, aiShield_, aiMaxShield_, kAiShield);
        drawRobotDiagram(x + 12.0f, y + kPanelHeaderHeight, aiParts_);
    }

    // ---- "CLICK TO PLAY" hint (while the cursor is not locked) ----
    if (!pointerLocked_ && !gameOver_) {
        const char* text = "CLICK TO PLAY";
        const int fontSize = 15;
        const int textWidth = MeasureText(text, fontSize);
        const float w = static_cast<float>(textWidth + 44);
        const float h = 41.0f;  // 15px text + 10px padding top/bottom + border
        const float x = static_cast<float>(GetScreenWidth()) * 0.5f - w * 0.5f;
        const float y = static_cast<float>(GetScreenHeight()) * 0.6f - h * 0.5f;
        const Rectangle box{x, y, w, h};
        DrawRectangleRec(box, kHintBg);
        DrawRectangleLinesEx(box, 1.0f, kHintBorder);
        DrawText(text, static_cast<int>(x + (w - textWidth) * 0.5f),
                 static_cast<int>(y + (h - fontSize) * 0.5f), fontSize, kLabelText);
    }

    // ---- Game-over overlay (winner announcement) ----
    if (gameOver_) {
        const int fontSize = 36;
        const int textWidth = MeasureText(winnerText_, fontSize);
        const float w = static_cast<float>(textWidth + 96);
        const float h = 100.0f;  // 36px text + 24px padding top/bottom + border
        const float x = static_cast<float>(GetScreenWidth()) * 0.5f - w * 0.5f;
        const float y = static_cast<float>(GetScreenHeight()) * 0.5f - h * 0.5f;
        const Rectangle box{x, y, w, h};
        DrawRectangleRec(box, kOverlayBg);
        DrawRectangleLinesEx(box, 2.0f, kOverlayBorder);
        DrawText(winnerText_, static_cast<int>(x + (w - textWidth) * 0.5f),
                 static_cast<int>(y + (h - fontSize) * 0.5f), fontSize, kLabelText);
    }
}
