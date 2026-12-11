/**
 * HUD — heads-up display rendered as a 2D overlay.
 *
 * Port of src/ui/HUD.js. Two health bars: player (blue, top-left) and AI
 * enemy (red, top-right). update(playerHealth, aiHealth) sets the bar widths
 * (0..100; the player bar turns orange below 30), setPointerLocked(false)
 * shows the "CLICK TO PLAY" hint, and showGameOver(winnerText) displays a
 * centered overlay announcing the winner.
 */

#pragma once

#include "common.hpp"

class HUD {
public:
    /**
     * @param playerHealth player health in 0..100
     * @param aiHealth AI robot health in 0..100
     */
    void update(float playerHealth, float aiHealth);

    /** Show/hide the "CLICK TO PLAY" hint (mouse look only works locked). */
    void setPointerLocked(bool locked);

    /** Display a centered overlay announcing the winner. */
    void showGameOver(const char* winnerText);

    /** Draw the HUD (call inside BeginDrawing/EndDrawing). */
    void draw() const;

private:
    float playerHealth_ = 100.0f;
    float aiHealth_ = 100.0f;
    bool pointerLocked_ = false;
    bool gameOver_ = false;
    const char* winnerText_ = "";
};
