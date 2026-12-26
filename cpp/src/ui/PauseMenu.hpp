/**
 * PauseMenu — in-game ESC menu (Resume / Save / Load / Quit) plus the shared
 * 10-slot Save Menu and 10-slot Load Menu (also used from the startup MainMenu).
 */

#pragma once

#include <array>
#include <string>

#include "common.hpp"
#include "rpg/SaveSystem.hpp"

enum class PauseMenuPage {
    Closed = 0,
    Root,      // Resume, Save, Load, Quit
    SaveSlots, // 10-slot Save Menu
    LoadSlots, // 10-slot Load Menu (in-game or from startup MainMenu)
};

enum class PauseMenuResultKind {
    None = 0,
    Resume,
    CycleRenderScale,
    SaveSlot,
    LoadSlot,
    BackToMainMenu,
    QuitGame,
};

struct PauseMenuResult {
    PauseMenuResultKind kind = PauseMenuResultKind::None;
    int slotIndex = -1;
};

class PauseMenu {
public:
    /** Open the in-game ESC pause menu. */
    void openPauseMenu();

    /** Open the 10-slot Load Menu directly (e.g. from the startup MainMenu). */
    void openLoadOnly(const std::string& saveDir = SaveSystem::kDefaultSaveDir);

    /** Close the pause/save/load overlay completely. */
    void close();

    /** Reload all 10 slot summaries from disk. */
    void refreshSlots(const std::string& saveDir = SaveSystem::kDefaultSaveDir);

    /** Display a temporary feedback banner inside the Save/Load menu. */
    void setStatusMessage(const std::string& message);

    /** Set the displayed internal 3D render scale (0.50 .. 1.00) and AUTO flag. */
    void setRenderScale(float scale, bool autoMode = false) {
        renderScale_ = scale;
        autoRenderScale_ = autoMode;
    }

    [[nodiscard]] bool isOpen() const { return page_ != PauseMenuPage::Closed; }
    [[nodiscard]] PauseMenuPage page() const { return page_; }

    /** Handle mouse clicks + Escape navigation. */
    PauseMenuResult update(const std::string& saveDir = SaveSystem::kDefaultSaveDir);

    /** Draw the active menu overlay (call inside BeginDrawing/EndDrawing). */
    void draw() const;

private:
    PauseMenuPage page_ = PauseMenuPage::Closed;
    bool loadOnlyFromMain_ = false;
    std::array<SaveSlotSummary, SaveSystem::kSlotCount> slots_{};
    std::string statusMessage_;
    float renderScale_ = 1.0f;
    bool autoRenderScale_ = true;
};
