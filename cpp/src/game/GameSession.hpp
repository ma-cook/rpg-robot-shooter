#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ai/AIRobot.hpp"
#include "ai/TacticalMap.hpp"
#include "audio/SoundSystem.hpp"
#include "core/DamageSystem.hpp"
#include "core/Input.hpp"
#include "core/LaserShot.hpp"
#include "core/MatchConfig.hpp"
#include "math/Geom.hpp"
#include "player/CameraController.hpp"
#include "player/PlayerRobot.hpp"
#include "raylib.h"
#include "rlgl.h"
#include "rpg/AllyFactorySystem.hpp"
#include "rpg/BasementJournalSystem.hpp"
#include "rpg/BasementStorageSystem.hpp"
#include "rpg/ExperienceSystem.hpp"
#include "rpg/Inventory.hpp"
#include "rpg/RepairBaySystem.hpp"
#include "rpg/SalvageSystem.hpp"
#include "rpg/SaveSystem.hpp"
#include "rpg/SkillSystem.hpp"
#include "ui/HUD.hpp"
#include "ui/MainMenu.hpp"
#include "ui/MechLoadout.hpp"
#include "ui/PauseMenu.hpp"
#include "ui/Reticle.hpp"
#include "ui/SkirmishMenu.hpp"
#include "ui/WorldMap.hpp"
#include "weapons/LaserSystem.hpp"
#include "weapons/RocketSystem.hpp"
#include "world/Arena.hpp"
#include "world/BillboardSystem.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CentralTowerSystem.hpp"
#include "world/CityChunkRenderer.hpp"
#include "world/CityLayout.hpp"
#include "world/CollapseSystem.hpp"
#include "world/DebrisSystem.hpp"
#include "world/Highway.hpp"
#include "world/InstancedPropSystem.hpp"
#include "world/LightingSystem.hpp"
#include "world/MilitaryBaseSystem.hpp"
#include "world/NorthFrontierSystem.hpp"
#include "world/RaisedRailwaySystem.hpp"
#include "world/ShippingContainerSystem.hpp"
#include "world/StreetLightSystem.hpp"
#include "world/WeaponsFactorySystem.hpp"

namespace gameConst {
constexpr float kCameraFov = 70.0f;
constexpr float kMaxFrameDelta = 0.1f;
constexpr float kSmokeDelta = 1.0f / 60.0f;
constexpr int kSmokeFrames = 1680;
constexpr int kSkirmishSmokeFrames = 2400;
constexpr int kSmokeFriendlyFireDelay = 30;
constexpr int kSmokeSpectatorDeathDelay = 10;

constexpr int kWindowWidth = 1920;
constexpr int kWindowHeight = 1080;

constexpr float kPlayerFireCooldown = 0.2f;
constexpr float kAiTargetLinger = 4.0f;
/** Lateral half-width (beyond a robot's radius) of the AI friendly-fire
 *  corridor pre-check; covers muzzle separation and beam spread. */
constexpr float kBeamCorridorPadding = 1.25f;

// Building light fixtures as point lights (like street lamps): radius
// activation — every alive fixture within LightingSystem::kStaticLightRadius
// of the player gets a managed light with the piece's own flicker seed; the
// rest are emissive-only glow orbs.
constexpr float kFixtureRefreshInterval = 0.25f;

// Robot headlight spotlights: the player's is reserved (can never be
// starved), allies are always lit, and every enemy within
// LightingSystem::kRobotLightRadius (matching building lights) activates with
// priority over static fixtures. Range is 4x the original 32.5u throw so the
// beam projects a long, smooth torch patch across streets and facades.
constexpr float kHeadlightRadius = 130.0f;    // 4x throw (was 32.5u)
constexpr float kHeadlightOffset = 0.6f;      // ahead of the face
constexpr float kHeadlightCosInner = 0.966f;  // ~15 degree focused torch core
constexpr float kHeadlightCosOuter = 0.891f;  // ~27 degree soft outer torch spill
constexpr float kHeadlightIntensity = 8.5f;
constexpr float kHeadlightGroundPitchBias = -0.075f;  // slight downward torch angle when level
/** Volumetric beam haze length/opacity (subtle night-air cone). */
constexpr float kVolumetricConeLength = 52.0f;
constexpr float kVolumetricConeOpacity = 0.085f;
/** Minimum angular visor size per unit distance (~2.5-5px at 720p) to prevent
 *  sub-pixel shimmering/flicker when the camera or AI robots move. */
constexpr float kVisorMinPixelWidth = 0.0060f;
constexpr float kVisorMinPixelHeight = 0.0028f;
// First-person viewmodel: the drawn arms hang 55-80 degrees off the headlight
// axis, far outside the long-throw cone, so with zero ambient they read as
// pure silhouette. A second short-throw cone lights them while the viewmodel
// is up. It anchors at the camera eye (not ahead of it like the headlight):
// ahead-of-eye placement put the raised aim-pose arms behind the light plane
// and ~85 degrees off the cone axis, so the cone factor collapsed to ~0 and
// the arms rendered pure black. At the eye every viewmodel fragment is in
// front of the light plane, inside the wide hot core, with NdotL high on the
// camera-facing surfaces. The tight radius keeps the extra spill on the arms
// and a soft floor pool instead of the whole street.
constexpr float kFpArmLightRadius = 3.5f;
constexpr float kFpArmLightCosInner = 0.34f;  // ~70 degree hot core
constexpr float kFpArmLightCosOuter = 0.05f;  // ~87 degree soft edge
constexpr float kFpArmLightIntensity = 4.0f;
// Omni companion for the viewmodel: an omni light carries the cosOuter
// sentinel (-2), which skips the spot-cone test entirely, so the arms are
// lit from their real positions even if the cone path misbehaves on a
// driver. Registered alongside the cone (both reserved) only while the
// first-person viewmodel is up; its radius stays small so the extra spill
// is a soft pool at the player's feet.
constexpr float kFpArmOmniRadius = 6.0f;
constexpr float kFpArmOmniIntensity = 2.6f;
// Player detail-glow lights: small reserved points co-located with the
// team-colored glow strips (legs / back / chest / arms) so the robot's own
// parts catch a little colored spill right where the strips sit.
constexpr float kGlowLightRadius = 2.6f;
constexpr float kGlowLightIntensity = 1.1f;
/**
 * Hostile AI headlight refresh throttle. The activation radius is
 * LightingSystem::kRobotLightRadius (300u, shared with the static world
 * lights).
 */
constexpr float kAiHeadlightRefresh = 0.15f;
constexpr Color kAllyVisorColor = ColorHex(0x4da3ff);
constexpr Color kEnemyVisorColor = ColorHex(0xff2a2a);
/**
 * Visor glow draw range: the emissive shader path fades 4x slower than lit
 * geometry (full fade at 4x the fog distance), so the visors stay visible to
 * the same 4x range as the building fixture orbs.
 */
constexpr float kVisorGlowRange = LightingSystem::kFogEnd * 4.0f;
constexpr Vector3 kAllyHeadlightColor{0.30f, 0.64f, 1.0f};
/** Team matches relocate the shared AI search area this often. */
constexpr float kSearchRelocateInterval = 30.0f;
/** Survival hostiles are sentries: they wander only this far from home. */
constexpr float kSurvivalSearchRadius = 150.0f;

constexpr int kShotFpFrame = kSmokeFrames - 20;
constexpr int kShotFpFireFrame = kShotFpFrame + 2;
constexpr int kShotEarlyFrame = kSmokeFrames - 60;
constexpr int kShotBeamFrame = kSmokeFrames - 1080;

constexpr Color kSkyColor{0x00, 0x00, 0x00, 255};

constexpr float kRobotSurfaceMetallic = 0.94f;
constexpr float kRobotSurfaceRoughness = 0.14f;

struct SpawnPoint {
    Vector3 position{};
    int team = kNeutralTeam;
    bool player = false;
};

inline float distanceXz(const Vector3& a, const Vector3& b) {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

inline Vector3 toward(const Vector3& from, const Vector3& to) {
    return Vector3{to.x - from.x, 0.0f, to.z - from.z};
}

inline bool surfaceTexturesValid(const LightingSystem& lighting, const RobotRig& rig) {
    const SurfaceTextures& st = lighting.surfaceTextures();
    const Texture2D& concrete = st.concreteTexture();
    const Texture2D& pillar = st.pillarMetalTexture();
    const Texture2D& brick = st.brickTexture();
    const Texture2D& asphalt = st.asphaltTexture();
    const Texture2D& sidewalk = st.sidewalkTexture();
    const Texture2D& sand = st.sandTexture();
    const Texture2D& facadeTrim = st.facadeTrimTexture();
    const Texture2D& robot = st.robotMetalTexture();
    const Texture2D& weapon = st.weaponMetalTexture();
    return lighting.surfaceTexturesReady() &&
           concrete.id != 0 && concrete.width >= 256 && concrete.height >= 256 &&
           pillar.id != 0 && pillar.width >= 256 && pillar.height >= 256 &&
           brick.id != 0 && brick.width >= 256 && brick.height >= 256 &&
           asphalt.id != 0 && asphalt.width >= 256 && asphalt.height >= 256 &&
           sidewalk.id != 0 && sidewalk.width >= 256 && sidewalk.height >= 256 &&
           sand.id != 0 && sand.width >= 256 && sand.height >= 256 &&
           facadeTrim.id != 0 && facadeTrim.width >= 256 && facadeTrim.height >= 256 &&
           robot.id != 0 && robot.width == 1024 && robot.height == 512 &&
           weapon.id != 0 && weapon.width >= 512 && weapon.height >= 512 &&
           concrete.id != pillar.id && concrete.id != robot.id &&
           pillar.id != robot.id && weapon.id != robot.id &&
           weapon.id != concrete.id && weapon.id != pillar.id &&
           rig.usesMetalTexture(robot) && rig.usesWeaponTexture(weapon);
}

/** --smoke-city first-person vantage points for the city showcase captures. */
struct CityShot {
    Vector3 position;
    float height;
    float yaw;
    float pitch;
    const char* file;
};
constexpr int kCityShotPhaseFrames = 12;
constexpr int kCityShotCount = 7;
constexpr CityShot kCityShots[kCityShotCount] = {
    {{-38.0f, 14.0f, -86.0f}, 14.0f, 0.30f, -0.05f, "smoke-city-ruin.png"},
    {{-82.0f, 30.0f, -85.0f}, 30.0f, 0.45f, -0.30f, "smoke-city-shapes.png"},
    {{40.0f, 26.0f, -225.0f}, 26.0f, -0.552f, -0.30f, "smoke-city-highway.png"},
    {{270.0f, 70.0f, -270.0f}, 70.0f, -0.785f, -0.35f, "smoke-city-overview.png"},
    {{92.0f, 4.0f, 0.0f}, 4.0f, -1.57f, -0.32f, "smoke-city-ramp.png"},
    {{42.0f, -11.5f, 0.0f}, -11.5f, -1.57f, -0.04f, "smoke-city-basement.png"},
    {{96.0f, 3.0f, 10.0f}, 3.0f, 1.98f, 0.08f, "smoke-city-titan.png"},
};
}  // namespace gameConst

using namespace gameConst;
#include "game/WorldRenderer.hpp"

struct Game {
    MatchConfig config;
    /** Deterministic, mode-specific city description. */
    CityLayout cityLayout;
    DamageSystem damageSystem;
    InputManager input;
    Arena arena;
    mutable LightingSystem lighting;
    StreetLightSystem streetLights{&lighting};
    DebrisSystem debrisSystem{damageSystem};
    Highway highway;
      std::vector<Building> buildings;
      /** Street props (footpaths, rocks, trees, craters, wrecks), one
       *  destructible building per district — held outside `buildings` so
       *  they stay off the minimap and out of cover-point generation. */
      std::vector<Building> propsBuildings;
      TacticalMap tacticalMap;
    CollapseSystem collapseSystem{&buildings, damageSystem};
    PlayerRobot player{damageSystem, &arena, &debrisSystem,
                       config.starterMech == StarterMech::SR1
                           ? RobotClass::ScoutSR1
                           : RobotClass::Standard};
    std::vector<std::unique_ptr<AIRobot>> aiRobots;
    std::vector<AIRobot*> aiTargets;
    /** Stable robot refs for collapse interaction (built once in the ctor). */
    std::vector<CollapseSystem::RobotTarget> collapseRobots;
    /** Previous snapshot positions + frame dt for AI aim-leading. */
    std::vector<Vector3> prevTargetPositions_;
    std::vector<Vector3> lastTargetVelocities_;
    std::vector<AiTargetSnapshot> targetScratch_;
    std::vector<Vector3> robotPositionScratch_;
    std::vector<MinimapBlip> minimapBlipsScratch_;
    struct VisibleRobotRef {
        AIRobot* robot = nullptr;
        RigLod lod = RigLod::Full;
        float distSq = 0.0f;
    };
    mutable std::vector<VisibleRobotRef> visibleRobotsScratch_;
    std::vector<float> effectiveBeforeScratch_;
    std::vector<std::pair<float, AIRobot*>> activeAiRankScratch_;
    std::vector<MilitaryBaseSystem::TurretTarget> turretTargetsScratch_;
    double lastGunshotBroadcastTime_[3] = {-10.0, -10.0, -10.0};
    Vector3 lastGunshotBroadcastPos_[3]{};
    float lastFrameDt_ = 0.0f;
    /** Team-match shared search areas + relocation timers. */
    Vector3 teamSearchCenters_[2]{};
    float teamSearchRelocateTimer_[2] = {kSearchRelocateInterval, kSearchRelocateInterval};

    Camera3D camera{};
    CameraController cameraController{camera, player, input, arena, &aiTargets, &buildings};
    LaserSystem laserSystem{damageSystem, &arena, &lighting};
    RocketSystem rocketSystem{damageSystem, &arena, &debrisSystem, &lighting};

    Reticle reticle;
    HUD hud;
    WorldMap worldMap;
    Inventory inventory;
    MechLoadout mechLoadout;
    ExperienceSystem experience;
    SkillSystem skills;
    RepairBaySystem repairBays;
    AllyFactorySystem allyFactory;
    BasementJournalSystem basementJournal;
    BasementStorageSystem basementStorage;
    AIRobot* companionAi_ = nullptr;
    const Damageable* lastPlayerTarget_ = nullptr;
    MilitaryBaseSystem militaryBase;
    MilitaryBaseSystem southMilitaryBase;
    CentralTowerSystem centralTower;
    WeaponsFactorySystem weaponsFactory;
    ShippingContainerSystem shippingContainers;
    RaisedRailwaySystem raisedRailway;
    NorthFrontierSystem northFrontier;
    InstancedPropSystem instancedProps;
    BillboardSystem billboards;
    CityChunkRenderer cityChunks;
    SalvageSystem salvageSystem;
    SoundSystem soundSystem;
    std::optional<SalvageSystem::ExamineTarget> examineTarget_;
    std::string salvageToast_;
    float salvageToastTimer_ = 0.0f;
    std::string levelUpTitle_;
    std::string levelUpSubtitle_;
    float levelUpTimer_ = 0.0f;

    Vector3 playerSpawn{};
    std::vector<Vector3> aiSpawns;

    bool gameOver = false;
    bool smokeMode = false;
    bool aiDebug = false;
    float playerFireCooldown_ = 0.0f;
    float aiTargetTimer_ = 0.0f;
    MissileLockTracker playerMissileLock_{};
    const AIRobot* playerMissileTargetAi_ = nullptr;
    // Team Skirmish allied AI formation & [E] command menu state.
    std::unordered_map<const AIRobot*, AllyCommandMode> skirmishAllyModes_;
    AIRobot* skirmishAllyMenuTarget_ = nullptr;
    int skirmishAllyMenuNumber_ = 1;
    int smokeAiBeamFrames_ = 0;
    bool smokeAiBeamDone_ = false;
    bool smokePlayerDamaged_ = false;
    bool smokeFriendlyFire_ = false;
    bool smokeSpectatorEntered_ = false;
    bool smokeAiAllyBlocked_ = false;
    float jetFlamePhase_ = 0.0f;
    /** Robots drawn as stand-in cubes last frame (render-LOD diagnostics). */
    int lastFrameRigBoxes_ = 0;

    // Frame profiler (--profile): logs per-section averages every ~2 seconds.
    bool profileEnabled_ = false;
    double profileWindow_ = 0.0;
    int profileWindowFrames_ = 0;
    double profileAiTime_ = 0.0;
    double profileSystemsTime_ = 0.0;
    double profileDrawTime_ = 0.0;
    double profileDrawWorld_ = 0.0;   // arena/buildings/highway/lamps + flush
    double profileDrawScene_ = 0.0;   // robots, debris, lasers, HUD
    double profileDrawPresent_ = 0.0; // EndDrawing (includes vsync wait)
    mutable double profileSceneStart_ = 0.0;
    mutable double profilePresentStart_ = 0.0;
    int lastFrameCachedBuildings_ = 0;

    // Optional internal 3D render scale (0.50 .. 1.00) with AUTO dynamic
    // scaling: keeps 2D HUD, reticle, and menus at crisp native resolution
    // while stepping 3D fillrate down smoothly if frame times exceed 20.5ms.
    static constexpr float kRenderScalePresets[5] = {1.0f, 0.85f, 0.75f, 0.67f, 0.50f};
    float renderScale3D_ = 1.0f;
    // Keep native 100% 3D resolution by default so looking up/down near
    // buildings never causes sudden sharpness/detail shifts (F7 still cycles
    // fixed presets or enables AUTO dynamic scaling on demand).
    bool autoRenderScale_ = false;
    float avgFrameMs_ = 16.67f;
    float autoScaleCooldown_ = 2.5f;
    RenderTexture2D sceneTarget_{};
    int sceneTargetWidth_ = 0;
    int sceneTargetHeight_ = 0;
    Shader fxaaShader_{};
    int fxaaResLoc_ = -1;
    bool fxaaLoadAttempted_ = false;

    void setRenderScale3D(float scale, bool autoMode = false) {
        autoRenderScale_ = autoMode;
        renderScale3D_ = std::clamp(scale, 0.50f, 1.0f);
        if (renderScale3D_ >= 0.999f) {
            renderScale3D_ = 1.0f;
            unloadSceneTarget();
        }
    }

    [[nodiscard]] bool autoRenderScale() const { return autoRenderScale_; }

    void updateAutoRenderScale(float rawDt) {
        if (!autoRenderScale_ || smokeMode || gameOver || rawDt <= 0.0f) return;
        const float frameMs = std::min(rawDt * 1000.0f, 100.0f);
        avgFrameMs_ += (frameMs - avgFrameMs_) * 0.06f;
        autoScaleCooldown_ = std::max(0.0f, autoScaleCooldown_ - rawDt);
        if (autoScaleCooldown_ > 0.0f) return;

        int curIdx = 0;
        for (int i = 0; i < 5; ++i) {
            if (std::fabs(renderScale3D_ - kRenderScalePresets[i]) < 0.03f) {
                curIdx = i;
                break;
            }
        }
        // Responsive hysteresis band + cooldown keeps 60 FPS locked during
        // dense 1080p city scenes without pumping when tilting up/down.
        if (avgFrameMs_ > 19.5f && curIdx < 3) {
            renderScale3D_ = kRenderScalePresets[curIdx + 1];
            autoScaleCooldown_ = 3.5f;
        } else if (avgFrameMs_ < 14.0f && curIdx > 0) {
            renderScale3D_ = kRenderScalePresets[curIdx - 1];
            if (renderScale3D_ >= 0.999f) {
                renderScale3D_ = 1.0f;
                unloadSceneTarget();
            }
            autoScaleCooldown_ = 4.5f;
        }
    }

    float cycleRenderScale3D(bool showToast = true) {
        if (autoRenderScale_) {
            setRenderScale3D(1.0f, false);
        } else {
            int curIdx = -1;
            for (int i = 0; i < 5; ++i) {
                if (std::fabs(renderScale3D_ - kRenderScalePresets[i]) < 0.02f) {
                    curIdx = i;
                    break;
                }
            }
            if (curIdx == 4) {
                setRenderScale3D(1.0f, true);
                avgFrameMs_ = 16.67f;
                autoScaleCooldown_ = 1.0f;
            } else {
                const int nextIdx = (curIdx < 0) ? 0 : (curIdx + 1);
                setRenderScale3D(kRenderScalePresets[nextIdx], false);
            }
        }
        if (showToast) {
            const int pct = static_cast<int>(renderScale3D_ * 100.0f + 0.5f);
            if (autoRenderScale_) {
                salvageToast_ = TextFormat("3D RENDER SCALE: AUTO (%d%%)", pct);
            } else if (renderScale3D_ >= 0.999f) {
                salvageToast_ = TextFormat("3D RENDER SCALE: 100%% NATIVE (%dx%d)",
                                           GetScreenWidth(), GetScreenHeight());
            } else {
                const int rw = std::max(
                    160, static_cast<int>(std::lround(GetScreenWidth() * renderScale3D_)));
                const int rh = std::max(
                    90, static_cast<int>(std::lround(GetScreenHeight() * renderScale3D_)));
                salvageToast_ = TextFormat("3D RENDER SCALE: %d%% (%dx%d)", pct, rw, rh);
            }
            salvageToastTimer_ = 2.6f;
        }
        return renderScale3D_;
    }

    RenderTexture2D* ensureSceneTarget(int targetW, int targetH) {
        if (sceneTarget_.id != 0 && sceneTargetWidth_ == targetW &&
            sceneTargetHeight_ == targetH) {
            return &sceneTarget_;
        }
        unloadSceneTarget();
        sceneTarget_ = LoadRenderTexture(targetW, targetH);
        if (sceneTarget_.id != 0) {
            SetTextureFilter(sceneTarget_.texture, TEXTURE_FILTER_BILINEAR);
            SetTextureWrap(sceneTarget_.texture, TEXTURE_WRAP_CLAMP);
            sceneTargetWidth_ = targetW;
            sceneTargetHeight_ = targetH;
            return &sceneTarget_;
        }
        return nullptr;
    }

    Shader* ensureFxaaShader() {
        if (!fxaaLoadAttempted_) {
            fxaaLoadAttempted_ = true;
            fxaaShader_ = LoadShader(nullptr, "src/shaders/fxaa.fs");
            if (fxaaShader_.id != 0) {
                fxaaResLoc_ = GetShaderLocation(fxaaShader_, "resolution");
            }
        }
        return fxaaShader_.id != 0 ? &fxaaShader_ : nullptr;
    }

    void unloadSceneTarget() {
        if (sceneTarget_.id != 0) {
            UnloadRenderTexture(sceneTarget_);
            sceneTarget_ = RenderTexture2D{};
            sceneTargetWidth_ = 0;
            sceneTargetHeight_ = 0;
        }
    }

    ~Game() {
        soundSystem.shutdown();
        shippingContainers.shutdown(&lighting);
        weaponsFactory.shutdown(&lighting);
        militaryBase.shutdown(&lighting);
        southMilitaryBase.shutdown(&lighting);
        centralTower.shutdown(&lighting);
        raisedRailway.shutdown(&lighting);
        northFrontier.shutdown(&lighting);
        cityChunks.shutdown();
        billboards.shutdown();
        instancedProps.shutdown();
        unloadSceneTarget();
        if (fxaaShader_.id != 0) {
            UnloadShader(fxaaShader_);
            fxaaShader_ = Shader{};
        }
    }
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    AIRobot* hudTargetAi_ = nullptr;
    AIRobot* spectatorAi_ = nullptr;
    bool spectating_ = false;

    /** Building light fixtures spatially bucketed (60u cells) for O(local) refresh. */
    static constexpr float kFixtureCellSize = 60.0f;
    std::vector<const BuildingPiece*> lightFixtures_;
    std::unordered_map<int64_t, std::vector<const BuildingPiece*>> fixtureCells_;
    std::unordered_map<const BuildingPiece*, int> fixtureLightOf_;
    struct RankedFixtureRef {
        float distance;
        const BuildingPiece* fixture;
    };
    std::vector<RankedFixtureRef> fixtureCandidatesScratch_;
    std::vector<int> basementLightIds_;
    float fixtureRefreshTimer_ = 0.0f;

    /** Buildings spatially bucketed (100u cells) for O(local) front-to-back visibility. */
    static constexpr float kBuildingCellSize = 100.0f;
    struct VisibleBuildingRef {
        float distSq = 0.0f;
        size_t index = 0;
    };
    std::unordered_map<int64_t, std::vector<size_t>> buildingCells_;
    std::vector<VisibleBuildingRef> visibleNearScratch_;
    std::vector<size_t> visibleFarOrbsScratch_;

    [[nodiscard]] static int64_t fixtureCellKey(int cx, int cz) {
        return (static_cast<int64_t>(cx) << 32) ^
               (static_cast<int64_t>(cz) & 0xFFFFFFFFll);
    }
    [[nodiscard]] static int64_t buildingCellKey(int cx, int cz) {
        return (static_cast<int64_t>(cx) << 32) ^
               (static_cast<int64_t>(cz) & 0xFFFFFFFFll);
    }

    /** Player/allied headlights plus radius-activated enemy headlight spotlights. */
    bool playerLightsEnabled_ = true;
    int playerHeadlightId_ = -1;
    /** First-person viewmodel arm lights: reserved cone + omni companion. */
    int playerFpArmLightId_ = -1;
    int playerFpArmOmniId_ = -1;
    /** Player detail-glow lights (legs / back / chest / two arms). */
    int playerGlowLightIds_[5] = {-1, -1, -1, -1, -1};
    std::unordered_map<AIRobot*, int> allyHeadlightIds_;
    std::unordered_map<AIRobot*, int> aiHeadlightIds_;
    float headlightRefreshTimer_ = 0.0f;

    static constexpr int kLoadStageDone = 10;
    int loadStage_ = 0;
    size_t loadCursor_ = 0;
    int loadLargeIndex_ = 0;
    int loadTier2CandidateCounter_ = 0;
    size_t loadFactoryPatrolStart_ = 0;
    std::vector<SpawnPoint> loadSpawnsScratch_;

    [[nodiscard]] static CityLayout makeLayoutForConfig(const MatchConfig& cfg) {
        if (cfg.isSurvival()) return makeSurvivalCityLayout(/*southBaseRuined=*/true);
        if (cfg.isTeamMode() || cfg.isFfa()) {
            return makeSurvivalCityLayout(/*southBaseRuined=*/false);
        }
        return makeCityLayout();
    }

