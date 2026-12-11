/**
 * Reticle — crosshair rendered as a 2D overlay.
 *
 * Port of src/ui/Reticle.js. A center dot plus four directional ticks.
 * update(hitEnemy) tints the whole crosshair red while the current aim
 * raycast is hitting the AI robot, and setFirstPerson(false) hides it
 * entirely in third-person view.
 */

#pragma once

#include "common.hpp"

class Reticle {
public:
    /** Tint the crosshair when the aim raycast hits the AI robot. */
    void update(bool hitEnemy);

    /** false (third person) hides the crosshair. */
    void setFirstPerson(bool isFirstPerson);

    /** Draw the crosshair (call inside BeginDrawing/EndDrawing). */
    void draw() const;

private:
    bool hitEnemy_ = false;
    bool firstPerson_ = true;
};
