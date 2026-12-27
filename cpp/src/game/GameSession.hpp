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
#include "core/DamageSystem.hpp"
#include "core/Input.hpp"
#include "core/LaserShot.hpp"
#include "core/MatchConfig.hpp"
#include "math/Geom.hpp"
#include "player/CameraController.hpp"
#include "player/PlayerRobot.hpp"
#include "raylib.h"
#include "rlgl.h"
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
#include "world/CityChunkRenderer.hpp"
#include "world/CityLayout.hpp"
#include "world/CollapseSystem.hpp"
#include "world/DebrisSystem.hpp"
#include "world/Highway.hpp"
#include "world/InstancedPropSystem.hpp"
#include "world/LightingSystem.hpp"
#include "world/MilitaryBaseSystem.hpp"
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

constexpr float kRobotSurfaceMetallic = 0.35f;
constexpr float kRobotSurfaceRoughness = 0.52f;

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
    return lighting.surfaceTexturesReady() &&
           concrete.id != 0 && concrete.width >= 256 && concrete.height >= 256 &&
           pillar.id != 0 && pillar.width >= 256 && pillar.height >= 256 &&
           brick.id != 0 && brick.width >= 256 && brick.height >= 256 &&
           asphalt.id != 0 && asphalt.width >= 256 && asphalt.height >= 256 &&
           sidewalk.id != 0 && sidewalk.width >= 256 && sidewalk.height >= 256 &&
           sand.id != 0 && sand.width >= 256 && sand.height >= 256 &&
           facadeTrim.id != 0 && facadeTrim.width >= 256 && facadeTrim.height >= 256 &&
           robot.id != 0 && robot.width >= 256 && robot.height >= 256 &&
           concrete.id != pillar.id && concrete.id != robot.id &&
           pillar.id != robot.id && rig.usesMetalTexture(robot);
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
    PlayerRobot player{damageSystem, &arena, &debrisSystem};
    std::vector<std::unique_ptr<AIRobot>> aiRobots;
    std::vector<AIRobot*> aiTargets;
    /** Stable robot refs for collapse interaction (built once in the ctor). */
    std::vector<CollapseSystem::RobotTarget> collapseRobots;
    /** Previous snapshot positions + frame dt for AI aim-leading. */
    std::vector<Vector3> prevTargetPositions_;
    std::vector<Vector3> lastTargetVelocities_;
    std::vector<AiTargetSnapshot> targetScratch_;
    std::vector<Vector3> robotPositionScratch_;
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
    MilitaryBaseSystem militaryBase;
    WeaponsFactorySystem weaponsFactory;
    InstancedPropSystem instancedProps;
    BillboardSystem billboards;
    CityChunkRenderer cityChunks;
    SalvageSystem salvageSystem;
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
        // Wide hysteresis band + 4s cooldown + 75% floor prevents resolution
        // pumping when tilting the camera up/down between buildings and sky.
        if (avgFrameMs_ > 26.0f && curIdx < 2) {
            renderScale3D_ = kRenderScalePresets[curIdx + 1];
            autoScaleCooldown_ = 4.0f;
        } else if (avgFrameMs_ < 13.5f && curIdx > 0) {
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

    void unloadSceneTarget() {
        if (sceneTarget_.id != 0) {
            UnloadRenderTexture(sceneTarget_);
            sceneTarget_ = RenderTexture2D{};
            sceneTargetWidth_ = 0;
            sceneTargetHeight_ = 0;
        }
    }

    ~Game() {
        cityChunks.shutdown();
        billboards.shutdown();
        instancedProps.shutdown();
        unloadSceneTarget();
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
    int playerHeadlightId_ = -1;
    /** First-person viewmodel arm lights: reserved cone + omni companion. */
    int playerFpArmLightId_ = -1;
    int playerFpArmOmniId_ = -1;
    /** Player detail-glow lights (legs / back / chest / two arms). */
    int playerGlowLightIds_[5] = {-1, -1, -1, -1, -1};
    std::unordered_map<AIRobot*, int> allyHeadlightIds_;
    std::unordered_map<AIRobot*, int> aiHeadlightIds_;
    float headlightRefreshTimer_ = 0.0f;

    explicit Game(MatchConfig matchConfig)
        : config(matchConfig.normalized()),
          cityLayout(config.isSurvival() ? makeSurvivalCityLayout() : makeCityLayout()),
          arena(cityLayout.arenaSize) {
        arena.configureLayout(cityLayout);
        arena.init(&lighting);
        lighting.init();

        player.rig.setShader(lighting.getShader());
        player.rig.setMetalTexture(lighting.robotMetalTexture());
        // Player and allied visors glow blue; hostile AI visors glow red.
        player.rig.setVisorColor(kAllyVisorColor);
        debrisSystem.setShader(lighting.getShader());
        salvageSystem.setShader(lighting.getShader());
        salvageSystem.setMetalTexture(lighting.robotMetalTexture());

        // Mixed-shape buildings from the deterministic mode-specific layout.
        buildings.reserve(cityLayout.buildings.size());
        for (const BuildingSpec& spec : cityLayout.buildings) {
            buildings.push_back(createBuilding(spec, damageSystem));
        }

        // Oval raised highway around the whole city, with four diagonal ramps
        // and four destroyed deck sections.
          highway = createHighway(cityLayout.highway, damageSystem);
          for (Building& building : buildings) {
              arena.addBuildingPieces(building.pieces, damageSystem);
          }
          propsBuildings.reserve(cityLayout.props.size());
          for (const std::vector<PropSpec>& group : cityLayout.props) {
              if (group.empty()) continue;
              propsBuildings.push_back(makePropsBuilding(group, damageSystem));
              arena.addBuildingPieces(propsBuildings.back().pieces, damageSystem);
          }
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
        militaryBase.configure(cityLayout.militaryBase, damageSystem, &lighting);
        arena.setMilitaryBase(&militaryBase);
        weaponsFactory.configure(cityLayout.weaponsFactory, &lighting);
        arena.setWeaponsFactory(&weaponsFactory);
        instancedProps.configure(cityLayout, arena);
        billboards.configure(cityLayout, arena, buildings);
        cityChunks.configure(buildings);
        tacticalMap.configure(&arena, &buildings, &highway);

        // Street-lamp placement needs the building footprints so poles are not
        // generated inside facades.
        streetLights.init(arena.roads(), &arena);

        player.teamId = kPlayerTeam;
        configureSpawns();

        if (config.isDuel() || config.isSurvival()) {
            player.yaw = 0.0f;
        } else {
            player.yaw = std::atan2(-playerSpawn.x, -playerSpawn.z);
        }
        player.position = playerSpawn;
        player.rig.position = player.position;
        player.rig.yaw = player.yaw;
        player.rig.pelvisYaw = player.yaw;

        std::vector<SpawnPoint> spawns;
        spawns.push_back(SpawnPoint{playerSpawn, kPlayerTeam, true});
        for (int i = 0; i < config.aiCount(); ++i) {
            spawns.push_back(
                SpawnPoint{aiSpawns[static_cast<size_t>(i)], config.aiTeam(i), false});
        }

        aiRobots.reserve(static_cast<size_t>(config.aiCount()));
        aiTargets.reserve(static_cast<size_t>(config.aiCount()));
        // Military paint palette: AI robots stand apart from the grey/teal
        // city and from the player's blue accents. Visor color identifies team.
        static constexpr unsigned int kAiBodyPalette[8] = {
            0x6b6b4a,  // olive drab
            0x8a4a3a,  // rust red
            0x5a6470,  // gunmetal
            0x9a8a6a,  // desert sand
            0x4a5f4a,  // forest green
            0x6f3a44,  // maroon
            0x7a5f42,  // dirt brown
            0x4f4f56,  // graphite
        };
        const size_t factoryPatrolStart =
            (config.isSurvival() && weaponsFactory.enabled() &&
             config.aiCount() >= static_cast<int>(weaponsFactory.patrolAssignments().size()))
                ? static_cast<size_t>(config.aiCount()) - weaponsFactory.patrolAssignments().size()
                : static_cast<size_t>(config.aiCount());
        int largeIndex = 0;
        for (int i = 0; i < config.aiCount(); ++i) {
            // New Game (Survival) and Duel field small Standard mechs, medium
            // Heavy bird mechs, and 2 colossal wandering 4-laser Large Titans.
            // The final 9 Survival robots are dedicated Small & Medium patrols
            // stationed inside the 3 East Weapons Factory buildings.
            RobotClass robotClass = RobotClass::Standard;
            const bool isFactoryPatrol =
                config.isSurvival() && weaponsFactory.enabled() &&
                static_cast<size_t>(i) >= factoryPatrolStart;
            if (config.isDuel()) {
                if (i == 0) robotClass = RobotClass::Heavy;
                else if (i >= 2) robotClass = RobotClass::Large;
            } else if (isFactoryPatrol) {
                const size_t pIdx = static_cast<size_t>(i) - factoryPatrolStart;
                robotClass = weaponsFactory.patrolAssignments()[pIdx].robotClass;
            } else if (config.isSurvival()) {
                if (i == 0 || i == static_cast<int>(factoryPatrolStart) / 2) {
                    robotClass = RobotClass::Large;
                } else if (i == 8) {
                    robotClass = RobotClass::Titan;
                } else if (i % 4 == 1) {
                    robotClass = RobotClass::Heavy;
                }
            }
            auto robot = std::make_unique<AIRobot>(damageSystem, &debrisSystem, robotClass);
            const Vector3 spawn = aiSpawns[static_cast<size_t>(i)];
            robot->teamId = config.aiTeam(i);
            robot->position = spawn;
            robot->rig.position = spawn;
            robot->rig.yaw = robot->yaw;
            robot->rig.pelvisYaw = robot->yaw;
              robot->rig.setShader(lighting.getShader());
              robot->rig.setMetalTexture(lighting.robotMetalTexture());
              if (robotClass == RobotClass::Titan) {
                  robot->rig.setColors(0x2a2f3au, 0xd93829u);
              } else if (robotClass == RobotClass::Large) {
                  const unsigned int titanBody = (largeIndex++ % 2 == 0) ? 0x363d47u : 0x3d463au;
                  const unsigned int titanAccent = (largeIndex % 2 == 1) ? 0xe85a2au : 0xe08a24u;
                  robot->rig.setColors(titanBody, titanAccent);
              } else {
                  robot->rig.setColors(
                      kAiBodyPalette[static_cast<size_t>(i) % 8u],
                      0xd88a3a);  // warm hazard accent, distinct per-robot body
              }
              robot->rig.setVisorColor(robot->teamId == kPlayerTeam ? kAllyVisorColor
                                                                    : kEnemyVisorColor);

            Vector3 nearest{};
            float nearestDistance = 1e30f;
            for (const SpawnPoint& candidate : spawns) {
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
            if (isFactoryPatrol) {
                const size_t pIdx = static_cast<size_t>(i) - factoryPatrolStart;
                robot->setPatrolWaypoints(weaponsFactory.patrolAssignments()[pIdx].waypoints);
            }
            robot->setThinkPhase(static_cast<float>(i) /
                                 static_cast<float>(std::max<size_t>(1, aiRobots.capacity())));
            aiRobots.push_back(std::move(robot));
            aiTargets.push_back(aiRobots.back().get());
        }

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
        }

        // Stable robot refs for collapse interaction (falling-damage + stepping).
        collapseRobots.push_back(CollapseSystem::RobotTarget{
            &player, &player.position, player.rig.build().topHeight,
            player.rig.build().radius, false});
        for (const auto& robot : aiRobots) {
            const bool juggernaut =
                robot->build().robotClass == RobotClass::Large ||
                robot->build().robotClass == RobotClass::Titan;
            collapseRobots.push_back(CollapseSystem::RobotTarget{
                robot.get(), &robot->position, robot->build().topHeight,
                robot->build().radius, juggernaut});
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
        } else if (config.isSurvival()) {
            // Survival hostiles patrol around their spawns, while the 2 Large
            // robots and the roaming Titan Class colossus patrol the entire map.
            for (auto& robot : aiRobots) {
                if (robot->build().robotClass == RobotClass::Large ||
                    robot->build().robotClass == RobotClass::Titan) {
                    robot->setSearchCenter(Vector3{0.0f, 0.0f, 0.0f});
                    robot->setSearchRadius(420.0f);
                } else {
                    robot->setSearchRadius(kSurvivalSearchRadius);
                }
            }
        } else if (config.isDuel()) {
            // The 2 Large Titans in Duel roam broadly across the city streets.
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

        camera.position = Vector3{player.position.x, player.rig.build().eyeHeight,
                                  player.position.z - 8.0f};
        camera.target = Vector3{player.position.x, player.rig.build().eyeHeight,
                                player.position.z + 10.0f};
        camera.up = Vector3{0.0f, 1.0f, 0.0f};
        camera.fovy = kCameraFov;
        camera.projection = CAMERA_PERSPECTIVE;
        cameraController.yaw = player.yaw;

        // Building light fixtures double as point lights: collect and bucket
        // them spatially once so refreshFixtureLights only visits nearby cells.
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
        worldMap.configure(cityLayout, buildings);
        worldMap.setMilitaryBase(&militaryBase);
        worldMap.setWeaponsFactory(&weaponsFactory);
        worldMap.revealAround(player.position);

        // Index buildings in a 100u spatial grid for O(local) visibility queries.
        for (size_t i = 0; i < buildings.size(); ++i) {
            const int bcx = static_cast<int>(std::floor(buildings[i].origin.x / kBuildingCellSize));
            const int bcz = static_cast<int>(std::floor(buildings[i].origin.z / kBuildingCellSize));
            buildingCells_[buildingCellKey(bcx, bcz)].push_back(i);
        }
        visibleNearScratch_.reserve(96);
        visibleFarOrbsScratch_.reserve(128);

        damageSystem.addDeathListener([this](Damageable& entity) { onRobotDeath(entity); });
    }

    /**
     * Radius activation for building fixtures: every alive fixture within
     * LightingSystem::kStaticLightRadius of the player gets a managed point
     * light with the piece's own flicker seed — no nearest-N budget. Lights
     * stay active to radius * hysteresis so boundary fixtures do not pop;
     * the nearest fill first only when the shared pool overflows.
     */
    void refreshFixtureLights(const Vector3& cameraPos) {
        // Tiny 8.5u building wall sconces only visibly light nearby walls;
        // capping their dynamic point lights at 140u (while their emissive
        // glow orbs remain visible to 1200u) prevents GPU tile overflow.
        constexpr float kFixturePointRadius = 140.0f;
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
        struct Ranked {
            float distance;
            const BuildingPiece* fixture;
        };
        std::vector<Ranked> candidates;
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
                    candidates.push_back(Ranked{dSq, fixture});
                }
            }
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const Ranked& a, const Ranked& b) { return a.distance < b.distance; });
        for (const Ranked& candidate : candidates) {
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
            const bool nearRamp = cameraPos.x >= 26.0f && cameraPos.x <= 112.0f &&
                                  std::fabs(cameraPos.z - cityLayout.basement.rampZ) <= 32.0f;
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

    void updateHeadlights() {
        const Vector3 lampColor{1.0f, 0.78f, 0.46f};  // lightpost amber
        const Vector3 aiRed{1.0f, 0.23f, 0.18f};

        // --- Player -------------------------------------------------------
        if (playerAlive()) {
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
                        /*reserved=*/true);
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
        if (playerAlive() && !cameraController.firstPerson) {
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

        // --- Hostile AI radius activation (same 300u radius as building
        //     lights; reserved so building fixtures never starve AI cones) --
        headlightRefreshTimer_ -= lastFrameDt_;
        if (headlightRefreshTimer_ > 0.0f) return;
        headlightRefreshTimer_ = kAiHeadlightRefresh;

        const float hysteresis =
            LightingSystem::kRobotLightRadius * LightingSystem::kLightHysteresis;
        for (auto it = aiHeadlightIds_.begin(); it != aiHeadlightIds_.end();) {
            const float d = distanceXz(it->first->position, camera.position);
            if (!damageSystem.isAlive(*it->first) || d > hysteresis) {
                lighting.unregisterPointLight(it->second);
                it = aiHeadlightIds_.erase(it);
            } else {
                ++it;
            }
        }

        struct Ranked {
            float distance;
            AIRobot* robot;
        };
        std::vector<Ranked> candidates;
        candidates.reserve(aiRobots.size());
        for (const auto& robot : aiRobots) {
            if (robot->teamId == kPlayerTeam) continue;
            if (!damageSystem.isAlive(*robot)) continue;
            if (aiHeadlightIds_.count(robot.get()) != 0) continue;
            const float d = distanceXz(robot->position, camera.position);
            if (d > LightingSystem::kRobotLightRadius) continue;
            candidates.push_back(Ranked{d, robot.get()});
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const Ranked& a, const Ranked& b) { return a.distance < b.distance; });
        for (const Ranked& candidate : candidates) {
            const Vector3 lookDir = aiLookDirection(*candidate.robot);
            const Vector3 dir = torchBeamDirection(lookDir);
            const Vector3 pos = Vector3Add(candidate.robot->rig.headCenterWorld(),
                                           Vector3Scale(lookDir, kHeadlightOffset));
            // Reserved so in-radius AI headlights can evict a distant static
            // building fixture instead of getting starved when the city fills
            // the pool.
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
        if (!cameraController.firstPerson && playerAlive()) {
            glow(player.rig, player.yaw, kAllyVisorColor, true);
        }
        if (playerAlive()) {
            detailGlows(player.rig, player.yaw, player.rig.pelvisYaw, kAllyVisorColor);
        }
        const float detailRangeSq = kRigLodFarDistance * kRigLodFarDistance;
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
     * Subtle translucent additive volumetric beam cones on robot torches so
     * sweeping AI searchlights are legible across the same 300u radius as
     * building lights even across open streets.
     */
    void drawVolumetricHeadlightCones(const geom::Frustum& frustum) const {
        const float outerTan =
            std::sqrt(std::max(0.0f, 1.0f - kHeadlightCosOuter * kHeadlightCosOuter)) /
            kHeadlightCosOuter;
        const float endRadius = kVolumetricConeLength * outerTan * 0.85f;
        const float boundRadius = kVolumetricConeLength * 0.62f;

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
            const Vector3 mid = Vector3Add(origin, Vector3Scale(dir, kVolumetricConeLength * 0.5f));
            if (!frustum.intersectsSphere(mid, boundRadius)) return;
            const float fogFade =
                1.0f - std::clamp((dist - LightingSystem::kFogStart) /
                                      (205.0f - LightingSystem::kFogStart),
                                  0.0f, 1.0f) * 0.72f;
            lighting.drawVolumetricCone(origin, dir, kVolumetricConeLength, endRadius,
                                        color, kVolumetricConeOpacity * 1.15f * fogFade);
        };

        if (playerAlive() && !cameraController.firstPerson) {
            const Vector3 aim = cameraController.aimDirection;
            const Vector3 lookDir = Vector3LengthSqr(aim) > 1e-6f
                                        ? Vector3Normalize(aim)
                                        : Vector3{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
            emitCone(player.rig.headCenterWorld(), lookDir, Color{255, 200, 120, 255});
        }
        for (const auto& robot : aiRobots) {
            if (!damageSystem.isAlive(*robot)) continue;
            const Color color = robot->teamId == kPlayerTeam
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
            playerSpawn = cityLayout.teamSouthSpawns.front();
            for (int i = 0; i < config.alliedAiCount; ++i) {
                aiSpawns.push_back(cityLayout.teamSouthSpawns[static_cast<size_t>(i + 1)]);
            }
            for (int i = 0; i < config.enemyAiCount; ++i) {
                aiSpawns.push_back(cityLayout.teamNorthSpawns[static_cast<size_t>(i)]);
            }
            return;
        }

        if (config.isSurvival()) {
            playerSpawn = tacticalMap.snapToWalkable(cityLayout.survivalPlayerSpawn)
                              .value_or(cityLayout.survivalPlayerSpawn);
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

        playerSpawn = cityLayout.ffaSpawns.front();
        for (int i = 0; i < config.ffaAiCount; ++i) {
            aiSpawns.push_back(cityLayout.ffaSpawns[static_cast<size_t>(i + 1)]);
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

    void endMatch(const char* result) {
        if (gameOver) return;
        gameOver = true;
        spectating_ = false;
        spectatorAi_ = nullptr;
        hud.setSpectator(false, 0);
        hud.showGameOver(result);
        input.releasePointerLock();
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

        // Destroyed enemy AI robots explode (torso) or topple to the ground
        // (head) and leave examinable scrap metal wreckage behind.
        if (deadAi != nullptr) {
            deadAi->rig.visible = false;
            if (deadAi->teamId != player.teamId) {
                salvageSystem.spawnFromRobot(*deadAi, &arena, &debrisSystem, &lighting);
                // Queue a 3-minute replacement at the matching North Military Base factory!
                if (militaryBase.enabled()) {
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
            }
        }

        if (config.isDuel()) {
            if (playerDied) {
                endMatch("AI WINS");
            } else if (totalAliveAi() == 0) {
                endMatch("YOU WIN");  // both the heavy bird robot and the smaller robot are down
            }
            return;
        }

        if (config.isFfa() || config.isSurvival()) {
            if (playerDied) {
                endMatch("DEFEAT");
            } else if (totalAliveAi() == 0 && playerAlive()) {
                endMatch("YOU WIN");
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

    /** Spawn a freshly manufactured equivalent AI robot from a North Base factory. */
    AIRobot* spawnFactoryReplacement(const MilitaryBaseSystem::CompletedOrder& order) {
        static constexpr unsigned int kAiBodyPalette[8] = {
            0x6b6b4a, 0x8a4a3a, 0x5a6470, 0x9a8a6a,
            0x4a5f4a, 0x6f3a44, 0x7a5f42, 0x4f4f56,
        };
        const size_t idx = aiRobots.size();
        auto robot = std::make_unique<AIRobot>(damageSystem, &debrisSystem, order.robotClass);
        robot->teamId = kEnemyTeam;
        robot->position = order.spawnPosition;
        robot->yaw = order.spawnYaw;
        robot->rig.position = order.spawnPosition;
        robot->rig.yaw = order.spawnYaw;
        robot->rig.pelvisYaw = order.spawnYaw;
        robot->rig.setShader(lighting.getShader());
        robot->rig.setMetalTexture(lighting.robotMetalTexture());
        if (order.robotClass == RobotClass::Titan) {
            robot->rig.setColors(0x2a2f3au, 0xd93829u);
        } else if (order.robotClass == RobotClass::Large) {
            robot->rig.setColors(0x363d47u, 0xe85a2au);
        } else {
            robot->rig.setColors(kAiBodyPalette[idx % 8u], 0xd88a3a);
        }
        robot->rig.setVisorColor(kEnemyVisorColor);
        robot->setWorld(&arena, &tacticalMap);
        robot->setHighway(&highway);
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
        aiRobots.push_back(std::move(robot));
        aiTargets.push_back(rawPtr);
        collapseRobots.push_back(CollapseSystem::RobotTarget{
            rawPtr, &rawPtr->position, rawPtr->build().topHeight,
            rawPtr->build().radius, juggernaut});
        return rawPtr;
    }

    void handleAiRocket(AIRobot& robot, const Vector3& origin, const Vector3& dir) {
        broadcastGunshot(robot.position, robot.teamId);
        if (rocketSystem.fireIndependent(origin, dir, &robot)) {
            lighting.registerPointLight(origin, Vector3{1.0f, 0.56f, 0.18f},
                                        5.5f, 18.0f, false, 0, false, 0.14f);
        }
    }

    void handleAiArtillery(AIRobot& robot, const Vector3& origin,
                           const Vector3& launchVelocity) {
        broadcastGunshot(robot.position, robot.teamId);
        if (rocketSystem.fireArtilleryShell(origin, launchVelocity, &robot)) {
            lighting.registerPointLight(origin, Vector3{1.0f, 0.48f, 0.14f},
                                        9.0f, 30.0f, false, 0, false, 0.22f);
        }
    }

    void handleAiTurretShot(AIRobot& robot, const LaserShot& shot) {
        if (teammateInBeamCorridor(robot, shot) && laserSystem.wouldHitFriendly(shot)) {
            return;
        }
        broadcastGunshot(robot.position, robot.teamId);
        laserSystem.fireProjectile(shot);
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
        const float effectiveBefore =
            player.totalPartsHealth() + damageSystem.getShield(player);
        laserSystem.fire(shot);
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

        std::vector<float> effectiveBefore;
        effectiveBefore.reserve(aiRobots.size());
        for (const auto& robot : aiRobots) {
            effectiveBefore.push_back(robot->totalPartsHealth() +
                                      damageSystem.getShield(*robot));
        }

        const RobotBuild& pb = player.rig.build();
        const float weaponRange =
            pb.weaponRange * (input.raiseArms() ? skills.aimedRangeMultiplier() : 1.0f);
        const float weaponDamage = pb.weaponDamage * skills.weaponDamageMultiplier();
        const float energyCost = kLaserCostPerBolt * skills.laserEnergyCostMultiplier();
        LaserShot shot{muzzleRightArm, muzzleLeftArm, aim, &player, fireSlot0, fireSlot1,
                       Vector3{}, Vector3{}, false, false, weaponRange, weaponDamage,
                       energyCost};
        laserSystem.fire(shot);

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
            const bool hitThisBot = effectiveAfter < effectiveBefore[i] - 1e-3f;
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
                    robot.notifyAttackedBy(&player, player.position);
                }
            }
        }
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
        if (rocketSystem.fire(origin, direction, &player)) {
            player.rig.shoulderRocketLoaded = false;
            lighting.registerPointLight(origin, Vector3{1.0f, 0.56f, 0.18f},
                                        5.0f, 16.0f, false, 0, false, 0.14f);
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
        }

        hud.update(player.parts, damageSystem.getShield(player), player.maxShield, target);

        // Minimap sensor frame: moving robots inside the sensor range around
        // the player (or the spectated ally).
        {
            const bool spectated = spectating_ && spectatorAi_ != nullptr;
            const Vector3 focusPos = spectated ? spectatorAi_->position : player.position;
            const float focusYaw = spectated ? spectatorAi_->yaw : player.yaw;
            std::vector<MinimapBlip> blips;
            for (size_t i = 0; i < aiRobots.size(); ++i) {
                const size_t velocityIndex = i + 1;
                if (velocityIndex >= lastTargetVelocities_.size()) break;
                const float speed =
                    Vector3Length(lastTargetVelocities_[velocityIndex]);
                if (speed < kMovingThreshold) continue;
                blips.push_back(MinimapBlip{
                    Vector2{aiRobots[i]->position.x, aiRobots[i]->position.z},
                    aiRobots[i]->teamId == player.teamId});
            }
            hud.updateMinimap(focusPos, focusYaw, blips);
        }

        hud.setJumpjetFuel(player.jumpjetFuel(), player.maxJumpjetFuel(),
                           player.jumpjetRegenerating());
        hud.setDashFuel(player.dashFuel(), PlayerRobot::kDashFuelMax,
                        player.dashRegenerating());
        hud.setEnergy(player.energy, player.maxEnergy);
        hud.setRocketReady(rocketSystem.cooldownReady());
        hud.setExperience(config.isSurvival(), experience.level(),
                          experience.currentExp(), experience.expToNextLevel(),
                          experience.isMaxLevel());
        const float levelUpAlpha = std::clamp(levelUpTimer_ / 0.8f, 0.0f, 1.0f);
        hud.setLevelUpBanner(levelUpTitle_, levelUpSubtitle_, levelUpAlpha);

        const RepairBaySystem::PromptInfo bayPrompt =
            (playerAlive() && !spectating_) ? repairBays.queryPrompt(player.position)
                                            : RepairBaySystem::PromptInfo{};
        if (bayPrompt.visible) {
            hud.setExaminePrompt(bayPrompt.text);
        } else if (examineTarget_.has_value() && playerAlive() && !spectating_) {
            if (examineTarget_->kind == SalvageSystem::PieceKind::DroppedRifle) {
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
        const bool uiCapturesMouse = mechLoadout.isOpen() || repairBays.isModalOpen();
        if (!smokeMode) input.update(!uiCapturesMouse);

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

        // Toggle [U] Mech Loadout overlay (auto-opens Inventory side-by-side
        // so weapons can be dragged straight into hand/shoulder slots).
        if (!gameOver && input.loadoutToggled()) {
            const bool nextOpen = !mechLoadout.isOpen();
            mechLoadout.setOpen(nextOpen);
            inventory.setOpen(nextOpen);
            if (nextOpen) {
                worldMap.setOpen(false);
                if (!smokeMode) input.releasePointerLock();
            }
        }

        // While [U] Mech Loadout / Skills overlay is open, freeze combat & let
        // mouse drag weapons, switch tabs, or invest skill points.
        if (mechLoadout.isOpen()) {
            std::string toast;
            const bool uiChanged = mechLoadout.updateUi(player, inventory, &toast, &skills);
            if (uiChanged) {
                syncSkillsToSystems(/*preserveCurrentHp=*/false);
            }
            if (!toast.empty()) {
                salvageToast_ = std::move(toast);
                salvageToastTimer_ = 2.6f;
            }
            salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
            hud.setPointerLocked(true);  // hide "CLICK TO PLAY" behind overlay
            updateHud();
            return;
        }

        // Toggle right-hand-side 2D RPG inventory overlay on [I] and full
        // 2D World Map overlay on [M].
        if (!gameOver && input.inventoryToggled()) {
            inventory.toggleOpen();
        }
        if (!gameOver && input.worldMapToggled()) {
            worldMap.toggleOpen();
        }

        damageSystem.update(dt);
        if (!repairBays.isBusy()) {
            cameraController.updateLook(dt);
        }

        if (playerAlive() && !spectating_) {
            if (repairBays.isBusy()) {
                repairBays.update(dt, player, cameraController, arena, &lighting);
            } else {
                player.update(dt, input, cameraController.yaw, cameraController.aimPoint);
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
            input.fireHeld() && playerFireCooldown_ <= 0.0f) {
            firePlayerVolley();
            playerFireCooldown_ = kPlayerFireCooldown;
        }

        // Right-click: shoulder rocket (edge-triggered; the pod's own cooldown
        // gates the launch).
        if (!gameOver && playerAlive() && !spectating_ && !repairBays.isBusy() &&
            input.rocketPressed()) {
            fireRocket();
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
            const std::vector<AiTargetSnapshot>& targets = buildTargets();
            for (const auto& robot : aiRobots) {
                robot->update(dt, targets);
                if (damageSystem.isAlive(*robot)) {
                    repairBays.collide(robot->position, robot->build().radius,
                                       robot->build().topHeight);
                    robot->rig.position = robot->position;
                }
                if (gameOver) break;
            }
            if (spectating_) {
                cameraController.syncTransformAndAim();
            }
            if (profileEnabled_) profileAiTime_ += GetTime() - aiStart;
        }

        const double systemsStart = profileEnabled_ ? GetTime() : 0.0;
        debrisSystem.update(dt, robotPositions());
        laserSystem.update(dt);
        rocketSystem.update(dt);
        player.rig.shoulderRocketLoaded = rocketSystem.cooldownReady() >= 0.999f;
        collapseSystem.update(dt, collapseRobots);
        salvageSystem.update(dt, &arena);
        if (militaryBase.enabled() && !gameOver) {
            const auto built = militaryBase.update(
                dt, player.position, playerAlive(), robotPositions(), arena,
                &tacticalMap, &laserSystem, &debrisSystem, &lighting);
            for (const MilitaryBaseSystem::CompletedOrder& order : built) {
                spawnFactoryReplacement(order);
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
                if (bayPrompt.visible) {
                    if (repairBays.tryInteract(player, inventory) && !smokeMode) {
                        input.releasePointerLock();
                    }
                    std::string toast;
                    if (repairBays.consumeToast(toast)) {
                        salvageToast_ = std::move(toast);
                        salvageToastTimer_ = 2.8f;
                    }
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
        hud.setPointerLocked(smokeMode || input.isPointerLocked());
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
        for (const auto& bot : aiRobots) {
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
            for (size_t i = 0; i < aiRobots.size(); ++i) {
                if (aiRobots[i].get() == owner) return static_cast<int>(i);
            }
            return -1;
        };
        for (const SalvageSystem::SalvageWreck& w : salvageSystem.wrecks()) {
            data.wrecks.push_back(SavedWreck{
                ownerIndexOf(w.owner), w.deathCause, w.scrapRemaining, w.collected});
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
        data.mapRevealPoints = worldMap.revealPoints();
        data.playerLevel = experience.level();
        data.playerExp = experience.currentExp();
        data.playerTotalExp = experience.totalExp();
        data.playerLeftHand = mechLoadout.leftHand();
        data.playerRightHand = mechLoadout.rightHand();
        data.playerLeftShoulder = mechLoadout.leftShoulder();
        data.playerRightShoulder = mechLoadout.rightShoulder();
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
            inventory.setSlot(i, s.id, s.weightTons);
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
                owner, w.deathCause, ItemId::ScrapMetal, w.scrapRemaining, w.collected});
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
        mechLoadout.syncToRobot(player);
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

        cameraController.syncTransformAndAim();
        updateHud();
    }

    void draw(const PauseMenu* overlayMenu = nullptr) {
        worldRenderer::drawFrame(*this, overlayMenu);
    }
};