    [[nodiscard]] bool isLoadComplete() const { return loadStage_ >= kLoadStageDone; }

    /**
     * Advance match initialization incrementally within `maxStepSec` so the
     * intro cutscene can render smoothly while the world, facilities, and AI
     * robots finish loading in the background. Returns true once complete.
     */
    bool stepDeferredLoad(double maxStepSec = 0.008) {
        if (loadStage_ >= kLoadStageDone) return true;
        const double startTime = GetTime();
        const auto withinBudget = [&]() -> bool {
            return (GetTime() - startTime) < maxStepSec;
        };

        while (loadStage_ < kLoadStageDone) {
            if (loadStage_ == 0) {
                arena.configureLayout(cityLayout);
                arena.init(&lighting);
                lighting.init();
                loadStage_ = 1;
                if (!withinBudget()) return false;
            } else if (loadStage_ == 1) {
                soundSystem.init();
                laserSystem.setSoundSystem(&soundSystem);
                rocketSystem.setSoundSystem(&soundSystem);
                player.onFootstep([this](const Vector3& footPos) {
                    handleFootstep(footPos, player.rig.build().robotClass, /*isPlayer=*/true);
                });

                player.rig.setShader(lighting.getShader());
                player.rig.setMetalTexture(lighting.robotMetalTexture(),
                                           &lighting.robotMetalNormalTexture());
                player.rig.setWeaponTexture(lighting.weaponMetalTexture(),
                                            &lighting.weaponMetalNormalTexture());
                // Player and allied visors glow blue; hostile AI visors glow red.
                player.rig.setVisorColor(kAllyVisorColor);
                mechLoadout.resetToStock(player.rig.build().robotClass);
                mechLoadout.syncToRobot(player);
                debrisSystem.setShader(lighting.getShader());
                salvageSystem.setShader(lighting.getShader());
                salvageSystem.setMetalTexture(lighting.robotMetalTexture());
                salvageSystem.setWeaponTexture(lighting.weaponMetalTexture());
                rocketSystem.setWeaponTexture(lighting.weaponMetalTexture());

                buildings.reserve(cityLayout.buildings.size());
                loadCursor_ = 0;
                loadStage_ = 2;
                if (!withinBudget()) return false;
            } else if (loadStage_ == 2) {
                // Build mixed-shape buildings in parallel across CPU cores!
                // Synchronous loads build all buildings in one parallel sweep;
                // cutscene loads build in parallel batches of 32 so frames stay smooth.
                const size_t totalBlds = cityLayout.buildings.size();
                const size_t batchSize = (maxStepSec > 0.5) ? totalBlds : 32u;
                while (loadCursor_ < totalBlds) {
                    const size_t nextEnd = std::min(totalBlds, loadCursor_ + batchSize);
                    const size_t beforeCount = buildings.size();
                    createBuildingsRangeParallel(cityLayout.buildings, loadCursor_,
                                                 nextEnd, damageSystem, buildings);
                    for (size_t bi = beforeCount; bi < buildings.size(); ++bi) {
                        arena.addBuildingPieces(buildings[bi].pieces, damageSystem);
                    }
                    loadCursor_ = nextEnd;
                    if (!withinBudget()) return false;
                }
                loadCursor_ = 0;
                loadStage_ = 3;
                if (!withinBudget()) return false;
            } else if (loadStage_ == 3) {
                // Oval raised highway around the city + collapse & pre-ruined scrap.
                highway = createHighway(cityLayout.highway, damageSystem,
                                        &cityLayout.roads, &cityLayout.circularRoad);
                arena.addBuildingPieces(highway.building.pieces, damageSystem);
                collapseSystem.setHighway(&highway);
                collapseSystem.onBuildingDestroyed([this](const Building& bld) {
                    salvageSystem.spawnFromDestroyedBuilding(bld, &arena, &lighting,
                                                             /*preDestroyed=*/false);
                });
                for (Building& bld : buildings) {
                    if (bld.decay == BuildingDecay::TotalRuin) {
                        bld.scrapSpawned = true;
                        salvageSystem.spawnFromDestroyedBuilding(bld, &arena, &lighting,
                                                                 /*preDestroyed=*/true);
                    }
                }
                player.setHighway(&highway);
                propsBuildings.reserve(cityLayout.props.size());
                loadCursor_ = 0;
                loadStage_ = 4;
                if (!withinBudget()) return false;
            } else if (loadStage_ == 4) {
                while (loadCursor_ < cityLayout.props.size()) {
                    const std::vector<PropSpec>& group = cityLayout.props[loadCursor_];
                    ++loadCursor_;
                    if (!group.empty()) {
                        propsBuildings.push_back(makePropsBuilding(group, damageSystem));
                        arena.addBuildingPieces(propsBuildings.back().pieces, damageSystem);
                    }
                    if (!withinBudget()) return false;
                }
                loadCursor_ = 0;
                loadStage_ = 5;
                if (!withinBudget()) return false;
            } else if (loadStage_ == 5) {
                if (loadCursor_ == 0) {
                    MilitaryBaseSpec northSpec = cityLayout.militaryBase;
                    if (config.isFfa()) northSpec.teamId = -1;
                    militaryBase.configure(northSpec, damageSystem, &lighting);
                    arena.setMilitaryBase(&militaryBase);
                    ++loadCursor_;
                    if (!withinBudget()) return false;
                }
                if (loadCursor_ == 1) {
                    MilitaryBaseSpec southSpec = cityLayout.southMilitaryBase;
                    if (config.isTeamMode()) {
                        southSpec.teamId = kPlayerTeam;
                    } else if (config.isFfa()) {
                        southSpec.teamId = -1;
                    }
                    southMilitaryBase.configure(southSpec, damageSystem, &lighting);
                    arena.setSouthMilitaryBase(&southMilitaryBase);
                    ++loadCursor_;
                    if (!withinBudget()) return false;
                }
                if (loadCursor_ == 2) {
                    centralTower.configure(cityLayout.centralTower, &damageSystem, &lighting);
                    arena.setCentralTower(&centralTower);
                    arena.addRayOnlyPieces(centralTower.destructiblePieces(), damageSystem);
                    ++loadCursor_;
                    if (!withinBudget()) return false;
                }
                if (loadCursor_ == 3) {
                    weaponsFactory.configure(cityLayout.weaponsFactory, &damageSystem, &lighting);
                    arena.setWeaponsFactory(&weaponsFactory);
                    arena.addRayOnlyPieces(weaponsFactory.destructiblePieces(), damageSystem);
                    shippingContainers.configure(cityLayout, &lighting);
                    arena.setShippingContainers(&shippingContainers);
                    loadCursor_ = 0;
                    loadStage_ = 6;
                    if (!withinBudget()) return false;
                }
            } else if (loadStage_ == 6) {
                if (loadCursor_ == 0) {
                    raisedRailway.configure(cityLayout.railway, &lighting);
                    arena.setRaisedRailway(&raisedRailway);
                    northFrontier.configure(cityLayout.northFrontier, cityLayout.arenaSize,
                                            &lighting, cityLayout.eastExtension);
                    arena.setNorthFrontier(&northFrontier);
                    ++loadCursor_;
                    if (!withinBudget()) return false;
                }
                if (loadCursor_ == 1) {
                    instancedProps.configure(cityLayout, arena);
                    billboards.configure(cityLayout, arena, buildings);
                    cityChunks.configure(buildings);
                    ++loadCursor_;
                    if (!withinBudget()) return false;
                }
                if (loadCursor_ == 2) {
                    tacticalMap.configure(&arena, &buildings, &highway);
                    streetLights.init(arena.roads(), &arena);
                    loadCursor_ = 0;
                    loadStage_ = 7;
                    if (!withinBudget()) return false;
                }
            } else if (loadStage_ == 7) {
                player.teamId = kPlayerTeam;
                configureSpawns();

                if (config.isDuel()) {
                    player.yaw = 0.0f;
                } else if (config.isSurvival() && playerSpawn.y < -1.0f) {
                    // Spawning inside the Basement North Side Room's Small Robot Factory:
                    // face South (-Z, yaw = PI) out through the archway toward the main hall!
                    player.yaw = PI;
                } else if (config.isSurvival()) {
                    player.yaw = 0.0f;
                } else {
                    player.yaw = std::atan2(-playerSpawn.x, -playerSpawn.z);
                }
                player.position = playerSpawn;
                player.rig.position = player.position;
                player.rig.yaw = player.yaw;
                player.rig.pelvisYaw = player.yaw;

                loadSpawnsScratch_.clear();
                loadSpawnsScratch_.push_back(SpawnPoint{playerSpawn, kPlayerTeam, true});
                for (int i = 0; i < config.aiCount(); ++i) {
                    loadSpawnsScratch_.push_back(
                        SpawnPoint{aiSpawns[static_cast<size_t>(i)], config.aiTeam(i), false});
                }

                aiRobots.reserve(static_cast<size_t>(config.aiCount()));
                aiTargets.reserve(static_cast<size_t>(config.aiCount()));
                loadFactoryPatrolStart_ =
                    (config.isSurvival() && weaponsFactory.enabled() &&
                     config.aiCount() >= static_cast<int>(weaponsFactory.patrolAssignments().size()))
                        ? static_cast<size_t>(config.aiCount()) -
                              weaponsFactory.patrolAssignments().size()
                        : static_cast<size_t>(config.aiCount());
                loadLargeIndex_ = 0;
                loadTier2CandidateCounter_ = 0;
                loadCursor_ = 0;
                loadStage_ = 8;
                if (!withinBudget()) return false;
            } else if (loadStage_ == 8) {
                // Deep dark anodized metallic palette: robots stand out sharply
                // against the lighter matte concrete buildings & streets.
                static constexpr unsigned int kAiBodyPalette[8] = {
                    0x282d20,  // dark olive steel
                    0x3c1f1a,  // dark crimson-rust alloy
                    0x1e2530,  // dark blued gunmetal
                    0x3a3224,  // dark burnished bronze
                    0x1b2a20,  // dark forest steel
                    0x361a24,  // dark metallic burgundy
                    0x34261a,  // dark copper-umber
                    0x1c1e26,  // dark obsidian graphite
                };
                while (static_cast<int>(loadCursor_) < config.aiCount()) {
                    const int i = static_cast<int>(loadCursor_);
                    RobotClass robotClass = RobotClass::Standard;
                    const bool isFactoryPatrol =
                        config.isSurvival() && weaponsFactory.enabled() &&
                        static_cast<size_t>(i) >= loadFactoryPatrolStart_;
                    if (config.isDuel()) {
                        if (i == 0) robotClass = RobotClass::Heavy;
                        else if (i >= 2) robotClass = RobotClass::Large;
                    } else if (isFactoryPatrol) {
                        const size_t pIdx = static_cast<size_t>(i) - loadFactoryPatrolStart_;
                        robotClass = weaponsFactory.patrolAssignments()[pIdx].robotClass;
                    } else if (config.isTeamMode() || config.isFfa()) {
                        robotClass = toRobotClass(config.aiRobotType(i));
                    } else if (config.isSurvival()) {
                        if (i == 0) {
                            robotClass = RobotClass::Titan;
                        } else if (i == 8 || i == static_cast<int>(loadFactoryPatrolStart_) / 2) {
                            robotClass = RobotClass::Large;
                        } else if (i == 3 || i == 10 || i == 19 || i == 26 || i == 32) {
                            robotClass = RobotClass::ScoutSR1;
                        } else if (i % 4 == 1) {
                            robotClass = RobotClass::Heavy;
                        }
                    }
                    auto robot = std::make_unique<AIRobot>(damageSystem, &debrisSystem, robotClass);
                    Vector3 spawn =
                        isFactoryPatrol
                            ? weaponsFactory.patrolAssignments()[static_cast<size_t>(i) - loadFactoryPatrolStart_].spawnPosition
                            : aiSpawns[static_cast<size_t>(i)];
                    if (config.isSurvival() && robotClass == RobotClass::Titan) {
                        spawn = cityLayout.survivalTitanSpawn;
                    } else if (config.isSurvival() && robotClass == RobotClass::Large) {
                        spawn = (loadLargeIndex_ == 0) ? cityLayout.survivalLargeEastSpawn
                                                       : cityLayout.survivalLargeWestSpawn;
                    }
                    if (!arena.inBasementHorizontalBounds(spawn.x, spawn.z, 2.0f) ||
                        spawn.y >= -0.45f) {
                        spawn.y = arena.terrainGroundHeight(spawn);
                    }
                    robot->teamId = config.aiTeam(i);
                    robot->position = spawn;
                    if (config.isSurvival() && robotClass == RobotClass::Titan) {
                        robot->yaw = PI * 0.5f;  // face West (+X) toward the Weapons Factory & city
                    } else if (config.isSurvival() && robotClass == RobotClass::Large) {
                        robot->yaw = PI;  // face South guarding either flank of the North Robot Base
                    }
                    robot->rig.position = spawn;
                    robot->rig.yaw = robot->yaw;
                    robot->rig.pelvisYaw = robot->yaw;
                    robot->rig.setShader(lighting.getShader());
                    robot->rig.setMetalTexture(lighting.robotMetalTexture(),
                                               &lighting.robotMetalNormalTexture());
                    robot->rig.setWeaponTexture(lighting.weaponMetalTexture(),
                                                &lighting.weaponMetalNormalTexture());
                    const bool isTeamAlly =
                        config.isTeamMode() && (robot->teamId == kPlayerTeam);
                    if (robotClass == RobotClass::Titan) {
                        robot->rig.setColors(isTeamAlly ? 0x152232u : 0x12151du,
                                             isTeamAlly ? 0x46c8ffu : 0xe23224u);
                    } else if (robotClass == RobotClass::Large) {
                        const unsigned int titanBody =
                            isTeamAlly ? 0x182636u
                                       : ((loadLargeIndex_++ % 2 == 0) ? 0x181d25u : 0x1e241fu);
                        const unsigned int titanAccent =
                            isTeamAlly ? 0x44beffu
                                       : ((loadLargeIndex_ % 2 == 1) ? 0xe85a2au : 0xe08a24u);
                        robot->rig.setColors(titanBody, titanAccent);
                    } else if (robotClass == RobotClass::ScoutSR1) {
                        robot->rig.setColors(isTeamAlly ? 0x1a2a3cu : 0x1b222cu,
                                             isTeamAlly ? 0x58d4ffu : 0xf0a830u);
                    } else {
                        robot->rig.setColors(
                            kAiBodyPalette[static_cast<size_t>(i) % 8u],
                            isTeamAlly ? 0x3cb6ffu : 0xd88a3a);
                    }
                    robot->rig.setVisorColor(robot->teamId == kPlayerTeam ? kAllyVisorColor
                                                                          : kEnemyVisorColor);
                    equipAiShoulderMissiles(*robot);
                    applyNewGameTieredEquipment(*robot);

                    Vector3 nearest{};
                    float nearestDistance = 1e30f;
                    for (const SpawnPoint& candidate : loadSpawnsScratch_) {
                        if (candidate.team == robot->teamId) continue;
                        const float distance = distanceXz(spawn, candidate.position);
                        if (distance < nearestDistance) {
                            nearestDistance = distance;
                            nearest = candidate.position;
                        }
                    }
                    if (nearestDistance < 1e29f) {
                        const Vector3 direction = toward(spawn, nearest);
                        robot->yaw = std::atan2(direction.x, direction.z);
                        robot->rig.yaw = robot->yaw;
                        robot->rig.pelvisYaw = robot->yaw;
                        robot->setSearchAnchor(nearest);
                    } else {
                        robot->setSearchAnchor(Vector3{});
                    }
                    robot->setWorld(&arena, &tacticalMap);
                    robot->setHighway(&highway);
                    robot->setCollapseSystem(&collapseSystem);
                    if (isFactoryPatrol) {
                        const size_t pIdx = static_cast<size_t>(i) - loadFactoryPatrolStart_;
                        robot->setPatrolWaypoints(weaponsFactory.patrolAssignments()[pIdx].waypoints);
                    }
                    robot->setThinkPhase(static_cast<float>(i) /
                                         static_cast<float>(std::max<size_t>(1, aiRobots.capacity())));
                    aiRobots.push_back(std::move(robot));
                    aiTargets.push_back(aiRobots.back().get());
                    ++loadCursor_;
                    if ((loadCursor_ & 3u) == 0u && !withinBudget()) return false;
                }
                loadSpawnsScratch_.clear();
                loadSpawnsScratch_.shrink_to_fit();
                loadStage_ = 9;
                if (!withinBudget()) return false;
            } else if (loadStage_ == 9) {
                for (AIRobot* robot : aiTargets) {
                    robot->onFire([this, robot](const LaserShot& shot) {
                        handleAiShot(*robot, shot);
                    });
                    robot->onFireRocket([this, robot](const Vector3& origin, const Vector3& dir) {
                        handleAiRocket(*robot, origin, dir);
                    });
                    robot->onFireArtillery([this, robot](const Vector3& origin, const Vector3& vel) {
                        handleAiArtillery(*robot, origin, vel);
                    });
                    robot->onFireShoulderTurret([this, robot](const LaserShot& shot) {
                        handleAiTurretShot(*robot, shot);
                    });
                    robot->onFireMissile([this, robot](const AIRobot::MissileLaunchEvent& ev) {
                        handleAiMissile(*robot, ev);
                    });
                    robot->onFootstep([this, robot](const Vector3& footPos) {
                        handleFootstep(footPos, robot->build().robotClass, /*isPlayer=*/false);
                    });
                }

                // Stable robot refs for collapse interaction (falling-damage + stepping).
                collapseRobots.push_back(CollapseSystem::RobotTarget{
                    &player, &player.position, player.rig.build().topHeight,
                    player.rig.build().radius, false, false});
                for (const auto& robot : aiRobots) {
                    const bool isTitan = robot->build().robotClass == RobotClass::Titan;
                    const bool juggernaut =
                        robot->build().robotClass == RobotClass::Large || isTitan;
                    collapseRobots.push_back(CollapseSystem::RobotTarget{
                        robot.get(), &robot->position, robot->build().topHeight,
                        robot->build().radius, juggernaut, isTitan});
                }

                // Search areas: each AI wanders around its own spawn; team matches
                // share one area per team (centered on the team's spawn row).
                for (size_t i = 0; i < aiRobots.size(); ++i) {
                    aiRobots[i]->setSearchCenter(aiSpawns[static_cast<size_t>(i)]);
                }
                if (config.isTeamMode()) {
                    const int teamIds[2] = {kPlayerTeam, kEnemyTeam};
                    for (int t = 0; t < 2; ++t) {
                        Vector3 center{};
                        int count = 0;
                        for (size_t i = 0; i < aiRobots.size(); ++i) {
                            if (aiRobots[i]->teamId == teamIds[t]) {
                                center = Vector3Add(center, aiSpawns[static_cast<size_t>(i)]);
                                ++count;
                            }
                        }
                        if (count == 0) continue;
                        teamSearchCenters_[t] =
                            Vector3Scale(center, 1.0f / static_cast<float>(count));
                        for (auto& robot : aiRobots) {
                            if (robot->teamId == teamIds[t]) {
                                robot->setSearchCenter(teamSearchCenters_[t]);
                            }
                        }
                    }
                    // Team Skirmish allied AI robots start by following the player in formation!
                    syncSkirmishAllies();
                } else if (config.isSurvival()) {
                    for (auto& robot : aiRobots) {
                        if (robot->build().robotClass == RobotClass::Titan) {
                            // Roam the middle of the East Cratered Wasteland.
                            robot->setSearchCenter(cityLayout.survivalTitanSpawn);
                            robot->setSearchRadius(240.0f);
                        } else if (robot->build().robotClass == RobotClass::Large) {
                            // Patrol around each Large robot's North Base flank sector.
                            robot->setSearchCenter(robot->position);
                            robot->setSearchRadius(260.0f);
                        } else {
                            robot->setSearchRadius(kSurvivalSearchRadius);
                        }
                    }
                } else if (config.isDuel()) {
                    for (auto& robot : aiRobots) {
                        if (robot->build().robotClass == RobotClass::Large) {
                            robot->setSearchCenter(Vector3{0.0f, 0.0f, 0.0f});
                            robot->setSearchRadius(220.0f);
                        }
                    }
                }

                // Minimap world: actual building footprints + the highway deck strip.
                {
                    std::vector<MinimapRect> rects;
                    rects.reserve(buildings.size() + 1);
                    for (const Building& building : buildings) {
                        const float hx = std::max(5.5f, (building.boundsMax.x - building.boundsMin.x) * 0.5f);
                        const float hz = std::max(5.5f, (building.boundsMax.z - building.boundsMin.z) * 0.5f);
                        rects.push_back(MinimapRect{
                            Vector2{building.origin.x, building.origin.z}, Vector2{hx, hz}});
                    }
                    rects.push_back(MinimapRect{
                        Vector2{highway.building.origin.x, highway.building.origin.z},
                        Vector2{6.0f, 110.0f}});
                    hud.setMinimapWorld(rects);
                }

                const float camFwdX = std::sin(player.yaw);
                const float camFwdZ = std::cos(player.yaw);
                camera.position = Vector3{player.position.x - camFwdX * 8.0f,
                                          player.position.y + player.rig.build().eyeHeight,
                                          player.position.z - camFwdZ * 8.0f};
                camera.target = Vector3{player.position.x + camFwdX * 10.0f,
                                        player.position.y + player.rig.build().eyeHeight,
                                        player.position.z + camFwdZ * 10.0f};
                camera.up = Vector3{0.0f, 1.0f, 0.0f};
                camera.fovy = kCameraFov;
                camera.projection = CAMERA_PERSPECTIVE;
                cameraController.yaw = player.yaw;

                for (const Building& building : buildings) {
                    for (const auto& piece : building.pieces) {
                        if (piece && piece->type == PieceType::LightFixture) {
                            lightFixtures_.push_back(piece.get());
                            const int cx = static_cast<int>(
                                std::floor(piece->center.x / kFixtureCellSize));
                            const int cz = static_cast<int>(
                                std::floor(piece->center.z / kFixtureCellSize));
                            fixtureCells_[fixtureCellKey(cx, cz)].push_back(piece.get());
                        }
                    }
                }
                basementLightIds_.assign(cityLayout.basement.lights.size(), -1);
                repairBays.configure(cityLayout.repairBays, &lighting);
                allyFactory.configure(cityLayout.basement, &lighting);
                basementJournal.configure(cityLayout.basement);
                basementStorage.configure(cityLayout.basement);
                worldMap.configure(cityLayout, buildings);
                worldMap.setMilitaryBase(&militaryBase);
                worldMap.setSouthMilitaryBase(&southMilitaryBase);
                worldMap.setWeaponsFactory(&weaponsFactory);
                worldMap.revealAround(player.position);

                for (size_t i = 0; i < buildings.size(); ++i) {
                    const int bcx = static_cast<int>(std::floor(buildings[i].origin.x / kBuildingCellSize));
                    const int bcz = static_cast<int>(std::floor(buildings[i].origin.z / kBuildingCellSize));
                    buildingCells_[buildingCellKey(bcx, bcz)].push_back(i);
                }
                visibleNearScratch_.reserve(96);
                visibleFarOrbsScratch_.reserve(128);

                damageSystem.addDeathListener([this](Damageable& entity) { onRobotDeath(entity); });
                // Pre-bake the static ground/road/pathway/basement VAO tiles
                // during loading so the first gameplay frame has zero bake hitch.
                arena.prewarmDrawCaches(&lighting);
                loadStage_ = kLoadStageDone;
                return true;
            }
        }
        return loadStage_ >= kLoadStageDone;
    }

    Game(MatchConfig matchConfig, CityLayout prebuiltLayout, bool deferredLoad)
        : config(matchConfig.normalized()),
          cityLayout(std::move(prebuiltLayout)),
          arena(cityLayout.arenaSize, cityLayout.northExtension,
                cityLayout.southExtension, cityLayout.eastExtension) {
        if (!deferredLoad) {
            while (!stepDeferredLoad(1.0e6)) {}
        }
    }

    explicit Game(MatchConfig matchConfig)
        : Game(matchConfig, makeLayoutForConfig(matchConfig.normalized()),
               /*deferredLoad=*/false) {}

