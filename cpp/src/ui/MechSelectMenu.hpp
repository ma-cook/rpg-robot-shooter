/**
 * MechSelectMenu — New Game starting chassis selection screen (SR1 / SR2 / SR3).
 *
 * Shown after clicking "New Game" from the Main Menu so the player can compare
 * silhouettes, stats, armament, and chassis part lists for SR1 (agile recon
 * scout), SR2 (balanced assault), and SR3 (heavy armored dual-missile mech)
 * before deploying.
 */

#pragma once

#include "common.hpp"
#include "core/MatchConfig.hpp"
#include "robot/RobotFactory.hpp"

enum class MechSelectAction {
    None,
    Start,
    Back,
};

class MechSelectMenu {
public:
    MechSelectMenu() = default;
    ~MechSelectMenu();

    MechSelectMenu(const MechSelectMenu&) = delete;
    MechSelectMenu& operator=(const MechSelectMenu&) = delete;

    /** Reset selection (defaults to SR2) when opening from Main Menu. */
    void open(StarterMech defaultChoice = StarterMech::SR2);

    /** Process mouse clicks and keyboard shortcuts (1/2/3, Left/Right, Enter, Esc). */
    MechSelectAction update();

    /** Draw the full-screen SR1 / SR2 / SR3 selection overlay. */
    void draw() const;

    [[nodiscard]] StarterMech selectedMech() const { return selected_; }
    void setSelectedMech(StarterMech mech) { selected_ = mech; }
    [[nodiscard]] MatchConfig config() const {
        return MatchConfig::survival(kMaxSurvivalAiRobots, selected_);
    }

private:
    struct Layout {
        Rectangle sr1Card{};
        Rectangle sr2Card{};
        Rectangle sr3Card{};
        Rectangle startBtn{};
        Rectangle backBtn{};
        float titleY = 0.0f;
        float subtitleY = 0.0f;
    };

    [[nodiscard]] Layout computeLayout() const;
    static bool hit(const Rectangle& r, Vector2 p);
    void ensurePortraitTextures() const;
    void unloadPortraits();
    void drawMechCard(const Rectangle& card, StarterMech mech,
                      bool selected, bool hovered) const;
    static void drawSchematicPreview(const Rectangle& box, StarterMech mech,
                                     Color accent);

    StarterMech selected_ = StarterMech::SR2;
    bool armed_ = false;
    float openCooldown_ = 0.0f;
    mutable bool portraitsAttempted_ = false;
    mutable Texture2D sr1Portrait_{};
    mutable Texture2D sr2Portrait_{};
    mutable Texture2D sr3Portrait_{};
};
