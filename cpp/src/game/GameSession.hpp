#pragma once

#include <algorithm>
#include <array>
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
    /**
     * Declared FIRST so C++ destroys it DEAD LAST (after arena, buildings,
     * highway, streetLights, cityChunks, and every facility have run their
     * destructors), draining all queued StaticCubeMeshCache VAOs cleanly on
     * match teardown so zero stale handles carry over into the next match.
     */
    struct DeferredMeshFlushGuard {
        ~DeferredMeshFlushGuard() { flushAllDeferredMeshUnloads(); }
    } deferredMeshFlushGuard_;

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
                           : (config.starterMech == StarterMech::SR3
                                  ? RobotClass::SmallSR3
                                  : RobotClass::Standard)};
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
    std::vector<CompassBlip> compassBlipsScratch_;
    std::vector<HudWaypoint> hudWaypointsScratch_;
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
    struct ThrusterParticle {
        Vector3 pos{};
        Vector3 vel{};
        float age = 0.0f;
        float life = 0.0f;
        float startRadius = 0.12f;
        float endRadius = 0.45f;
        Color color{255, 160, 48, 255};
        bool additive = true;  // true = hot ember/plasma spark, false = smoke/dust puff
    };
    static constexpr size_t kMaxThrusterParticles = 280;
    std::array<ThrusterParticle, kMaxThrusterParticles> thrusterParticles_{};
    size_t thrusterParticleCursor_ = 0;
    float thrusterEmitAccum_ = 0.0f;
    uint32_t thrusterVfxRng_ = 0x5A3C9E1Du;
    int playerThrusterLightId_ = -1;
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

    void setRenderScale3D(float scale, bool autoMode = false);

    [[nodiscard]] bool autoRenderScale() const { return autoRenderScale_; }

    void updateAutoRenderScale(float rawDt);

    float cycleRenderScale3D(bool showToast = true);

    RenderTexture2D* ensureSceneTarget(int targetW, int targetH);

    Shader* ensureFxaaShader();

    /** Release process-wide cached post-process shaders once before CloseWindow(). */
    static void releaseProcessCache();

    void unloadSceneTarget();

    ~Game();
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
    std::array<int, 6> commandRoomLightIds_{-1, -1, -1, -1, -1, -1};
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

    static constexpr int kLoadStageDone = 12;
    int loadStage_ = 0;
    size_t loadCursor_ = 0;
    int loadLargeIndex_ = 0;
    int loadTier2CandidateCounter_ = 0;
    size_t loadFactoryPatrolStart_ = 0;
    std::vector<SpawnPoint> loadSpawnsScratch_;

    [[nodiscard]] static CityLayout makeLayoutForConfig(const MatchConfig& cfg);

    [[nodiscard]] bool isLoadComplete() const { return loadStage_ >= kLoadStageDone; }

    /**
     * Advance match initialization incrementally within `maxStepSec` so the
     * intro cutscene can render smoothly while the world, facilities, and AI
     * robots finish loading in the background. Returns true once complete.
     */
    bool stepDeferredLoad(double maxStepSec = 0.008);

    Game(MatchConfig matchConfig, CityLayout prebuiltLayout, bool deferredLoad);

    explicit Game(MatchConfig matchConfig);

    /**
     * Radius activation for building fixtures: every alive fixture within
     * LightingSystem::kStaticLightRadius of the player gets a managed point
     * light with the piece's own flicker seed — no nearest-N budget. Lights
     * stay active to radius * hysteresis so boundary fixtures do not pop;
     * the nearest fill first only when the shared pool overflows.
     */
    void refreshFixtureLights(const Vector3& cameraPos);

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
    [[nodiscard]] Vector3 aiLookDirection(const AIRobot& robot) const;

    /**
     * Torch beam direction: applies a gentle downward pitch bias when looking
     * near level so a headlight mounted at mech height (~6.2u) sweeps across
     * the road and casts an elongated elliptical patch of light like a torch.
     */
    [[nodiscard]] static Vector3 torchBeamDirection(const Vector3& lookDir);

    [[nodiscard]] bool playerLightsEnabled() const { return playerLightsEnabled_; }

    void setPlayerLightsEnabled(bool enabled, bool showToast = false);

    void togglePlayerLights(bool showToast = true) {
        setPlayerLightsEnabled(!playerLightsEnabled_, showToast);
    }

    void updateHeadlights();

    /**
     * Emissive visor bar + anti-flicker distant glow sprite on every robot's
     * helmet face. Scales up with distance so distant visors never drop below
     * rasterization coverage, and offsets cleanly proud of RigLod::Box stand-in
     * cubes so red visors stay steadily visible at any range or camera motion.
     */
    void drawVisorGlows(const geom::Frustum* frustum = nullptr) const;

    /**
     * Raycast along a robot headlight beam against solid world geometry
     * (buildings, facilities, basement walls/doors, arena bounds, ground)
     * so volumetric headlight cones stop cleanly at walls instead of poking
     * through buildings.
     */
    float raycastConeLength(const Vector3& origin, const Vector3& dir,
                            float maxDist) const;

    /**
     * Subtle translucent additive volumetric beam cones on robot torches so
     * sweeping AI searchlights are legible across streets without stacking
     * 20+ full-screen additive cones in massive crowds, clipped cleanly by
     * world raycasts so cones never poke through buildings or walls.
     */
    void drawVolumetricHeadlightCones(const geom::Frustum& frustum) const;


    void configureSpawns();

    [[nodiscard]] bool playerAlive() const { return damageSystem.isAlive(player); }

    [[nodiscard]] int aiNumber(const AIRobot* robot) const;

    [[nodiscard]] int aliveAiCount(int teamId) const;

    [[nodiscard]] int totalAliveAi() const;

    [[nodiscard]] AIRobot* firstLivingAlly() const;

    [[nodiscard]] AIRobot* primaryAi() const;

    void broadcastGunshot(const Vector3& position, int sourceTeam);

    /**
     * Lateral corridor test for the AI friendly-fire guard: true when a living
     * teammate is close enough to the beam that the exact per-muzzle raycast
     * (wouldHitFriendly) must run. Deliberately conservative — a miss here
     * only costs the raycasts, never a blocked volley.
     */
    [[nodiscard]] bool teammateInBeamCorridor(const AIRobot& robot,
                                              const LaserShot& shot) const;

    AiTargetSnapshot playerSnapshot() const;

    AiTargetSnapshot robotSnapshot(const AIRobot& robot) const;

    const std::vector<AiTargetSnapshot>& buildTargets();

    const std::vector<Vector3>& robotPositions();

    void beginSpectating();

    void refreshSpectator();

    void endMatch(const char* result, bool allowRespawn = false);

    /**
     * Respawn the player at the Basement Small Robot Factory after death:
     *   - Deducts 20% of the player's current XP progress toward their next level
     *   - Clears the player's inventory (all carried cargo/scrap/unequipped items lost)
     *   - Restores a fresh full-health chassis at the factory bay facing South
     */
    void respawnPlayer();

    void onRobotDeath(Damageable& entity);

    /** Spawn a freshly manufactured equivalent AI robot from a North or South Base factory. */
    AIRobot* spawnFactoryReplacement(const MilitaryBaseSystem::CompletedOrder& order,
                                     int spawnTeam = kEnemyTeam);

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
                                                   float extraClearance = 0.0f) const;

    [[nodiscard]] AllyCommandMode skirmishAllyMode(const AIRobot* bot) const;

    void commandSkirmishAlly(AIRobot* bot, AllyCommandMode mode);

    void syncSkirmishAllies();

    [[nodiscard]] AIRobot* findNearbySkirmishAlly(int* outAllyNumber = nullptr) const;

    void openSkirmishAllyMenu(AIRobot* target, int allyNum = 1);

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

    [[nodiscard]] SkirmishAllyMenuLayout computeSkirmishAllyMenuLayout() const;

    void updateSkirmishAllyMenu();

    void drawSkirmishAllyMenu() const;

    /** Power up & spawn the player-assembled SR2 companion from the Basement Ally Factory. */
    AIRobot* spawnCompanionAlly(const Vector3* posOverride = nullptr,
                                float yawOverride = -PI * 0.5f,
                                AllyCommandMode initialMode = AllyCommandMode::Follow);

    /** Dock the live companion SR2 back into the Basement Ally Factory bay for part changes. */
    void dockCompanionAllyToFactory();

    /** Equip shoulder-mounted 3-cell missile pod on ALL robots in Skirmish matches
     *  (Duel / Team / FFA). Enemy AI robots in New Game (Survival) matches are not
     *  equipped with missiles. */
    void equipAiShoulderMissiles(AIRobot& robot);

    /**
     * New Game (Survival) Weapon & Part Tier System:
     * Small (SR1, SR2) and Medium (Heavy) AI robots start or are fabricated by
     * robot factories with a 30% chance of carrying higher-tier (Tier 2: +20% all
     * stats) weapons and/or mech parts, while the remaining 70% carry Basic Tier 1.
     */
    void applyNewGameTieredEquipment(AIRobot& robot);

    void handleFootstep(const Vector3& footPos, RobotClass cls, bool isPlayer);
    void updateRobotMobilityAudio();

    void handleAiMissile(AIRobot& robot, const AIRobot::MissileLaunchEvent& ev);

    void handleAiRocket(AIRobot& robot, const Vector3& origin, const Vector3& dir);

    void handleAiArtillery(AIRobot& robot, const Vector3& origin,
                           const Vector3& launchVelocity);

    void handleAiTurretShot(AIRobot& robot, const LaserShot& shot);

    void handleAiShot(AIRobot& robot, const LaserShot& shot);

    void firePlayerVolley(const Vector3* aimOverride = nullptr);

    /**
     * Project an enemy AI robot's missile targeting square into screen space.
     * Shared by Game::updatePlayerMissileLock and Game::updateHud so the
     * reticle lock-on area matches the visible red targeting square exactly.
     */
    [[nodiscard]] bool projectMissileTargetSquare(const AIRobot& bot,
                                                  Vector2& outCenter,
                                                  float& outBoxSize) const;

    /** Advance the player's shoulder-missile weapons lock (500u range, 1.0s re-acquire). */
    void updatePlayerMissileLock(float dt);

    /** Middle-mouse click: fire 3 homing missiles from the spare shoulder once locked! */
    bool firePlayerMissiles();

    /** Read-only player missile lock state (diagnostics/smoke tests). */
    [[nodiscard]] const MissileLockTracker& playerMissileLock() const {
        return playerMissileLock_;
    }

    /** Right-click: launch a shoulder rocket along the crosshair ray. */
    void fireRocket();

    void updateHud();

    struct PlayerFactoryPrompt {
        bool visible = false;
        const char* factoryName = "SMALL ROBOT FACTORY";
        std::string text;
    };

    /** Query whether the player is standing inside any operational Small Robot Factory. */
    [[nodiscard]] PlayerFactoryPrompt queryPlayerSmallFactoryPrompt() const;

    const AIRobot* debugFocusAi() const;

    void frame(float dt);

    void drawPlayerJumpjet() const;

    /**
     * Horizontal jet streaks trailing behind a dashing robot's feet — the
     * jumpjet flame pattern laid flat along -dashDir, length riding dashBlend.
     * Drawn in the batched emissive-cube world pass (no per-robot draw calls).
     */
    void drawDashTrails() const;

    /** Simulate thruster exhaust sparks, plasma embers, smoke puffs, and thruster light. */
    void updateThrusterVfx(float dt);

    /** Draw detailed additive volumetric jumpjet/dash plumes, Mach diamonds, kinetic rings,
     *  slipstream streaks, ground downwash rings, and exhaust particles (Pass 3). */
    void drawThrusterEffects(const geom::Frustum* frustum = nullptr) const;

    /** Draw subtle first-person peripheral dash speed-lines & jumpjet thermal updraft streaks. */
    void drawFirstPersonMobilityOverlay() const;

    /** Capture a complete persistent snapshot of the current match for SaveSystem. */
    [[nodiscard]] GameSaveData captureSaveData() const;

    /** Push all RPG skill multipliers into player chassis & weapon systems. */
    void syncSkillsToSystems(bool preserveCurrentHp = false);

    /** Restore complete match state from a loaded GameSaveData snapshot. */
    void applySaveData(const GameSaveData& data);

    /**
     * Advance reactor crouch-charging (3.0s hold -> +30% Lv1 / +60% Lv2 weapon
     * damage for 60s) and 60s buff countdowns for both the player and AI robots.
     */
    void updateReactorPowerCharges(float dt);

    /**
     * Solid robot-vs-robot collision separation (robots never walk through each
     * other) plus directional dash-ram impacts:
     *   - Behind: victim stumbles forwards, takes damage across all body parts.
     *   - Front : victim stumbles backwards, takes damage across all body parts.
     *   - Side  : victim stumbles away from hit side, takes damage on struck-side
     *             arm & leg only.
     * Total dash-ram damage (kDashRamTotalDamage = 24) stays strictly below
     * rocket direct explosion damage (RocketSystem::kDirectDamage = 30).
     */
    static constexpr float kDashRamTotalDamage = 24.0f;
    static constexpr float kDashRamCooldownSec = 0.65f;
    struct DashRamCooldown {
        const Damageable* attacker = nullptr;
        const Damageable* victim = nullptr;
        float timer = 0.0f;
    };
    std::vector<DashRamCooldown> dashRamCooldowns_;
    void resolveRobotCollisionsAndDashRams(float dt);

    // --- Opening New-Game Power Surge & Basement Door Breach Sequence --------
    static constexpr float kOpeningPowerSurgeDuration = 6.5f;
    static constexpr float kOpeningShieldInvulnDuration = 30.0f;
    static constexpr float kOpeningDoorBlastDelay = 0.65f;
    static constexpr float kOpeningDoorBlastFxDuration = 1.65f;
    // Breacher robot voice callout timing once both SR2 attackers finish fanning out:
    //   t = 0.00s : Right robot -> "Power source detected" (1.53s)
    //   t = 2.55s : (+1.0s pause) Left robot -> "Legacy system detected" (1.57s)
    //   t = 5.15s : (+1.0s pause) Right robot -> "Destroy target" (1.23s) & both attack!
    static constexpr float kBreachVoiceLine2Delay = 2.55f;
    static constexpr float kBreachVoiceLine3Delay = 5.15f;
    static constexpr float kBreachFanOutFailsafe = 11.5f;

    bool openingBreachActive_ = false;
    bool openingDoorsExploded_ = false;
    float openingSurgeElapsed_ = 0.0f;
    float openingDoorBlastFxTimer_ = 0.0f;
    float openingPostBlastElapsed_ = 0.0f;
    Vector3 openingDoorBlastPos_{};
    std::array<AIRobot*, 2> openingBreachRobots_{nullptr, nullptr};
    int breachVoiceStage_ = 0;       // 0=waiting fan-out, 1=Right power source, 2=Left legacy, 3=Right destroy & attack
    float breachVoiceTimer_ = 0.0f;
    bool breachAttackReleased_ = false;

    /** Start the automatic opening power surge & basement door breach sequence. */
    void beginOpeningBreachSequence();
    void updateOpeningBreachSequence(float dt);
    void drawOpeningDoorExplosionFx() const;
    [[nodiscard]] bool openingPowerSurgeActive() const { return openingBreachActive_; }
    [[nodiscard]] float openingPowerSurgeProgress() const {
        return openingBreachActive_
                   ? std::clamp(openingSurgeElapsed_ / kOpeningPowerSurgeDuration, 0.0f, 1.0f)
                   : 0.0f;
    }
    [[nodiscard]] const std::array<AIRobot*, 2>& openingBreachRobots() const {
        return openingBreachRobots_;
    }
    [[nodiscard]] int breachVoiceStage() const { return breachVoiceStage_; }
    [[nodiscard]] bool breachAttackReleased() const { return breachAttackReleased_; }

    // --- Post-Breach XR3 Neural-Link Dialogue & Basement Alarm Sequence ------
    static constexpr float kXr3BeatPlayerReply1Start = 1.0f;   // 1s after XR3 opens
    static constexpr float kXr3BeatRobotLine2Start   = 4.5f;   // "I am XR3..."
    static constexpr float kXr3BeatPlayerReply2Start = 9.5f;   // "I don't know..."
    static constexpr float kXr3BeatRobotLine3Start   = 13.5f;  // "I have detected...missing MBR"
    static constexpr float kXr3BeatRepairBayStart    = 18.5f;  // "No time for analysis...use the repair bay" + waypoint
    static constexpr float kXr3DialogueFadeStart     = 24.0f;
    static constexpr float kXr3DialogueTotalDuration = 25.0f;

    static constexpr float kXr3FleeDialogueFadeStart     = 5.5f;
    static constexpr float kXr3FleeDialogueTotalDuration = 6.5f;

    static constexpr float kXr3RampDialogueFadeStart     = 6.5f;
    static constexpr float kXr3RampDialogueTotalDuration = 7.5f;

    // Halfway-to-first-waypoint XR3 context-discrepancy dialogue sequence:
    //   0.0..4.0s  : XR3 "Context discrepancy...thinking" (disappears after 4s)
    //   4.0..6.0s  : 2-second silent pause (dialogue card hidden)
    //   6.0..8.0s  : XR3 "Previous diagnosis states emergency shutdown..."
    //   8.0..12.0s : + Player "Is that why these....robots, are attacking us?"
    //   12.0..18.5s: XR3 "Highly Likely. More information might be found..."
    static constexpr float kXr3MidwayLine1End          = 4.0f;
    static constexpr float kXr3MidwayLine2Start        = 6.0f;
    static constexpr float kXr3MidwayPlayerReplyStart  = 8.0f;
    static constexpr float kXr3MidwayLine3Start        = 12.0f;
    static constexpr float kXr3MidwayFadeStart         = 17.5f;
    static constexpr float kXr3MidwayTotalDuration     = 18.5f;

    static constexpr float kXr3SouthArrivalFadeStart     = 6.5f;
    static constexpr float kXr3SouthArrivalTotalDuration = 7.5f;
    static constexpr float kXr3SouthRampFadeStart        = 5.0f;
    static constexpr float kXr3SouthRampTotalDuration    = 6.0f;
    static constexpr float kXr3SouthBasementFadeStart    = 6.5f;
    static constexpr float kXr3SouthBasementTotalDuration = 7.5f;

    bool xr3DialogueTriggered_ = false;
    bool xr3DialogueActive_ = false;
    float xr3DialogueElapsed_ = 0.0f;
    bool xr3RepairBayWaypointSet_ = false;
    bool xr3RepairBayWaypointCleared_ = false;
    bool xr3AlarmRestarted_ = false;
    bool xr3FleeDialogueActive_ = false;
    float xr3FleeDialogueElapsed_ = 0.0f;

    bool xr3RampDialogueTriggered_ = false;
    bool xr3RampDialogueActive_ = false;
    float xr3RampDialogueElapsed_ = 0.0f;

    bool xr3MidwayDialogueTriggered_ = false;
    bool xr3MidwayDialogueActive_ = false;
    float xr3MidwayDialogueElapsed_ = 0.0f;
    Vector3 xr3FirstWaypointTarget_{};
    float xr3FirstWaypointStartDist_ = 0.0f;
    bool xr3SouthWaypointReached_ = false;
    bool xr3SouthBaseArrivalTriggered_ = false;
    bool xr3SouthBaseArrivalActive_ = false;
    float xr3SouthBaseArrivalElapsed_ = 0.0f;
    bool xr3SouthRampDialogueTriggered_ = false;
    bool xr3SouthRampDialogueActive_ = false;
    float xr3SouthRampDialogueElapsed_ = 0.0f;
    bool xr3SouthBasementDialogueTriggered_ = false;
    bool xr3SouthBasementDialogueActive_ = false;
    float xr3SouthBasementDialogueElapsed_ = 0.0f;

    // 4 industrial rotating/strobing red warning beacons mounted in the 4
    // corners of the main basement hall (ON on door blast, OFF when the 2
    // breachers fall, ON again after XR3's "missing MBR" line).
    bool basementWarningLightsActive_ = false;
    float basementWarningLightsPhase_ = 0.0f;
    float basementAlarmSoundTimer_ = 0.0f;
    std::array<int, 4> basementWarningLightIds_{-1, -1, -1, -1};

    // 2 stationary enemy Medium robots staged 100u further East & West; when the
    // player passes through the basement doorway onto the ramp they march to their
    // firing posts flanking the ramp top and hold there while firing in range.
    bool rampGuardsSpawned_ = false;
    bool rampGuardsMobilized_ = false;
    std::array<AIRobot*, 2> rampTopGuards_{nullptr, nullptr};
    std::array<Vector3, 2> rampGuardPostPos_{};
    std::array<Vector3, 2> rampGuardStartPos_{};

    void setBasementWarningLights(bool active);
    void updateBasementWarningLights(float dt);
    void drawBasementWarningLights() const;
    void spawnRampTopMediumGuards();

    [[nodiscard]] bool xr3DialogueActive() const { return xr3DialogueActive_; }
    [[nodiscard]] bool xr3DialogueTriggered() const { return xr3DialogueTriggered_; }
    [[nodiscard]] float xr3DialogueElapsed() const { return xr3DialogueElapsed_; }
    [[nodiscard]] bool xr3RampDialogueActive() const { return xr3RampDialogueActive_; }
    [[nodiscard]] bool xr3RampDialogueTriggered() const { return xr3RampDialogueTriggered_; }
    [[nodiscard]] bool xr3MidwayDialogueActive() const { return xr3MidwayDialogueActive_; }
    [[nodiscard]] bool xr3MidwayDialogueTriggered() const { return xr3MidwayDialogueTriggered_; }
    [[nodiscard]] bool xr3SouthWaypointReached() const { return xr3SouthWaypointReached_; }
    [[nodiscard]] bool xr3SouthBaseArrivalActive() const { return xr3SouthBaseArrivalActive_; }
    [[nodiscard]] bool xr3SouthBaseArrivalTriggered() const { return xr3SouthBaseArrivalTriggered_; }
    [[nodiscard]] bool xr3SouthRampDialogueActive() const { return xr3SouthRampDialogueActive_; }
    [[nodiscard]] bool xr3SouthRampDialogueTriggered() const { return xr3SouthRampDialogueTriggered_; }
    [[nodiscard]] bool xr3SouthBasementDialogueActive() const { return xr3SouthBasementDialogueActive_; }
    [[nodiscard]] bool xr3SouthBasementDialogueTriggered() const { return xr3SouthBasementDialogueTriggered_; }
    [[nodiscard]] float xr3MidwayDialogueElapsed() const { return xr3MidwayDialogueElapsed_; }
    [[nodiscard]] bool basementWarningLightsActive() const { return basementWarningLightsActive_; }
    [[nodiscard]] bool rampGuardsMobilized() const { return rampGuardsMobilized_; }
    [[nodiscard]] const std::array<AIRobot*, 2>& rampTopGuards() const { return rampTopGuards_; }
    [[nodiscard]] const std::array<Vector3, 2>& rampGuardPostPositions() const {
        return rampGuardPostPos_;
    }
    [[nodiscard]] const std::array<Vector3, 2>& rampGuardStartPositions() const {
        return rampGuardStartPos_;
    }
    [[nodiscard]] std::array<Vector3, 4> basementWarningLightPositions() const;

    [[nodiscard]] bool isAnyMenuOpen() const {
        return gameOver ||
               mechLoadout.isOpen() ||
               inventory.isOpen() ||
               worldMap.isOpen() ||
               repairBays.isModalOpen() ||
               allyFactory.isAnyModalOpen() ||
               isSkirmishAllyMenuOpen() ||
               basementJournal.isModalOpen() ||
               basementStorage.isModalOpen();
    }

    void draw(const PauseMenu* overlayMenu = nullptr) {
        worldRenderer::drawFrame(*this, overlayMenu);
    }
};