    /**
     * Radius activation for building fixtures: every alive fixture within
     * LightingSystem::kStaticLightRadius of the player gets a managed point
     * light with the piece's own flicker seed — no nearest-N budget. Lights
     * stay active to radius * hysteresis so boundary fixtures do not pop;
     * the nearest fill first only when the shared pool overflows.
     */
    void refreshFixtureLights(const Vector3& cameraPos) {
        // Tiny 8.5u building wall sconces only visibly light nearby walls;
        // capping their dynamic point lights at 90u (while their emissive
        // glow orbs remain visible to 1200u) keeps GPU light tiles lean.
        constexpr float kFixturePointRadius = 90.0f;
        const float radiusSq = kFixturePointRadius * kFixturePointRadius;
        const float hysteresis = kFixturePointRadius * LightingSystem::kLightHysteresis;
        const float hysteresisSq = hysteresis * hysteresis;

        // Deactivate fixtures beyond the hysteresis radius (or destroyed with
        // their wall).
        for (auto it = fixtureLightOf_.begin(); it != fixtureLightOf_.end();) {
            const BuildingPiece* fixture = it->first;
            const float dx = fixture->center.x - cameraPos.x;
            const float dz = fixture->center.z - cameraPos.z;
            if (fixture->health <= 0.0f || dx * dx + dz * dz > hysteresisSq) {
                lighting.unregisterPointLight(it->second);
                it = fixtureLightOf_.erase(it);
            } else {
                ++it;
            }
        }

        // Activate in-radius fixtures from nearby spatial cells only, nearest first.
        fixtureCandidatesScratch_.clear();
        const int minCx = static_cast<int>(
            std::floor((cameraPos.x - kFixturePointRadius) / kFixtureCellSize));
        const int maxCx = static_cast<int>(
            std::floor((cameraPos.x + kFixturePointRadius) / kFixtureCellSize));
        const int minCz = static_cast<int>(
            std::floor((cameraPos.z - kFixturePointRadius) / kFixtureCellSize));
        const int maxCz = static_cast<int>(
            std::floor((cameraPos.z + kFixturePointRadius) / kFixtureCellSize));
        for (int cz = minCz; cz <= maxCz; ++cz) {
            for (int cx = minCx; cx <= maxCx; ++cx) {
                const auto cellIt = fixtureCells_.find(fixtureCellKey(cx, cz));
                if (cellIt == fixtureCells_.end()) continue;
                for (const BuildingPiece* fixture : cellIt->second) {
                    if (fixture->health <= 0.0f) continue;
                    if (fixtureLightOf_.count(fixture) != 0) continue;
                    const float dx = fixture->center.x - cameraPos.x;
                    const float dz = fixture->center.z - cameraPos.z;
                    const float dSq = dx * dx + dz * dz;
                    if (dSq > radiusSq) continue;
                    fixtureCandidatesScratch_.push_back(RankedFixtureRef{dSq, fixture});
                }
            }
        }
        std::sort(fixtureCandidatesScratch_.begin(), fixtureCandidatesScratch_.end(),
                  [](const RankedFixtureRef& a, const RankedFixtureRef& b) {
                      return a.distance < b.distance;
                  });
        for (const RankedFixtureRef& candidate : fixtureCandidatesScratch_) {
            if (lighting.managedLightCount() >= lighting.managedLightBudget()) break;
            const int id = lighting.registerPointLight(
                candidate.fixture->center, Vector3{1.0f, 0.85f, 0.54f}, 1.15f, 8.5f,
                candidate.fixture->flickers, candidate.fixture->flickerSeed,
                /*managed=*/true);
            if (id >= 0) fixtureLightOf_.emplace(candidate.fixture, id);
        }

        // Central underground basement overhead strip lights & ramp beacons:
        // only activate sealed underground interior lights when underground or
        // right beside the open ramp trench so surface frames don't waste GPU
        // light tiles on subterranean lamps.
        if (cityLayout.basement.enabled) {
            const float bRadius = 150.0f;
            const float bRadiusSq = bRadius * bRadius;
            const float bHystSq = (bRadius * LightingSystem::kLightHysteresis) *
                                  (bRadius * LightingSystem::kLightHysteresis);
            const bool underground = cameraPos.y < 1.5f;
            const bool nearRamp = cameraPos.z <= -40.0f && cameraPos.z >= -146.0f &&
                                  std::fabs(cameraPos.x - cityLayout.basement.rampX) <= 32.0f;
            for (size_t i = 0; i < cityLayout.basement.lights.size(); ++i) {
                const Vector3& lp = cityLayout.basement.lights[i];
                const bool isEntrance = lp.y > 0.0f;
                const bool isRampLight = !isEntrance && lp.y < cityLayout.basement.ceilingY - 0.8f;
                const float dx = lp.x - cameraPos.x;
                const float dz = lp.z - cameraPos.z;
                const float dSq = dx * dx + dz * dz;
                const bool allowActive =
                    isEntrance ? (dSq <= bRadiusSq)
                               : (underground || (nearRamp && isRampLight));
                int& id = basementLightIds_[i];
                if (id >= 0) {
                    const bool keepActive =
                        isEntrance ? (dSq <= bHystSq)
                                   : (underground || (nearRamp && isRampLight));
                    if (!keepActive) {
                        lighting.unregisterPointLight(id);
                        id = -1;
                    }
                } else if (allowActive) {
                    const Vector3 tint = isEntrance ? Vector3{1.0f, 0.62f, 0.22f}
                                                    : Vector3{1.0f, 0.88f, 0.66f};
                    const float intensity = isEntrance ? 2.6f : 3.8f;
                    const float radius = isEntrance ? 18.0f : 36.0f;
                    id = lighting.registerPointLight(
                        lp, tint, intensity, radius, /*flickers=*/false, 0,
                        /*managed=*/true, /*lifetime=*/0.0f, /*reserved=*/underground);
                }
            }
        }
    }

    /** True while the player's headlight spotlight is registered. */
    [[nodiscard]] bool headlightActive() const { return playerHeadlightId_ >= 0; }

    /**
     * Headlight activation: the player's own spotlight (and the first-person
     * viewmodel arm light) are reserved and follow the look direction every
     * frame; allies are always lit; every hostile within
     * LightingSystem::kRobotLightRadius activates on the throttled refresh —
     * no nearest-N budget.
     */
    /** Aim direction of an AI's headlight cone (yaw + arm-aim pitch). */
    [[nodiscard]] Vector3 aiLookDirection(const AIRobot& robot) const {
        const float pitch = robot.rig.armAimPitch;
        const float horizontal = std::cos(pitch);
        return Vector3Normalize(Vector3{std::sin(robot.yaw) * horizontal,
                                        std::sin(pitch),
                                        std::cos(robot.yaw) * horizontal});
    }

    /**
     * Torch beam direction: applies a gentle downward pitch bias when looking
     * near level so a headlight mounted at mech height (~6.2u) sweeps across
     * the road and casts an elongated elliptical patch of light like a torch.
     */
    [[nodiscard]] static Vector3 torchBeamDirection(const Vector3& lookDir) {
        const float horiz = std::sqrt(lookDir.x * lookDir.x + lookDir.z * lookDir.z);
        if (horiz < 1e-4f) return lookDir;
        const float pitch = std::atan2(lookDir.y, horiz);
        // Full downward bias near horizon, tapering smoothly to zero when
        // looking steeply up or down so manual elevation still feels exact.
        const float levelWeight = std::max(0.0f, 1.0f - std::fabs(pitch) / 0.55f);
        const float biasedPitch = std::clamp(pitch + kHeadlightGroundPitchBias * levelWeight,
                                             -1.45f, 1.45f);
        const float cosB = std::cos(biasedPitch);
        return Vector3Normalize(Vector3{(lookDir.x / horiz) * cosB,
                                        std::sin(biasedPitch),
                                        (lookDir.z / horiz) * cosB});
    }

    [[nodiscard]] bool playerLightsEnabled() const { return playerLightsEnabled_; }

    void setPlayerLightsEnabled(bool enabled, bool showToast = false) {
        if (playerLightsEnabled_ == enabled) return;
        playerLightsEnabled_ = enabled;
        player.rig.setVisorColor(playerLightsEnabled_ ? kAllyVisorColor : ColorHex(0x141d28));
        updateHeadlights();
        if (showToast) {
            salvageToast_ = playerLightsEnabled_ ? "ROBOT LIGHTS: ON [F1]"
                                                 : "ROBOT LIGHTS: OFF [F1]";
            salvageToastTimer_ = 2.0f;
        }
    }

    void togglePlayerLights(bool showToast = true) {
        setPlayerLightsEnabled(!playerLightsEnabled_, showToast);
    }

