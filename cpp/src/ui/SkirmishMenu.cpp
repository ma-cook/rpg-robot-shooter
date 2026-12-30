#include "ui/SkirmishMenu.hpp"

#include "core/Input.hpp"

#include <algorithm>

namespace {
constexpr Color kMenuBg{10, 14, 21, 248};
constexpr Color kPanelBg{14, 20, 31, 236};
constexpr Color kAllyHeaderBg{16, 36, 54, 240};
constexpr Color kEnemyHeaderBg{48, 20, 24, 240};
constexpr Color kFfaHeaderBg{28, 26, 46, 240};
constexpr Color kAllyBorder{70, 196, 255, 195};
constexpr Color kEnemyBorder{244, 96, 82, 195};
constexpr Color kFfaBorder{158, 178, 255, 195};
constexpr Color kTitle{140, 235, 255, 245};
constexpr Color kSubtitle{210, 224, 236, 175};
constexpr Color kButtonText{232, 240, 246, 238};
constexpr Color kMutedText{136, 152, 168, 185};
constexpr Color kDisabledText{136, 152, 168, 88};
constexpr Color kButtonBg{20, 28, 42, 232};
constexpr Color kButtonBorder{120, 196, 235, 105};
constexpr Color kHoverBg{64, 156, 255, 62};
constexpr Color kHoverBorder{140, 235, 255, 235};
constexpr Color kSelectedBg{52, 148, 240, 86};
constexpr Color kSelectedBorder{140, 235, 255, 245};
constexpr Color kSlotOpenBg{16, 22, 33, 210};
constexpr Color kSlotAllyFilledBg{18, 34, 48, 232};
constexpr Color kSlotEnemyFilledBg{40, 20, 26, 232};
constexpr Color kSlotFfaFilledBg{26, 24, 42, 232};

constexpr int kTitleFontSize = 38;
constexpr int kSubtitleFontSize = 14;
constexpr int kButtonFontSize = 15;
constexpr int kPillFontSize = 12;

constexpr std::array<SkirmishRobotClass, kSkirmishRobotClassCount> kAllClasses = {
    SkirmishRobotClass::SR1,
    SkirmishRobotClass::SR2,
    SkirmishRobotClass::Medium,
    SkirmishRobotClass::Large,
    SkirmishRobotClass::Titan,
};

Color classAccentColor(SkirmishRobotClass cls) {
    switch (cls) {
        case SkirmishRobotClass::SR1:    return Color{246, 186, 74, 255};   // amber scout
        case SkirmishRobotClass::SR2:    return Color{86, 204, 255, 255};   // cyan standard
        case SkirmishRobotClass::Medium: return Color{78, 232, 168, 255};   // emerald medium
        case SkirmishRobotClass::Large:  return Color{250, 122, 66, 255};   // orange siege
        case SkirmishRobotClass::Titan:  return Color{255, 76, 126, 255};   // crimson boss
    }
    return kSelectedBorder;
}

void drawButtonRect(const Rectangle& rect, bool hot, bool selected, bool enabled,
                    Color accent = kSelectedBorder) {
    Color bg = kButtonBg;
    Color border = kButtonBorder;
    if (selected) {
        bg = Color{static_cast<unsigned char>(accent.r / 4 + 14),
                   static_cast<unsigned char>(accent.g / 4 + 18),
                   static_cast<unsigned char>(accent.b / 4 + 24), 240};
        border = accent;
    } else if (hot && enabled) {
        bg = kHoverBg;
        border = kHoverBorder;
    }
    DrawRectangleRec(rect, bg);
    DrawRectangleLinesEx(rect, selected ? 2.0f : 1.0f,
                         enabled ? border : Color{90, 104, 120, 72});
}

void drawCenteredText(const char* text, const Rectangle& rect, int fontSize, Color color) {
    const int width = MeasureText(text, fontSize);
    DrawText(text, static_cast<int>(rect.x + (rect.width - static_cast<float>(width)) * 0.5f),
             static_cast<int>(rect.y + (rect.height - static_cast<float>(fontSize)) * 0.5f),
             fontSize, color);
}

void layoutSlotRow(float x, float y, float w, float h,
                   Rectangle& rowRect, Rectangle& openBtn,
                   std::array<Rectangle, kSkirmishRobotClassCount>& classBtns) {
    rowRect = Rectangle{x, y, w, h};
    const float btnH = h - 14.0f;
    const float btnY = y + 7.0f;
    const float gap = 6.0f;
    constexpr float kOpenW = 58.0f;
    constexpr std::array<float, kSkirmishRobotClassCount> kClassW = {
        50.0f, 50.0f, 58.0f, 68.0f, 68.0f};
    float totalBtnsW = kOpenW;
    for (float cw : kClassW) totalBtnsW += gap + cw;
    float curX = x + w - 10.0f - totalBtnsW;
    openBtn = Rectangle{curX, btnY, kOpenW, btnH};
    curX += kOpenW + gap;
    for (int c = 0; c < kSkirmishRobotClassCount; ++c) {
        classBtns[static_cast<size_t>(c)] =
            Rectangle{curX, btnY, kClassW[static_cast<size_t>(c)], btnH};
        curX += kClassW[static_cast<size_t>(c)] + gap;
    }
}
}  // namespace

