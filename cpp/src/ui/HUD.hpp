#pragma once

#include "common.hpp"

struct HudTarget {
    PartVitals parts[static_cast<int>(RobotPart::Count)]{};
    float shield = 0.0f;
    float maxShield = 0.0f;
    bool visible = false;
    bool ally = false;
    int number = 1;
};

enum class HudGameOverAction {
    None,
    Restart,
    MainMenu,
};

class HUD {
public:
    void update(const PartVitals* playerParts, float playerShield, float playerMaxShield,
                const HudTarget& target);

    void setMatchStatus(bool visible, bool teamMode, int alliesAlive, int alliesTotal,
                        int enemiesAlive, int enemiesTotal, int ffaAlive, int ffaTotal);
    void setSpectator(bool active, int allyNumber);
    void setJumpjetFuel(float fuel, float maxFuel, bool regenerating);
    void setDashFuel(float fuel, float maxFuel, bool regenerating);

    void setPointerLocked(bool locked);
    void showGameOver(const char* winnerText);

    void draw();

    [[nodiscard]] HudGameOverAction consumeGameOverAction() {
        const HudGameOverAction action = gameOverAction_;
        gameOverAction_ = HudGameOverAction::None;
        return action;
    }

private:
    void drawRobotDiagram(float x, float y, const PartVitals* parts) const;

    PartVitals playerParts_[static_cast<int>(RobotPart::Count)]{};
    HudTarget target_{};
    float playerShield_ = 0.0f;
    float playerMaxShield_ = 0.0f;
    float jumpjetFuel_ = 0.0f;
    float jumpjetMaxFuel_ = 0.0f;
    bool jumpjetRegenerating_ = false;
    float dashFuel_ = 0.0f;
    float dashMaxFuel_ = 0.0f;
    bool dashRegenerating_ = false;
    bool pointerLocked_ = false;
    bool gameOver_ = false;
    const char* winnerText_ = "";
    HudGameOverAction gameOverAction_ = HudGameOverAction::None;

    bool matchStatusVisible_ = false;
    bool teamMode_ = false;
    int alliesAlive_ = 0;
    int alliesTotal_ = 0;
    int enemiesAlive_ = 0;
    int enemiesTotal_ = 0;
    int ffaAlive_ = 0;
    int ffaTotal_ = 0;

    bool spectating_ = false;
    int spectatorNumber_ = 1;
};
