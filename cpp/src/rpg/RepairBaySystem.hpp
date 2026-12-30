/**
 * RepairBaySystem — walk-through robot repair bays sized for the smallest
 * (Standard) robots, supporting damaged/repaired bay states, variable scrap
 * metal repair costs, interactive 0-100% repair slider, 5-second repair cycle,
 * and automatic opposite-side walk-out upon completion.
 */

#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "common.hpp"
#include "rpg/Inventory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

class Arena;
class CameraController;
class PlayerRobot;
struct BakedSurfaceBuffers;

namespace geom {
struct Frustum;
}

class RepairBaySystem {
public:
    // Bay geometry dimensions — large industrial walk-through mech service
    // gantry with open portals along local +/-Z, heavy armored side walls and
    // articulated robotic repair arms lining both sides and overhead rails.
    static constexpr float kHalfLength = 6.4f;       // 12.8u long service bay
    static constexpr float kInteriorHalfW = 3.1f;    // 6.2u wide interior walkway
    static constexpr float kWallThickness = 1.35f;   // 1.35u structural side walls
    static constexpr float kOuterHalfW = kInteriorHalfW + kWallThickness;  // 4.45u (8.9u total width)
    static constexpr float kPortalClearH = 7.4f;     // 7.4u interior clearance
    static constexpr float kOuterHeight = 9.2f;      // 9.2u total gantry height
    static constexpr float kInteractRange = 7.5f;    // E-key reach for damaged bay

    // Scrap metal economy & timing rules.
    static constexpr float kFacilityRepairCostTons = 5.0f;
    static constexpr float kDestroyedLimbCostTons = 5.0f;
    static constexpr float kPartialSectionFullCostTons = 2.0f;  // 50% dmg = 1.0t, 25% = 0.5t
    static constexpr float kRepairCycleDuration = 5.0f;

    struct Bay {
        Vector3 position{};
        float yaw = 0.0f;
        bool damaged = true;
        std::string name = "Repair Bay";
        int lightIds[2] = {-1, -1};
        /** +1 if player last approached from +forward, -1 if from -forward. */
        float lastApproachSign = -1.0f;
        bool approachKnown = false;
        mutable std::unique_ptr<StaticCubeMeshCache> staticCache;
        mutable bool cacheBuilt = false;
        mutable bool cacheDamaged = true;
    };

    struct RepairBreakdown {
        float partDamageFrac[static_cast<int>(RobotPart::Count)]{};
        float partFullCostTons[static_cast<int>(RobotPart::Count)]{};
        bool partDestroyed[static_cast<int>(RobotPart::Count)]{};
        float fullCostTons = 0.0f;
        int damagedPartCount = 0;
        bool hasDestroyedLimb = false;
        bool needsRepair = false;
    };

    enum class UiMode {
        None = 0,
        DamagedModal,
        RepairModal,
    };

    enum class CycleState {
        Idle = 0,
        Repairing,
        WalkingOut,
    };

    struct PromptInfo {
        bool visible = false;
        int bayIndex = -1;
        bool bayDamaged = false;
        bool insideBay = false;
        std::string text;
    };

    RepairBaySystem() = default;
    ~RepairBaySystem() = default;

    /** Populate bays from the city layout and register their diagnostic lights. */
    void configure(const std::vector<RepairBaySpec>& specs, LightingSystem* lighting);
    /** Remove registered lights before teardown or rebuild. */
    void clearLights(LightingSystem* lighting);

    /** Evaluate full 100% repair cost breakdown for the player's current damage. */
    [[nodiscard]] static RepairBreakdown evaluateRepair(const PlayerRobot& player);

    /** Horizontal wall collision: blocks side walls while leaving both portals open. */
    void collide(Vector3& pos, float radius, float bodyTop = 3.5f) const;

    /** Track player approach side & advance active 5s repair cycle / walk-out. */
    void update(float dt, PlayerRobot& player, CameraController& camera,
                const Arena& arena, LightingSystem* lighting);

    /** Query context prompt for the HUD when player is near or inside a bay. */
    [[nodiscard]] PromptInfo queryPrompt(const Vector3& playerPos) const;

    /**
     * Handle pressing `E`: opens Damaged Facility popup when near a damaged
     * bay, or opens the Repair Slider popup when inside an operational bay.
     * @returns true if a repair bay interaction was opened.
     */
    bool tryInteract(const PlayerRobot& player, const Inventory& inventory);

    /** Close any open 2D popup without taking action. */
    void closeModal();

    /** Pre-bake static repair bay VAOs during match loading. */
    void prewarmDrawCaches(const LightingSystem& lighting) const;

    /** Programmatic / UI-triggered repair of a damaged bay (costs 5.0t scrap). */
    bool repairDamagedBay(int bayIndex, Inventory& inventory, LightingSystem* lighting);

    /**
     * Programmatic / UI-triggered start of the 5-second robot repair cycle.
     * Spends `fullCost * sliderFrac` scrap metal and locks player in bay.
     */
    bool startRobotRepair(int bayIndex, float sliderFrac, PlayerRobot& player,
                          Inventory& inventory);