SkirmishMenu::SkirmishMenu() {
    mode_ = MatchMode::Team;
    alliedSlots_[0] = SkirmishRobotClass::SR2;
    enemySlots_[0] = SkirmishRobotClass::SR2;
    enemySlots_[1] = SkirmishRobotClass::SR2;
    ffaSlots_[0] = SkirmishRobotClass::SR2;
    ffaSlots_[1] = SkirmishRobotClass::SR2;
    ffaSlots_[2] = SkirmishRobotClass::SR2;
}

SkirmishMenu::ScreenLayout SkirmishMenu::computeLayout() const {
    ScreenLayout lay{};
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    lay.cx = sw * 0.5f;
    lay.bottom = sh;

    lay.modeTeam = Rectangle{lay.cx - 228.0f, 128.0f, 218.0f, 40.0f};
    lay.modeFfa = Rectangle{lay.cx + 10.0f, 128.0f, 218.0f, 40.0f};

    const float panelW = std::min(548.0f, (sw - 72.0f) * 0.5f);
    const float panelGap = 24.0f;
    const float panelY = 186.0f;
    const float headerH = 48.0f;
    const float rowH = 52.0f;
    const float rowGap = 7.0f;
    const float panelH = headerH + 14.0f + 7.0f * rowH + 6.0f * rowGap + 14.0f;

    lay.leftPanel = Rectangle{lay.cx - panelGap * 0.5f - panelW, panelY, panelW, panelH};
    lay.rightPanel = Rectangle{lay.cx + panelGap * 0.5f, panelY, panelW, panelH};
    lay.ffaPanel = Rectangle{lay.cx - panelW * 0.5f, panelY, panelW, panelH};

    const float leftRowX = lay.leftPanel.x + 12.0f;
    const float rightRowX = lay.rightPanel.x + 12.0f;
    const float ffaRowX = lay.ffaPanel.x + 12.0f;
    const float rowW = panelW - 24.0f;
    const float firstRowY = panelY + headerH + 12.0f;

    lay.playerRow = Rectangle{leftRowX, firstRowY, rowW, rowH};
    for (int i = 0; i < kMaxTeamAlliedAi; ++i) {
        const float y = firstRowY + static_cast<float>(i + 1) * (rowH + rowGap);
        layoutSlotRow(leftRowX, y, rowW, rowH,
                      lay.alliedRows[static_cast<size_t>(i)].rowRect,
                      lay.alliedRows[static_cast<size_t>(i)].openBtn,
                      lay.alliedRows[static_cast<size_t>(i)].classBtns);
    }
    for (int i = 0; i < kMaxTeamEnemyAi; ++i) {
        const float y = firstRowY + static_cast<float>(i) * (rowH + rowGap);
        layoutSlotRow(rightRowX, y, rowW, rowH,
                      lay.enemyRows[static_cast<size_t>(i)].rowRect,
                      lay.enemyRows[static_cast<size_t>(i)].openBtn,
                      lay.enemyRows[static_cast<size_t>(i)].classBtns);
    }
    for (int i = 0; i < kMaxAiRobots; ++i) {
        const float y = firstRowY + static_cast<float>(i) * (rowH + rowGap);
        layoutSlotRow(ffaRowX, y, rowW, rowH,
                      lay.ffaRows[static_cast<size_t>(i)].rowRect,
                      lay.ffaRows[static_cast<size_t>(i)].openBtn,
                      lay.ffaRows[static_cast<size_t>(i)].classBtns);
    }

    const float btnY = std::max(panelY + panelH + 46.0f, sh - 96.0f);
    lay.startBtn = Rectangle{lay.cx - 222.0f, btnY, 210.0f, 46.0f};
    lay.backBtn = Rectangle{lay.cx + 12.0f, btnY, 210.0f, 46.0f};
    return lay;
}