    void updateHeadlights() {
        const Vector3 lampColor{1.0f, 0.78f, 0.46f};  // lightpost amber
        const Vector3 aiRed{1.0f, 0.23f, 0.18f};

        // --- Player -------------------------------------------------------
        if (playerAlive() && playerLightsEnabled_) {
            const Vector3 aim = cameraController.aimDirection;
            const Vector3 lookDir = Vector3LengthSqr(aim) > 1e-6f
                                        ? Vector3Normalize(aim)
                                        : Vector3{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
            const Vector3 dir = torchBeamDirection(lookDir);
            const Vector3 pos = Vector3Add(player.rig.headCenterWorld(),
                                           Vector3Scale(lookDir, kHeadlightOffset));
            if (playerHeadlightId_ < 0) {
                playerHeadlightId_ = lighting.registerSpotLight(
                    pos, dir, lampColor, kHeadlightIntensity, kHeadlightRadius,
                    kHeadlightCosInner, kHeadlightCosOuter, /*managed=*/true,
                    /*reserved=*/true);
            } else if (!lighting.moveSpotLight(playerHeadlightId_, pos, dir)) {
                playerHeadlightId_ = -1;
            }

            // In first person the drawn viewmodel arms replace the world rig,
            // so keep a second cone alive to light them (they sit far outside
            // the long-throw cone). The cone anchors at the camera eye so the
            // raised aim-pose arms stay inside it — see the constant block
            // above for why ahead-of-eye placement rendered them black.
            if (cameraController.firstPerson) {
                const Vector3 fpPos = camera.position;
                if (playerFpArmLightId_ < 0) {
                    // Reserved: this light may evict even other managed
                    // lights, so the viewmodel can never lose its
                    // illumination.
                    playerFpArmLightId_ = lighting.registerSpotLight(
                        fpPos, lookDir, lampColor, kFpArmLightIntensity, kFpArmLightRadius,
                        kFpArmLightCosInner, kFpArmLightCosOuter, /*managed=*/true,
                        /*reserved=*/true, /*castsShadow=*/false);
                    if (playerFpArmLightId_ < 0) {
                        TraceLog(LOG_WARNING,
                                 "HEADLIGHTS: first-person arm light failed to register");
                    }
                } else if (!lighting.moveSpotLight(playerFpArmLightId_, fpPos, lookDir)) {
                    playerFpArmLightId_ = -1;
                }

                // Omni companion on the aim line 0.5u ahead of the eye: the
                // sentinel cosOuter skips the spot-cone test entirely, so the
                // arms are lit from their real positions even if the cone
                // path misbehaves on a driver.
                const Vector3 omniPos = Vector3Add(fpPos, Vector3Scale(lookDir, 0.5f));
                if (playerFpArmOmniId_ < 0) {
                    playerFpArmOmniId_ = lighting.registerPointLight(
                        omniPos, lampColor, kFpArmOmniIntensity, kFpArmOmniRadius,
                        /*flickers=*/false, /*flickerSeed=*/0, /*managed=*/true,
                        /*lifetime=*/0.0f, /*reserved=*/true);
                    if (playerFpArmOmniId_ < 0) {
                        TraceLog(LOG_WARNING,
                                 "HEADLIGHTS: first-person omni light failed to register");
                    }
                } else if (!lighting.moveSpotLight(playerFpArmOmniId_, omniPos, lookDir)) {
                    playerFpArmOmniId_ = -1;
                }
            } else {
                if (playerFpArmLightId_ >= 0) {
                    lighting.unregisterPointLight(playerFpArmLightId_);
                    playerFpArmLightId_ = -1;
                }
                if (playerFpArmOmniId_ >= 0) {
                    lighting.unregisterPointLight(playerFpArmOmniId_);
                    playerFpArmOmniId_ = -1;
                }
            }
        } else {
            if (playerHeadlightId_ >= 0) {
                lighting.unregisterPointLight(playerHeadlightId_);
                playerHeadlightId_ = -1;
            }
            if (playerFpArmLightId_ >= 0) {
                lighting.unregisterPointLight(playerFpArmLightId_);
                playerFpArmLightId_ = -1;
            }
            if (playerFpArmOmniId_ >= 0) {
                lighting.unregisterPointLight(playerFpArmOmniId_);
                playerFpArmOmniId_ = -1;
            }
        }

        // --- Allied AI: always-lit team lights, updated every frame --------
        for (const auto& robot : aiRobots) {
            AIRobot* ally = robot.get();
            if (ally->teamId != kPlayerTeam) continue;
            auto light = allyHeadlightIds_.find(ally);
            if (!damageSystem.isAlive(*ally)) {
                if (light != allyHeadlightIds_.end()) {
                    lighting.unregisterPointLight(light->second);
                    allyHeadlightIds_.erase(light);
                }
                continue;
            }

            const Vector3 lookDir = aiLookDirection(*ally);
            const Vector3 dir = torchBeamDirection(lookDir);
            const Vector3 pos = Vector3Add(ally->rig.headCenterWorld(),
                                           Vector3Scale(lookDir, kHeadlightOffset));
            if (light == allyHeadlightIds_.end()) {
                const int id = lighting.registerSpotLight(
                    pos, dir, kAllyHeadlightColor, kHeadlightIntensity, kHeadlightRadius,
                    kHeadlightCosInner, kHeadlightCosOuter, /*managed=*/true,
                    /*reserved=*/true);
                if (id >= 0) allyHeadlightIds_.emplace(ally, id);
            } else if (!lighting.moveSpotLight(light->second, pos, dir)) {
                allyHeadlightIds_.erase(light);
            }
        }

        // --- Player detail-glow lights (legs / back / chest / arms) --------
        // Only register in Third-Person mode: in First-Person mode these 5
        // body lights sit behind/around the camera and were flooding every
        // screen tile while the dedicated FP arm lights already illuminate
        // the viewmodel arms.
        if (playerAlive() && playerLightsEnabled_ && !cameraController.firstPerson) {
            const Color glowColor = kAllyVisorColor;
            const Vector3 tint{glowColor.r / 255.0f * 0.55f,
                               glowColor.g / 255.0f * 0.55f,
                               glowColor.b / 255.0f * 0.55f};
            struct GlowLight {
                Vector3 position;
                int* id;
            };
            const Vector3 legPos = player.rig.legGlowLightWorld();
            const Vector3 backPos = Vector3Add(player.rig.backGlowWorld(),
                                               Vector3Scale(player.rig.backGlowNormal(), -0.15f));
            const Vector3 chestPos = Vector3Add(
                player.rig.chestGlowWorld(false),
                Vector3Scale(player.rig.chestGlowNormal(), 0.18f));
            const Vector3 armLeftPos = Vector3Add(
                player.rig.armGlowWorld(true, true),
                Vector3Scale(player.rig.armGlowNormal(true), 0.12f));
            const Vector3 armRightPos = Vector3Add(
                player.rig.armGlowWorld(false, true),
                Vector3Scale(player.rig.armGlowNormal(false), 0.12f));
            GlowLight glowLights[5] = {
                {legPos, &playerGlowLightIds_[0]},
                {backPos, &playerGlowLightIds_[1]},
                {chestPos, &playerGlowLightIds_[2]},
                {armLeftPos, &playerGlowLightIds_[3]},
                {armRightPos, &playerGlowLightIds_[4]},
            };
            for (GlowLight& entry : glowLights) {
                if (*entry.id < 0) {
                    *entry.id = lighting.registerPointLight(
                        entry.position, tint, kGlowLightIntensity, kGlowLightRadius,
                        /*flickers=*/false, /*flickerSeed=*/0, /*managed=*/true,
                        /*lifetime=*/0.0f, /*reserved=*/true);
                    if (*entry.id < 0) {
                        TraceLog(LOG_WARNING,
                                 "HEADLIGHTS: player glow light failed to register");
                    }
                } else if (!lighting.moveSpotLight(*entry.id, entry.position,
                                                   Vector3{0.0f, 0.0f, 1.0f})) {
                    *entry.id = -1;
                }
            }
        } else {
            for (int& id : playerGlowLightIds_) {
                if (id >= 0) {
                    lighting.unregisterPointLight(id);
                    id = -1;
                }
            }
        }

        // --- Hostile AI: move active spotlights EVERY frame so beams track
        //     walking and turning robots seamlessly -------------------------
        for (auto it = aiHeadlightIds_.begin(); it != aiHeadlightIds_.end();) {
            AIRobot* enemy = it->first;
            if (!damageSystem.isAlive(*enemy)) {
                lighting.unregisterPointLight(it->second);
                it = aiHeadlightIds_.erase(it);
                continue;
            }
            const Vector3 lookDir = aiLookDirection(*enemy);
            const Vector3 dir = torchBeamDirection(lookDir);
            const Vector3 pos = Vector3Add(enemy->rig.headCenterWorld(),
                                           Vector3Scale(lookDir, kHeadlightOffset));
            if (!lighting.moveSpotLight(it->second, pos, dir)) {
                it = aiHeadlightIds_.erase(it);
            } else {
                ++it;
            }
        }

        // --- Hostile AI radius activation: cap to the closest 8 active enemy
        //     spotlights within 180u so massive 20+ robot brawls never flood
        //     screen light tiles to 20 spotlights/pixel. ---
        headlightRefreshTimer_ -= lastFrameDt_;
        if (headlightRefreshTimer_ > 0.0f) return;
        headlightRefreshTimer_ = kAiHeadlightRefresh;

        constexpr int kMaxEnemySpotlights = 8;
        constexpr float kEnemySpotRadius = 180.0f;
        const float hysteresis = kEnemySpotRadius * LightingSystem::kLightHysteresis;

        struct Ranked {
            float distance;
            AIRobot* robot;
        };
        std::vector<Ranked> inRange;
        inRange.reserve(aiRobots.size());
        for (const auto& robot : aiRobots) {
            if (robot->teamId == kPlayerTeam) continue;
            if (!damageSystem.isAlive(*robot)) continue;
            const float d = distanceXz(robot->position, camera.position);
            const bool alreadyLit = aiHeadlightIds_.count(robot.get()) != 0;
            if (d <= (alreadyLit ? hysteresis : kEnemySpotRadius)) {
                inRange.push_back(Ranked{d, robot.get()});
            }
        }
        std::sort(inRange.begin(), inRange.end(),
                  [](const Ranked& a, const Ranked& b) { return a.distance < b.distance; });
        if (static_cast<int>(inRange.size()) > kMaxEnemySpotlights) {
            inRange.resize(kMaxEnemySpotlights);
        }

        // Unregister any active enemy spotlight that fell outside the top-8 closest.
        for (auto it = aiHeadlightIds_.begin(); it != aiHeadlightIds_.end();) {
            bool keep = false;
            if (damageSystem.isAlive(*it->first)) {
                for (const Ranked& r : inRange) {
                    if (r.robot == it->first) {
                        keep = true;
                        break;
                    }
                }
            }
            if (!keep) {
                lighting.unregisterPointLight(it->second);
                it = aiHeadlightIds_.erase(it);
            } else {
                ++it;
            }
        }

        for (const Ranked& candidate : inRange) {
            if (aiHeadlightIds_.count(candidate.robot) != 0) continue;
            const Vector3 lookDir = aiLookDirection(*candidate.robot);
            const Vector3 dir = torchBeamDirection(lookDir);
            const Vector3 pos = Vector3Add(candidate.robot->rig.headCenterWorld(),
                                           Vector3Scale(lookDir, kHeadlightOffset));
            const int id = lighting.registerSpotLight(
                pos, dir, aiRed, kHeadlightIntensity, kHeadlightRadius,
                kHeadlightCosInner, kHeadlightCosOuter, /*managed=*/true,
                /*reserved=*/true);
            if (id >= 0) aiHeadlightIds_.emplace(candidate.robot, id);
        }
    }

    /**
     * Emissive visor bar + anti-flicker distant glow sprite on every robot's
     * helmet face. Scales up with distance so distant visors never drop below
     * rasterization coverage, and offsets cleanly proud of RigLod::Box stand-in
     * cubes so red visors stay steadily visible at any range or camera motion.
     */
    void drawVisorGlows() const {
        const float time = lighting.time();
        const float breathe = 0.85f + 0.15f * std::sin(time * 2.2f);
        const float visorRangeSq = kVisorGlowRange * kVisorGlowRange;

        const auto glow = [&](const RobotRig& rig, float yaw, const Color& color,
                              bool friendly) {
            Vector3 visor = rig.headFaceWorld();
            const float dist = Vector3Distance(camera.position, visor);
            const Vector3 fwd{std::sin(yaw), 0.0f, std::cos(yaw)};

            // At Box LOD (>= kRigLodFarDistance) the stand-in cube extends out
            // to `build().radius` ahead of the robot center, which would bury
            // the standard headFaceWorld() inside the box. Push the visor
            // cleanly proud of the stand-in face + depth-bias slightly by
            // distance to eliminate any distant z-fighting.
            if (dist >= kRigLodFarDistance) {
                const Vector3 headCenter = rig.headCenterWorld();
                visor = Vector3Add(headCenter, Vector3Scale(fwd, rig.build().radius + 0.18f));
            } else {
                const float depthBias = std::min(0.12f, dist * 0.0005f);
                visor = Vector3Add(visor, Vector3Scale(fwd, depthBias));
            }

            const float w = std::max(rig.build().headWidth * 0.69f,
                                     dist * kVisorMinPixelWidth);
            const float h = std::max(rig.build().headHeight * 0.18f,
                                     dist * kVisorMinPixelHeight);
            const float d = std::max(0.06f, dist * 0.0014f);
            lighting.drawCube(visor, Vector3{w, h, d}, color, yaw,
                              /*emissive=*/true, 1.45f * breathe);

            // Beyond 25u queue a camera-facing additive visor glow orb (shares
            // the single consolidated orb pass at endWorldPass()).
            if (dist > 25.0f) {
                const Vector3 toCam = Vector3Normalize(Vector3Subtract(camera.position, visor));
                const Vector3 orbPos = Vector3Add(visor, Vector3Scale(toCam, 0.25f));
                lighting.queueVisorGlowOrb(
                    orbPos, std::max(w * 0.72f, dist * 0.0048f),
                    std::max(h * 0.95f, dist * 0.0028f), friendly);
            }
        };
        // Detail glows: team-colored emissive strips on the legs (thigh
        // fronts), back (backpack bar), chest (pair flanking the plate) and
        // the outer sides of all four arm segments.
        const auto detailGlows = [&](const RobotRig& rig, float yaw, float pelvisYaw,
                                     const Color& color) {
            const float level = 0.9f * breathe;
            const float s = std::clamp(rig.build().torsoWidth / 2.2f, 1.0f, 2.2f);
            for (const bool left : {true, false}) {
                lighting.drawCube(rig.thighGlowWorld(left),
                                  Vector3{0.09f * s, 0.30f * s, 0.05f * s}, color, pelvisYaw,
                                  /*emissive=*/true, level);
                lighting.drawCube(rig.chestGlowWorld(left),
                                  Vector3{0.07f * s, 0.07f * s, 0.05f * s},
                                  color, yaw, true, level);
                lighting.drawCube(rig.armGlowWorld(left, true),
                                  Vector3{0.06f * s, 0.26f * s, 0.13f * s}, color, yaw, true, level);
                lighting.drawCube(rig.armGlowWorld(left, false),
                                  Vector3{0.06f * s, 0.22f * s, 0.11f * s}, color, yaw, true, level);
            }
            lighting.drawCube(rig.backGlowWorld(),
                              Vector3{rig.build().torsoWidth * 0.38f, 0.09f * s, 0.04f * s},
                              color, yaw, true, level);
        };
        if (!cameraController.firstPerson && playerAlive() && playerLightsEnabled_) {
            glow(player.rig, player.yaw, kAllyVisorColor, true);
        }
        if (playerAlive() && playerLightsEnabled_) {
            detailGlows(player.rig, player.yaw, player.rig.pelvisYaw, kAllyVisorColor);
        }
        // Only emit the 9 extra per-limb detail glow strips on near Full-LOD
        // robots (< 60u) so distant crowds emit 1 visor cube instead of 10.
        const float detailRangeSq = kRigLodMidDistance * kRigLodMidDistance;
        for (const auto& robot : aiRobots) {
            if (!damageSystem.isAlive(*robot)) continue;
            const float distSq = Vector3DistanceSqr(camera.position, robot->position);
            if (distSq > visorRangeSq) continue;
            const bool friendly = robot->teamId == kPlayerTeam;
            const Color color = friendly ? kAllyVisorColor : kEnemyVisorColor;
            glow(robot->rig, robot->yaw, color, friendly);
            if (distSq < detailRangeSq) {
                detailGlows(robot->rig, robot->yaw, robot->rig.pelvisYaw, color);
            }
        }
    }

    /**
     * Raycast along a robot headlight beam against solid world geometry
     * (buildings, facilities, basement walls/doors, arena bounds, ground)
     * so volumetric headlight cones stop cleanly at walls instead of poking
     * through buildings.
     */
    float raycastConeLength(const Vector3& origin, const Vector3& dir,
                            float maxDist) const {
        float bestT = maxDist;
        const Ray ray{origin, dir};
        for (const BoundingBox& box : arena.obstacles()) {
            const float t = geom::rayAabb(origin, dir, box, bestT);
            if (t >= 0.0f && t < bestT) bestT = t;
        }
        {
            float basementT = 0.0f;
            if (arena.rayHitBasement(ray, bestT, basementT) && basementT < bestT) {
                bestT = basementT;
            }
        }
        for (BuildingPiece* piece : arena.rayCandidates(origin, dir, bestT)) {
            if (piece == nullptr || piece->health <= 0.0f) continue;
            const float t = piece->rayHit(ray, bestT, nullptr);
            if (t >= 0.0f && t < bestT) bestT = t;
        }
        if (origin.y > 0.05f && dir.y < -0.005f) {
            const float groundT = -origin.y / dir.y;
            if (groundT >= 0.0f && groundT < bestT) {
                const Vector3 hitPt = Vector3Add(origin, Vector3Scale(dir, groundT));
                if (!arena.inBasementRampOpening(hitPt.x, hitPt.z, 0.5f)) {
                    bestT = groundT;
                }
            }
        }
        return std::clamp(bestT, 0.25f, maxDist);
    }

    /**
     * Subtle translucent additive volumetric beam cones on robot torches so
     * sweeping AI searchlights are legible across streets without stacking
     * 20+ full-screen additive cones in massive crowds, clipped cleanly by
     * world raycasts so cones never poke through buildings or walls.
     */
    void drawVolumetricHeadlightCones(const geom::Frustum& frustum) const {
        const float outerTan =
            std::sqrt(std::max(0.0f, 1.0f - kHeadlightCosOuter * kHeadlightCosOuter)) /
            kHeadlightCosOuter;

        BeginBlendMode(BLEND_ADDITIVE);
        rlDisableDepthMask();

        const auto emitCone = [&](const Vector3& headPos, const Vector3& lookDir,
                                  Color color) {
            const Vector3 dir = torchBeamDirection(lookDir);
            const Vector3 origin = Vector3Add(headPos, Vector3Scale(lookDir, kHeadlightOffset));
            const float dist = Vector3Distance(camera.position, origin);
            if (dist > 205.0f) {
                return;
            }
            const float maxBoundR = kVolumetricConeLength * 0.62f;
            const Vector3 roughMid =
                Vector3Add(origin, Vector3Scale(dir, kVolumetricConeLength * 0.5f));
            if (!frustum.intersectsSphere(roughMid, maxBoundR)) return;

            const float coneLen = raycastConeLength(origin, dir, kVolumetricConeLength);
            if (coneLen <= 0.35f) return;
            const float endRadius = coneLen * outerTan * 0.85f;
            const float fogFade =
                1.0f - std::clamp((dist - LightingSystem::kFogStart) /
                                      (205.0f - LightingSystem::kFogStart),
                                  0.0f, 1.0f) * 0.72f;
            lighting.drawVolumetricCone(origin, dir, coneLen, endRadius,
                                        color, kVolumetricConeOpacity * 1.15f * fogFade);
        };

        if (playerAlive() && playerLightsEnabled_ && !cameraController.firstPerson) {
            const Vector3 aim = cameraController.aimDirection;
            const Vector3 lookDir = Vector3LengthSqr(aim) > 1e-6f
                                        ? Vector3Normalize(aim)
                                        : Vector3{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
            emitCone(player.rig.headCenterWorld(), lookDir, Color{255, 200, 120, 255});
        }
        // Cap volumetric cones to the nearest 8 visible robots (already sorted
        // front-to-back in visibleRobotsScratch_) plus allied headlights.
        constexpr int kMaxEnemyCones = 8;
        int enemyConesDrawn = 0;
        for (const VisibleRobotRef& vr : visibleRobotsScratch_) {
            const AIRobot* robot = vr.robot;
            if (robot == nullptr || !damageSystem.isAlive(*robot)) continue;
            const bool friendly = robot->teamId == kPlayerTeam;
            if (!friendly && enemyConesDrawn >= kMaxEnemyCones) continue;
            if (!friendly) ++enemyConesDrawn;
            const Color color = friendly
                                    ? Color{80, 165, 255, 255}
                                    : Color{255, 65, 50, 255};
            emitCone(robot->rig.headCenterWorld(), aiLookDirection(*robot), color);
        }

        rlEnableDepthMask();
        EndBlendMode();
    }


    void configureSpawns() {
        aiSpawns.clear();

        if (config.isDuel()) {
            playerSpawn = cityLayout.duelPlayerSpawn;
            aiSpawns.push_back(cityLayout.duelOpponentSpawn);
            aiSpawns.push_back(cityLayout.duelOpponentSpawn2);
            aiSpawns.push_back(tacticalMap.snapToWalkable(cityLayout.duelLargeSpawn1)
                                   .value_or(cityLayout.duelLargeSpawn1));
            aiSpawns.push_back(tacticalMap.snapToWalkable(cityLayout.duelLargeSpawn2)
                                   .value_or(cityLayout.duelLargeSpawn2));
            return;
        }

        if (config.isTeamMode()) {
            playerSpawn = tacticalMap.snapToWalkable(cityLayout.teamSouthSpawns.front())
                              .value_or(cityLayout.teamSouthSpawns.front());
            const float startYaw = std::atan2(-playerSpawn.x, -playerSpawn.z);
            for (int i = 0; i < config.alliedAiCount; ++i) {
                const RobotClass cls = toRobotClass(config.aiRobotType(i));
                aiSpawns.push_back(skirmishFormationSlotPos(
                    i, &playerSpawn, &startYaw, formationClearanceForClass(cls)));
            }
            for (int i = 0; i < config.enemyAiCount; ++i) {
                const Vector3 req = cityLayout.teamNorthSpawns[static_cast<size_t>(i)];
                aiSpawns.push_back(tacticalMap.snapToWalkable(req).value_or(req));
            }
            return;
        }

        if (config.isSurvival()) {
            // New Game players spawn directly inside the Basement Side Room's
            // Small Robot Factory (underground at y = -24.0, do NOT snap to surface).
            if (cityLayout.survivalPlayerSpawn.y < -1.0f) {
                playerSpawn = cityLayout.survivalPlayerSpawn;
            } else {
                playerSpawn = tacticalMap.snapToWalkable(cityLayout.survivalPlayerSpawn)
                                  .value_or(cityLayout.survivalPlayerSpawn);
            }
            for (int i = 0; i < config.aiCount(); ++i) {
                const Vector3 requested =
                    cityLayout.survivalAiSpawns[static_cast<size_t>(i)];
                auto spawn = tacticalMap.snapToWalkable(requested);
                for (float inset = 15.0f; !spawn && inset <= 120.0f; inset += 15.0f) {
                    const float scale =
                        std::max(0.5f, (Vector3Length(Vector3{requested.x, 0.0f,
                                                            requested.z}) - inset) /
                                           Vector3Length(Vector3{requested.x, 0.0f,
                                                                 requested.z}));
                    spawn = tacticalMap.snapToWalkable(
                        Vector3{requested.x * scale, 0.0f, requested.z * scale});
                }
                aiSpawns.push_back(spawn.value_or(requested));
            }
            return;
        }

        playerSpawn = tacticalMap.snapToWalkable(cityLayout.ffaSpawns.front())
                          .value_or(cityLayout.ffaSpawns.front());
        for (int i = 0; i < config.ffaAiCount; ++i) {
            const Vector3 req = cityLayout.ffaSpawns[static_cast<size_t>(i + 1)];
            aiSpawns.push_back(tacticalMap.snapToWalkable(req).value_or(req));
        }
    }

    [[nodiscard]] bool playerAlive() const { return damageSystem.isAlive(player); }

    [[nodiscard]] int aiNumber(const AIRobot* robot) const {
        for (size_t i = 0; i < aiRobots.size(); ++i) {
            if (aiRobots[i].get() == robot) return static_cast<int>(i) + 1;
        }
        return 0;
    }

    [[nodiscard]] int aliveAiCount(int teamId) const {
        int alive = 0;
        for (const auto& robot : aiRobots) {
            if (robot->teamId == teamId && damageSystem.isAlive(*robot)) ++alive;
        }
        return alive;
    }

    [[nodiscard]] int totalAliveAi() const {
        int alive = 0;
        for (const auto& robot : aiRobots) {
            if (damageSystem.isAlive(*robot)) ++alive;
        }
        return alive;
    }

    [[nodiscard]] AIRobot* firstLivingAlly() const {
        for (const auto& robot : aiRobots) {
            if (robot->teamId == player.teamId && damageSystem.isAlive(*robot)) {
                return robot.get();
            }
        }
        return nullptr;
    }

    [[nodiscard]] AIRobot* primaryAi() const {
        return aiRobots.empty() ? nullptr : aiRobots.front().get();
    }

    void broadcastGunshot(const Vector3& position, int sourceTeam) {
        // Throttle gunshot audio-alert scans per team (0.20s window unless the
        // shooter moved >24u) so 100/s Titan gatlings and 20-robot brawls don't
        // scan all 45 AI robots 10,000+ times per second.
        const int slot = (sourceTeam >= 0 && sourceTeam < 3) ? sourceTeam : 2;
        const double now = static_cast<double>(lighting.time());
        const float movedSq = Vector3DistanceSqr(position, lastGunshotBroadcastPos_[slot]);
        if (now - lastGunshotBroadcastTime_[slot] < 0.20 && movedSq < 24.0f * 24.0f) {
            return;
        }
        lastGunshotBroadcastTime_[slot] = now;
        lastGunshotBroadcastPos_[slot] = position;
        for (const auto& robot : aiRobots) {
            robot->notifyHostileShot(position, sourceTeam);
        }
    }

    /**
     * Lateral corridor test for the AI friendly-fire guard: true when a living
     * teammate is close enough to the beam that the exact per-muzzle raycast
     * (wouldHitFriendly) must run. Deliberately conservative — a miss here
     * only costs the raycasts, never a blocked volley.
     */
    [[nodiscard]] bool teammateInBeamCorridor(const AIRobot& robot,
                                              const LaserShot& shot) const {
        const Vector3 from =
            Vector3Scale(Vector3Add(shot.muzzleLeft, shot.muzzleRight), 0.5f);
        Vector3 delta = Vector3Subtract(shot.aimPoint, from);
        delta.y = 0.0f;
        const float length = Vector3Length(delta);
        if (length < 1e-3f) return true;  // degenerate: defer to the exact check
        const Vector3 dir = Vector3Scale(delta, 1.0f / length);
        for (const auto& other : aiRobots) {
            if (other.get() == &robot) continue;
            if (other->teamId != robot.teamId) continue;
            if (!damageSystem.isAlive(*other)) continue;
            const Vector3 offset = Vector3Subtract(other->position, from);
            const float along = offset.x * dir.x + offset.z * dir.z;
            if (along <= 0.0f || along >= length) continue;
            const float lateral = std::fabs(offset.x * dir.z - offset.z * dir.x);
            if (lateral > other->build().radius + kBeamCorridorPadding) continue;
            return true;
        }
        return false;
    }

    AiTargetSnapshot playerSnapshot() const {
        AiTargetSnapshot snapshot;
        snapshot.entity = &player;
        snapshot.position = player.position;
        snapshot.yaw = player.yaw;
        snapshot.aimDirection = cameraController.aimDirection;
        snapshot.health = damageSystem.getHealth(player);
        snapshot.maxHealth = player.maxHealth;
        snapshot.shield = damageSystem.getShield(player);
        snapshot.maxShield = player.maxShield;
        snapshot.dead = !damageSystem.isAlive(player);
        snapshot.teamId = player.teamId;
        snapshot.isPlayer = true;
        const RobotBuild& b = player.rig.build();
        snapshot.torsoHeight = b.torsoTopY;
        snapshot.headHeight = b.headY;
        snapshot.legHeight = b.legHeight;
        snapshot.shoulderX = b.shoulderX;
        snapshot.legOffsetX = b.legOffsetX;
        snapshot.hasPartCenters = true;
        for (int p = 0; p < kRobotPartCount; ++p) {
            snapshot.partDestroyed[p] = player.parts[p].destroyed;
            snapshot.partCenters[p] = player.rig.partAimWorld(static_cast<RobotPart>(p));
        }
        return snapshot;
    }

    AiTargetSnapshot robotSnapshot(const AIRobot& robot) const {
        AiTargetSnapshot snapshot;
        snapshot.entity = &robot;
        snapshot.position = robot.position;
        snapshot.yaw = robot.yaw;
        snapshot.aimDirection = Vector3{std::sin(robot.yaw), 0.0f, std::cos(robot.yaw)};
        snapshot.health = damageSystem.getHealth(robot);
        snapshot.maxHealth = robot.maxHealth;
        snapshot.shield = damageSystem.getShield(robot);
        snapshot.maxShield = robot.maxShield;
        snapshot.dead = !damageSystem.isAlive(robot);
        snapshot.teamId = robot.teamId;
        const RobotBuild& b = robot.build();
        snapshot.torsoHeight = b.torsoTopY;
        snapshot.headHeight = b.headY;
        snapshot.legHeight = b.legHeight;
        snapshot.shoulderX = b.shoulderX;
        snapshot.legOffsetX = b.legOffsetX;
        snapshot.hasPartCenters = true;
        for (int p = 0; p < kRobotPartCount; ++p) {
            snapshot.partDestroyed[p] = robot.parts[p].destroyed;
            snapshot.partCenters[p] = robot.rig.partAimWorld(static_cast<RobotPart>(p));
        }
        return snapshot;
    }

    const std::vector<AiTargetSnapshot>& buildTargets() {
        std::vector<AiTargetSnapshot>& targets = targetScratch_;
        targets.clear();
        if (targets.capacity() < aiRobots.size() + 1) targets.reserve(aiRobots.size() + 1);
        targets.push_back(playerSnapshot());
        for (const auto& robot : aiRobots) {
            targets.push_back(robotSnapshot(*robot));
        }
        // Per-target velocity by frame diffing: the AI leads moving targets.
        const float dt = lastFrameDt_;
        lastTargetVelocities_.assign(targets.size(), Vector3{});
        for (size_t i = 0; i < targets.size(); ++i) {
            if (dt > 1e-5f && i < prevTargetPositions_.size()) {
                Vector3 velocity = Vector3Scale(
                    Vector3Subtract(targets[i].position, prevTargetPositions_[i]),
                    1.0f / dt);
                velocity.y = 0.0f;
                targets[i].velocity = velocity;
                lastTargetVelocities_[i] = velocity;
            }
            if (prevTargetPositions_.size() <= i) {
                prevTargetPositions_.push_back(targets[i].position);
            } else {
                prevTargetPositions_[i] = targets[i].position;
            }
        }
        return targets;
    }

    const std::vector<Vector3>& robotPositions() {
        std::vector<Vector3>& positions = robotPositionScratch_;
        positions.clear();
        if (positions.capacity() < aiRobots.size() + 1) positions.reserve(aiRobots.size() + 1);
        positions.push_back(player.position);
        for (const auto& robot : aiRobots) {
            positions.push_back(robot->position);
        }
        return positions;
    }

    void beginSpectating() {
        AIRobot* ally = firstLivingAlly();
        if (ally == nullptr) return;
        spectating_ = true;
        spectatorAi_ = ally;
        cameraController.setSpectatorTarget(ally);
        hud.setSpectator(true, aiNumber(ally));
        if (smokeMode) smokeSpectatorEntered_ = true;
    }

    void refreshSpectator() {
        if (!spectating_) return;
        if (spectatorAi_ != nullptr && damageSystem.isAlive(*spectatorAi_)) return;
        AIRobot* ally = firstLivingAlly();
        if (ally == nullptr) return;
        spectatorAi_ = ally;
        cameraController.setSpectatorTarget(ally);
        hud.setSpectator(true, aiNumber(ally));
    }

    void endMatch(const char* result, bool allowRespawn = false) {
        if (gameOver) return;
        gameOver = true;
        spectating_ = false;
        spectatorAi_ = nullptr;
        hud.setSpectator(false, 0);
        hud.showGameOver(result, allowRespawn);
        input.releasePointerLock();
    }

    /**
     * Respawn the player at the Basement Small Robot Factory after death:
     *   - Deducts 20% of the player's current XP progress toward their next level
     *   - Clears the player's inventory (all carried cargo/scrap/unequipped items lost)
     *   - Restores a fresh full-health chassis at the factory bay facing South
     */
    void respawnPlayer() {
        const Vector3 factoryPos =
            (cityLayout.basement.enabled && cityLayout.basement.hasSmallRobotFactory)
                ? cityLayout.basement.factorySpawnPos
                : playerSpawn;
        const float respawnYaw = (factoryPos.y < -1.0f) ? PI : 0.0f;

        const int lostExp = experience.applyDeathPenalty(0.20f);
        inventory.clear();
        inventory.setOpen(false);
        mechLoadout.setOpen(false);
        worldMap.setOpen(false);
        repairBays.closeModal();
        allyFactory.closeTerminal();
        allyFactory.closeAllyMenu();
        basementJournal.closeJournal();
        basementStorage.closeModal();

        // Restore complete stock chassis/internal parts at the Small Robot Factory
        // while preserving any upgraded Dash Unit & equipped weapons.
        auto respawnParts = mechLoadout.captureChassisAndInternalParts();
        respawnParts[0] = ItemId::PartHead;
        respawnParts[1] = ItemId::PartTorso;
        respawnParts[2] = ItemId::PartArm;
        respawnParts[3] = ItemId::PartArm;
        respawnParts[4] = ItemId::PartLeg;
        respawnParts[5] = ItemId::PartLeg;
        respawnParts[6] = ItemId::PartReactor;
        respawnParts[7] = ItemId::PartJumpJets;
        if (!MechLoadout::isDashPartItem(respawnParts[8])) {
            respawnParts[8] = (player.rig.build().robotClass == RobotClass::ScoutSR1)
                                  ? ItemId::PartDashSR1
                                  : ItemId::PartDashSR2;
        }
        mechLoadout.restoreChassisAndInternalParts(respawnParts);
        player.respawnAt(factoryPos, respawnYaw, skills);
        mechLoadout.syncToRobot(player);
        player.powerCharge.resetAll();
        playerMissileLock_.reset();
        playerMissileTargetAi_ = nullptr;
        cameraController.setSpectatorTarget(nullptr);
        cameraController.yaw = respawnYaw;
        cameraController.pitch = 0.0f;
        gameOver = false;
        spectating_ = false;
        spectatorAi_ = nullptr;
        hud.setSpectator(false, 0);
        hud.clearGameOver();
        worldMap.revealAround(player.position);

        if (lostExp > 0) {
            salvageToast_ = TextFormat("RESPAWNED AT FACTORY  (-%d EXP | INVENTORY LOST)", lostExp);
        } else {
            salvageToast_ = "RESPAWNED AT FACTORY  (INVENTORY LOST)";
        }
        salvageToastTimer_ = 3.6f;
    }

    void onRobotDeath(Damageable& entity) {
        if (gameOver) return;

        const bool playerDied = &entity == static_cast<Damageable*>(&player);
        AIRobot* deadAi = nullptr;
        for (const auto& robot : aiRobots) {
            if (&entity == static_cast<Damageable*>(robot.get())) {
                deadAi = robot.get();
                break;
            }
        }
        const bool aiDied = deadAi != nullptr;
        if (!playerDied && !aiDied) return;

        // Play class-specific robot destruction sound effect.
        if (playerDied) {
            soundSystem.playWeapon(WeaponSound::SmallRobotDestroyed, player.position,
                                   /*isPlayer=*/true);
        } else if (deadAi != nullptr) {
            WeaponSound destroySfx = WeaponSound::SmallRobotDestroyed;
            switch (deadAi->build().robotClass) {
                case RobotClass::ScoutSR1: destroySfx = WeaponSound::SmallRobotDestroyed; break;
                case RobotClass::Standard: destroySfx = WeaponSound::SmallRobotDestroyed; break;
                case RobotClass::Heavy:    destroySfx = WeaponSound::MediumRobotDestroyed; break;
                case RobotClass::Large:    destroySfx = WeaponSound::LargeRobotDestroyed; break;
                case RobotClass::Titan:    destroySfx = WeaponSound::TitanRobotDestroyed; break;
            }
            soundSystem.playWeapon(destroySfx, deadAi->position, false);
        }

        // Destroyed enemy AI robots explode (torso) or topple to the ground
        // (head) and leave examinable scrap metal wreckage behind.
        if (deadAi != nullptr) {
            deadAi->rig.visible = false;
            if (deadAi == companionAi_) {
                companionAi_ = nullptr;
                allyFactory.markDocked();
                salvageToast_ = "ALLIED SR2 DESTROYED - REBUILD AT BASEMENT FACTORY";
                salvageToastTimer_ = 3.2f;
            }
            if (deadAi->teamId != player.teamId) {
                salvageSystem.spawnFromRobot(*deadAi, &arena, &debrisSystem, &lighting);
                // Queue a 3-minute replacement at the matching North Military Base factory!
                if (militaryBase.isOperational()) {
                    militaryBase.queueReplacement(deadAi->build().robotClass,
                                                  deadAi->position,
                                                  deadAi->searchCenter());
                }
                // New Game (Survival) RPG experience points:
                // Small = 25 EXP, Medium = 35 EXP, Large = 50 EXP.
                if (config.isSurvival() && playerAlive()) {
                    const ExperienceSystem::GainResult gain =
                        experience.awardForRobotKill(deadAi->build().robotClass);
                    if (gain.expAwarded > 0) {
                        salvageToast_ = TextFormat("+%d EXP", gain.expAwarded);
                        salvageToastTimer_ = 2.4f;
                    }
                    if (gain.levelsGained > 0) {
                        const int gainedSkillPts =
                            gain.levelsGained * SkillSystem::kPointsPerLevel;
                        skills.addSkillPoints(gainedSkillPts);
                        levelUpTitle_ = TextFormat("LEVEL UP!  LEVEL %d", gain.newLevel);
                        levelUpSubtitle_ =
                            experience.isMaxLevel()
                                ? TextFormat("+%d SKILL PTS  |  MAX LEVEL 50", gainedSkillPts)
                                : TextFormat("+%d SKILL PTS  |  NEXT LEVEL: %d EXP",
                                             gainedSkillPts, experience.expToNextLevel());
                        levelUpTimer_ = 3.5f;
                    }
                }
            } else if (config.isTeamMode() && southMilitaryBase.isOperational()) {
                // Team Skirmish: operational South Base fabricates allied replacements!
                southMilitaryBase.queueReplacement(deadAi->build().robotClass,
                                                   deadAi->position,
                                                   deadAi->searchCenter());
            }
        }

        const bool canRespawnAtFactory =
            cityLayout.basement.enabled && cityLayout.basement.hasSmallRobotFactory;
        if (config.isDuel()) {
            if (playerDied) {
                endMatch("AI WINS", canRespawnAtFactory);
            } else if (totalAliveAi() == 0) {
                endMatch("YOU WIN", false);  // both the heavy bird robot and the smaller robot are down
            }
            return;
        }

        if (config.isFfa() || config.isSurvival()) {
            const int remainingFoes =
                config.isSurvival() ? aliveAiCount(kEnemyTeam) : totalAliveAi();
            if (playerDied) {
                endMatch("ROBOT DESTROYED", canRespawnAtFactory);
            } else if (remainingFoes == 0 && playerAlive()) {
                endMatch("YOU WIN", false);
            }
            return;
        }

        const int alliesAlive =
            (playerAlive() ? 1 : 0) + aliveAiCount(kPlayerTeam);
        const int enemiesAlive = aliveAiCount(kEnemyTeam);

        if (enemiesAlive == 0 && alliesAlive == 0) {
            endMatch("DRAW");
        } else if (enemiesAlive == 0) {
            endMatch("YOUR TEAM WINS");
        } else if (alliesAlive == 0) {
            endMatch("YOUR TEAM LOST");
        } else if (playerDied) {
            beginSpectating();
        } else if (spectating_) {
            refreshSpectator();
        }
    }

    /** Spawn a freshly manufactured equivalent AI robot from a North or South Base factory. */
    AIRobot* spawnFactoryReplacement(const MilitaryBaseSystem::CompletedOrder& order,
                                     int spawnTeam = kEnemyTeam) {
        static constexpr unsigned int kAiBodyPalette[8] = {
            0x282d20, 0x3c1f1a, 0x1e2530, 0x3a3224,
            0x1b2a20, 0x361a24, 0x34261a, 0x1c1e26,
        };
        const size_t idx = aiRobots.size();
        auto robot = std::make_unique<AIRobot>(damageSystem, &debrisSystem, order.robotClass);
        const int effectiveTeam = (spawnTeam == kPlayerTeam) ? kPlayerTeam : kEnemyTeam;
        robot->teamId = effectiveTeam;
        robot->position = order.spawnPosition;
        robot->yaw = order.spawnYaw;
        robot->rig.position = order.spawnPosition;
        robot->rig.yaw = order.spawnYaw;
        robot->rig.pelvisYaw = order.spawnYaw;
        robot->rig.setShader(lighting.getShader());
        robot->rig.setMetalTexture(lighting.robotMetalTexture(),
                                   &lighting.robotMetalNormalTexture());
        robot->rig.setWeaponTexture(lighting.weaponMetalTexture(),
                                    &lighting.weaponMetalNormalTexture());
        if (order.robotClass == RobotClass::Titan) {
            robot->rig.setColors(0x12151du, 0xe23224u);
        } else if (order.robotClass == RobotClass::Large) {
            robot->rig.setColors(0x181d25u, 0xe85a2au);
        } else if (order.robotClass == RobotClass::ScoutSR1) {
            robot->rig.setColors(0x1b222cu, 0xf0a830u);
        } else {
            robot->rig.setColors(kAiBodyPalette[idx % 8u], 0xd88a3a);
        }
        robot->rig.setVisorColor(effectiveTeam == kPlayerTeam ? kAllyVisorColor
                                                              : kEnemyVisorColor);
        equipAiShoulderMissiles(*robot);
        applyNewGameTieredEquipment(*robot);
        robot->setWorld(&arena, &tacticalMap);
        robot->setHighway(&highway);
        robot->setCollapseSystem(&collapseSystem);
        const bool juggernaut = order.robotClass == RobotClass::Large ||
                                order.robotClass == RobotClass::Titan;
        robot->setSearchRadius(juggernaut ? 420.0f : kSurvivalSearchRadius);
        robot->setMarchWaypoints(order.rolloutWaypoints, order.targetPosition);
        AIRobot* rawPtr = robot.get();
        rawPtr->onFire([this, rawPtr](const LaserShot& shot) {
            handleAiShot(*rawPtr, shot);
        });
        rawPtr->onFireRocket([this, rawPtr](const Vector3& origin, const Vector3& dir) {
            handleAiRocket(*rawPtr, origin, dir);
        });
        rawPtr->onFireArtillery([this, rawPtr](const Vector3& origin, const Vector3& vel) {
            handleAiArtillery(*rawPtr, origin, vel);
        });
        rawPtr->onFireShoulderTurret([this, rawPtr](const LaserShot& shot) {
            handleAiTurretShot(*rawPtr, shot);
        });
        rawPtr->onFireMissile([this, rawPtr](const AIRobot::MissileLaunchEvent& ev) {
            handleAiMissile(*rawPtr, ev);
        });
        rawPtr->onFootstep([this, rawPtr](const Vector3& footPos) {
            handleFootstep(footPos, rawPtr->build().robotClass, /*isPlayer=*/false);
        });
        aiRobots.push_back(std::move(robot));
        aiTargets.push_back(rawPtr);
        const bool isTitan = rawPtr->build().robotClass == RobotClass::Titan;
        collapseRobots.push_back(CollapseSystem::RobotTarget{
            rawPtr, &rawPtr->position, rawPtr->build().topHeight,
            rawPtr->build().radius, juggernaut, isTitan});
        if (config.isTeamMode() && effectiveTeam == kPlayerTeam) {
            skirmishAllyModes_[rawPtr] = AllyCommandMode::Follow;
            syncSkirmishAllies();
        }
        return rawPtr;
    }

    [[nodiscard]] static RobotClass toRobotClass(SkirmishRobotClass cls) {
        switch (cls) {
            case SkirmishRobotClass::SR1:    return RobotClass::ScoutSR1;
            case SkirmishRobotClass::SR2:    return RobotClass::Standard;
            case SkirmishRobotClass::Medium: return RobotClass::Heavy;
            case SkirmishRobotClass::Large:  return RobotClass::Large;
            case SkirmishRobotClass::Titan:  return RobotClass::Titan;
        }
        return RobotClass::Standard;
    }

    [[nodiscard]] static float formationClearanceForClass(RobotClass cls) {
        if (cls == RobotClass::Titan) return 11.0f;
        if (cls == RobotClass::Large) return 5.5f;
        return 0.0f;
    }

    // --- Team Skirmish Allied AI Formation & [E] Command Menu ----------------
    [[nodiscard]] Vector3 skirmishFormationSlotPos(int slotIndex,
                                                   const Vector3* anchorPos = nullptr,
                                                   const float* anchorYaw = nullptr,
                                                   float extraClearance = 0.0f) const {
        const Vector3 origin = (anchorPos != nullptr) ? *anchorPos : player.position;
        const float yawRef = (anchorYaw != nullptr) ? *anchorYaw : player.yaw;
        const int row = slotIndex / 2;
        const float side = (slotIndex % 2 == 0) ? -1.0f : 1.0f;  // alternating left / right wings
        const float lateral =
            ((row == 0) ? 10.0f : ((row == 1) ? 15.5f : 8.5f)) + extraClearance * 0.6f;
        const float back =
            ((row == 0) ? 10.0f : ((row == 1) ? 18.0f : 24.0f)) + extraClearance;
        const float sinY = std::sin(yawRef);
        const float cosY = std::cos(yawRef);
        const Vector3 fwd{sinY, 0.0f, cosY};
        const Vector3 right{-cosY, 0.0f, sinY};
        Vector3 desired{
            origin.x - fwd.x * back + right.x * (side * lateral),
            origin.y,
            origin.z - fwd.z * back + right.z * (side * lateral),
        };
        if (desired.y >= -6.0f && tacticalMap.ready()) {
            if (auto snapped = tacticalMap.snapToWalkable(desired)) {
                if (distanceXz(*snapped, desired) <= 14.0f) {
                    desired.x = snapped->x;
                    desired.z = snapped->z;
                }
            }
            desired.y = arena.terrainGroundHeight(desired);
        }
        return desired;
    }

    [[nodiscard]] AllyCommandMode skirmishAllyMode(const AIRobot* bot) const {
        if (bot == nullptr) return AllyCommandMode::Follow;
        const auto it = skirmishAllyModes_.find(bot);
        return (it != skirmishAllyModes_.end()) ? it->second : AllyCommandMode::Follow;
    }

    void commandSkirmishAlly(AIRobot* bot, AllyCommandMode mode) {
        if (bot == nullptr || bot == companionAi_ || bot->teamId != kPlayerTeam) return;
        const AllyCommandMode eff =
            (mode == AllyCommandMode::Sentry) ? AllyCommandMode::Sentry : AllyCommandMode::Follow;
        skirmishAllyModes_[bot] = eff;
        syncSkirmishAllies();
    }

    void syncSkirmishAllies() {
        if (!config.isTeamMode()) return;
        const bool alive = playerAlive();
        int followSlot = 0;
        for (const auto& robotPtr : aiRobots) {
            AIRobot* bot = robotPtr.get();
            if (bot == nullptr || bot == companionAi_ || bot->teamId != kPlayerTeam) continue;
            if (!damageSystem.isAlive(*bot)) continue;
            if (!alive) {
                // Player died (spectator mode): release allies to fight autonomously.
                bot->setCompanionMode(false, AllyCommandMode::Follow, bot->position, nullptr,
                                      bot->position);
                continue;
            }
            auto it = skirmishAllyModes_.find(bot);
            if (it == skirmishAllyModes_.end()) {
                it = skirmishAllyModes_.emplace(bot, AllyCommandMode::Follow).first;
            }
            const RobotClass cls = bot->build().robotClass;
            const float arriveRad =
                (cls == RobotClass::Titan) ? 7.5f : ((cls == RobotClass::Large) ? 5.2f : 3.2f);
            if (it->second == AllyCommandMode::Sentry) {
                bot->setCompanionMode(true, AllyCommandMode::Sentry, bot->position,
                                      lastPlayerTarget_, bot->position, arriveRad);
            } else {
                const Vector3 slotPos = skirmishFormationSlotPos(
                    followSlot++, nullptr, nullptr, formationClearanceForClass(cls));
                bot->setCompanionMode(true, AllyCommandMode::Follow, slotPos,
                                      lastPlayerTarget_, slotPos, arriveRad);
            }
        }
    }

    [[nodiscard]] AIRobot* findNearbySkirmishAlly(int* outAllyNumber = nullptr) const {
        if (!config.isTeamMode() || !playerAlive() || spectating_) return nullptr;
        constexpr float kInteractRange = 14.0f;
        AIRobot* best = nullptr;
        int bestNum = 1;
        float bestScore = 1e30f;
        int allyIdx = 0;
        for (const auto& robotPtr : aiRobots) {
            AIRobot* bot = robotPtr.get();
            if (bot == nullptr || bot == companionAi_ || bot->teamId != kPlayerTeam) continue;
            ++allyIdx;
            if (!damageSystem.isAlive(*bot)) continue;
            const float dist = Vector3Distance(player.position, bot->position);
            if (dist > kInteractRange) continue;
            const Vector3 toBot = Vector3Normalize(Vector3Subtract(bot->position, camera.position));
            const float aimAlign = std::clamp(
                Vector3DotProduct(cameraController.aimDirection, toBot), -1.0f, 1.0f);
            const float score = dist - aimAlign * 3.5f;
            if (score < bestScore) {
                bestScore = score;
                best = bot;
                bestNum = allyIdx;
            }
        }
        if (best != nullptr && outAllyNumber != nullptr) *outAllyNumber = bestNum;
        return best;
    }

    void openSkirmishAllyMenu(AIRobot* target, int allyNum = 1) {
        if (target == nullptr || !damageSystem.isAlive(*target)) return;
        skirmishAllyMenuTarget_ = target;
        skirmishAllyMenuNumber_ = std::max(1, allyNum);
    }

    void closeSkirmishAllyMenu() { skirmishAllyMenuTarget_ = nullptr; }

    [[nodiscard]] bool isSkirmishAllyMenuOpen() const {
        return skirmishAllyMenuTarget_ != nullptr &&
               damageSystem.isAlive(*skirmishAllyMenuTarget_);
    }

    struct SkirmishAllyMenuLayout {
        Rectangle panel{};
        Rectangle followBtn{};
        Rectangle sentryBtn{};
        Rectangle closeBtn{};
    };

    [[nodiscard]] SkirmishAllyMenuLayout computeSkirmishAllyMenuLayout() const {
        const float sw = static_cast<float>(GetScreenWidth());
        const float sh = static_cast<float>(GetScreenHeight());
        const float pw = 400.0f;
        const float ph = 248.0f;
        const float px = (sw - pw) * 0.5f;
        const float py = (sh - ph) * 0.5f;
        SkirmishAllyMenuLayout lay{};
        lay.panel = Rectangle{px, py, pw, ph};
        lay.followBtn = Rectangle{px + 20.0f, py + 60.0f, pw - 40.0f, 52.0f};
        lay.sentryBtn = Rectangle{px + 20.0f, py + 122.0f, pw - 40.0f, 52.0f};
        lay.closeBtn = Rectangle{px + 120.0f, py + 194.0f, pw - 240.0f, 34.0f};
        return lay;
    }

    void updateSkirmishAllyMenu() {
        if (!isSkirmishAllyMenuOpen()) {
            skirmishAllyMenuTarget_ = nullptr;
            return;
        }
        const SkirmishAllyMenuLayout lay = computeSkirmishAllyMenuLayout();
        const Vector2 mouse = GetMousePosition();
        const bool clicked = InputManager::uiConfirmPressed();
        if (IsKeyPressed(KEY_ESCAPE) || InputManager::uiBackPressed() ||
            (clicked && CheckCollisionPointRec(mouse, lay.closeBtn))) {
            closeSkirmishAllyMenu();
            return;
        }
        if (IsKeyPressed(KEY_ONE) || (clicked && CheckCollisionPointRec(mouse, lay.followBtn))) {
            commandSkirmishAlly(skirmishAllyMenuTarget_, AllyCommandMode::Follow);
            salvageToast_ = TextFormat("ALLY #%d: FOLLOWING IN FORMATION", skirmishAllyMenuNumber_);
            salvageToastTimer_ = 2.6f;
            closeSkirmishAllyMenu();
            return;
        }
        if (IsKeyPressed(KEY_TWO) || (clicked && CheckCollisionPointRec(mouse, lay.sentryBtn))) {
            commandSkirmishAlly(skirmishAllyMenuTarget_, AllyCommandMode::Sentry);
            salvageToast_ = TextFormat("ALLY #%d: HOLDING POSITION (SENTRY)", skirmishAllyMenuNumber_);
            salvageToastTimer_ = 2.6f;
            closeSkirmishAllyMenu();
            return;
        }
    }

    void drawSkirmishAllyMenu() const {
        if (!isSkirmishAllyMenuOpen()) return;
        const SkirmishAllyMenuLayout lay = computeSkirmishAllyMenuLayout();
        const Vector2 mouse = GetMousePosition();
        const AllyCommandMode curMode = skirmishAllyMode(skirmishAllyMenuTarget_);
        const Color bg{6, 15, 13, 244};
        const Color hdr{10, 26, 22, 248};
        const Color border{64, 232, 162, 235};
        const Color txt{152, 250, 206, 255};
        const Color muted{86, 162, 132, 215};
        const Color slotBg{11, 24, 20, 232};
        const Color slotHov{18, 42, 34, 245};
        const Color valid{92, 250, 158, 255};

        DrawRectangleRec(lay.panel, bg);
        DrawRectangleLinesEx(lay.panel, 2.0f, border);
        DrawRectangle(static_cast<int>(lay.panel.x), static_cast<int>(lay.panel.y),
                      static_cast<int>(lay.panel.width), 46, hdr);
        DrawText(TextFormat("// SQUAD ALLY #%d COMMAND", skirmishAllyMenuNumber_),
                 static_cast<int>(lay.panel.x + 16.0f), static_cast<int>(lay.panel.y + 10.0f),
                 15, txt);
        DrawText(TextFormat("STATUS: ONLINE  |  SHIELD %.0f  |  MODE: %s",
                            skirmishAllyMenuTarget_->shield,
                            curMode == AllyCommandMode::Sentry ? "SENTRY" : "FOLLOW"),
                 static_cast<int>(lay.panel.x + 16.0f), static_cast<int>(lay.panel.y + 30.0f),
                 11, muted);

        auto drawBtn = [&](Rectangle r, const char* title, const char* desc, bool active) {
            const bool hov = CheckCollisionPointRec(mouse, r);
            DrawRectangleRec(r, active ? Color{20, 68, 52, 240} : (hov ? slotHov : slotBg));
            DrawRectangleLinesEx(r, (active || hov) ? 2.0f : 1.0f, active ? valid : border);
            DrawText(title, static_cast<int>(r.x + 14.0f), static_cast<int>(r.y + 8.0f),
                     14, active ? valid : txt);
            DrawText(desc, static_cast<int>(r.x + 14.0f), static_cast<int>(r.y + 28.0f),
                     10, muted);
        };
        drawBtn(lay.followBtn, "[1] FOLLOW IN FORMATION",
                "Follow player in flanking wedge & engage enemies in range",
                curMode == AllyCommandMode::Follow);
        drawBtn(lay.sentryBtn, "[2] STAY & ATTACK (SENTRY)",
                "Hold current position & fire at any enemy in range",
                curMode == AllyCommandMode::Sentry);

        const bool closeHov = CheckCollisionPointRec(mouse, lay.closeBtn);
        DrawRectangleRec(lay.closeBtn, closeHov ? slotHov : slotBg);
        DrawRectangleLinesEx(lay.closeBtn, 1.0f, muted);
        const char* cTxt = "CLOSE [ESC]";
        DrawText(cTxt,
                 static_cast<int>(lay.closeBtn.x + (lay.closeBtn.width - MeasureText(cTxt, 12)) * 0.5f),
                 static_cast<int>(lay.closeBtn.y + 10.0f), 12, txt);
    }

    /** Power up & spawn the player-assembled SR2 companion from the Basement Ally Factory. */
    AIRobot* spawnCompanionAlly(const Vector3* posOverride = nullptr,
                                float yawOverride = -PI * 0.5f,
                                AllyCommandMode initialMode = AllyCommandMode::Follow) {
        if (companionAi_ != nullptr) {
            dockCompanionAllyToFactory();
        }
        auto robot = std::make_unique<AIRobot>(damageSystem, &debrisSystem, RobotClass::Standard);
        robot->teamId = kPlayerTeam;
        const Vector3 spawnPos =
            (posOverride != nullptr) ? *posOverride : allyFactory.factoryDockExitPos();
        const float spawnYaw =
            (posOverride != nullptr) ? yawOverride : allyFactory.factoryFacingYaw();
        robot->position = spawnPos;
        robot->yaw = spawnYaw;
        robot->rig.position = spawnPos;
        robot->rig.yaw = spawnYaw;
        robot->rig.pelvisYaw = spawnYaw;
        robot->rig.setShader(lighting.getShader());
        robot->rig.setMetalTexture(lighting.robotMetalTexture(),
                                   &lighting.robotMetalNormalTexture());
        robot->rig.setWeaponTexture(lighting.weaponMetalTexture(),
                                    &lighting.weaponMetalNormalTexture());
        robot->rig.setColors(0x223244u, 0x46e896u);
        robot->rig.setVisorColor(kAllyVisorColor);
        allyFactory.applyLoadoutToAlly(*robot);
        robot->setWorld(&arena, &tacticalMap);
        robot->setHighway(&highway);
        robot->setCollapseSystem(&collapseSystem);

        const AllyCommandMode effectiveMode =
            (initialMode == AllyCommandMode::Docked) ? AllyCommandMode::Follow : initialMode;
        robot->setCompanionMode(true, effectiveMode, player.position, lastPlayerTarget_,
                                allyFactory.factoryPos());

        AIRobot* rawPtr = robot.get();
        rawPtr->onFire([this, rawPtr](const LaserShot& shot) {
            handleAiShot(*rawPtr, shot);
        });
        rawPtr->onFireRocket([this, rawPtr](const Vector3& origin, const Vector3& dir) {
            handleAiRocket(*rawPtr, origin, dir);
        });
        rawPtr->onFireMissile([this, rawPtr](const AIRobot::MissileLaunchEvent& ev) {
            handleAiMissile(*rawPtr, ev);
        });
        rawPtr->onFootstep([this, rawPtr](const Vector3& footPos) {
            handleFootstep(footPos, rawPtr->build().robotClass, /*isPlayer=*/false);
        });

        aiRobots.push_back(std::move(robot));
        aiTargets.push_back(rawPtr);
        collapseRobots.push_back(CollapseSystem::RobotTarget{
            rawPtr, &rawPtr->position, rawPtr->build().topHeight,
            rawPtr->build().radius, false, false});
        companionAi_ = rawPtr;
        allyFactory.markPoweredUp(effectiveMode);
        return rawPtr;
    }

    /** Dock the live companion SR2 back into the Basement Ally Factory bay for part changes. */
    void dockCompanionAllyToFactory() {
        if (companionAi_ != nullptr) {
            AIRobot* doomed = companionAi_;
            companionAi_ = nullptr;
            if (hudTargetAi_ == doomed) hudTargetAi_ = nullptr;
            if (spectatorAi_ == doomed) spectatorAi_ = nullptr;
            const auto lightIt = allyHeadlightIds_.find(doomed);
            if (lightIt != allyHeadlightIds_.end()) {
                lighting.unregisterPointLight(lightIt->second);
                allyHeadlightIds_.erase(lightIt);
            }
            damageSystem.unregister(*doomed);
            collapseRobots.erase(
                std::remove_if(collapseRobots.begin(), collapseRobots.end(),
                               [doomed](const CollapseSystem::RobotTarget& t) {
                                   return t.entity == static_cast<Damageable*>(doomed);
                               }),
                collapseRobots.end());
            aiTargets.erase(std::remove(aiTargets.begin(), aiTargets.end(), doomed),
                            aiTargets.end());
            aiRobots.erase(
                std::remove_if(aiRobots.begin(), aiRobots.end(),
                               [doomed](const std::unique_ptr<AIRobot>& p) {
                                   return p.get() == doomed;
                               }),
                aiRobots.end());
        }
        allyFactory.markDocked();
    }

    /** Equip shoulder-mounted 3-cell missile pod on ALL robots in Skirmish matches
     *  (Duel / Team / FFA). Enemy AI robots in New Game (Survival) matches are not
     *  equipped with missiles. */
    void equipAiShoulderMissiles(AIRobot& robot) {
        if (!config.isSurvival()) {
            // Skirmish matches: all robots carry shoulder-mounted homing missiles.
            const RobotClass cls = robot.build().robotClass;
            if (cls == RobotClass::ScoutSR1) {
                robot.rig.setShoulderMissiles(/*rightSide=*/true, /*leftSide=*/false);
            } else {
                robot.rig.setShoulderMissiles(/*rightSide=*/false, /*leftSide=*/true);
            }
            return;
        }
        // New Game (Survival): enemy AI robots are not equipped with shoulder missiles.
        if (robot.teamId != kPlayerTeam) {
            robot.rig.setShoulderMissiles(/*rightSide=*/false, /*leftSide=*/false);
        }
    }

    /**
     * New Game (Survival) Weapon & Part Tier System:
     * Small (SR1, SR2) and Medium (Heavy) AI robots start or are fabricated by
     * robot factories with a 30% chance of carrying higher-tier (Tier 2: +20% all
     * stats) weapons and/or mech parts, while the remaining 70% carry Basic Tier 1.
     */
    void applyNewGameTieredEquipment(AIRobot& robot) {
        if (!config.isSurvival()) return;
        const RobotClass cls = robot.build().robotClass;
        if (cls != RobotClass::Standard && cls != RobotClass::ScoutSR1 &&
            cls != RobotClass::Heavy) {
            return;
        }
        ++loadTier2CandidateCounter_;
        // Exact 30% distribution across spawned and factory-fabricated Small & Medium AI:
        // deterministic per-robot index so initial waves and factory replacements stay
        // faithfully at 30% Tier 2 / 70% Basic Tier 1.
        const bool grantTier2 = ((loadTier2CandidateCounter_ * 3) / 10) !=
                                (((loadTier2CandidateCounter_ - 1) * 3) / 10);
        if (!grantTier2) return;

        // Pick 1..3 installed weapons/parts to upgrade to Tier 2 (+20% all stats).
        uint32_t h = static_cast<uint32_t>(loadTier2CandidateCounter_) * 2654435761u ^ 0x71E2u;
        const auto nextRand = [&]() -> uint32_t {
            h ^= h >> 16;
            h *= 0x7feb352du;
            h ^= h >> 15;
            h *= 0x846ca68bu;
            h ^= h >> 16;
            return h;
        };

        RobotPartTiers tiers{};
        int eligibleSlots[12]{};
        int eligibleCount = 0;
        // 0=handWeapon, 1=head, 2=torso, 3=armL, 4=armR, 5=legL, 6=legR,
        // 7=reactor, 8=jumpJets, 9=dash, 10=shoulderRocket, 11=shoulderMissile
        for (int s = 0; s <= 9; ++s) eligibleSlots[eligibleCount++] = s;
        if (robot.build().shoulderRocketRight || robot.build().shoulderRocketLeft) {
            eligibleSlots[eligibleCount++] = 10;
        }
        if (robot.hasShoulderMissile()) {
            eligibleSlots[eligibleCount++] = 11;
        }

        const int upgradeCount = 1 + static_cast<int>(nextRand() % 3u);  // 1..3 Tier 2 parts/weapons
        for (int k = 0; k < upgradeCount && eligibleCount > 0; ++k) {
            const int pickIdx = static_cast<int>(nextRand() % static_cast<uint32_t>(eligibleCount));
            const int slot = eligibleSlots[pickIdx];
            eligibleSlots[pickIdx] = eligibleSlots[--eligibleCount];
            switch (slot) {
                case 0:  tiers.handWeapon = 2; break;
                case 1:  tiers.head = 2; break;
                case 2:  tiers.torso = 2; break;
                case 3:  tiers.armL = 2; break;
                case 4:  tiers.armR = 2; break;
                case 5:  tiers.legL = 2; break;
                case 6:  tiers.legR = 2; break;
                case 7:  tiers.reactor = 2; break;
                case 8:  tiers.jumpJets = 2; break;
                case 9:  tiers.dash = 2; break;
                case 10: tiers.shoulderRocket = 2; break;
                case 11: tiers.shoulderMissile = 2; break;
                default: break;
            }
        }
        robot.applyTieredLoadout(tiers);
    }

    void handleFootstep(const Vector3& footPos, RobotClass cls, bool isPlayer) {
        float pitch = 1.0f;
        float volumeScale = 1.0f;
        float maxRange = 160.0f;
        switch (cls) {
            case RobotClass::ScoutSR1:
                pitch = 1.06f; volumeScale = 0.90f; maxRange = 145.0f; break;
            case RobotClass::Standard:
                pitch = 1.00f; volumeScale = 1.00f; maxRange = 160.0f; break;
            case RobotClass::Heavy:
                pitch = 0.90f; volumeScale = 1.08f; maxRange = 195.0f; break;
            case RobotClass::Large:
                pitch = 0.78f; volumeScale = 1.15f; maxRange = 250.0f; break;
            case RobotClass::Titan:
                pitch = 0.65f; volumeScale = 1.25f; maxRange = 330.0f; break;
        }
        soundSystem.playFootstep(footPos, isPlayer, pitch, volumeScale, maxRange);
    }

    void handleAiMissile(AIRobot& robot, const AIRobot::MissileLaunchEvent& ev) {
        broadcastGunshot(robot.position, robot.teamId);
        const float dmgMult = robot.powerCharge.damageMultiplierFor(ReactorChargeType::Missile);
        const int tier = robot.powerCharge.tierFor(ReactorChargeType::Missile);
        const bool mslT2 = robot.partTiers().shoulderMissile >= 2;
        if (rocketSystem.fireMissileSalvo(ev.origins, ev.launchDirection, &robot,
                                          ev.target, ev.targetPos, ev.targetAimHeight,
                                          /*isPlayer=*/false, dmgMult, tier, mslT2)) {
            const Vector3 lightCol =
                (tier >= 2) ? Vector3{0.72f, 0.24f, 1.0f}
                            : ((tier == 1) ? Vector3{1.0f, 0.52f, 0.12f}
                                           : Vector3{1.0f, 0.36f, 0.24f});
            lighting.registerPointLight(ev.origins[1], lightCol,
                                        5.5f, 18.0f, false, 0, false, 0.16f);
            soundSystem.playWeapon(WeaponSound::Rocket, ev.origins[1], false);
        }
    }

    void handleAiRocket(AIRobot& robot, const Vector3& origin, const Vector3& dir) {
        broadcastGunshot(robot.position, robot.teamId);
        const float dmgMult = robot.powerCharge.damageMultiplierFor(ReactorChargeType::Rocket);
        const int tier = robot.powerCharge.tierFor(ReactorChargeType::Rocket);
        const bool rktT2 = robot.partTiers().shoulderRocket >= 2;
        if (rocketSystem.fireIndependent(origin, dir, &robot, dmgMult, tier, rktT2)) {
            const Vector3 lightCol =
                (tier >= 2) ? Vector3{0.72f, 0.24f, 1.0f} : Vector3{1.0f, 0.54f, 0.16f};
            lighting.registerPointLight(origin, lightCol,
                                        5.5f, 18.0f, false, 0, false, 0.14f);
            soundSystem.playWeapon(WeaponSound::Rocket, origin, false);
        }
    }

    void handleAiArtillery(AIRobot& robot, const Vector3& origin,
                           const Vector3& launchVelocity) {
        broadcastGunshot(robot.position, robot.teamId);
        const float dmgMult = robot.powerCharge.damageMultiplierFor(ReactorChargeType::Rocket);
        const int tier = robot.powerCharge.tierFor(ReactorChargeType::Rocket);
        if (rocketSystem.fireArtilleryShell(origin, launchVelocity, &robot, dmgMult, tier)) {
            const Vector3 lightCol =
                (tier >= 2) ? Vector3{0.72f, 0.24f, 1.0f} : Vector3{1.0f, 0.48f, 0.14f};
            lighting.registerPointLight(origin, lightCol,
                                        9.0f, 30.0f, false, 0, false, 0.22f);
            soundSystem.playWeapon(WeaponSound::ArtilleryCannon, origin, false);
        }
    }

    void handleAiTurretShot(AIRobot& robot, const LaserShot& shot) {
        if (teammateInBeamCorridor(robot, shot) && laserSystem.wouldHitFriendly(shot)) {
            return;
        }
        broadcastGunshot(robot.position, robot.teamId);
        LaserShot taggedShot = shot;
        taggedShot.weaponKind = LaserWeaponKind::Rifle;
        laserSystem.fireProjectile(taggedShot);
        soundSystem.playWeapon(WeaponSound::Rifle, robot.position, false);
    }

    void handleAiShot(AIRobot& robot, const LaserShot& shot) {
        // Cheap geometric pre-check: `wouldHitFriendly` runs a full beam
        // raycast per muzzle, so only pay for it when a living teammate is
        // actually inside the (generously widened) beam corridor.
        if (teammateInBeamCorridor(robot, shot) && laserSystem.wouldHitFriendly(shot)) {
            if (smokeMode) smokeAiAllyBlocked_ = true;
            robot.noteAllyBlockedShot();
            return;
        }
        broadcastGunshot(robot.position, robot.teamId);
        const float costPerBolt =
            shot.energyCost >= 0.0f ? shot.energyCost : kLaserCostPerBolt;
        const bool anyBarrel =
            shot.fireLeft || shot.fireRight || shot.fireShoulderLeft || shot.fireShoulderRight;
        const bool canAfford =
            robot.maxEnergy <= 0.0f || costPerBolt <= 1e-4f ||
            robot.energy + 1e-4f >= costPerBolt;
        const WeaponLoadout loadout = robot.build().weaponLoadout;
        LaserWeaponKind weaponKind = LaserWeaponKind::Handgun;
        WeaponSound sfx = WeaponSound::Handgun;
        if (loadout == WeaponLoadout::DualGatlings) {
            weaponKind = LaserWeaponKind::Gatling;
            sfx = WeaponSound::Gatling;
        } else if (loadout == WeaponLoadout::TwoHandedRifle ||
                   loadout == WeaponLoadout::DualRifles) {
            weaponKind = LaserWeaponKind::Rifle;
            sfx = WeaponSound::Rifle;
        }
        LaserShot taggedShot = shot;
        taggedShot.weaponKind = weaponKind;
        const float effectiveBefore =
            player.totalPartsHealth() + damageSystem.getShield(player);
        laserSystem.fire(taggedShot);
        if (anyBarrel && canAfford) {
            soundSystem.playWeapon(sfx, robot.position, false);
        }
        const float effectiveAfter =
            player.totalPartsHealth() + damageSystem.getShield(player);
        const bool hitPlayer = effectiveAfter < effectiveBefore - 1e-3f;
        if (smokeMode && hitPlayer) smokePlayerDamaged_ = true;
        if (smokeMode && hitPlayer && !smokeAiBeamDone_ && smokeAiBeamFrames_ == 0) {
            smokeAiBeamFrames_ = 2;
        }
    }

    void firePlayerVolley(const Vector3* aimOverride = nullptr) {
        if (gameOver || spectating_ || !playerAlive()) return;

        const Vector3 muzzleRightArm = player.rig.muzzleWorld(true);   // -X right arm
        const Vector3 muzzleLeftArm = player.rig.muzzleWorld(false);   // +X left arm
        const Vector3 aim = aimOverride ? *aimOverride : cameraController.aimPoint;
        const bool rightArmAlive =
            !player.parts[static_cast<int>(RobotPart::ArmL)].destroyed;
        const bool leftArmAlive =
            !player.parts[static_cast<int>(RobotPart::ArmR)].destroyed;

        bool fireSlot0 = false;
        bool fireSlot1 = false;
        if (mechLoadout.hasTwoHandedRifle()) {
            fireSlot0 = rightArmAlive || leftArmAlive;
            fireSlot1 = false;
        } else {
            fireSlot0 = rightArmAlive && mechLoadout.hasHandWeapon(true);
            fireSlot1 = leftArmAlive && mechLoadout.hasHandWeapon(false);
        }
        if (!fireSlot0 && !fireSlot1) return;

        broadcastGunshot(player.position, player.teamId);

        effectiveBeforeScratch_.clear();
        effectiveBeforeScratch_.reserve(aiRobots.size());
        for (const auto& robot : aiRobots) {
            effectiveBeforeScratch_.push_back(robot->totalPartsHealth() +
                                              damageSystem.getShield(*robot));
        }

        const RobotBuild& pb = player.rig.build();
        const float weaponRange =
            pb.weaponRange * (input.raiseArms() ? skills.aimedRangeMultiplier() : 1.0f);
        const float laserPowerMult =
            player.powerCharge.damageMultiplierFor(ReactorChargeType::Laser);
        const int laserPowerTier =
            player.powerCharge.tierFor(ReactorChargeType::Laser);
        const float weaponDamage =
            pb.weaponDamage * skills.weaponDamageMultiplier() * laserPowerMult;
        const float energyCost =
            mechLoadout.activeHandEnergyCost() * skills.laserEnergyCostMultiplier();
        const bool playerHasEnergy =
            player.maxEnergy <= 0.0f || energyCost <= 1e-4f ||
            player.energy + 1e-4f >= energyCost;
        LaserShot shot{muzzleRightArm, muzzleLeftArm, aim, &player, fireSlot0, fireSlot1,
                       Vector3{}, Vector3{}, false, false, weaponRange, weaponDamage,
                       energyCost,
                       mechLoadout.hasTwoHandedRifle() ? LaserWeaponKind::Rifle
                                                       : LaserWeaponKind::Handgun,
                       laserPowerTier};
        laserSystem.fire(shot);
        if (playerHasEnergy) {
            soundSystem.playWeapon(mechLoadout.hasTwoHandedRifle() ? WeaponSound::Rifle
                                                                   : WeaponSound::Handgun,
                                   player.position, /*isPlayer=*/true);
        }

        const Vector3 rayOrigin =
            fireSlot0 && !fireSlot1
                ? muzzleRightArm
                : (!fireSlot0 && fireSlot1
                       ? muzzleLeftArm
                       : Vector3Scale(Vector3Add(muzzleRightArm, muzzleLeftArm), 0.5f));
        Vector3 rayDir = Vector3Subtract(aim, rayOrigin);
        const float rayLen = Vector3Length(rayDir);
        const bool validRay = rayLen > 1e-4f;
        if (validRay) rayDir = Vector3Scale(rayDir, 1.0f / rayLen);

        for (size_t i = 0; i < aiRobots.size(); ++i) {
            AIRobot& robot = *aiRobots[i];
            const float effectiveAfter =
                robot.totalPartsHealth() + damageSystem.getShield(robot);
            const bool hitThisBot = effectiveAfter < effectiveBeforeScratch_[i] - 1e-3f;
            if (hitThisBot) {
                hudTargetAi_ = &robot;
                aiTargetTimer_ = kAiTargetLinger;
                if (smokeMode && robot.teamId == player.teamId) {
                    smokeFriendlyFire_ = true;
                }
            }
            // Immediate counter-attack: if the player hits OR fires directly at
            // an enemy AI robot, it immediately locks onto the player and fights back.
            if (robot.teamId != player.teamId && damageSystem.isAlive(robot)) {
                bool firedUpon = hitThisBot;
                if (!firedUpon && validRay) {
                    const Vector3 chest = Vector3Add(
                        robot.position, Vector3{0.0f, robot.build().torsoTopY, 0.0f});
                    const Vector3 toBot = Vector3Subtract(chest, rayOrigin);
                    const float proj = Vector3DotProduct(toBot, rayDir);
                    if (proj > 0.0f && proj <= weaponRange) {
                        const Vector3 closest =
                            Vector3Add(rayOrigin, Vector3Scale(rayDir, proj));
                        const float missDist = Vector3Distance(chest, closest);
                        if (missDist <= robot.build().radius + 6.0f) {
                            firedUpon = true;
                        }
                    }
                }
                if (firedUpon) {
                    lastPlayerTarget_ = &robot;
                    robot.notifyAttackedBy(&player, player.position);
                }
            }
        }
    }

    /** Advance the player's 3.0s shoulder-missile weapons lock (500u range, 1.0s re-acquire). */
    void updatePlayerMissileLock(float dt) {
        if (gameOver || spectating_ || !playerAlive() ||
            !mechLoadout.hasAnyShoulderMissile() ||
            player.parts[static_cast<int>(RobotPart::Torso)].destroyed) {
            playerMissileLock_.reset();
            playerMissileTargetAi_ = nullptr;
            return;
        }

        const Vector3 rayOrigin = camera.position;
        Vector3 rayDir = cameraController.aimDirection;
        if (Vector3LengthSqr(rayDir) < 1e-8f) {
            rayDir = Vector3{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
        } else {
            rayDir = Vector3Normalize(rayDir);
        }
        const Ray aimRay{rayOrigin, rayDir};

        const AIRobot* reticleEnemy = nullptr;
        float bestMetric = 1e30f;
        const AIRobot* trackedAi = nullptr;
        bool trackedValid = false;

        const float maxMslRange =
            mechLoadout.hasTier2ShoulderMissile() ? RocketSystem::kMissileT2MaxRange
                                                  : RocketSystem::kMissileMaxRange;
        for (const auto& robotPtr : aiRobots) {
            const AIRobot& bot = *robotPtr;
            if (bot.teamId == player.teamId || !damageSystem.isAlive(bot)) continue;

            const Vector3 chest = Vector3Add(bot.position, Vector3{0.0f, bot.build().torsoTopY, 0.0f});
            const float distFromPlayer = Vector3Distance(player.position, bot.position);
            const bool inRange = distFromPlayer <= maxMslRange;

            if (&bot == playerMissileLock_.target) {
                if (inRange) {
                    trackedValid = true;
                    trackedAi = &bot;
                }
            }
            if (!inRange) continue;

            const Vector3 toChest = Vector3Subtract(chest, rayOrigin);
            const float proj = Vector3DotProduct(toChest, rayDir);
            if (proj <= 1.0f || proj > maxMslRange + 12.0f) continue;

            // Check either exact ray hit on the robot OR tight crosshair reticle cone.
            const bool directHit = (bot.rayHit(aimRay, proj + bot.build().radius * 2.0f, nullptr) >= 0.0f);
            const Vector3 closest = Vector3Add(rayOrigin, Vector3Scale(rayDir, proj));
            const float perpDist = Vector3Distance(chest, closest);
            const float coneRadius = bot.build().radius * 1.45f + proj * 0.022f;
            if (!directHit && perpDist > coneRadius) continue;

            // Require clear line of sight to start/hold reticle on target.
            if (!tacticalMap.lineOfSight(rayOrigin, chest)) continue;

            const float metric = directHit ? (perpDist * 0.25f) : perpDist;
            if (metric < bestMetric) {
                bestMetric = metric;
                reticleEnemy = &bot;
            }
        }

        playerMissileLock_.update(dt, reticleEnemy, trackedValid);
        if (playerMissileLock_.target == nullptr) {
            playerMissileTargetAi_ = nullptr;
        } else if (trackedAi != nullptr && playerMissileLock_.target == trackedAi) {
            playerMissileTargetAi_ = trackedAi;
        } else if (reticleEnemy != nullptr && playerMissileLock_.target == reticleEnemy) {
            playerMissileTargetAi_ = reticleEnemy;
        } else {
            playerMissileTargetAi_ = nullptr;
            for (const auto& robotPtr : aiRobots) {
                if (robotPtr.get() == playerMissileLock_.target && damageSystem.isAlive(*robotPtr)) {
                    playerMissileTargetAi_ = robotPtr.get();
                    break;
                }
            }
        }
    }

    /** Middle-mouse click: fire 3 homing missiles from the spare shoulder once locked! */
    bool firePlayerMissiles() {
        if (gameOver || spectating_ || !playerAlive()) return false;
        if (player.parts[static_cast<int>(RobotPart::Torso)].destroyed) return false;
        if (!mechLoadout.hasAnyShoulderMissile()) return false;
        if (!playerMissileLock_.isLocked() || playerMissileTargetAi_ == nullptr) return false;
        if (!damageSystem.isAlive(*playerMissileTargetAi_)) return false;

        const bool useRight = mechLoadout.hasShoulderMissile(true);
        Vector3 origins[3]{};
        for (int t = 0; t < 3; ++t) {
            origins[t] = player.rig.missileMuzzleWorld(useRight, t);
        }

        // Launch along the player's current aim angle (horizontal when aiming flat,
        // lofted upward over buildings when pitched up, or downward from high ground!).
        Vector3 launchDir = cameraController.aimDirection;
        if (Vector3LengthSqr(launchDir) < 1e-8f) {
            launchDir = Vector3{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
        } else {
            launchDir = Vector3Normalize(launchDir);
        }

        const float targetH = playerMissileTargetAi_->build().torsoTopY;
        const Vector3 targetPos = Vector3Add(
            playerMissileTargetAi_->position, Vector3{0.0f, targetH, 0.0f});

        const float missilePowerMult =
            player.powerCharge.damageMultiplierFor(ReactorChargeType::Missile);
        const int missilePowerTier =
            player.powerCharge.tierFor(ReactorChargeType::Missile);
        const bool mslT2 = mechLoadout.hasTier2ShoulderMissile();
        if (!rocketSystem.fireMissileSalvo(origins, launchDir, &player,
                                           playerMissileTargetAi_, targetPos, targetH,
                                           /*isPlayer=*/true, missilePowerMult,
                                           missilePowerTier, mslT2)) {
            return false;
        }

        player.rig.shoulderMissileLoaded = false;
        const Vector3 launchCol =
            (missilePowerTier >= 2) ? Vector3{0.72f, 0.24f, 1.0f}
                                    : ((missilePowerTier == 1) ? Vector3{1.0f, 0.52f, 0.12f}
                                                               : Vector3{1.0f, 0.36f, 0.24f});
        lighting.registerPointLight(origins[1], launchCol,
                                    5.5f, 18.0f, false, 0, false, 0.16f);
        soundSystem.playWeapon(WeaponSound::Rocket, origins[1], /*isPlayer=*/true);

        // Alert the locked enemy robot to the incoming salvo.
        for (const auto& robot : aiRobots) {
            if (robot.get() == playerMissileTargetAi_) {
                robot->notifyAttackedBy(&player, player.position);
                break;
            }
        }

        playerMissileLock_.reset();
        playerMissileTargetAi_ = nullptr;
        return true;
    }

    /** Read-only player missile lock state (diagnostics/smoke tests). */
    [[nodiscard]] const MissileLockTracker& playerMissileLock() const {
        return playerMissileLock_;
    }

    /** Right-click: launch a shoulder rocket along the crosshair ray. */
    void fireRocket() {
        if (gameOver || spectating_ || !playerAlive()) return;
        if (player.parts[static_cast<int>(RobotPart::Torso)].destroyed) return;
        const bool rightPod = mechLoadout.hasShoulderRocket(true);
        const bool leftPod = mechLoadout.hasShoulderRocket(false);
        if (!rightPod && !leftPod) return;

        const Vector3 origin = player.rig.rocketMuzzleWorld(rightPod);
        Vector3 direction = Vector3Subtract(cameraController.aimPoint, origin);
        if (Vector3LengthSqr(direction) < 1e-8f) {
            // Degenerate aim (crosshair on the pod): fire along the look ray.
            direction = cameraController.aimDirection;
        }
        if (Vector3LengthSqr(direction) < 1e-8f) {
            direction = Vector3{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
        }
        direction = Vector3Normalize(direction);
        const bool mk2Pod = mechLoadout.hasMk2ShoulderRocket();
        const bool t2Pod = mechLoadout.hasTier2ShoulderRocket();
        const float rocketPowerMult =
            player.powerCharge.damageMultiplierFor(ReactorChargeType::Rocket);
        const int rocketPowerTier =
            player.powerCharge.tierFor(ReactorChargeType::Rocket);
        if (rocketSystem.fire(origin, direction, &player, mk2Pod,
                              rocketPowerMult, rocketPowerTier, t2Pod)) {
            player.rig.shoulderRocketLoaded = false;
            const Vector3 launchCol =
                (rocketPowerTier >= 2) ? Vector3{0.72f, 0.24f, 1.0f}
                                       : Vector3{1.0f, 0.54f, 0.16f};
            lighting.registerPointLight(origin, launchCol,
                                        5.0f, 16.0f, false, 0, false, 0.14f);
            soundSystem.playWeapon(WeaponSound::Rocket, origin, /*isPlayer=*/true);
        }
        for (const auto& robot : aiRobots) {
            if (robot->teamId == player.teamId || !damageSystem.isAlive(*robot)) continue;
            const Vector3 chest = Vector3Add(
                robot->position, Vector3{0.0f, robot->build().torsoTopY, 0.0f});
            const Vector3 toBot = Vector3Subtract(chest, origin);
            const float proj = Vector3DotProduct(toBot, direction);
            if (proj > 0.0f && proj <= 220.0f) {
                const Vector3 closest = Vector3Add(origin, Vector3Scale(direction, proj));
                if (Vector3Distance(chest, closest) <= robot->build().radius + 8.0f) {
                    robot->notifyAttackedBy(&player, player.position);
                }
            }
        }
    }

    void updateHud() {
        HudTarget target;
        if (hudTargetAi_ != nullptr && aiTargetTimer_ > 0.0f) {
            for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
                target.parts[i] = hudTargetAi_->parts[i];
            }
            target.shield = damageSystem.getShield(*hudTargetAi_);
            target.maxShield = hudTargetAi_->maxShield;
            target.visible = true;
            target.ally = hudTargetAi_->teamId == player.teamId;
            target.number = aiNumber(hudTargetAi_);
            target.classTag = robotClassDesignation(hudTargetAi_->build().robotClass);
        }

        hud.update(player.parts, damageSystem.getShield(player), player.maxShield, target);

        // Top-left following allied companion sectional health icon.
        HudFollowingAlly followAlly{};
        if (companionAi_ != nullptr && damageSystem.isAlive(*companionAi_) &&
            allyFactory.isPoweredUp() &&
            allyFactory.commandMode() == AllyCommandMode::Follow) {
            followAlly.visible = true;
            followAlly.label = "ALLY SR2";
            followAlly.shield = damageSystem.getShield(*companionAi_);
            followAlly.maxShield = companionAi_->maxShield;
            for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
                followAlly.parts[i] = companionAi_->parts[i];
            }
        } else if (config.isTeamMode() && playerAlive()) {
            const AIRobot* nearestFollow = nullptr;
            int nearestNum = 1;
            float bestDistSq = 1e30f;
            int allyIdx = 0;
            for (const auto& robotPtr : aiRobots) {
                const AIRobot* bot = robotPtr.get();
                if (bot == nullptr || bot == companionAi_ || bot->teamId != kPlayerTeam) continue;
                ++allyIdx;
                if (!damageSystem.isAlive(*bot)) continue;
                if (skirmishAllyMode(bot) != AllyCommandMode::Follow) continue;
                const float dSq = Vector3DistanceSqr(player.position, bot->position);
                if (dSq < bestDistSq) {
                    bestDistSq = dSq;
                    nearestFollow = bot;
                    nearestNum = allyIdx;
                }
            }
            if (nearestFollow != nullptr) {
                followAlly.visible = true;
                followAlly.label = TextFormat("ALLY #%d", nearestNum);
                followAlly.shield = damageSystem.getShield(*nearestFollow);
                followAlly.maxShield = nearestFollow->maxShield;
                for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
                    followAlly.parts[i] = nearestFollow->parts[i];
                }
            }
        }
        hud.setFollowingAlly(followAlly);

        // Minimap sensor frame: moving robots inside the sensor range around
        // the player (or the spectated ally), reusing scratch buffer.
        {
            const bool spectated = spectating_ && spectatorAi_ != nullptr;
            const Vector3 focusPos = spectated ? spectatorAi_->position : player.position;
            const float focusYaw = spectated ? spectatorAi_->yaw : player.yaw;
            minimapBlipsScratch_.clear();
            for (size_t i = 0; i < aiRobots.size(); ++i) {
                const size_t velocityIndex = i + 1;
                if (velocityIndex >= lastTargetVelocities_.size()) break;
                const float speed =
                    Vector3Length(lastTargetVelocities_[velocityIndex]);
                if (speed < kMovingThreshold) continue;
                minimapBlipsScratch_.push_back(MinimapBlip{
                    Vector2{aiRobots[i]->position.x, aiRobots[i]->position.z},
                    aiRobots[i]->teamId == player.teamId});
            }
            hud.updateMinimap(focusPos, focusYaw, minimapBlipsScratch_);
        }

        hud.setJumpjetFuel(player.jumpjetFuel(), player.maxJumpjetFuel(),
                           player.jumpjetRegenerating());
        hud.setDashFuel(player.dashFuel(), player.maxDashFuel(),
                        player.dashRegenerating());
        float speedKmh = player.displaySpeedKmh();
        if (spectating_ && spectatorAi_ != nullptr) {
            for (size_t i = 0; i < aiRobots.size(); ++i) {
                if (aiRobots[i].get() == spectatorAi_ &&
                    i + 1 < lastTargetVelocities_.size()) {
                    speedKmh = Vector3Length(lastTargetVelocities_[i + 1]) * kUnitsPerSecToKmh;
                    break;
                }
            }
        }
        hud.setSpeedKmh(speedKmh);
        hud.setEnergy(player.energy, player.maxEnergy);
        hud.setRocketReady(rocketSystem.cooldownReady());

        // Project locked/locking missile target to screen space for the red tracking square
        // + weapons lock meter underneath.
        HudMissileLock mLock{};
        mLock.equipped = mechLoadout.hasAnyShoulderMissile();
        mLock.cooldownReady = rocketSystem.missileCooldownReady();
        if (mLock.equipped && playerMissileLock_.isActive() &&
            playerMissileTargetAi_ != nullptr && damageSystem.isAlive(*playerMissileTargetAi_)) {
            mLock.active = true;
            mLock.locked = playerMissileLock_.isLocked();
            mLock.losingLock = playerMissileLock_.losingLock;
            mLock.lockFrac = playerMissileLock_.lockFraction();
            mLock.graceFrac = playerMissileLock_.graceRemainingFraction();
            mLock.reacquireFrac = playerMissileLock_.reacquireFraction();

            const RobotBuild& tb = playerMissileTargetAi_->build();
            const Vector3 centerW = Vector3Add(
                playerMissileTargetAi_->position, Vector3{0.0f, tb.topHeight * 0.52f, 0.0f});
            const Vector3 topW = Vector3Add(
                playerMissileTargetAi_->position, Vector3{0.0f, tb.topHeight, 0.0f});
            const Vector3 botW = playerMissileTargetAi_->position;
            mLock.distance = Vector3Distance(player.position, playerMissileTargetAi_->position);

            const Vector3 camFwd = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
            const Vector3 toTarget = Vector3Subtract(centerW, camera.position);
            if (Vector3DotProduct(toTarget, camFwd) > 0.5f) {
                mLock.onScreen = true;
                mLock.screenCenter = GetWorldToScreen(centerW, camera);
                const Vector2 sTop = GetWorldToScreen(topW, camera);
                const Vector2 sBot = GetWorldToScreen(botW, camera);
                const float pixelH = std::fabs(sBot.y - sTop.y);
                mLock.boxSize = std::clamp(pixelH * 1.12f, 44.0f, 185.0f);
            }
        }
        hud.setMissileLock(mLock);
        HudPowerCharge pCharge{};
        pCharge.charging = player.powerCharge.charging;
        pCharge.chargingType = player.powerCharge.chargingType;
        pCharge.chargeFrac = player.powerCharge.chargeFraction();
        pCharge.laserTier = player.powerCharge.tierFor(ReactorChargeType::Laser);
        pCharge.laserRemaining = player.powerCharge.remainingFor(ReactorChargeType::Laser);
        pCharge.rocketTier = player.powerCharge.tierFor(ReactorChargeType::Rocket);
        pCharge.rocketRemaining = player.powerCharge.remainingFor(ReactorChargeType::Rocket);
        pCharge.missileTier = player.powerCharge.tierFor(ReactorChargeType::Missile);
        pCharge.missileRemaining = player.powerCharge.remainingFor(ReactorChargeType::Missile);
        hud.setPowerCharge(pCharge);
        if (!spectating_) {
            hud.setHitEdgeGlow(player.shieldEdgeGlow(), player.bodyEdgeGlow());
        } else {
            hud.setHitEdgeGlow(0.0f, 0.0f);
        }
        hud.setExperience(config.isSurvival(), experience.level(),
                          experience.currentExp(), experience.expToNextLevel(),
                          experience.isMaxLevel());
        const float levelUpAlpha = std::clamp(levelUpTimer_ / 0.8f, 0.0f, 1.0f);
        hud.setLevelUpBanner(levelUpTitle_, levelUpSubtitle_, levelUpAlpha);

        const RepairBaySystem::PromptInfo bayPrompt =
            (playerAlive() && !spectating_) ? repairBays.queryPrompt(player.position)
                                            : RepairBaySystem::PromptInfo{};
        const PlayerFactoryPrompt playerFacPrompt =
            (playerAlive() && !spectating_) ? queryPlayerSmallFactoryPrompt()
                                            : PlayerFactoryPrompt{};
        const AllyFactorySystem::PromptInfo allyPrompt =
            (playerAlive() && !spectating_)
                ? allyFactory.queryPrompt(player.position, companionAi_)
                : AllyFactorySystem::PromptInfo{};
        const BasementJournalSystem::PromptInfo journalPrompt =
            (playerAlive() && !spectating_)
                ? basementJournal.queryPrompt(player.position)
                : BasementJournalSystem::PromptInfo{};
        const BasementStorageSystem::PromptInfo storagePrompt =
            (playerAlive() && !spectating_)
                ? basementStorage.queryPrompt(player.position, camera.position,
                                              cameraController.aimDirection)
                : BasementStorageSystem::PromptInfo{};
        int skirmishAllyNum = 1;
        AIRobot* nearbySkirmishAlly = findNearbySkirmishAlly(&skirmishAllyNum);
        const ShippingContainerSystem::PromptInfo cratePrompt =
            (playerAlive() && !spectating_) ? shippingContainers.queryPrompt(player.position)
                                            : ShippingContainerSystem::PromptInfo{};
        if (bayPrompt.visible) {
            hud.setExaminePrompt(bayPrompt.text);
        } else if (playerFacPrompt.visible) {
            hud.setExaminePrompt(playerFacPrompt.text);
        } else if (allyPrompt.visible) {
            hud.setExaminePrompt(allyPrompt.text);
        } else if (nearbySkirmishAlly != nullptr) {
            const AllyCommandMode curM = skirmishAllyMode(nearbySkirmishAlly);
            hud.setExaminePrompt(TextFormat(
                "[E] COMMAND ALLY #%d (%s)", skirmishAllyNum,
                curM == AllyCommandMode::Sentry ? "SENTRY" : "FOLLOW"));
        } else if (journalPrompt.visible) {
            hud.setExaminePrompt(journalPrompt.text);
        } else if (storagePrompt.visible) {
            hud.setExaminePrompt(storagePrompt.text);
        } else if (cratePrompt.visible) {
            hud.setExaminePrompt(cratePrompt.text);
        } else if (examineTarget_.has_value() && playerAlive() && !spectating_) {
            if (examineTarget_->lootPartId != ItemId::None) {
                const ItemDef& pDef = Inventory::itemDef(examineTarget_->lootPartId);
                if (!inventory.canFitItem(examineTarget_->lootPartId)) {
                    hud.setExaminePrompt(TextFormat(
                        "[E] NEED %d SLOTS & %.1ft FOR %s",
                        pDef.slotCost, pDef.unitWeightTons, pDef.name));
                } else {
                    hud.setExaminePrompt(TextFormat(
                        "[E] LOOT %s (%.1ft | %d SLOT%s)",
                        pDef.name, pDef.unitWeightTons, pDef.slotCost,
                        pDef.slotCost == 1 ? "" : "S"));
                }
            } else if (examineTarget_->kind == SalvageSystem::PieceKind::DroppedRifle) {
                const ItemDef& rDef = Inventory::itemDef(ItemId::LaserRifle);
                if (inventory.usedSlotCount() >= Inventory::kSlotCount ||
                    inventory.remainingCapacityTons() + 1e-4f < rDef.unitWeightTons) {
                    hud.setExaminePrompt("[E] CARGO FULL - NEED 1 SLOT & 0.8t");
                } else {
                    hud.setExaminePrompt(TextFormat(
                        "[E] PICK UP %s (%.1ft)",
                        SalvageSystem::pieceLabel(examineTarget_->kind),
                        rDef.unitWeightTons));
                }
            } else if (inventory.isFullFor(ItemId::ScrapMetal)) {
                hud.setExaminePrompt("[E] CARGO FULL (10.0 / 10.0 TONS)");
            } else {
                hud.setExaminePrompt(TextFormat(
                    "[E] EXAMINE %s (%.1ft SCRAP METAL)",
                    SalvageSystem::pieceLabel(examineTarget_->kind),
                    examineTarget_->scrapTons));
            }
        } else {
            hud.setExaminePrompt("");
        }
        const float toastAlpha = std::clamp(salvageToastTimer_ / 0.6f, 0.0f, 1.0f);
        hud.setSalvageToast(salvageToast_, toastAlpha);

        if (config.isTeamMode()) {
            const int alliesAlive =
                (playerAlive() ? 1 : 0) + aliveAiCount(kPlayerTeam);
            const int alliesTotal = 1 + config.alliedAiCount;
            const int enemiesAlive = aliveAiCount(kEnemyTeam);
            hud.setMatchStatus(true, true, alliesAlive, alliesTotal, enemiesAlive,
                               config.enemyAiCount, 0, 0);
        } else if (config.isFfa() || config.isSurvival()) {
            const int alive = (playerAlive() ? 1 : 0) + totalAliveAi();
            hud.setMatchStatus(true, false, 0, 0, 0, 0, alive, 1 + config.aiCount());
        } else {
            hud.setMatchStatus(false, false, 0, 0, 0, 0, 0, 0);
        }

        hud.setSpectator(spectating_,
                         spectatorAi_ != nullptr ? aiNumber(spectatorAi_) : 0);
    }

    struct PlayerFactoryPrompt {
        bool visible = false;
        const char* factoryName = "SMALL ROBOT FACTORY";
        std::string text;
    };

    /** Query whether the player is standing inside any operational Small Robot Factory. */
    [[nodiscard]] PlayerFactoryPrompt queryPlayerSmallFactoryPrompt() const {
        PlayerFactoryPrompt info{};
        if (cityLayout.basement.enabled && cityLayout.basement.hasSmallRobotFactory) {
            const Vector3 fp = cityLayout.basement.factorySpawnPos;
            if (std::fabs(player.position.y - fp.y) < 5.0f &&
                Vector3Distance(player.position, fp) <= 18.0f) {
                info.visible = true;
                info.factoryName = "BASEMENT SMALL ROBOT FACTORY";
                info.text = "[E] ACCESS SMALL ROBOT FACTORY TERMINAL";
                return info;
            }
        }
        if (militaryBase.isOperational()) {
            const Vector3 fp = militaryBase.smallFactoryPad();
            if (std::fabs(player.position.y - fp.y) < 6.0f &&
                Vector3Distance(player.position, fp) <= 26.0f) {
                info.visible = true;
                info.factoryName = "NORTH SMALL ROBOT FACTORY";
                info.text = "[E] ACCESS NORTH SMALL ROBOT FACTORY";
                return info;
            }
        }
        if (southMilitaryBase.isOperational()) {
            const Vector3 fp = southMilitaryBase.smallFactoryPad();
            if (std::fabs(player.position.y - fp.y) < 6.0f &&
                Vector3Distance(player.position, fp) <= 26.0f) {
                info.visible = true;
                info.factoryName = "SOUTH SMALL ROBOT FACTORY";
                info.text = "[E] ACCESS SOUTH SMALL ROBOT FACTORY";
                return info;
            }
        }
        return info;
    }

    const AIRobot* debugFocusAi() const {
        if (const AIRobot* hit = cameraController.hitRobot()) return hit;
        const AIRobot* nearest = nullptr;
        float nearestDistance = 1e30f;
        for (const auto& robot : aiRobots) {
            if (!damageSystem.isAlive(*robot)) continue;
            const float distance = distanceXz(player.position, robot->position);
            if (distance < nearestDistance) {
                nearestDistance = distance;
                nearest = robot.get();
            }
        }
        return nearest;
    }

    void frame(float dt) {
        lastFrameDt_ = dt;
        soundSystem.setMuted(smokeMode);
        soundSystem.setListener(camera);
        const bool uiCapturesMouse =
            mechLoadout.isOpen() || repairBays.isModalOpen() ||
            allyFactory.isAnyModalOpen() || isSkirmishAllyMenuOpen() ||
            basementJournal.isModalOpen() ||
            basementStorage.isModalOpen() || inventory.isOpen();
        if (!smokeMode) {
            input.update(!uiCapturesMouse, dt);
            if (uiCapturesMouse) InputManager::updateMenuGamepadCursor(dt);
        }

        // Shared helper: process right-click inventory dropdown menu (works both
        // when viewing [I] Inventory standalone and alongside [U] Mech Loadout).
        const auto handleInventoryDropdown = [&]() -> bool {
            if (!inventory.isOpen()) return false;
            int slotIdx = -1;
            const Inventory::ContextAction action =
                inventory.handleContextMenuInput(&slotIdx);
            if (action == Inventory::ContextAction::None) return false;
            std::string toast;
            if (action == Inventory::ContextAction::Equip) {
                if (mechLoadout.equipBestSlotFromInventory(
                        slotIdx, inventory, player, &toast,
                        mechLoadout.isFactoryTerminalOpen())) {
                    syncSkillsToSystems(/*preserveCurrentHp=*/false);
                }
            } else if (action == Inventory::ContextAction::Scrap) {
                inventory.scrapSlot(slotIdx, &toast);
            }
            if (!toast.empty()) {
                salvageToast_ = std::move(toast);
                salvageToastTimer_ = 2.6f;
            }
            return true;
        };

        // While a Repair Bay 2D popup is open, freeze combat & let the player
        // interact with the Damaged Facility buttons or 0-100% Repair Slider.
        if (repairBays.isModalOpen()) {
            repairBays.updateUi(player, inventory, &lighting);
            std::string toast;
            if (repairBays.consumeToast(toast)) {
                salvageToast_ = std::move(toast);
                salvageToastTimer_ = 2.8f;
            }
            salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
            hud.setPointerLocked(true);  // hide "CLICK TO PLAY" behind modal UI
            updateHud();
            return;
        }

        // While Basement Ally Factory Assembly Terminal or Live Ally Command Menu is open,
        // freeze combat & let the player drag parts, POWER UP, or command the ally!
        if (allyFactory.isAnyModalOpen()) {
            const bool wasTerminalOpen = allyFactory.isTerminalOpen();
            std::string toast;
            const AllyFactorySystem::UiAction act = allyFactory.updateUi(inventory, &toast);
            if (!toast.empty()) {
                salvageToast_ = std::move(toast);
                salvageToastTimer_ = 2.8f;
            }
            if (act == AllyFactorySystem::UiAction::PowerUpAlly) {
                spawnCompanionAlly(nullptr, allyFactory.factoryFacingYaw(),
                                   AllyCommandMode::Follow);
                inventory.setOpen(false);
                salvageToast_ = "ALLY SR2 POWERED UP  |  MODE: FOLLOW";
                salvageToastTimer_ = 3.2f;
            } else if (act == AllyFactorySystem::UiAction::CommandFollow &&
                       companionAi_ != nullptr) {
                allyFactory.setCommandMode(AllyCommandMode::Follow);
                companionAi_->setCompanionMode(true, AllyCommandMode::Follow, player.position,
                                               lastPlayerTarget_, allyFactory.factoryPos());
                salvageToast_ = "ALLY SR2: FOLLOWING PLAYER";
                salvageToastTimer_ = 2.4f;
            } else if (act == AllyFactorySystem::UiAction::CommandSentry &&
                       companionAi_ != nullptr) {
                allyFactory.setCommandMode(AllyCommandMode::Sentry);
                companionAi_->setCompanionMode(true, AllyCommandMode::Sentry, player.position,
                                               lastPlayerTarget_, allyFactory.factoryPos());
                salvageToast_ = "ALLY SR2: SENTRY MODE (HOLDING POSITION)";
                salvageToastTimer_ = 2.4f;
            } else if (act == AllyFactorySystem::UiAction::CommandReturnToFactory &&
                       companionAi_ != nullptr) {
                allyFactory.setCommandMode(AllyCommandMode::ReturningToFactory);
                companionAi_->setCompanionMode(true, AllyCommandMode::ReturningToFactory,
                                               player.position, nullptr,
                                               allyFactory.factoryPos());
                salvageToast_ = "ALLY SR2: RETURNING TO BASEMENT FACTORY";
                salvageToastTimer_ = 2.8f;
            } else if (wasTerminalOpen && !allyFactory.isTerminalOpen()) {
                inventory.setOpen(false);
            }
            salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
            hud.setPointerLocked(true);
            updateHud();
            return;
        }

        // While the Skirmish Allied AI Command Menu is open, freeze combat & handle commands.
        if (isSkirmishAllyMenuOpen()) {
            updateSkirmishAllyMenu();
            salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
            hud.setPointerLocked(true);
            updateHud();
            return;
        }

        // While the Command Room Journal Console menu is open, freeze combat & handle UI.
        if (basementJournal.isModalOpen()) {
            basementJournal.updateUi();
            salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
            hud.setPointerLocked(true);
            updateHud();
            return;
        }

        // While a West Basement Storage Container transfer overlay is open, freeze
        // combat & let the player transfer items between Cargo Inventory and Storage.
        if (basementStorage.isModalOpen()) {
            std::string toast;
            basementStorage.updateUi(inventory, &toast);
            if (!toast.empty()) {
                salvageToast_ = std::move(toast);
                salvageToastTimer_ = 2.6f;
            }
            if (!basementStorage.isModalOpen()) {
                inventory.setOpen(false);
            }
            salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
            hud.setPointerLocked(true);
            updateHud();
            return;
        }

        if (!gameOver && playerAlive() && input.lightsToggled()) {
            togglePlayerLights(/*showToast=*/true);
            input.setLightsToggleState(false);
        }

        // Toggle [U] Mech Loadout overlay (auto-opens Inventory side-by-side
        // so weapons can be dragged straight into hand/shoulder slots).
        // When inside a Small Robot Factory terminal, [U] validates exit cleanly.
        if (!gameOver && input.loadoutToggled()) {
            if (mechLoadout.isFactoryTerminalOpen()) {
                std::string toast;
                if (mechLoadout.requestCloseFactoryTerminal(&toast)) {
                    inventory.setOpen(false);
                }
                if (!toast.empty()) {
                    salvageToast_ = std::move(toast);
                    salvageToastTimer_ = 2.6f;
                }
            } else {
                const bool nextOpen = !mechLoadout.isOpen();
                mechLoadout.setOpen(nextOpen);
                inventory.setOpen(nextOpen);
                if (nextOpen) {
                    worldMap.setOpen(false);
                    if (!smokeMode) input.releasePointerLock();
                }
            }
        }

        // While [U] Mech Loadout / Skills overlay or Small Robot Factory Refit Terminal
        // is open, freeze combat & let mouse drag parts/weapons, right-click inventory
        // items, switch tabs, or invest skill points.
        if (mechLoadout.isOpen()) {
            const bool wasFactoryTerm = mechLoadout.isFactoryTerminalOpen();
            const bool dropdownConsumed = handleInventoryDropdown();
            if (!dropdownConsumed) {
                std::string toast;
                const bool uiChanged = mechLoadout.updateUi(player, inventory, &toast, &skills);
                if (uiChanged) {
                    syncSkillsToSystems(/*preserveCurrentHp=*/false);
                }
                if (!toast.empty()) {
                    salvageToast_ = std::move(toast);
                    salvageToastTimer_ = 2.6f;
                }
            }
            if (wasFactoryTerm && !mechLoadout.isFactoryTerminalOpen()) {
                inventory.setOpen(false);
            }
            salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
            hud.setPointerLocked(true);  // hide "CLICK TO PLAY" behind overlay
            updateHud();
            return;
        }

        // Toggle right-hand-side 2D RPG inventory overlay on [I] and full
        // 2D World Map overlay on [M]. Opening Inventory unlocks the cursor so
        // the player can right-click weapons/parts to equip or scrap them.
        if (!gameOver && input.inventoryToggled()) {
            inventory.toggleOpen();
            if (inventory.isOpen() && !smokeMode) {
                input.releasePointerLock();
            }
        }
        if (!gameOver && input.worldMapToggled()) {
            worldMap.toggleOpen();
        }

        if (inventory.isOpen()) {
            (void)handleInventoryDropdown();
        }

        damageSystem.update(dt);
        if (!repairBays.isBusy() && !inventory.isOpen()) {
            cameraController.updateLook(dt);
        }

        if (playerAlive() && !spectating_) {
            if (repairBays.isBusy()) {
                repairBays.update(dt, player, cameraController, arena, &lighting);
            } else {
                player.update(dt, input, cameraController.yaw, cameraController.aimPoint);
                input.notifyGrounded(player.grounded());
                repairBays.collide(player.position, kRobotRadius,
                                   player.rig.build().topHeight);
                player.rig.position = player.position;
                repairBays.update(dt, player, cameraController, arena, &lighting);
            }
            std::string toast;
            if (repairBays.consumeToast(toast)) {
                salvageToast_ = std::move(toast);
                salvageToastTimer_ = 2.8f;
            }
            worldMap.revealAround(player.position);
        }
        // Sync camera to current-frame player rig immediately after movement
        // so first-person view never lags behind the robot's head.
        cameraController.syncTransformAndAim();
        if (playerAlive() && !spectating_ && !repairBays.isBusy()) {
            player.syncAimPitch(cameraController.aimPoint);
        }

        playerFireCooldown_ = std::max(0.0f, playerFireCooldown_ - dt);
        if (!gameOver && playerAlive() && !spectating_ && !repairBays.isBusy() &&
            !inventory.isOpen() && input.fireHeld() && playerFireCooldown_ <= 0.0f) {
            firePlayerVolley();
            playerFireCooldown_ = kPlayerFireCooldown;
        }

        // Right-click: shoulder rocket (edge-triggered; suppressed while
        // viewing inventory so RMB opens the item dropdown instead).
        if (!gameOver && playerAlive() && !spectating_ && !repairBays.isBusy() &&
            !inventory.isOpen() && input.rocketPressed()) {
            fireRocket();
        }

        // Shoulder-mounted homing missile lock-on (1.0s lock, 1.0s re-acquire)
        // + Middle-mouse click to fire a 3-missile salvo once locked!
        updatePlayerMissileLock(dt);
        if (!gameOver && playerAlive() && !spectating_ && !repairBays.isBusy() &&
            !inventory.isOpen() && input.missilePressed()) {
            firePlayerMissiles();
        }

        aiTargetTimer_ = std::max(0.0f, aiTargetTimer_ - dt);
        if (aiTargetTimer_ <= 0.0f) hudTargetAi_ = nullptr;

        tacticalMap.refreshIfNeeded(damageSystem.navigationRevision(), &damageSystem);

        // Team matches: relocate the shared search area to a random spot on
        // the opposite side of the map (mirrored through the map center with
        // a random jitter) so teams sweep across the arena.
        if (config.isTeamMode() && !gameOver) {
            const int teamIds[2] = {kPlayerTeam, kEnemyTeam};
            for (int t = 0; t < 2; ++t) {
                teamSearchRelocateTimer_[t] -= dt;
                if (teamSearchRelocateTimer_[t] > 0.0f) continue;
                teamSearchRelocateTimer_[t] = kSearchRelocateInterval;
                Vector3 next = Vector3Negate(teamSearchCenters_[t]);
                next.x += static_cast<float>(GetRandomValue(-3000, 3000)) / 100.0f;
                next.z += static_cast<float>(GetRandomValue(-3000, 3000)) / 100.0f;
                next.x = std::max(-140.0f, std::min(140.0f, next.x));
                next.z = std::max(-140.0f, std::min(140.0f, next.z));
                if (const auto snapped = tacticalMap.snapToWalkable(next)) {
                    teamSearchCenters_[t] = *snapped;
                    for (auto& robot : aiRobots) {
                        if (robot->teamId == teamIds[t]) {
                            robot->setSearchCenter(teamSearchCenters_[t]);
                        }
                    }
                }
            }
        }

        if (!gameOver) {
            const double aiStart = profileEnabled_ ? GetTime() : 0.0;
            // Budget full A* searches per frame so 20+ simultaneous fighters
            // never cause pathfinding CPU spikes (direct-line moves bypass A*).
            tacticalMap.beginFrame(4);
            const std::vector<AiTargetSnapshot>& targets = buildTargets();

            // Crowd-aware Active think scaling: keep the closest 8 living AI
            // robots at full 10 Hz responsiveness and step further crowd
            // fighters to 5 Hz so massive multi-robot brawls stay smooth.
            activeAiRankScratch_.clear();
            activeAiRankScratch_.reserve(aiRobots.size());
            for (const auto& robot : aiRobots) {
                if (!damageSystem.isAlive(*robot)) continue;
                const float dx = robot->position.x - player.position.x;
                const float dz = robot->position.z - player.position.z;
                activeAiRankScratch_.emplace_back(dx * dx + dz * dz, robot.get());
            }
            if (activeAiRankScratch_.size() > 8) {
                std::nth_element(
                    activeAiRankScratch_.begin(),
                    activeAiRankScratch_.begin() + 8,
                    activeAiRankScratch_.end(),
                    [](const auto& a, const auto& b) { return a.first < b.first; });
                for (size_t i = 0; i < activeAiRankScratch_.size(); ++i) {
                    activeAiRankScratch_[i].second->setCrowdThinkScale(i < 8 ? 1.0f : 2.0f);
                }
            } else {
                for (const auto& entry : activeAiRankScratch_) {
                    entry.second->setCrowdThinkScale(1.0f);
                }
            }

            // Keep live player-assembled SR2 companion synced with player position,
            // current priority target, and factory-return docking check.
            if (lastPlayerTarget_ != nullptr && !damageSystem.isAlive(*lastPlayerTarget_)) {
                lastPlayerTarget_ = nullptr;
            }
            if (playerMissileTargetAi_ != nullptr &&
                damageSystem.isAlive(*playerMissileTargetAi_)) {
                lastPlayerTarget_ = playerMissileTargetAi_;
            }
            if (companionAi_ != nullptr && damageSystem.isAlive(*companionAi_)) {
                companionAi_->setCompanionMode(true, allyFactory.commandMode(),
                                               player.position, lastPlayerTarget_,
                                               allyFactory.factoryPos());
            }
            syncSkirmishAllies();

            for (const auto& robot : aiRobots) {
                robot->update(dt, targets);
                if (damageSystem.isAlive(*robot)) {
                    repairBays.collide(robot->position, robot->build().radius,
                                       robot->build().topHeight);
                    robot->rig.position = robot->position;
                }
                if (gameOver) break;
            }
            if (companionAi_ != nullptr && companionAi_->hasReachedFactoryHome()) {
                dockCompanionAllyToFactory();
                salvageToast_ = "ALLY SR2 DOCKED AT FACTORY - READY FOR PART CHANGES";
                salvageToastTimer_ = 3.2f;
            }
            if (spectating_) {
                cameraController.syncTransformAndAim();
            }
            if (profileEnabled_) profileAiTime_ += GetTime() - aiStart;
        }

        const double systemsStart = profileEnabled_ ? GetTime() : 0.0;
        // Build living robot position list ONCE per frame instead of 3x!
        const auto& cachedRobotPositions = robotPositions();
        debrisSystem.update(dt, cachedRobotPositions);
        laserSystem.update(dt);
        rocketSystem.setRocketPodUpgraded(mechLoadout.hasMk2ShoulderRocket());
        rocketSystem.setRocketPodTier2(mechLoadout.hasTier2ShoulderRocket());
        rocketSystem.setMissilePodTier2(mechLoadout.hasTier2ShoulderMissile());
        rocketSystem.update(dt);
        shippingContainers.update(dt);
        player.rig.shoulderRocketLoaded = rocketSystem.cooldownReady() >= 0.999f;
        player.rig.shoulderMissileLoaded = rocketSystem.missileCooldownReady() >= 0.999f;
        collapseSystem.update(dt, collapseRobots);
        salvageSystem.update(dt, &arena);
        updateReactorPowerCharges(dt);
        arena.updateBasement(dt, cachedRobotPositions);
        if ((militaryBase.isOperational() || southMilitaryBase.isOperational()) && !gameOver) {
            turretTargetsScratch_.clear();
            if (playerAlive()) {
                turretTargetsScratch_.push_back(MilitaryBaseSystem::TurretTarget{
                    player.position, player.teamId, player.rig.build().topHeight * 0.62f});
            }
            for (const auto& r : aiRobots) {
                if (!damageSystem.isAlive(*r)) continue;
                turretTargetsScratch_.push_back(MilitaryBaseSystem::TurretTarget{
                    r->position, r->teamId, r->build().topHeight * 0.58f});
            }
            if (militaryBase.isOperational()) {
                const auto built = militaryBase.update(
                    dt, player.position, playerAlive(), cachedRobotPositions, arena,
                    &tacticalMap, &laserSystem, &debrisSystem, &lighting, &soundSystem,
                    &turretTargetsScratch_);
                for (const MilitaryBaseSystem::CompletedOrder& order : built) {
                    spawnFactoryReplacement(order, militaryBase.spec().teamId);
                }
            }
            if (southMilitaryBase.isOperational()) {
                const auto built = southMilitaryBase.update(
                    dt, player.position, playerAlive(), cachedRobotPositions, arena,
                    &tacticalMap, &laserSystem, &debrisSystem, &lighting, &soundSystem,
                    &turretTargetsScratch_);
                for (const MilitaryBaseSystem::CompletedOrder& order : built) {
                    spawnFactoryReplacement(order, southMilitaryBase.spec().teamId);
                }
            }
        }
        salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
        levelUpTimer_ = std::max(0.0f, levelUpTimer_ - dt);
        if (playerAlive() && !spectating_ && !repairBays.isBusy()) {
            examineTarget_ = salvageSystem.findExamineTarget(
                player.position, camera.position, cameraController.aimDirection);
            if (input.interactPressed()) {
                const RepairBaySystem::PromptInfo bayPrompt =
                    repairBays.queryPrompt(player.position);
                const PlayerFactoryPrompt playerFacPrompt =
                    queryPlayerSmallFactoryPrompt();
                const AllyFactorySystem::PromptInfo allyPrompt =
                    allyFactory.queryPrompt(player.position, companionAi_);
                const BasementJournalSystem::PromptInfo journalPrompt =
                    basementJournal.queryPrompt(player.position);
                const BasementStorageSystem::PromptInfo storagePrompt =
                    basementStorage.queryPrompt(player.position, camera.position,
                                                cameraController.aimDirection);
                if (bayPrompt.visible) {
                    if (repairBays.tryInteract(player, inventory) && !smokeMode) {
                        input.releasePointerLock();
                    }
                    std::string toast;
                    if (repairBays.consumeToast(toast)) {
                        salvageToast_ = std::move(toast);
                        salvageToastTimer_ = 2.8f;
                    }
                } else if (playerFacPrompt.visible) {
                    mechLoadout.openFactoryTerminal(playerFacPrompt.factoryName);
                    inventory.setOpen(true);
                    worldMap.setOpen(false);
                    if (!smokeMode) input.releasePointerLock();
                } else if (allyPrompt.visible) {
                    if (allyPrompt.isAllyRobot) {
                        allyFactory.openAllyMenu();
                        if (!smokeMode) input.releasePointerLock();
                    } else if (allyPrompt.isSpareCache) {
                        if (allyFactory.collectSparePartsCache(inventory, &salvageToast_)) {
                            salvageToastTimer_ = 3.4f;
                        } else if (!salvageToast_.empty()) {
                            salvageToastTimer_ = 2.8f;
                        }
                    } else {
                        allyFactory.openTerminal();
                        inventory.setOpen(true);
                        worldMap.setOpen(false);
                        if (!smokeMode) input.releasePointerLock();
                    }
                } else if (int skAllyNum = 1; AIRobot* skAlly = findNearbySkirmishAlly(&skAllyNum)) {
                    openSkirmishAllyMenu(skAlly, skAllyNum);
                    if (!smokeMode) input.releasePointerLock();
                } else if (journalPrompt.visible) {
                    basementJournal.openJournal();
                    worldMap.setOpen(false);
                    if (!smokeMode) input.releasePointerLock();
                } else if (storagePrompt.visible) {
                    basementStorage.openContainer(storagePrompt.containerIndex);
                    inventory.setOpen(true);
                    worldMap.setOpen(false);
                    if (!smokeMode) input.releasePointerLock();
                } else if (shippingContainers.tryInteract(player.position, inventory,
                                                          &salvageToast_, &lighting)) {
                    salvageToastTimer_ = 3.2f;
                } else if (examineTarget_.has_value()) {
                    salvageSystem.examine(*examineTarget_, inventory, &salvageToast_);
                    salvageToastTimer_ = 2.6f;
                    examineTarget_ = salvageSystem.findExamineTarget(
                        player.position, camera.position, cameraController.aimDirection);
                }
            }
        } else {
            examineTarget_.reset();
        }
        if (profileEnabled_) profileSystemsTime_ += GetTime() - systemsStart;

        reticle.update(cameraController.hitEnemy, cameraController.hitAlly,
                       cameraController.aimSwayPixels);
        hud.setPointerLocked(smokeMode || input.isPointerLocked() ||
                             input.isGamepadConnected() || inventory.isOpen());
        updateHud();
        updateAutoRenderScale(GetFrameTime());
        jetFlamePhase_ += player.jumpjetActive() ? dt : 0.0f;
        lighting.update(dt);
        // Activation order = fill priority: the reserved player lights and
        // in-radius enemy headlights claim slots first, then the static world
        // lights (lamps, fixtures) fill what remains of the managed budget.
        updateHeadlights();
        streetLights.update(dt, camera.position);
        fixtureRefreshTimer_ -= dt;
        if (fixtureRefreshTimer_ <= 0.0f) {
            fixtureRefreshTimer_ = kFixtureRefreshInterval;
            refreshFixtureLights(camera.position);
        }

        if (profileEnabled_) {
            profileWindow_ += dt;
            ++profileWindowFrames_;
            if (profileWindow_ >= 2.0) {
                const double toMs = 1000.0 / std::max(1, profileWindowFrames_);
                const int rw =
                    renderScale3D_ < 0.999f
                        ? std::max(160, static_cast<int>(std::lround(GetScreenWidth() * renderScale3D_)))
                        : GetScreenWidth();
                const int rh =
                    renderScale3D_ < 0.999f
                        ? std::max(90, static_cast<int>(std::lround(GetScreenHeight() * renderScale3D_)))
                        : GetScreenHeight();
                TraceLog(LOG_INFO,
                         "profile: %.2f ms/frame | ai %.2f | systems %.2f | "
                         "draw %.2f (world %.2f scene %.2f present %.2f) | "
                         "scale %.0f%% (%dx%d) | "
                         "chunks %d (mid %d, det %d) instProps %d (%d dc) | "
                         "rigBoxes %d cachedBld %d cubes %d lights %d (up %d, maxTile %d, dyn %d) | frames %d",
                         profileWindow_ * 1000.0 / std::max(1, profileWindowFrames_),
                         profileAiTime_ * toMs, profileSystemsTime_ * toMs,
                         profileDrawTime_ * toMs, profileDrawWorld_ * toMs,
                         profileDrawScene_ * toMs, profileDrawPresent_ * toMs,
                         renderScale3D_ * 100.0f, rw, rh,
                         cityChunks.lastDrawnChunks(), cityChunks.lastMidLodChunks(),
                         cityChunks.lastDetachedDrawn(),
                         instancedProps.lastDrawnInstances(), instancedProps.lastDrawCalls(),
                         lastFrameRigBoxes_, lastFrameCachedBuildings_,
                         lighting.cubesDrawn(), lighting.activeLightCount(),
                         lighting.uploadedLights(), lighting.lastMaxLightsPerTile(),
                         lighting.dynamicLightCount(),
                         profileWindowFrames_);
                profileWindow_ = 0.0;
                profileWindowFrames_ = 0;
                profileAiTime_ = 0.0;
                profileSystemsTime_ = 0.0;
                profileDrawTime_ = 0.0;
                profileDrawWorld_ = 0.0;
                profileDrawScene_ = 0.0;
                profileDrawPresent_ = 0.0;
            }
        }
    }

    void drawPlayerJumpjet() const {
        if (!player.jumpjetActive() || player.rig.jumpjetBlend <= 0.01f) return;

        const float strength = player.rig.jumpjetBlend;
        for (const bool left : {true, false}) {
            const Vector3 nozzle = player.rig.footWorld(left);
            const float flicker =
                0.82f + 0.12f * std::sin(jetFlamePhase_ * 37.0f + (left ? 0.0f : 1.9f)) +
                0.06f * std::sin(jetFlamePhase_ * 61.0f + (left ? 2.4f : 0.7f));
            const float length = (0.55f + 0.45f * flicker) * (0.55f + 0.45f * strength);
            const float width = 0.22f * (0.75f + 0.25f * strength);

            lighting.drawCube(
                Vector3{nozzle.x, nozzle.y - length * 0.5f + 0.10f, nozzle.z},
                Vector3{width, length, width}, ColorHex(0xff6a12), 0.0f, true, 1.35f);
            lighting.drawCube(
                Vector3{nozzle.x, nozzle.y - length * 0.72f + 0.10f, nozzle.z},
                Vector3{width * 0.56f, length * 0.52f, width * 0.56f}, ColorHex(0xffe08a),
                0.0f, true, 1.8f);
        }
    }

    /**
     * Horizontal jet streaks trailing behind a dashing robot's feet — the
     * jumpjet flame pattern laid flat along -dashDir, length riding dashBlend.
     * Drawn in the batched emissive-cube world pass (no per-robot draw calls).
     */
    void drawDashTrails() const {
        const float time = lighting.time();
        const auto trail = [&](const RobotRig& rig, const Vector3& dashDir) {
            const float strength = rig.dashBlend;
            if (strength <= 0.05f || Vector3LengthSqr(dashDir) < 1e-6f) return;
            const Vector3 back = Vector3Normalize(Vector3{-dashDir.x, 0.0f, -dashDir.z});
            const float yaw = std::atan2(back.x, back.z);
            for (const bool left : {true, false}) {
                const Vector3 nozzle = rig.footWorld(left);
                const float flicker =
                    0.85f + 0.14f * std::sin(time * 43.0f + (left ? 0.0f : 1.7f)) +
                    0.07f * std::sin(time * 71.0f + (left ? 2.6f : 0.9f));
                const float length = (1.1f + 0.7f * flicker) * strength;
                const float width = 0.20f + 0.06f * strength;
                const Vector3 center = Vector3Add(
                    nozzle, Vector3Scale(back, length * 0.5f + 0.25f));
                // Outer plume + hot core, laid horizontally behind the foot.
                lighting.drawCube(Vector3{center.x, center.y - 0.06f, center.z},
                                  Vector3{width, width, length}, ColorHex(0xff6a12),
                                  yaw, true, 1.3f);
                lighting.drawCube(Vector3{center.x, center.y - 0.06f, center.z},
                                  Vector3{width * 0.55f, width * 0.55f, length * 0.72f},
                                  ColorHex(0xffe08a), yaw, true, 1.75f);
            }
        };
        if (player.dashing()) trail(player.rig, player.dashDirection());
        for (const auto& robot : aiRobots) {
            if (robot->dashing()) trail(robot->rig, robot->dashDirection());
        }
    }

    /** Capture a complete persistent snapshot of the current match for SaveSystem. */
    [[nodiscard]] GameSaveData captureSaveData() const {
        GameSaveData data;
        data.version = SaveSystem::kSaveVersion;
        data.timestamp = SaveSystem::currentTimestamp();
        data.config = config;
        data.aliveEnemies = aliveAiCount(kEnemyTeam);
        int totalEnemies = 0;
        for (const auto& bot : aiRobots) {
            if (bot->teamId == kEnemyTeam) ++totalEnemies;
        }
        data.totalEnemies = totalEnemies;

        data.playerPosition = player.position;
        data.playerYaw = player.yaw;
        data.playerPelvisYaw = player.rig.pelvisYaw;
        data.cameraPitch = cameraController.pitch;
        data.firstPerson = cameraController.firstPerson;
        data.playerHealth = player.health;
        data.playerShield = player.shield;
        data.playerEnergy = player.energy;
        data.jumpjetFuel = player.jumpjetFuel();
        data.dashFuel = player.dashFuel();
        for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
            data.playerParts[i] = player.parts[i];
        }
        data.playerArmDestroyed[0] = player.rig.armDestroyed[0];
        data.playerArmDestroyed[1] = player.rig.armDestroyed[1];
        data.playerLegDestroyed[0] = player.rig.legDestroyed[0];
        data.playerLegDestroyed[1] = player.rig.legDestroyed[1];

        data.inventorySlots = inventory.slots();

        data.aiRobots.reserve(aiRobots.size());
        std::unordered_map<const AIRobot*, int> savedAiIdx;
        for (const auto& bot : aiRobots) {
            if (bot.get() == companionAi_) continue;  // saved separately in allyFactoryState
            savedAiIdx.emplace(bot.get(), static_cast<int>(data.aiRobots.size()));
            SavedAiRobot ai;
            ai.robotClass = bot->build().robotClass;
            ai.teamId = bot->teamId;
            ai.position = bot->position;
            ai.yaw = bot->yaw;
            ai.pelvisYaw = bot->rig.pelvisYaw;
            ai.health = bot->health;
            ai.shield = bot->shield;
            ai.energy = bot->energy;
            ai.deathCause = bot->deathCause();
            ai.visible = bot->rig.visible;
            ai.armDestroyed[0] = bot->rig.armDestroyed[0];
            ai.armDestroyed[1] = bot->rig.armDestroyed[1];
            ai.legDestroyed[0] = bot->rig.legDestroyed[0];
            ai.legDestroyed[1] = bot->rig.legDestroyed[1];
            for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
                ai.parts[i] = bot->parts[i];
            }
            data.aiRobots.push_back(ai);
        }

        const auto ownerIndexOf = [&](const AIRobot* owner) -> int {
            const auto it = savedAiIdx.find(owner);
            return (it != savedAiIdx.end()) ? it->second : -1;
        };
        for (const SalvageSystem::SalvageWreck& w : salvageSystem.wrecks()) {
            data.wrecks.push_back(SavedWreck{
                ownerIndexOf(w.owner), w.deathCause, w.scrapRemaining, w.collected,
                w.reactorType, w.reactorConsumed, w.lootPartId, w.lootPartCollected});
        }
        for (const SalvageSystem::SalvagePiece& p : salvageSystem.pieces()) {
            data.salvagePieces.push_back(SavedPiece{
                p.wreckIndex, p.kind, p.position, p.velocity, p.rotation, p.spin,
                p.yaw, p.fallPitch, p.fallAngularVel, p.fallSign, p.restRadius, p.settled});
        }

        for (size_t bIdx = 0; bIdx < buildings.size(); ++bIdx) {
            const auto& pieces = buildings[bIdx].pieces;
            for (size_t pIdx = 0; pIdx < pieces.size(); ++pIdx) {
                if (pieces[pIdx] && pieces[pIdx]->health <= 0.0f) {
                    data.destroyedBuildingPieces.emplace_back(
                        static_cast<int>(bIdx), static_cast<int>(pIdx));
                }
            }
        }
        data.repairBayDamaged = repairBays.captureDamagedStates();
        data.lootContainers = shippingContainers.captureLootStates();
        data.hasAllyFactoryState = allyFactory.enabled();
        if (data.hasAllyFactoryState) {
            data.allyFactoryState = allyFactory.captureState(companionAi_);
        }
        data.hasPowerChargeState = true;
        for (int i = 0; i < 3; ++i) {
            data.playerPowerTier[i] = player.powerCharge.tier[i];
            data.playerPowerTimer[i] = player.powerCharge.timer[i];
        }
        data.basementStorageContainers = basementStorage.captureState();
        data.mapRevealPoints = worldMap.revealPoints();
        data.playerLevel = experience.level();
        data.playerExp = experience.currentExp();
        data.playerTotalExp = experience.totalExp();
        data.playerLeftHand = mechLoadout.leftHand();
        data.playerRightHand = mechLoadout.rightHand();
        data.playerLeftShoulder = mechLoadout.leftShoulder();
        data.playerRightShoulder = mechLoadout.rightShoulder();
        data.hasDashUnit = true;
        data.playerDashUnit = mechLoadout.dashUnit();
        data.hasPlayerChassisParts = true;
        data.playerChassisParts = mechLoadout.captureChassisAndInternalParts();
        if (militaryBase.enabled()) {
            data.baseTurretDestroyed = militaryBase.captureTurretDestroyed();
            for (const MilitaryBaseSystem::ProductionOrder& o : militaryBase.productionQueue()) {
                data.factoryOrders.push_back(SavedFactoryOrder{
                    o.robotClass, o.targetPosition, o.searchCenter, o.timeRemaining});
            }
        }
        data.unspentSkillPoints = skills.unspentPoints();
        data.skillPoints = skills.allPoints();
        return data;
    }

