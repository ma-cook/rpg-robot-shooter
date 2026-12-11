/**
 * MainMenu — title-screen overlay.
 *
 * Port of src/ui/MainMenu.js. Shows the game title and three buttons:
 *   - New Game:  update() reports true once and the caller starts the match
 *                (the JS menu removed itself and fired its onStart callback).
 *   - Load Game: placeholder — logs "coming soon".
 *   - Options:   placeholder — logs "coming soon".
 *
 * Buttons are hit-tested against the mouse position (the DOM menu used real
 * buttons with hover/click styling; the port reproduces the same look and
 * interaction with rectangles).
 */

#pragma once

#include "common.hpp"

class MainMenu {
public:
    MainMenu();

    /**
     * Poll the mouse. Call once per frame while the menu is up.
     * @returns true exactly once, when New Game is clicked
     */
    bool update();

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
    Button buttons_[3]{};
};