bool SkirmishMenu::hovered(const Rectangle& rect) const {
    return CheckCollisionPointRec(GetMousePosition(), rect);
}

bool SkirmishMenu::clicked(const Rectangle& rect) const {
    return hovered(rect) && InputManager::uiConfirmReleased();
}

int SkirmishMenu::countFilledAllies() const {
    int count = 0;
    for (const auto& s : alliedSlots_) {
        if (s.has_value()) ++count;
    }
    return count;
}

int SkirmishMenu::countFilledEnemies() const {
    int count = 0;
    for (const auto& s : enemySlots_) {
        if (s.has_value()) ++count;
    }
    return count;
}

int SkirmishMenu::countFilledFfa() const {
    int count = 0;
    for (const auto& s : ffaSlots_) {
        if (s.has_value()) ++count;
    }
    return count;
}

void SkirmishMenu::setAlliedSlot(int slotIndex, std::optional<SkirmishRobotClass> cls) {
    if (slotIndex < 0 || slotIndex >= kMaxTeamAlliedAi) return;
    alliedSlots_[static_cast<size_t>(slotIndex)] = cls;
}

void SkirmishMenu::setEnemySlot(int slotIndex, std::optional<SkirmishRobotClass> cls) {
    if (slotIndex < 0 || slotIndex >= kMaxTeamEnemyAi) return;
    if (!cls.has_value() && enemySlots_[static_cast<size_t>(slotIndex)].has_value() &&
        countFilledEnemies() <= 1) {
        return;  // always keep at least 1 enemy robot active
    }
    enemySlots_[static_cast<size_t>(slotIndex)] = cls;
}

void SkirmishMenu::setFfaSlot(int slotIndex, std::optional<SkirmishRobotClass> cls) {
    if (slotIndex < 0 || slotIndex >= kMaxAiRobots) return;
    if (!cls.has_value() && ffaSlots_[static_cast<size_t>(slotIndex)].has_value() &&
        countFilledFfa() <= 1) {
        return;  // always keep at least 1 FFA opponent active
    }
    ffaSlots_[static_cast<size_t>(slotIndex)] = cls;
}

MatchConfig SkirmishMenu::config() const {
    MatchConfig cfg{};
    cfg.mode = mode_;

    int allyN = 0;
    for (const auto& s : alliedSlots_) {
        if (s.has_value() && allyN < kMaxTeamAlliedAi) {
            cfg.alliedClasses[static_cast<size_t>(allyN++)] = *s;
        }
    }
    cfg.alliedAiCount = allyN;

    int enemyN = 0;
    for (const auto& s : enemySlots_) {
        if (s.has_value() && enemyN < kMaxTeamEnemyAi) {
            cfg.enemyClasses[static_cast<size_t>(enemyN++)] = *s;
        }
    }
    if (enemyN == 0) {
        cfg.enemyClasses[0] = SkirmishRobotClass::SR2;
        enemyN = 1;
    }
    cfg.enemyAiCount = enemyN;

    int ffaN = 0;
    for (const auto& s : ffaSlots_) {
        if (s.has_value() && ffaN < kMaxAiRobots) {
            cfg.ffaClasses[static_cast<size_t>(ffaN++)] = *s;
        }
    }
    if (ffaN == 0) {
        cfg.ffaClasses[0] = SkirmishRobotClass::SR2;
        ffaN = 1;
    }
    cfg.ffaAiCount = ffaN;

    return cfg.normalized();
}