    /** Push all RPG skill multipliers into player chassis & weapon systems. */
    void syncSkillsToSystems(bool preserveCurrentHp = false) {
        player.applySkills(skills, preserveCurrentHp);
        rocketSystem.setSkillMultipliers(skills.weaponDamageMultiplier(),
                                         skills.kineticReloadMultiplier());
    }

    /** Restore complete match state from a loaded GameSaveData snapshot. */
    void applySaveData(const GameSaveData& data) {
        player.position = data.playerPosition;
        player.yaw = data.playerYaw;
        player.rig.position = data.playerPosition;
        player.rig.yaw = data.playerYaw;
        player.rig.pelvisYaw = data.playerPelvisYaw;
        cameraController.yaw = data.playerYaw;
        cameraController.pitch = data.cameraPitch;
        cameraController.firstPerson = data.firstPerson;
        player.health = data.playerHealth;
        player.shield = data.playerShield;
        player.energy = data.playerEnergy;
        player.restoreMobilityFuel(data.jumpjetFuel, data.dashFuel);
        for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
            player.parts[i] = data.playerParts[i];
        }
        player.rig.armDestroyed[0] = data.playerArmDestroyed[0];
        player.rig.armDestroyed[1] = data.playerArmDestroyed[1];
        player.rig.legDestroyed[0] = data.playerLegDestroyed[0];
        player.rig.legDestroyed[1] = data.playerLegDestroyed[1];

