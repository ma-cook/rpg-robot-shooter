/**
 * Reticle — crosshair rendered as a 2D overlay.
 *
 * Port of src/ui/Reticle.js. A center dot plus four directional ticks.
 * update(hitEnemy, hitAlly, swayPixels) tints the whole crosshair red while
 * the current aim raycast is hitting the AI robot and offsets the crosshair
 * by the walk-swagger aim drift (screen pixels; zero while aiming), and
 * setFirstPerson(false) hides it entirely in third-person view.
 */

#pragma once

#include "common.hpp"

class Reticle {
public:
    /**
     * Tint the crosshair red for enemies and amber for allies; `swayPixels`
     * is the walk-swagger aim drift (camera pixels) the shots follow.
     */
    void update(bool hitEnemy, bool hitAlly, Vector2 swayPixels = Vector2{0.0f, 0.0f});

    /** false (third person) hides the crosshair. */
    void setFirstPerson(bool isFirstPerson);

    /** Draw the crosshair (call inside BeginDrawing/EndDrawing). */
    void draw() const;

private:
    bool hitEnemy_ = false;
    bool hitAlly_ = false;
    bool firstPerson_ = true;
    Vector2 swayPixels_{0.0f, 0.0f};
};
