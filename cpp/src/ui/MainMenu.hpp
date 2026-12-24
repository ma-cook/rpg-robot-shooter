/**
 * MainMenu — title-screen overlay.
 *
 * Port of src/ui/MainMenu.js. Shows the game title and three buttons:
 *   - New Game: starts the duel against the heavy bird robot and a smaller
 *     standard robot.
 *   - Skirmish: opens the FFA/team setup screen.
 *   - Options:  placeholder — logs "coming soon".
 *
 * Buttons are hit-tested against the mouse position (the DOM menu used real
 * buttons with hover/click styling; the port reproduces the same look and
 * interaction with rectangles).
 */

#pragma once

#include "common.hpp"

enum class MainMenuAction {
    None,
    NewGame,
    LoadGame,
    Skirmish,
    Quit,
};

class MainMenu {
public:
    MainMenu();

    MainMenuAction update();

    /** Draw the menu overlay (call inside BeginDrawing/EndDrawing). */
    void draw() const;

private:
    struct Button {
        Rectangle rect;
        const char* label;
    };

    [[nodiscard]] bool hovered(const Button& button) const;

    bool removed_ = false;
    Rectangle titleArea_{};
    Rectangle subtitleArea_{};
    Button buttons_[5]{};
};