SkirmishAction SkirmishMenu::update() {
    const ScreenLayout lay = computeLayout();
    if (clicked(lay.modeTeam)) mode_ = MatchMode::Team;
    if (clicked(lay.modeFfa)) mode_ = MatchMode::FFA;

    if (mode_ == MatchMode::Team) {
        for (int i = 0; i < kMaxTeamAlliedAi; ++i) {
            const SlotRowLayout& row = lay.alliedRows[static_cast<size_t>(i)];
            if (clicked(row.openBtn)) {
                setAlliedSlot(i, std::nullopt);
            }
            for (int c = 0; c < kSkirmishRobotClassCount; ++c) {
                if (clicked(row.classBtns[static_cast<size_t>(c)])) {
                    setAlliedSlot(i, kAllClasses[static_cast<size_t>(c)]);
                }
            }
        }
        for (int i = 0; i < kMaxTeamEnemyAi; ++i) {
            const SlotRowLayout& row = lay.enemyRows[static_cast<size_t>(i)];
            if (clicked(row.openBtn)) {
                setEnemySlot(i, std::nullopt);
            }
            for (int c = 0; c < kSkirmishRobotClassCount; ++c) {
                if (clicked(row.classBtns[static_cast<size_t>(c)])) {
                    setEnemySlot(i, kAllClasses[static_cast<size_t>(c)]);
                }
            }
        }
    } else {
        for (int i = 0; i < kMaxAiRobots; ++i) {
            const SlotRowLayout& row = lay.ffaRows[static_cast<size_t>(i)];
            if (clicked(row.openBtn)) {
                setFfaSlot(i, std::nullopt);
            }
            for (int c = 0; c < kSkirmishRobotClassCount; ++c) {
                if (clicked(row.classBtns[static_cast<size_t>(c)])) {
                    setFfaSlot(i, kAllClasses[static_cast<size_t>(c)]);
                }
            }
        }
    }

    if (clicked(lay.startBtn)) return SkirmishAction::Start;
    if (clicked(lay.backBtn) || InputManager::uiBackPressed()) return SkirmishAction::Back;
    return SkirmishAction::None;
}

