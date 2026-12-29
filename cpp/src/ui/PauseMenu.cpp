#include "ui/PauseMenu.hpp"

#include "core/Input.hpp"

#include <algorithm>

namespace {
constexpr Color kBackdrop{8, 11, 16, 205};
constexpr Color kPanelBg{14, 19, 28, 242};
constexpr Color kPanelBorder{140, 235, 255, 175};
constexpr Color kTitle{140, 235, 255, 245};
constexpr Color kSubText{175, 192, 210, 210};
constexpr Color kButtonText{230, 237, 243, 240};
constexpr Color kDisabledText{160, 172, 188, 95};
constexpr Color kButtonBg{22, 30, 44, 235};
constexpr Color kButtonBorder{140, 235, 255, 115};
constexpr Color kHoverBg{64, 156, 255, 72};
constexpr Color kHoverBorder{140, 235, 255, 235};
constexpr Color kQuitHoverBg{210, 62, 58, 96};
constexpr Color kQuitHoverBorder{255, 110, 100, 235};
constexpr Color kSlotFilledBg{26, 36, 50, 235};
constexpr Color kSlotFilledBorder{232, 176, 88, 190};
constexpr Color kAccentGold{242, 192, 102, 245};
constexpr Color kStatusGreen{110, 230, 165, 245};

void drawCenteredLabel(const char* text, const Rectangle& rect, int fontSize, Color color) {
    const int w = MeasureText(text, fontSize);
    DrawText(text, static_cast<int>(rect.x + (rect.width - static_cast<float>(w)) * 0.5f),
             static_cast<int>(rect.y + (rect.height - static_cast<float>(fontSize)) * 0.5f),
             fontSize, color);
}

bool rectHovered(const Rectangle& rect) {
    return CheckCollisionPointRec(GetMousePosition(), rect);
}

void formatDisplayTimestamp(const std::string& raw, char* out, size_t outSize) {
    size_t n = std::min(raw.size(), outSize - 1);
    for (size_t i = 0; i < n; ++i) {
        out[i] = raw[i] == '_' ? ' ' : raw[i];
    }
    out[n] = '\0';
}
}  // namespace

void PauseMenu::openPauseMenu() {
    loadOnlyFromMain_ = false;
    page_ = PauseMenuPage::Root;
    statusMessage_.clear();
}

void PauseMenu::openLoadOnly(const std::string& saveDir) {
    loadOnlyFromMain_ = true;
    page_ = PauseMenuPage::LoadSlots;
    statusMessage_.clear();
    refreshSlots(saveDir);
}

void PauseMenu::close() {
    page_ = PauseMenuPage::Closed;
    loadOnlyFromMain_ = false;
    statusMessage_.clear();
}

void PauseMenu::refreshSlots(const std::string& saveDir) {
    slots_ = SaveSystem::listAllSlots(saveDir);
}

void PauseMenu::setStatusMessage(const std::string& message) {
    statusMessage_ = message;
}