        inventory.clear();
        for (int i = 0; i < Inventory::kSlotCount; ++i) {
            const InventorySlot& s = data.inventorySlots[static_cast<size_t>(i)];
            inventory.setSlot(i, s.id, s.weightTons, s.headSlot);
        }

        if (companionAi_ != nullptr) {
            dockCompanionAllyToFactory();
        }

        while (aiRobots.size() < data.aiRobots.size()) {
            const SavedAiRobot& src = data.aiRobots[aiRobots.size()];
            MilitaryBaseSystem::CompletedOrder stub{};
            stub.robotClass = src.robotClass;
            stub.spawnPosition = src.position;
            stub.spawnYaw = src.yaw;
            stub.targetPosition = src.position;
            stub.searchCenter = src.position;
            spawnFactoryReplacement(stub);
        }
        const size_t count = std::min(aiRobots.size(), data.aiRobots.size());
        for (size_t i = 0; i < count; ++i) {
            AIRobot& bot = *aiRobots[i];
            const SavedAiRobot& src = data.aiRobots[i];
            bot.teamId = src.teamId;
            bot.position = src.position;
            bot.yaw = src.yaw;
            bot.rig.position = src.position;
            bot.rig.yaw = src.yaw;
            bot.rig.pelvisYaw = src.pelvisYaw;
            bot.health = src.health;
            bot.shield = src.shield;
            bot.energy = src.energy;
            bot.setDeathCause(src.deathCause);
            bot.rig.visible = src.visible;
            bot.rig.armDestroyed[0] = src.armDestroyed[0];
            bot.rig.armDestroyed[1] = src.armDestroyed[1];
            bot.rig.legDestroyed[0] = src.legDestroyed[0];
            bot.rig.legDestroyed[1] = src.legDestroyed[1];
            for (int p = 0; p < static_cast<int>(RobotPart::Count); ++p) {
                bot.parts[p] = src.parts[p];
            }
        }