    /** Update active 2D popup (buttons, slider dragging, ESC cancel). */
    void updateUi(PlayerRobot& player, Inventory& inventory, LightingSystem* lighting);

    /** Draw 2D popup overlays and in-progress repair HUD banner. */
    void drawUi(const PlayerRobot& player, const Inventory& inventory) const;

    /** Draw 3D repair bay geometry inside the PBR world pass. */
    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              float timeSec, const Vector3* cameraPos = nullptr) const;

    /** Draw additive scanner/welding/spark effects (unlit additive pass). */
    void drawEffects(float timeSec, const Vector3* cameraPos = nullptr) const;

    [[nodiscard]] bool isModalOpen() const { return uiMode_ != UiMode::None; }
    [[nodiscard]] UiMode uiMode() const { return uiMode_; }
    [[nodiscard]] bool isBusy() const { return cycleState_ != CycleState::Idle; }
    [[nodiscard]] CycleState cycleState() const { return cycleState_; }
    [[nodiscard]] float cycleProgress() const {
        return cycleState_ == CycleState::Repairing
                   ? std::clamp(cycleTimer_ / kRepairCycleDuration, 0.0f, 1.0f)
                   : (cycleState_ == CycleState::WalkingOut ? 1.0f : 0.0f);
    }
    [[nodiscard]] float sliderFraction() const { return sliderFrac_; }
    void setSliderFraction(float frac) { sliderFrac_ = std::clamp(frac, 0.0f, 1.0f); }
    [[nodiscard]] int activeBayIndex() const { return activeBayIndex_; }

    /** Save/load accessors for bay operational/damaged states. */
    [[nodiscard]] const std::vector<Bay>& bays() const { return bays_; }
    [[nodiscard]] std::vector<bool> captureDamagedStates() const;
    void applyDamagedStates(const std::vector<bool>& damagedStates,
                            LightingSystem* lighting);

    /** Consume latest status toast message (for HUD notification). */
    bool consumeToast(std::string& outMessage);

    /** Helper: bay local axes in world space. */
    [[nodiscard]] static Vector3 bayForward(float yaw) {
        return Vector3{std::sin(yaw), 0.0f, std::cos(yaw)};
    }
    [[nodiscard]] static Vector3 bayRight(float yaw) {
        return Vector3{std::cos(yaw), 0.0f, -std::sin(yaw)};
    }

private:
    void syncBayLights(Bay& bay, LightingSystem* lighting);
    [[nodiscard]] Vector3 worldToBayLocal(const Bay& bay, const Vector3& world) const;
    [[nodiscard]] Vector3 bayLocalToWorld(const Bay& bay, const Vector3& local) const;
    [[nodiscard]] bool isInsideBay(const Bay& bay, const Vector3& worldPos,
                                   float marginX = 0.25f, float marginZ = 0.45f) const;
    [[nodiscard]] int findBestBay(const Vector3& playerPos, bool* outInside) const;

    void drawDamagedModal(const Inventory& inventory) const;
    void drawRepairModal(const PlayerRobot& player, const Inventory& inventory) const;
    void drawOperationalBay3D(const Bay& bay, const LightingSystem& lighting,
                              float timeSec, bool activeRepair,
                              BakedSurfaceBuffers* bakeOut = nullptr) const;
    void drawDamagedBay3D(const Bay& bay, const LightingSystem& lighting,
                          float timeSec,
                          BakedSurfaceBuffers* bakeOut = nullptr) const;
    void drawSideRepairArm(const Bay& bay, const LightingSystem& lighting,
                           int side, float railZ, float mountY, float timeSec,
                           bool activeRepair, bool welderTool, float phaseOff) const;
    void drawOverheadScannerArm(const Bay& bay, const LightingSystem& lighting,
                                int side, float railZ, float timeSec,
                                bool activeRepair, float phaseOff) const;
    [[nodiscard]] Vector3 sideArmTipLocal(int side, float railZ, float mountY,
                                          float timeSec, bool activeRepair,
                                          float phaseOff) const;

    std::vector<Bay> bays_;

    UiMode uiMode_ = UiMode::None;
    int activeBayIndex_ = -1;
    float sliderFrac_ = 1.0f;
    bool draggingSlider_ = false;

    // 5-second repair cycle + opposite-side walk-out state.
    CycleState cycleState_ = CycleState::Idle;
    float cycleTimer_ = 0.0f;
    float exitSign_ = 1.0f;       // +1 exits along +forward, -1 exits along -forward
    float walkOutPhase_ = 0.0f;
    float walkOutTimer_ = 0.0f;
    float repairFracApplied_ = 1.0f;
    PartVitals startParts_[static_cast<int>(RobotPart::Count)]{};
    PartVitals targetParts_[static_cast<int>(RobotPart::Count)]{};
    float startShield_ = 0.0f;
    float targetShield_ = 0.0f;

    std::string pendingToast_;
};