PauseMenuResult PauseMenu::update(const std::string& saveDir) {
    if (page_ == PauseMenuPage::Closed) return {};

    const float cx = static_cast<float>(GetScreenWidth()) * 0.5f;
    const float cy = static_cast<float>(GetScreenHeight()) * 0.5f;

    if (page_ == PauseMenuPage::Root) {
        if (InputManager::uiBackPressed()) {
            close();
            return PauseMenuResult{PauseMenuResultKind::Resume, -1};
        }

        constexpr float kPanelH = 404.0f;
        constexpr float kBtnW = 264.0f;
        constexpr float kBtnH = 46.0f;
        constexpr float kGap = 14.0f;
        const float startY = cy - kPanelH * 0.5f + 78.0f;

        const Rectangle resumeRect{cx - kBtnW * 0.5f, startY, kBtnW, kBtnH};
        const Rectangle scaleRect{cx - kBtnW * 0.5f, startY + (kBtnH + kGap) * 1.0f, kBtnW, kBtnH};
        const Rectangle saveRect{cx - kBtnW * 0.5f, startY + (kBtnH + kGap) * 2.0f, kBtnW, kBtnH};
        const Rectangle loadRect{cx - kBtnW * 0.5f, startY + (kBtnH + kGap) * 3.0f, kBtnW, kBtnH};
        const Rectangle quitRect{cx - kBtnW * 0.5f, startY + (kBtnH + kGap) * 4.0f, kBtnW, kBtnH};

        if (InputManager::uiConfirmReleased()) {
            if (rectHovered(resumeRect)) {
                close();
                return PauseMenuResult{PauseMenuResultKind::Resume, -1};
            }
            if (rectHovered(scaleRect)) {
                return PauseMenuResult{PauseMenuResultKind::CycleRenderScale, -1};
            }
            if (rectHovered(saveRect)) {
                refreshSlots(saveDir);
                statusMessage_.clear();
                page_ = PauseMenuPage::SaveSlots;
                return {};
            }
            if (rectHovered(loadRect)) {
                refreshSlots(saveDir);
                statusMessage_.clear();
                page_ = PauseMenuPage::LoadSlots;
                return {};
            }
            if (rectHovered(quitRect)) {
                return PauseMenuResult{PauseMenuResultKind::QuitGame, -1};
            }
        }
        return {};
    }

    // SaveSlots or LoadSlots (10 slots in a 2 x 5 grid).
    const bool isSave = page_ == PauseMenuPage::SaveSlots;
    if (InputManager::uiBackPressed()) {
        if (loadOnlyFromMain_) {
            close();
            return PauseMenuResult{PauseMenuResultKind::BackToMainMenu, -1};
        }
        page_ = PauseMenuPage::Root;
        statusMessage_.clear();
        return {};
    }

    constexpr float kPanelW = 740.0f;
    constexpr float kPanelH = 510.0f;
    const float panelX = cx - kPanelW * 0.5f;
    const float panelY = cy - kPanelH * 0.5f;
    constexpr float kPad = 22.0f;
    constexpr float kGapX = 14.0f;
    constexpr float kGapY = 10.0f;
    constexpr float kSlotH = 62.0f;
    const float slotW = (kPanelW - kPad * 2.0f - kGapX) * 0.5f;
    const float gridY = panelY + 84.0f;

    const Rectangle backRect{cx - 105.0f, panelY + kPanelH - 58.0f, 210.0f, 40.0f};

    if (InputManager::uiConfirmReleased()) {
        if (rectHovered(backRect)) {
            if (loadOnlyFromMain_) {
                close();
                return PauseMenuResult{PauseMenuResultKind::BackToMainMenu, -1};
            }
            page_ = PauseMenuPage::Root;
            statusMessage_.clear();
            return {};
        }

        for (int i = 0; i < SaveSystem::kSlotCount; ++i) {
            const int col = i % 2;
            const int row = i / 2;
            const Rectangle slotRect{
                panelX + kPad + static_cast<float>(col) * (slotW + kGapX),
                gridY + static_cast<float>(row) * (kSlotH + kGapY),
                slotW, kSlotH};
            if (!rectHovered(slotRect)) continue;

            if (isSave) {
                return PauseMenuResult{PauseMenuResultKind::SaveSlot, i};
            }
            if (slots_[static_cast<size_t>(i)].occupied) {
                return PauseMenuResult{PauseMenuResultKind::LoadSlot, i};
            }
        }
    }
    return {};
}