        std::vector<SalvageSystem::SalvageWreck> restoredWrecks;
        restoredWrecks.reserve(data.wrecks.size());
        for (const SavedWreck& w : data.wrecks) {
            const AIRobot* owner =
                (w.ownerIndex >= 0 && static_cast<size_t>(w.ownerIndex) < aiRobots.size())
                    ? aiRobots[static_cast<size_t>(w.ownerIndex)].get()
                    : nullptr;
            restoredWrecks.push_back(SalvageSystem::SalvageWreck{
                owner, w.deathCause, ItemId::ScrapMetal, w.scrapRemaining, w.collected,
                w.reactorType, w.reactorConsumed, w.lootPartId, w.lootPartCollected});
        }
        std::vector<SalvageSystem::SalvagePiece> restoredPieces;
        restoredPieces.reserve(data.salvagePieces.size());
        for (const SavedPiece& p : data.salvagePieces) {
            restoredPieces.push_back(SalvageSystem::SalvagePiece{
                p.wreckIndex, p.kind, p.position, p.velocity, p.rotation, p.spin,
                p.yaw, p.fallPitch, p.fallAngularVel, p.fallSign, p.restRadius, p.settled});
        }
        salvageSystem.restoreState(std::move(restoredWrecks), std::move(restoredPieces));

