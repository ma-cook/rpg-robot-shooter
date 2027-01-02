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

/** Following allied companion robot sectional health & shield HUD widget (top-left). */
struct HudFollowingAlly {
    PartVitals parts[static_cast<int>(RobotPart::Count)]{};
    float shield = 0.0f;
    float maxShield = 0.0f;
    bool visible = false;
    const char* label = "ALLY SR2";
};

/** Screen-space missile weapons-lock tracking square + lock-on meter underneath. */
struct HudMissileLock {
    bool active = false;        // true while acquiring lock or locked onto a target
    bool locked = false;        // true when full 1.0s weapons lock achieved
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

/** Bottom-of-HUD reactor crouch-charge loading bar, stand-over prompt & active 60s weapon buff pills. */
struct HudPowerCharge {
    bool standingOverReactor = false;
    ReactorChargeType nearbyReactorType = ReactorChargeType::None;
    bool charging = false;
    ReactorChargeType chargingType = ReactorChargeType::None;
    float chargeFrac = 0.0f;  // 0..1 over 3.0s
    int laserTier = 0;
    float laserRemaining = 0.0f;
    int rocketTier = 0;
    float rocketRemaining = 0.0f;
    int missileTier = 0;
    float missileRemaining = 0.0f;
};

/** Post-breach cyberpunk neural-comms portrait & dialogue overlay (XR3 <-> Player). */
struct HudCommsDialogue {
    bool active = false;
    float alpha = 1.0f;           // 0..1 fade in/out
    const char* speaker = "XR3";
    const char* robotText = "";   // displayed beside XR3 portrait below minimap
    const char* playerText = "";  // displayed centered 1/3 up from bottom of HUD
    bool corruptedAccent = false; // amber/red warning accent on final missing-MBR line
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

/** One detected hostile bearing shown as a red dot on the top HUD compass bar. */
struct CompassBlip {
    float bearingDeg = 0.0f;  // 0 = N (+Z), 90 = E (-X), 180 = S (-Z), 270 = W (+X)
    float distance = 0.0f;    // world distance in units
};

/** One active waypoint shown on both the round minimap and top HUD compass bar. */
struct HudWaypoint {
    Vector2 worldXZ{};        // world (x, z)
    float bearingDeg = 0.0f;  // 0 = N (+Z), 90 = E (-X), 180 = S (-Z), 270 = W (+X)
    float distance = 0.0f;    // horizontal world distance from player (units)
    Color color{255, 224, 48, 255};
    std::string label;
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

    /** Reactor power-charge crouch loading bar & active weapon overcharge buffs. */
    void setPowerCharge(const HudPowerCharge& chargeState) { powerCharge_ = chargeState; }
    [[nodiscard]] const HudPowerCharge& powerCharge() const { return powerCharge_; }

    /** Pre-render the offscreen minimap FBO before binding main 3D/2D backbuffer. */
    void prepareMinimapTarget();

    /** Post-breach XR3 cyberpunk portrait & neural-link dialogue overlay. */
    void setCommsDialogue(const HudCommsDialogue& dlg) { commsDialogue_ = dlg; }
    [[nodiscard]] const HudCommsDialogue& commsDialogue() const { return commsDialogue_; }

    /** Screen-edge translucent hit glow (green = shield hit, red = body hit with shields down). */
    void setHitEdgeGlow(float shieldIntensity, float bodyIntensity) {
        hitEdgeGlowShield_ = std::clamp(shieldIntensity, 0.0f, 1.0f);
        hitEdgeGlowBody_ = std::clamp(bodyIntensity, 0.0f, 1.0f);
    }
    [[nodiscard]] float hitEdgeGlowShield() const { return hitEdgeGlowShield_; }
    [[nodiscard]] float hitEdgeGlowBody() const { return hitEdgeGlowBody_; }

    /** Opening New-Game power-surge activation HUD overlay (active + 0..1 progress). */
    void setOpeningPowerSurge(bool active, float progress) {
        openingSurgeActive_ = active;
        openingSurgeProgress_ = std::clamp(progress, 0.0f, 1.0f);
    }

    /** Remaining seconds of power-surge shield invulnerability (0 = inactive). */
    void setShieldInvulnerable(float remainingSec) {
        shieldInvulnRemaining_ = std::max(0.0f, remainingSec);
    }

    /** Live mech ground speed converted from units/sec to km/h (bottom-left HUD). */
    void setSpeedKmh(float kmh) { speedKmh_ = std::max(0.0f, kmh); }
    [[nodiscard]] float speedKmh() const { return speedKmh_; }