void PauseMenu::draw() const {
    if (page_ == PauseMenuPage::Closed) return;

    const float screenW = static_cast<float>(GetScreenWidth());
    const float screenH = static_cast<float>(GetScreenHeight());
    const float cx = screenW * 0.5f;
    const float cy = screenH * 0.5f;

    DrawRectangle(0, 0, static_cast<int>(screenW), static_cast<int>(screenH), kBackdrop);

    if (page_ == PauseMenuPage::Root) {
        constexpr float kPanelW = 354.0f;
        constexpr float kPanelH = 404.0f;
        const Rectangle panel{cx - kPanelW * 0.5f, cy - kPanelH * 0.5f, kPanelW, kPanelH};
        DrawRectangleRec(panel, kPanelBg);
        DrawRectangleLinesEx(panel, 1.5f, kPanelBorder);

        const char* title = "MAIN MENU";
        const int tw = MeasureText(title, 28);
        DrawText(title, static_cast<int>(cx - static_cast<float>(tw) * 0.5f),
                 static_cast<int>(panel.y + 24.0f), 28, kTitle);

        constexpr float kBtnW = 264.0f;
        constexpr float kBtnH = 46.0f;
        constexpr float kGap = 14.0f;
        const float startY = panel.y + 78.0f;
        const int pct = static_cast<int>(renderScale_ * 100.0f + 0.5f);
        const char* scaleLabel =
            autoRenderScale_
                ? TextFormat("3D Scale: AUTO (%d%%) [F8]", pct)
                : (renderScale_ >= 0.999f
                       ? "3D Scale: 100% Native [F8]"
                       : TextFormat("3D Scale: %d%% (%dx%d) [F8]", pct,
                                    static_cast<int>(screenW * renderScale_ + 0.5f),
                                    static_cast<int>(screenH * renderScale_ + 0.5f)));
        const char* labels[5] = {"Resume", scaleLabel, "Save Game", "Load Game", "Quit"};

        for (int i = 0; i < 5; ++i) {
            const Rectangle rect{cx - kBtnW * 0.5f,
                                 startY + (kBtnH + kGap) * static_cast<float>(i),
                                 kBtnW, kBtnH};
            const bool hot = rectHovered(rect);
            const bool isQuit = i == 4;
            const bool isScale = i == 1;
            DrawRectangleRec(rect, hot ? (isQuit ? kQuitHoverBg : kHoverBg) : kButtonBg);
            DrawRectangleLinesEx(
                rect, 1.2f,
                hot ? (isQuit ? kQuitHoverBorder : kHoverBorder)
                    : (isScale && renderScale_ < 0.999f ? kSlotFilledBorder : kButtonBorder));
            drawCenteredLabel(labels[i], rect, isScale ? 15 : 17,
                              isScale && renderScale_ < 0.999f ? kAccentGold : kButtonText);
        }
        return;
    }

    // 10-slot Save Menu or Load Menu.
    const bool isSave = page_ == PauseMenuPage::SaveSlots;
    constexpr float kPanelW = 740.0f;
    constexpr float kPanelH = 510.0f;
    const float panelX = cx - kPanelW * 0.5f;
    const float panelY = cy - kPanelH * 0.5f;
    const Rectangle panel{panelX, panelY, kPanelW, kPanelH};
    DrawRectangleRec(panel, kPanelBg);
    DrawRectangleLinesEx(panel, 1.5f, kPanelBorder);

    const char* title = isSave ? "SAVE GAME" : "LOAD GAME";
    const int tw = MeasureText(title, 26);
    DrawText(title, static_cast<int>(cx - static_cast<float>(tw) * 0.5f),
             static_cast<int>(panelY + 18.0f), 26, kTitle);

    const char* subtitle = isSave
                               ? "Select a slot to save current progress (10 slots)"
                               : "Select a saved game slot to load";
    const int sw = MeasureText(subtitle, 13);
    DrawText(subtitle, static_cast<int>(cx - static_cast<float>(sw) * 0.5f),
             static_cast<int>(panelY + 50.0f), 13, kSubText);

    constexpr float kPad = 22.0f;
    constexpr float kGapX = 14.0f;
    constexpr float kGapY = 10.0f;
    constexpr float kSlotH = 62.0f;
    const float slotW = (kPanelW - kPad * 2.0f - kGapX) * 0.5f;
    const float gridY = panelY + 84.0f;

    for (int i = 0; i < SaveSystem::kSlotCount; ++i) {
        const int col = i % 2;
        const int row = i / 2;
        const Rectangle rect{
            panelX + kPad + static_cast<float>(col) * (slotW + kGapX),
            gridY + static_cast<float>(row) * (kSlotH + kGapY),
            slotW, kSlotH};
        const SaveSlotSummary& s = slots_[static_cast<size_t>(i)];
        const bool clickable = isSave || s.occupied;
        const bool hot = clickable && rectHovered(rect);

        const Color bg = hot ? kHoverBg : (s.occupied ? kSlotFilledBg : kButtonBg);
        const Color border =
            hot ? kHoverBorder : (s.occupied ? kSlotFilledBorder : kButtonBorder);
        DrawRectangleRec(rect, bg);
        DrawRectangleLinesEx(rect, 1.1f, border);

        DrawText(TextFormat("SLOT %02d", i + 1), static_cast<int>(rect.x + 12.0f),
                 static_cast<int>(rect.y + 8.0f), 13,
                 s.occupied ? kAccentGold : kSubText);

        if (s.occupied) {
            char tsBuf[32];
            formatDisplayTimestamp(s.timestamp, tsBuf, sizeof(tsBuf));
            const int tsw = MeasureText(tsBuf, 11);
            DrawText(tsBuf, static_cast<int>(rect.x + rect.width - 12.0f - tsw),
                     static_cast<int>(rect.y + 9.0f), 11, kSubText);

            const char* info = TextFormat(
                "%s  |  Enemies %d/%d  |  HP %.0f  |  Cargo %.1ft",
                SaveSystem::modeLabel(s.mode), s.aliveEnemies, s.totalEnemies,
                s.playerHealth, s.cargoTons);
            DrawText(info, static_cast<int>(rect.x + 12.0f),
                     static_cast<int>(rect.y + 34.0f), 12, kButtonText);
        } else {
            const char* emptyText = isSave ? "EMPTY SLOT  —  Click to Save" : "EMPTY SLOT";
            DrawText(emptyText, static_cast<int>(rect.x + 12.0f),
                     static_cast<int>(rect.y + 34.0f), 12,
                     isSave ? kSubText : kDisabledText);
        }
    }

    if (!statusMessage_.empty()) {
        const int mw = MeasureText(statusMessage_.c_str(), 13);
        DrawText(statusMessage_.c_str(),
                 static_cast<int>(cx - static_cast<float>(mw) * 0.5f),
                 static_cast<int>(panelY + kPanelH - 80.0f), 13, kStatusGreen);
    }

    const Rectangle backRect{cx - 105.0f, panelY + kPanelH - 58.0f, 210.0f, 40.0f};
    const bool backHot = rectHovered(backRect);
    DrawRectangleRec(backRect, backHot ? kHoverBg : kButtonBg);
    DrawRectangleLinesEx(backRect, 1.2f, backHot ? kHoverBorder : kButtonBorder);
    drawCenteredLabel("Back", backRect, 15, kButtonText);
}
