#pragma once

#include <string>
#include <vector>

#include "common.hpp"

struct HudTarget {
    PartVitals parts[static_cast<int>(RobotPart::Count)]{};
    float shield = 0.0f;
    float maxShield = 0.0f;
    bool visible = false;
    bool ally = false;
    int number = 1;
    const char* classTag = nullptr;
};

/** Screen-space missile weapons-lock tracking square + lock-on meter underneath. */
struct HudMissileLock {
    bool active = false;        // true while acquiring lock or locked onto a target
    bool locked = false;        // true when full 3.0s weapons lock achieved
    bool losingLock = false;    // true when off-target inside grace/re-acquire window
    bool onScreen = false;      // projected target is in front of the camera
    Vector2 screenCenter{};     // 2D screen position of the target
    float boxSize = 72.0f;      // screen-space width & height of the red tracking square
    float lockFrac = 0.0f;      // 0..1 weapons lock meter fill
    float graceFrac = 1.0f;     // 1..0 remaining grace time before lock drops
    float reacquireFrac = 0.0f; // 0..1 progress of the 1.0s re-acquire hold
    float distance = 0.0f;      // range to target (up to 500u)
    float cooldownReady = 1.0f; // 0..1 missile pod reload readiness
    bool equipped = false;      // player has a shoulder missile pod equipped
};

/** World-space XZ rectangle shown on the minimap (building, deck strip...). */
struct MinimapRect {
    Vector2 center{};
    Vector2 half{};
};

/** One moving robot on the minimap. Vector2.y carries world z. */
struct MinimapBlip {
    Vector2 pos{};
    bool ally = false;
};

enum class HudGameOverAction {
    None,
    Respawn,
    Restart,
    MainMenu,
};

class HUD {
public:
    ~HUD();

    void update(const PartVitals* playerParts, float playerShield, float playerMaxShield,
                const HudTarget& target);


    void setMatchStatus(bool visible, bool teamMode, int alliesAlive, int alliesTotal,
                        int enemiesAlive, int enemiesTotal, int ffaAlive, int ffaTotal);
    void setSpectator(bool active, int allyNumber);
    void setJumpjetFuel(float fuel, float maxFuel, bool regenerating);
    void setDashFuel(float fuel, float maxFuel, bool regenerating);
    void setEnergy(float energy, float maxEnergy);
    /** Rocket pod readiness 0..1 (1 = ready); < 0 hides the row. */
    void setRocketReady(float ready);
    /** Shoulder missile pod targeting square, weapons-lock meter, and MSL readiness bar. */
    void setMissileLock(const HudMissileLock& lockState) { missileLock_ = lockState; }
    [[nodiscard]] const HudMissileLock& missileLock() const { return missileLock_; }

    /** New-game RPG experience level and bar (hidden when `visible` is false). */
    void setExperience(bool visible, int level, int currentExp, int nextLevelExp,
                       bool maxLevel);
    /** Celebratory centered level-up banner (alpha 0..1). */
    void setLevelUpBanner(const std::string& title, const std::string& subtitle,
                          float alpha);

    /** Interactive [E] examine prompt for nearby robot wreckage (empty hides). */
    void setExaminePrompt(const std::string& prompt);
    /** Brief salvage pickup / cargo-full toast message (alpha 0..1). */
    void setSalvageToast(const std::string& toast, float alpha);

    /** Static world features shown on the minimap (set once after spawn). */
    void setMinimapWorld(const std::vector<MinimapRect>& rects);

    /**
     * Per-frame sensor frame: the minimap centers on `focusPos` (rotated so
     * its yaw faces up) and shows `blips` (moving robots).
     */
    void updateMinimap(const Vector3& focusPos, float focusYaw,
                       const std::vector<MinimapBlip>& blips);

    void setPointerLocked(bool locked);
    void showGameOver(const char* winnerText, bool allowRespawn = false);
    void clearGameOver() {
        gameOver_ = false;
        allowRespawn_ = false;
        gameOverAction_ = HudGameOverAction::None;
    }
    [[nodiscard]] bool isRespawnAvailable() const { return gameOver_ && allowRespawn_; }

    void draw();

    [[nodiscard]] HudGameOverAction consumeGameOverAction() {
        const HudGameOverAction action = gameOverAction_;
        gameOverAction_ = HudGameOverAction::None;
        return action;
    }

    // Test accessors.
    [[nodiscard]] const std::vector<MinimapBlip>& lastMinimapBlips() const {
        return minimapBlips_;
    }
    /** World XZ -> minimap texture pixels for a focus position/yaw. */
    static Vector2 mapWorldToMinimap(const Vector2& world, const Vector2& focus,
                                     float yaw);

private:
    void drawRobotDiagram(float x, float y, const PartVitals* parts) const;
    void drawMinimap();
    void ensureMinimapResources() const;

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
    float energy_ = 0.0f;
    float maxEnergy_ = 0.0f;
    float rocketReady_ = -1.0f;  // < 0 hides the rocket row
    HudMissileLock missileLock_{};
    bool pointerLocked_ = false;
    bool gameOver_ = false;
    bool allowRespawn_ = false;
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

    std::string examinePrompt_;
    std::string salvageToast_;
    float salvageToastAlpha_ = 0.0f;

    bool expVisible_ = false;
    int expLevel_ = 1;
    int expCurrent_ = 0;
    int expNext_ = 200;
    bool expMaxLevel_ = false;
    std::string levelUpTitle_;
    std::string levelUpSubtitle_;
    float levelUpAlpha_ = 0.0f;

    // Round rotating minimap (top-left): world rects + moving-robot blips.
    std::vector<MinimapRect> minimapWorld_{};
    std::vector<MinimapBlip> minimapBlips_{};
    Vector3 minimapFocus_{};
    float minimapYaw_ = 0.0f;
    mutable RenderTexture minimapTarget_{};
    mutable Shader minimapMask_{};
    mutable bool minimapResourcesLoaded_ = false;
    // Cached FBO redraw state (throttles offscreen minimap re-renders to ~20 Hz).
    mutable bool minimapDirty_ = true;
    mutable double minimapLastRenderTime_ = -10.0;
    mutable Vector3 minimapLastFocus_{};
    mutable float minimapLastYaw_ = 0.0f;
    mutable size_t minimapLastBlipCount_ = 0;

    void unloadMinimapResources();
};