    /** Following allied robot sectional health icon shown in top-left HUD. */
    void setFollowingAlly(const HudFollowingAlly& ally) { followingAlly_ = ally; }
    [[nodiscard]] const HudFollowingAlly& followingAlly() const { return followingAlly_; }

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

    /**
     * Per-frame top compass bar: updates current heading from `focusYaw`
     * (matching minimap world axes: +Z = North 0 deg, -X = East 90 deg) and
     * detected enemy bearings rendered as red dots along the compass tape.
     */
    void updateCompass(float focusYaw, const std::vector<CompassBlip>& enemies);

    /** Set active world waypoints displayed on both the minimap and top HUD compass. */
    void setWaypoints(const std::vector<HudWaypoint>& waypoints) { waypoints_ = waypoints; }
    [[nodiscard]] const std::vector<HudWaypoint>& waypoints() const { return waypoints_; }

    /** World XZ delta -> compass bearing in [0, 360) (0=N:+Z, 90=E:-X, 180=S:-Z, 270=W:+X). */
    [[nodiscard]] static float worldBearingDeg(float dx, float dz);
    /** Robot/camera yaw -> compass heading in [0, 360). */
    [[nodiscard]] static float yawToHeadingDeg(float yaw);
    /** Signed angular offset from `headingDeg` to `targetBearingDeg` in [-180, +180] (+ = right). */
    [[nodiscard]] static float relativeCompassDeg(float targetBearingDeg, float headingDeg);
    [[nodiscard]] float compassHeadingDeg() const { return compassHeadingDeg_; }
    [[nodiscard]] const std::vector<CompassBlip>& compassEnemies() const {
        return compassEnemies_;
    }

    void setPointerLocked(bool locked);
    void showGameOver(const char* winnerText, bool allowRespawn = false);
    void clearGameOver() {
        gameOver_ = false;
        allowRespawn_ = false;
        gameOverAction_ = HudGameOverAction::None;
    }
    [[nodiscard]] bool isRespawnAvailable() const { return gameOver_ && allowRespawn_; }

    void draw();

    /** Prewarm minimap FBO/shader, hit-edge glow shader, and XR3 portrait during loading. */
    void prewarmResources() const {
        ensureMinimapResources();
        ensureHitGlowResources();
        ensureXr3PortraitLoaded();
    }
    [[nodiscard]] bool resourcesReady() const {
        return minimapResourcesLoaded_ && hitGlowLoaded_ && xr3PortraitAttempted_;
    }

    /** Release process-wide cached HUD shaders and portrait texture once before CloseWindow(). */
    static void releaseProcessCache();

    [[nodiscard]] HudGameOverAction consumeGameOverAction() {
        const HudGameOverAction action = gameOverAction_;
        gameOverAction_ = HudGameOverAction::None;
        return action;
    }

    /** World-unit detection radius shown on the 220px round minimap (75u + 150u = 225u). */
    static constexpr float kMinimapRange = kSensorRange + 150.0f;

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
    void drawCompass() const;
    void drawHitEdgeGlow() const;
    void drawCommsDialogue() const;
    void ensureMinimapResources() const;
    void ensureHitGlowResources() const;
    void ensureXr3PortraitLoaded() const;

    PartVitals playerParts_[static_cast<int>(RobotPart::Count)]{};
    HudTarget target_{};
    HudFollowingAlly followingAlly_{};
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
    HudPowerCharge powerCharge_{};
    HudCommsDialogue commsDialogue_{};
    mutable Texture2D xr3PortraitTex_{};
    mutable bool xr3PortraitAttempted_ = false;
    float speedKmh_ = 0.0f;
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

    // Top-of-HUD compass tape + detected enemy red-dot bearings + waypoints.
    float compassHeadingDeg_ = 0.0f;
    std::vector<CompassBlip> compassEnemies_{};
    std::vector<HudWaypoint> waypoints_{};

    // Translucent screen-edge weapon-hit glow (green = shields hit, red = body hit).
    float hitEdgeGlowShield_ = 0.0f;
    float hitEdgeGlowBody_ = 0.0f;
    bool openingSurgeActive_ = false;
    float openingSurgeProgress_ = 0.0f;
    float shieldInvulnRemaining_ = 0.0f;
    mutable Shader hitGlowShader_{};
    mutable int hitGlowColorLoc_ = -1;
    mutable int hitGlowInvSizeLoc_ = -1;
    mutable int hitGlowTimeLoc_ = -1;
    mutable bool hitGlowLoaded_ = false;

    void unloadMinimapResources();
};