        bool navChanged = false;
        for (const auto& [bIdx, pIdx] : data.destroyedBuildingPieces) {
            if (bIdx < 0 || static_cast<size_t>(bIdx) >= buildings.size()) continue;
            Building& bld = buildings[static_cast<size_t>(bIdx)];
            if (pIdx < 0 || static_cast<size_t>(pIdx) >= bld.pieces.size()) continue;
            BuildingPiece* piece = bld.pieces[static_cast<size_t>(pIdx)].get();
            if (piece == nullptr || piece->health <= 0.0f) continue;
            piece->health = 0.0f;
            bld.markPieceLost(*piece);
            if (piece->affectsNavigation) navChanged = true;
        }
        if (navChanged) damageSystem.notifyNavigationChanged();
        if (!data.repairBayDamaged.empty()) {
            repairBays.applyDamagedStates(data.repairBayDamaged, &lighting);
        }
        if (!data.lootContainers.empty()) {
            shippingContainers.applyLootStates(data.lootContainers, &lighting);
        }
        if (data.hasAllyFactoryState) {
            allyFactory.applyState(data.allyFactoryState);
            if (data.allyFactoryState.poweredUp) {
                const Vector3* posPtr =
                    data.allyFactoryState.hasLiveSnapshot
                        ? &data.allyFactoryState.allyPosition
                        : nullptr;
                AIRobot* ally = spawnCompanionAlly(posPtr, data.allyFactoryState.allyYaw,
                                                   data.allyFactoryState.mode);
                if (ally != nullptr && data.allyFactoryState.hasLiveSnapshot) {
                    ally->health = std::max(1.0f, data.allyFactoryState.allyHealth);
                    ally->parts[static_cast<int>(RobotPart::Torso)].health = ally->health;
                    ally->shield = data.allyFactoryState.allyShield;
                }
            }
        }
        if (!data.mapRevealPoints.empty()) {
            worldMap.restoreRevealPoints(data.mapRevealPoints);
        } else {
            worldMap.revealAround(player.position);
        }
        experience.restore(data.playerLevel, data.playerExp, data.playerTotalExp);
        skills.restore(data.unspentSkillPoints, data.skillPoints);
        syncSkillsToSystems(/*preserveCurrentHp=*/true);
        player.restoreMobilityFuel(data.jumpjetFuel, data.dashFuel);
        levelUpTimer_ = 0.0f;
        mechLoadout.restoreWeapons(data.playerLeftHand, data.playerRightHand,
                                   data.playerLeftShoulder, data.playerRightShoulder);
        if (data.hasPlayerChassisParts) {
            mechLoadout.restoreChassisAndInternalParts(data.playerChassisParts);
        } else if (data.hasDashUnit) {
            mechLoadout.restoreDashUnit(data.playerDashUnit);
        } else {
            mechLoadout.restoreDashUnit(
                player.rig.build().robotClass == RobotClass::ScoutSR1
                    ? ItemId::PartDashSR1
                    : ItemId::PartDashSR2);
        }
        mechLoadout.syncToRobot(player);
        syncSkillsToSystems(/*preserveCurrentHp=*/true);
        player.restoreMobilityFuel(data.jumpjetFuel, data.dashFuel);
        if (militaryBase.enabled() &&
            (!data.baseTurretDestroyed.empty() || !data.factoryOrders.empty())) {
            std::vector<MilitaryBaseSystem::ProductionOrder> restoredOrders;
            restoredOrders.reserve(data.factoryOrders.size());
            for (const SavedFactoryOrder& o : data.factoryOrders) {
                restoredOrders.push_back(MilitaryBaseSystem::ProductionOrder{
                    o.robotClass, o.targetPosition, o.searchCenter, o.timeRemaining});
            }
            militaryBase.restoreState(data.baseTurretDestroyed, restoredOrders);
        }

        if (data.hasPowerChargeState) {
            player.powerCharge.resetAll();
            for (int i = 0; i < 3; ++i) {
                player.powerCharge.tier[i] =
                    std::clamp(data.playerPowerTier[i], 0, PowerChargeState::kMaxTier);
                player.powerCharge.timer[i] = std::max(0.0f, data.playerPowerTimer[i]);
            }
        }
        if (!data.basementStorageContainers.empty()) {
            basementStorage.applyState(data.basementStorageContainers);
        } else {
            basementStorage.resetAll();
        }
        cameraController.syncTransformAndAim();
        updateHud();
    }

    /**
     * Advance reactor crouch-charging (3.0s hold -> +30% Lv1 / +60% Lv2 weapon
     * damage for 60s) and 60s buff countdowns for both the player and AI robots.
     */
    void updateReactorPowerCharges(float dt) {
        if (dt <= 0.0f) return;

        const auto reactorLightCol = [](ReactorChargeType t, int tier) -> Vector3 {
            if (tier >= 2) return Vector3{0.72f, 0.24f, 1.0f};
            switch (t) {
                case ReactorChargeType::Laser:   return Vector3{0.20f, 1.0f, 0.45f};
                case ReactorChargeType::Rocket:  return Vector3{1.0f, 0.55f, 0.14f};
                case ReactorChargeType::Missile: return Vector3{1.0f, 0.22f, 0.22f};
                case ReactorChargeType::None:    break;
            }
            return Vector3{1.0f, 0.55f, 0.14f};
        };
        const auto weaponLabel = [](ReactorChargeType t) -> const char* {
            switch (t) {
                case ReactorChargeType::Laser:   return "LASER";
                case ReactorChargeType::Rocket:  return "ROCKET";
                case ReactorChargeType::Missile: return "MISSILE";
                case ReactorChargeType::None:    break;
            }
            return "WEAPON";
        };

        // 1. Player active buff timers & crouch-channeling over a fallen glowing reactor.
        player.powerCharge.update(dt);
        if (playerAlive() && !spectating_ && !repairBays.isBusy() && player.crouched()) {
            const auto spot = salvageSystem.findReactorUnderRobot(
                player.position, player.rig.build().radius);
            if (spot.has_value()) {
                if (player.powerCharge.charging &&
                    player.powerCharge.chargingWreckIndex == static_cast<int>(spot->wreckIndex)) {
                    player.powerCharge.chargeProgress += dt;
                } else {
                    player.powerCharge.charging = true;
                    player.powerCharge.chargingType = spot->type;
                    player.powerCharge.chargingWreckIndex = static_cast<int>(spot->wreckIndex);
                    player.powerCharge.chargeProgress = dt;
                }
                if (player.powerCharge.chargeProgress >= PowerChargeState::kChargeHoldTime) {
                    if (salvageSystem.consumeReactor(spot->wreckIndex)) {
                        player.powerCharge.grantCharge(spot->type);
                        const int newTier = player.powerCharge.tierFor(spot->type);
                        lighting.registerPointLight(
                            Vector3Add(player.position, Vector3{0.0f, 2.2f, 0.0f}),
                            reactorLightCol(spot->type, newTier),
                            14.0f, 20.0f, false, 0, false, 0.55f);
                        salvageToast_ = TextFormat(
                            "%s POWER CHARGE LV%d (+%d%% DMG - 60s)",
                            weaponLabel(spot->type), newTier, newTier * 30);
                        salvageToastTimer_ = 3.2f;
                    }
                    player.powerCharge.clearChannel();
                }
            } else {
                player.powerCharge.clearChannel();
            }
        } else {
            player.powerCharge.clearChannel();
        }

        // 2. AI robots: tick 60s buff timers, seek nearby fallen reactors, and
        //    crouch-charge over them for 3.0 seconds!
        const bool anyReactors = salvageSystem.hasActiveReactors();
        for (const auto& botPtr : aiRobots) {
            AIRobot& bot = *botPtr;
            bot.powerCharge.update(dt);
            if (!damageSystem.isAlive(bot) || !anyReactors) {
                bot.powerCharge.clearChannel();
                bot.setReactorSeekTarget(std::nullopt);
                continue;
            }
            const auto under = salvageSystem.findReactorUnderRobot(bot.position, bot.build().radius);
            if (bot.crouching() && under.has_value()) {
                if (bot.powerCharge.charging &&
                    bot.powerCharge.chargingWreckIndex == static_cast<int>(under->wreckIndex)) {
                    bot.powerCharge.chargeProgress += dt;
                } else {
                    bot.powerCharge.charging = true;
                    bot.powerCharge.chargingType = under->type;
                    bot.powerCharge.chargingWreckIndex = static_cast<int>(under->wreckIndex);
                    bot.powerCharge.chargeProgress = dt;
                }
                if (bot.powerCharge.chargeProgress >= PowerChargeState::kChargeHoldTime) {
                    if (salvageSystem.consumeReactor(under->wreckIndex)) {
                        bot.powerCharge.grantCharge(under->type);
                        const int newTier = bot.powerCharge.tierFor(under->type);
                        lighting.registerPointLight(
                            Vector3Add(bot.position, Vector3{0.0f, 2.4f, 0.0f}),
                            reactorLightCol(under->type, newTier),
                            12.0f, 18.0f, false, 0, false, 0.50f);
                    }
                    bot.powerCharge.clearChannel();
                    bot.setReactorSeekTarget(std::nullopt);
                }
                continue;
            }
            bot.powerCharge.clearChannel();

            // Non-sentry / non-returning AI within 48u can seek a useful glowing reactor.
            if (bot.isPlayerCompanion() &&
                (bot.companionMode() == AllyCommandMode::Sentry ||
                 bot.companionMode() == AllyCommandMode::ReturningToFactory)) {
                bot.setReactorSeekTarget(std::nullopt);
                continue;
            }
            const RobotBuild& rb = bot.build();
            const bool wantLaser = bot.powerCharge.tierFor(ReactorChargeType::Laser) < PowerChargeState::kMaxTier;
            const bool wantRocket =
                (rb.shoulderRocketRight || rb.shoulderRocketLeft || rb.shoulderArtillery) &&
                bot.powerCharge.tierFor(ReactorChargeType::Rocket) < PowerChargeState::kMaxTier;
            const bool wantMissile =
                bot.hasShoulderMissile() &&
                bot.powerCharge.tierFor(ReactorChargeType::Missile) < PowerChargeState::kMaxTier;
            if (wantLaser || wantRocket || wantMissile) {
                const auto nearR = salvageSystem.findNearestActiveReactor(
                    bot.position, 48.0f, wantLaser, wantRocket, wantMissile);
                if (nearR.has_value()) {
                    bot.setReactorSeekTarget(nearR->position);
                } else {
                    bot.setReactorSeekTarget(std::nullopt);
                }
            } else {
                bot.setReactorSeekTarget(std::nullopt);
            }
        }
    }

    void draw(const PauseMenu* overlayMenu = nullptr) {
        worldRenderer::drawFrame(*this, overlayMenu);
    }
};
