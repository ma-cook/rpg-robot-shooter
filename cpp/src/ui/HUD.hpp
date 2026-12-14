/**
 * HUD — heads-up display rendered as a 2D overlay.
 *
 * Port of src/ui/HUD.js, reworked for sectional robot health: instead of two
 * single bars, each robot gets a small blocky diagram (head, torso, both
 * arms, both legs). Every piece is tinted by its remaining health — green
 * (>50%), orange (25-50%), red (<25%) and black when destroyed — with the
 * current HP drawn next to it. Above each diagram, a thin shield readout
 * ("SHIELD n" plus a bar) shows the robot-wide shield that absorbs damage
 * before any section.
 *
 * The player diagram sits in the bottom-right corner. The AI diagram shares
 * the top-right corner but only appears while the AI is targeted (a player
 * beam that damaged the AI refreshes a short linger timer owned by main.cpp).
 * setPointerLocked(false) shows the "CLICK TO PLAY" hint, and
 * showGameOver(winnerText) displays a centered overlay announcing the winner.
 */

#pragma once

#include "common.hpp"

class HUD {
public:
    /**
     * @param playerParts the player's 6 sectional health records (indexed by
     *        RobotPart, ordered Torso..LegR)
     * @param playerShield / playerMaxShield the player's current/full shield
     * @param aiParts the AI robot's 6 sectional health records
     * @param aiShield / aiMaxShield the AI's current/full shield
     * @param aiTargeted true while the AI target panel should be visible
     */
    void update(const PartVitals* playerParts, float playerShield, float playerMaxShield,
                const PartVitals* aiParts, float aiShield, float aiMaxShield, bool aiTargeted);

    /** Show/hide the "CLICK TO PLAY" hint (mouse look only works locked). */
    void setPointerLocked(bool locked);

    /** Display a centered overlay announcing the winner. */
    void showGameOver(const char* winnerText);

    /** Draw the HUD (call inside BeginDrawing/EndDrawing). */
    void draw() const;

private:
    /** Draw one blocky robot diagram with per-part HP numbers, top-left at (x, y). */
    void drawRobotDiagram(float x, float y, const PartVitals* parts) const;

    PartVitals playerParts_[static_cast<int>(RobotPart::Count)]{};
    PartVitals aiParts_[static_cast<int>(RobotPart::Count)]{};
    float playerShield_ = 0.0f;
    float playerMaxShield_ = 0.0f;
    float aiShield_ = 0.0f;
    float aiMaxShield_ = 0.0f;
    bool aiTargeted_ = false;
    bool pointerLocked_ = false;
    bool gameOver_ = false;
    const char* winnerText_ = "";
};