void SkirmishMenu::draw() const {
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), kMenuBg);
    const ScreenLayout lay = computeLayout();
    const Vector2 mouse = GetMousePosition();

    const char* title = "SKIRMISH";
    const int titleWidth = MeasureText(title, kTitleFontSize);
    DrawText(title, static_cast<int>(lay.cx - static_cast<float>(titleWidth) * 0.5f), 46,
             kTitleFontSize, kTitle);
    const char* subtitle = "Assign AI robot classes to open slots on each team";
    const int subtitleWidth = MeasureText(subtitle, kSubtitleFontSize);
    DrawText(subtitle, static_cast<int>(lay.cx - static_cast<float>(subtitleWidth) * 0.5f), 92,
             kSubtitleFontSize, kSubtitle);

    drawButtonRect(lay.modeTeam, CheckCollisionPointRec(mouse, lay.modeTeam),
                   mode_ == MatchMode::Team, true, kAllyBorder);
    drawButtonRect(lay.modeFfa, CheckCollisionPointRec(mouse, lay.modeFfa),
                   mode_ == MatchMode::FFA, true, kFfaBorder);
    drawCenteredText("TEAMS", lay.modeTeam, kButtonFontSize, kButtonText);
    drawCenteredText("FREE FOR ALL", lay.modeFfa, kButtonFontSize, kButtonText);

    auto drawSlotRow = [&](const SlotRowLayout& row, const char* slotLabel,
                           const std::optional<SkirmishRobotClass>& assigned,
                           bool canClear, Color filledBg, Color sideColor) {
        const bool isFilled = assigned.has_value();
        DrawRectangleRec(row.rowRect, isFilled ? filledBg : kSlotOpenBg);
        DrawRectangleLinesEx(row.rowRect, 1.0f,
                             isFilled ? Color{sideColor.r, sideColor.g, sideColor.b, 140}
                                      : Color{84, 102, 124, 90});

        // Colored status dot + slot title on the left of the row.
        const Color dotColor = isFilled ? classAccentColor(*assigned) : Color{84, 98, 114, 150};
        DrawCircle(static_cast<int>(row.rowRect.x + 16.0f),
                   static_cast<int>(row.rowRect.y + row.rowRect.height * 0.5f), 5.0f, dotColor);
        DrawText(slotLabel, static_cast<int>(row.rowRect.x + 28.0f),
                 static_cast<int>(row.rowRect.y + 10.0f), 13,
                 isFilled ? kButtonText : kMutedText);
        DrawText(isFilled ? skirmishRobotClassLabel(*assigned) : "OPEN SLOT",
                 static_cast<int>(row.rowRect.x + 28.0f),
                 static_cast<int>(row.rowRect.y + 28.0f), 11,
                 isFilled ? dotColor : kDisabledText);

        // [OPEN] pill
        const bool openSelected = !isFilled;
        const bool openEnabled = openSelected || canClear;
        const bool openHot = openEnabled && CheckCollisionPointRec(mouse, row.openBtn);
        drawButtonRect(row.openBtn, openHot, openSelected, openEnabled,
                       Color{136, 156, 176, 220});
        drawCenteredText("OPEN", row.openBtn, kPillFontSize,
                         openSelected ? kButtonText
                                      : (openEnabled ? kMutedText : kDisabledText));

        // [SR1] [SR2] [MED] [LARGE] [TITAN] pills
        for (int c = 0; c < kSkirmishRobotClassCount; ++c) {
            const SkirmishRobotClass cls = kAllClasses[static_cast<size_t>(c)];
            const Rectangle& btn = row.classBtns[static_cast<size_t>(c)];
            const bool selected = isFilled && (*assigned == cls);
            const bool hot = CheckCollisionPointRec(mouse, btn);
            const Color accent = classAccentColor(cls);
            drawButtonRect(btn, hot, selected, true, accent);
            drawCenteredText(skirmishRobotClassLabel(cls), btn, kPillFontSize,
                             selected ? accent : kButtonText);
        }
    };

    if (mode_ == MatchMode::Team) {
        const int allyCount = countFilledAllies();
        const int enemyCount = countFilledEnemies();

        // --- LEFT PANEL: ALLIED TEAM ---
        DrawRectangleRec(lay.leftPanel, kPanelBg);
        DrawRectangle(static_cast<int>(lay.leftPanel.x), static_cast<int>(lay.leftPanel.y),
                      static_cast<int>(lay.leftPanel.width), 48, kAllyHeaderBg);
        DrawRectangleLinesEx(lay.leftPanel, 2.0f, kAllyBorder);
        DrawText("ALLIED AI SQUAD", static_cast<int>(lay.leftPanel.x + 16.0f),
                 static_cast<int>(lay.leftPanel.y + 15.0f), 17, kAllyBorder);
        const char* allyBadge = TextFormat("YOU + %d / %d AI", allyCount, kMaxTeamAlliedAi);
        const int allyBadgeW = MeasureText(allyBadge, 14);
        DrawText(allyBadge,
                 static_cast<int>(lay.leftPanel.x + lay.leftPanel.width - 16.0f -
                                  static_cast<float>(allyBadgeW)),
                 static_cast<int>(lay.leftPanel.y + 17.0f), 14, kButtonText);

        // Fixed Row 0: Player slot on Allied Team
        DrawRectangleRec(lay.playerRow, Color{20, 44, 64, 240});
        DrawRectangleLinesEx(lay.playerRow, 1.5f, kAllyBorder);
        DrawCircle(static_cast<int>(lay.playerRow.x + 16.0f),
                   static_cast<int>(lay.playerRow.y + lay.playerRow.height * 0.5f),
                   5.5f, kAllyBorder);
        DrawText("PLAYER (YOU)", static_cast<int>(lay.playerRow.x + 28.0f),
                 static_cast<int>(lay.playerRow.y + 11.0f), 14, kAllyBorder);
        DrawText("SQUAD COMMANDER - SR2  |  PRESS [E] IN-GAME TO COMMAND ALLIES",
                 static_cast<int>(lay.playerRow.x + 28.0f),
                 static_cast<int>(lay.playerRow.y + 30.0f), 11, kSubtitle);

        for (int i = 0; i < kMaxTeamAlliedAi; ++i) {
            drawSlotRow(lay.alliedRows[static_cast<size_t>(i)],
                        TextFormat("ALLY %d", i + 1),
                        alliedSlots_[static_cast<size_t>(i)],
                        /*canClear=*/true, kSlotAllyFilledBg, kAllyBorder);
        }

        // --- RIGHT PANEL: ENEMY TEAM ---
        DrawRectangleRec(lay.rightPanel, kPanelBg);
        DrawRectangle(static_cast<int>(lay.rightPanel.x), static_cast<int>(lay.rightPanel.y),
                      static_cast<int>(lay.rightPanel.width), 48, kEnemyHeaderBg);
        DrawRectangleLinesEx(lay.rightPanel, 2.0f, kEnemyBorder);
        DrawText("ENEMY AI SQUAD", static_cast<int>(lay.rightPanel.x + 16.0f),
                 static_cast<int>(lay.rightPanel.y + 15.0f), 17, kEnemyBorder);
        const char* enemyBadge = TextFormat("%d / %d AI", enemyCount, kMaxTeamEnemyAi);
        const int enemyBadgeW = MeasureText(enemyBadge, 14);
        DrawText(enemyBadge,
                 static_cast<int>(lay.rightPanel.x + lay.rightPanel.width - 16.0f -
                                  static_cast<float>(enemyBadgeW)),
                 static_cast<int>(lay.rightPanel.y + 17.0f), 14, kButtonText);

        for (int i = 0; i < kMaxTeamEnemyAi; ++i) {
            drawSlotRow(lay.enemyRows[static_cast<size_t>(i)],
                        TextFormat("ENEMY %d", i + 1),
                        enemySlots_[static_cast<size_t>(i)],
                        /*canClear=*/enemyCount > 1, kSlotEnemyFilledBg, kEnemyBorder);
        }

        const char* summary =
            TextFormat("ALLIES: YOU + %d AI   vs   ENEMIES: %d AI   (TOTAL AI: %d)",
                       allyCount, enemyCount, allyCount + enemyCount);
        const int sumW = MeasureText(summary, 14);
        DrawText(summary, static_cast<int>(lay.cx - static_cast<float>(sumW) * 0.5f),
                 static_cast<int>(lay.leftPanel.y + lay.leftPanel.height + 12.0f), 14, kButtonText);
    } else {
        const int ffaCount = countFilledFfa();
        DrawRectangleRec(lay.ffaPanel, kPanelBg);
        DrawRectangle(static_cast<int>(lay.ffaPanel.x), static_cast<int>(lay.ffaPanel.y),
                      static_cast<int>(lay.ffaPanel.width), 48, kFfaHeaderBg);
        DrawRectangleLinesEx(lay.ffaPanel, 2.0f, kFfaBorder);
        DrawText("FREE FOR ALL OPPONENTS", static_cast<int>(lay.ffaPanel.x + 16.0f),
                 static_cast<int>(lay.ffaPanel.y + 15.0f), 17, kFfaBorder);
        const char* ffaBadge = TextFormat("%d / %d AI", ffaCount, kMaxAiRobots);
        const int ffaBadgeW = MeasureText(ffaBadge, 14);
        DrawText(ffaBadge,
                 static_cast<int>(lay.ffaPanel.x + lay.ffaPanel.width - 16.0f -
                                  static_cast<float>(ffaBadgeW)),
                 static_cast<int>(lay.ffaPanel.y + 17.0f), 14, kButtonText);

        for (int i = 0; i < kMaxAiRobots; ++i) {
            drawSlotRow(lay.ffaRows[static_cast<size_t>(i)],
                        TextFormat("BOT %d", i + 1),
                        ffaSlots_[static_cast<size_t>(i)],
                        /*canClear=*/ffaCount > 1, kSlotFfaFilledBg, kFfaBorder);
        }

        const char* summary = TextFormat("EVERY ROBOT IS HOSTILE  |  TOTAL AI: %d / %d",
                                         ffaCount, kMaxAiRobots);
        const int sumW = MeasureText(summary, 14);
        DrawText(summary, static_cast<int>(lay.cx - static_cast<float>(sumW) * 0.5f),
                 static_cast<int>(lay.ffaPanel.y + lay.ffaPanel.height + 12.0f), 14, kButtonText);
    }

    // Class legend strip above Start/Back buttons
    const char* legend =
        "SR1: Fast Recon   |   SR2: Standard   |   MED: Rifle + Rocket   |   LARGE: Heavy Siege   |   TITAN: Boss Gatlings + Artillery + Turret";
    const int legW = MeasureText(legend, 12);
    DrawText(legend, static_cast<int>(lay.cx - static_cast<float>(legW) * 0.5f),
             static_cast<int>(lay.startBtn.y - 24.0f), 12, kMutedText);

    drawButtonRect(lay.startBtn, CheckCollisionPointRec(mouse, lay.startBtn), false, true, kTitle);
    drawButtonRect(lay.backBtn, CheckCollisionPointRec(mouse, lay.backBtn), false, true, kTitle);
    drawCenteredText("START SKIRMISH", lay.startBtn, kButtonFontSize, kButtonText);
    drawCenteredText("BACK", lay.backBtn, kButtonFontSize, kButtonText);
}
