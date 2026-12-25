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
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/CollapseSystem.hpp"
#include "world/DebrisSystem.hpp"
#include "world/Highway.hpp"
#include "world/LightingSystem.hpp"
#include "world/StreetLightSystem.hpp"

namespace {
constexpr float kCameraFov = 70.0f;
constexpr float kMaxFrameDelta = 0.1f;
constexpr float kSmokeDelta = 1.0f / 60.0f;
constexpr int kSmokeFrames = 1680;
constexpr int kSkirmishSmokeFrames = 2400;
constexpr int kSmokeFriendlyFireDelay = 30;
constexpr int kSmokeSpectatorDeathDelay = 10;

constexpr int kWindowWidth = 1280;
constexpr int kWindowHeight = 720;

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

float distanceXz(const Vector3& a, const Vector3& b) {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

Vector3 toward(const Vector3& from, const Vector3& to) {
    return Vector3{to.x - from.x, 0.0f, to.z - from.z};
}

bool surfaceTexturesValid(const LightingSystem& lighting, const RobotRig& rig) {
    const SurfaceTextures& st = lighting.surfaceTextures();
    const Texture2D& concrete = st.concreteTexture();
    const Texture2D& pillar = st.pillarMetalTexture();
    const Texture2D& brick = st.brickTexture();
    const Texture2D& asphalt = st.asphaltTexture();
    const Texture2D& sidewalk = st.sidewalkTexture();
    const Texture2D& sand = st.sandTexture();
    const Texture2D& robot = st.robotMetalTexture();
    return lighting.surfaceTexturesReady() &&
           concrete.id != 0 && concrete.width >= 256 && concrete.height >= 256 &&
           pillar.id != 0 && pillar.width >= 256 && pillar.height >= 256 &&
           brick.id != 0 && brick.width >= 256 && brick.height >= 256 &&
           asphalt.id != 0 && asphalt.width >= 256 && asphalt.height >= 256 &&
           sidewalk.id != 0 && sidewalk.width >= 256 && sidewalk.height >= 256 &&
           sand.id != 0 && sand.width >= 256 && sand.height >= 256 &&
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
}  // namespace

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
    RepairBaySystem repairBays;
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

    [[nodiscard]] static int64_t fixtureCellKey(int cx, int cz) {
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
        int largeIndex = 0;
        for (int i = 0; i < config.aiCount(); ++i) {
            // New Game (Survival) and Duel field small Standard mechs, medium
            // Heavy bird mechs, and 2 colossal wandering 4-laser Large Titans.
            RobotClass robotClass = RobotClass::Standard;
            if (config.isDuel()) {
                if (i == 0) robotClass = RobotClass::Heavy;
                else if (i >= 2) robotClass = RobotClass::Large;
            } else if (config.isSurvival()) {
                if (i == 0 || i == config.aiCount() / 2) {
                    robotClass = RobotClass::Large;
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
              if (robotClass == RobotClass::Large) {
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
            robot->setThinkPhase(static_cast<float>(i) /
                                 static_cast<float>(std::max<size_t>(1, aiRobots.capacity())));
            aiRobots.push_back(std::move(robot));
            aiTargets.push_back(aiRobots.back().get());
        }

        for (AIRobot* robot : aiTargets) {
            robot->onFire([this, robot](const LaserShot& shot) {
                handleAiShot(*robot, shot);
            });
        }

        // Stable robot refs for collapse interaction (falling-damage + stepping).
        collapseRobots.push_back(CollapseSystem::RobotTarget{&player, &player.position});
        for (const auto& robot : aiRobots) {
            collapseRobots.push_back(
                CollapseSystem::RobotTarget{robot.get(), &robot->position});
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
            // Titans roam widely across the entire city map.
            for (auto& robot : aiRobots) {
                if (robot->build().robotClass == RobotClass::Large) {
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
        worldMap.revealAround(player.position);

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
        // Small reserved point lights co-located with the emissive glow
        // strips; they read as the strips casting light on the robot's own
        // parts. The player's are reserved so their own mech is always lit.
        if (playerAlive()) {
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
        rlDisableBackfaceCulling();

        const auto emitCone = [&](const Vector3& headPos, const Vector3& lookDir,
                                  Color color) {
            const Vector3 dir = torchBeamDirection(lookDir);
            const Vector3 origin = Vector3Add(headPos, Vector3Scale(lookDir, kHeadlightOffset));
            const float dist = Vector3Distance(camera.position, origin);
            if (dist > LightingSystem::kRobotLightRadius * LightingSystem::kLightHysteresis) {
                return;
            }
            const Vector3 mid = Vector3Add(origin, Vector3Scale(dir, kVolumetricConeLength * 0.5f));
            if (!frustum.intersectsSphere(mid, boundRadius)) return;
            const float fogFade =
                1.0f - std::clamp((dist - LightingSystem::kFogStart) /
                                      (LightingSystem::kFogEnd - LightingSystem::kFogStart),
                                  0.0f, 1.0f) * 0.65f;
            lighting.drawVolumetricCone(origin, dir, kVolumetricConeLength, endRadius,
                                        color, kVolumetricConeOpacity * fogFade);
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

        rlEnableBackfaceCulling();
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
                        levelUpTitle_ = TextFormat("LEVEL UP!  LEVEL %d", gain.newLevel);
                        levelUpSubtitle_ = experience.isMaxLevel()
                                               ? "MAX LEVEL 50 REACHED"
                                               : TextFormat("NEXT LEVEL: %d EXP",
                                                            experience.expToNextLevel());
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
        LaserShot shot{muzzleRightArm, muzzleLeftArm, aim, &player, fireSlot0, fireSlot1,
                       Vector3{}, Vector3{}, false, false, pb.weaponRange, pb.weaponDamage};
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
                    if (proj > 0.0f && proj <= pb.weaponRange) {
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

        hud.setJumpjetFuel(player.jumpjetFuel(), PlayerRobot::kJumpjetFuelMax,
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
        if (!smokeMode) input.update();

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
            hud.setPointerLocked(false);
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

        // While [U] Mech Loadout is open, freeze combat & let mouse drag weapons.
        if (mechLoadout.isOpen()) {
            std::string toast;
            if (mechLoadout.updateUi(player, inventory, &toast) || !toast.empty()) {
                if (!toast.empty()) {
                    salvageToast_ = std::move(toast);
                    salvageToastTimer_ = 2.6f;
                }
            }
            salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
            hud.setPointerLocked(false);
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

        tacticalMap.refreshIfNeeded(damageSystem.navigationRevision());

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
                TraceLog(LOG_INFO,
                         "profile: %.2f ms/frame | ai %.2f | systems %.2f | "
                         "draw %.2f (world %.2f scene %.2f present %.2f) | "
                         "rigBoxes %d cachedBld %d cubes %d lights %d (up %d, dyn %d) | frames %d",
                         profileWindow_ * 1000.0 / std::max(1, profileWindowFrames_),
                         profileAiTime_ * toMs, profileSystemsTime_ * toMs,
                         profileDrawTime_ * toMs, profileDrawWorld_ * toMs,
                         profileDrawScene_ * toMs, profileDrawPresent_ * toMs,
                           lastFrameRigBoxes_, lastFrameCachedBuildings_,
                           lighting.cubesDrawn(), lighting.activeLightCount(),
                           lighting.uploadedLights(), lighting.dynamicLightCount(),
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
        return data;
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
        levelUpTimer_ = 0.0f;
        mechLoadout.restoreWeapons(data.playerLeftHand, data.playerRightHand,
                                   data.playerLeftShoulder, data.playerRightShoulder);
        mechLoadout.syncToRobot(player);

        cameraController.syncTransformAndAim();
        updateHud();
    }

    void draw(const PauseMenu* overlayMenu = nullptr) {
        const double drawStart = profileEnabled_ ? GetTime() : 0.0;
        BeginDrawing();
        ClearBackground(kSkyColor);

        const geom::Frustum frustum = geom::Frustum::fromCamera(camera);
        lighting.beginLighting(camera, &frustum);
        BeginMode3D(camera);

        arena.draw(&lighting);
        beginBuildingCacheFrame();  // budget static-mesh bakes across frames
        lastFrameCachedBuildings_ = 0;
        for (const Building& building : buildings) {
            building.draw(&lighting, &frustum, &camera.position);
            if (building.renderCache != nullptr) ++lastFrameCachedBuildings_;
        }
        for (const Building& props : propsBuildings) {
            props.draw(&lighting, &frustum, &camera.position);
        }
        highway.building.draw(&lighting, &frustum, &camera.position);
        repairBays.draw(lighting, &frustum, lighting.time());
        streetLights.draw(&frustum);
        drawPlayerJumpjet();
        drawDashTrails();
        drawVisorGlows();

        // Robots beyond the far rig tier render as one batched cube each,
        // folded into the world pass so they share its draw batching.
        lastFrameRigBoxes_ = 0;
        for (const auto& robot : aiRobots) {
            if (!robot->rig.visible) continue;
            const Vector3 center = Vector3Add(
                robot->position, Vector3{0.0f, robot->build().topHeight * 0.5f, 0.0f});
            if (!frustum.intersectsSphere(center, robot->build().topHeight)) continue;
            // Fog cull: fully fogged robots are invisible, so skip their
            // stand-in cubes entirely.
            if (Vector3Distance(camera.position, center) > LightingSystem::kFogEnd) {
                continue;
            }
            if (rigLodTier(Vector3Distance(camera.position, center)) != RigLod::Box) {
                continue;
            }
            lighting.drawCube(
                center,
                Vector3{robot->build().radius * 2.0f, robot->build().topHeight,
                        robot->build().radius * 2.0f},
                robot->rig.baseColor(), robot->yaw, false, 1.0f, 0.0f, 0.0f,
                SurfaceKind::Metal);
            ++lastFrameRigBoxes_;
        }
        lighting.endWorldPass();
        if (profileEnabled_) {
            const double now = GetTime();
            profileDrawWorld_ += now - drawStart;
            profileSceneStart_ = now;
        }

        lighting.setMaterial(kRobotSurfaceMetallic, kRobotSurfaceRoughness, 1.0f);
        player.draw();
        for (const auto& robot : aiRobots) {
            const Vector3 center = Vector3Add(
                robot->position, Vector3{0.0f, robot->build().topHeight * 0.5f, 0.0f});
            if (!frustum.intersectsSphere(center, robot->build().topHeight)) continue;
            // Fog cull: past the fog end a full rig would render as pure
            // fog color, so skip the skeleton entirely.
            if (Vector3Distance(camera.position, center) > LightingSystem::kFogEnd) {
                continue;
            }
            const RigLod lod = rigLodTier(Vector3Distance(camera.position, center));
            if (lod == RigLod::Box) continue;  // drawn as a cube in the world pass
            robot->draw(lod);
        }
        salvageSystem.draw(&frustum, &camera.position);

        lighting.setMaterial();
        debrisSystem.draw(&frustum);
        laserSystem.draw();
        rocketSystem.draw();

        // First person renders the real world rig: the camera sits inside the
        // head, whose inner faces backface-cull away, so the parts visible
        // from the player's point of view (shoulders, arms, torso top) are
        // the actual robot, lit by the real headlight cone plus the reserved
        // viewmodel cone + omni lights. No ambient floor: nothing is faked.
        if (aiDebug) {
            for (const auto& robot : aiRobots) {
                const Vector3 center = Vector3Add(
                    robot->position, Vector3{0.0f, robot->build().topHeight * 0.5f, 0.0f});
                if (frustum.intersectsSphere(center, robot->build().topHeight)) {
                    robot->drawDebug3D();
                }
            }
        }

        lighting.endLighting();
        salvageSystem.drawEffects(player.position, lighting.time());
        repairBays.drawEffects(lighting.time());
        drawVolumetricHeadlightCones(frustum);

        EndMode3D();

        reticle.draw();
        hud.draw();
        inventory.drawOverlay();
        mechLoadout.draw(player, inventory);
        worldMap.draw(player.position, player.yaw, repairBays);
        repairBays.drawUi(player, inventory);
        if (overlayMenu != nullptr && overlayMenu->isOpen()) {
            overlayMenu->draw();
        }
        if (aiDebug) {
            if (const AIRobot* focus = debugFocusAi()) focus->drawDebugHud();
        }
        if (profileEnabled_) {
            const double now = GetTime();
            profileDrawScene_ += now - profileSceneStart_;
            profilePresentStart_ = now;
        }
        EndDrawing();
        if (profileEnabled_) {
            const double now = GetTime();
            profileDrawPresent_ += now - profilePresentStart_;
            profileDrawTime_ += now - drawStart;
        }
    }
};

namespace {

bool runCombatSmokeTests() {
    bool passed = true;

    bool glassBlocked = false;
    bool destroyedGlassOpen = false;
    {
        DamageSystem damage;
        LaserSystem laser(damage, nullptr);

        BuildingPiece wall;
        wall.type = PieceType::WindowGlass;
        wall.center = Vector3{0.0f, 2.0f, 0.0f};
        wall.half = Vector3{2.0f, 2.0f, 0.25f};
        wall.health = wall.maxHealth = 100.0f;
        wall.baseColor = ColorHex(0x88ccff);
        wall.scorch = 1.0f;

        BuildingPiece target;
        target.type = PieceType::WallPanel;
        target.center = Vector3{0.0f, 2.0f, 10.0f};
        target.half = Vector3{1.0f, 1.0f, 1.0f};
        target.health = target.maxHealth = 100.0f;
        target.baseColor = ColorHex(0xcccccc);
        target.scorch = 1.0f;

        damage.registerEntity(wall);
        damage.registerEntity(target);

        const Vector3 muzzle{0.0f, 2.0f, -10.0f};
        const Vector3 aim{0.0f, 2.0f, 10.0f};
        const LaserShot shot{muzzle, muzzle, aim, nullptr, true, false};

        const LaserSystem::BeamTrace blockedTrace = laser.traceBeam(muzzle, aim, nullptr);
        laser.fire(shot);
        glassBlocked = blockedTrace.entity == &wall &&
                       wall.health == wall.maxHealth - LaserSystem::kBeamDamage &&
                       target.health == target.maxHealth;

        damage.applyDamage(wall, 1.0e6f);
        const LaserSystem::BeamTrace openTrace = laser.traceBeam(muzzle, aim, nullptr);
        laser.fire(shot);
        destroyedGlassOpen = openTrace.entity == &target &&
                             target.health == target.maxHealth - LaserSystem::kBeamDamage;
    }

    // --- Laser energy pool + 150-unit beam range ------------------------------
    // Full two-bolt volleys cost 4; partial volleys fire only the affordable
    // arms; dry pools fire nothing; energy regenerates at 7/s with no delay.
    // The beam (and its bolt visual) clips at 150 units.
    bool laserEnergyVolleys = false;
    bool laserEnergyPartial = false;
    bool laserEnergyRegen = false;
    bool laserRangeClip = false;
    {
        DamageSystem damage;
        LaserSystem laser(damage, nullptr);
        PlayerRobot shooter{damage, nullptr, nullptr};

        const Vector3 muzzle{0.0f, 2.0f, 0.0f};
        const Vector3 aim{0.0f, 2.0f, 300.0f};

        // Two full two-bolt volleys: 50 - 2 * 4 = 42.
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, true});
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, true});
        laserEnergyVolleys = std::abs(shooter.energy - 42.0f) < 1e-3f;

        // 3 energy pays for exactly one bolt (partial volley).
        shooter.energy = 3.0f;
        const int boltsBefore = laser.boltCount();
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, true});
        laserEnergyPartial = laser.boltCount() == boltsBefore + 1 &&
                             std::abs(shooter.energy - 1.0f) < 1e-3f;

        // 1 energy cannot pay for any bolt: no bolts spawn, nothing spent.
        shooter.energy = 1.0f;
        const int boltsHeld = laser.boltCount();
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, true});
        laserEnergyPartial = laserEnergyPartial &&
                             laser.boltCount() == boltsHeld &&
                             std::abs(shooter.energy - 1.0f) < 1e-3f;

        // Regeneration: 7 per second, no delay.
        shooter.energy = 0.0f;
        damage.update(2.0f);
        laserEnergyRegen = std::abs(shooter.energy - 14.0f) < 1e-3f;

        // Beam range: a piece at 100 is hit; one at 250 is past the 200-unit
        // pistol range and the bolt vanishes without reaching it.
        BuildingPiece nearPiece;
        nearPiece.type = PieceType::WallPanel;
        nearPiece.center = Vector3{0.0f, 2.0f, 100.0f};
        nearPiece.half = Vector3{2.0f, 2.0f, 0.5f};
        nearPiece.health = nearPiece.maxHealth = 100.0f;
        BuildingPiece farPiece = nearPiece;
        farPiece.center = Vector3{0.0f, 2.0f, 250.0f};
        damage.registerEntity(nearPiece);
        damage.registerEntity(farPiece);
        shooter.energy = 50.0f;
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, false});
        laserRangeClip =
            nearPiece.health == nearPiece.maxHealth - LaserSystem::kBeamDamage &&
            farPiece.health == farPiece.maxHealth;
    }

    // --- Shoulder rocket: cooldown, direct hit + splash, flight profile ------
    bool rocketDirectSplash = false;
    bool rocketCooldown = false;
    bool rocketStraightThenFall = false;
    bool rocketGroundBlast = false;
    {
        DamageSystem damage;
        RocketSystem rockets(damage, nullptr, nullptr);

        AIRobot direct{damage, nullptr, RobotClass::Standard};
        AIRobot splashBot{damage, nullptr, RobotClass::Standard};
        AIRobot outside{damage, nullptr, RobotClass::Standard};
        for (AIRobot* bot : {&direct, &splashBot, &outside}) {
            (void)bot;
        }
        direct.position = Vector3{0.0f, 0.0f, 50.0f};
        direct.rig.position = direct.position;
        splashBot.position = Vector3{0.0f, 0.0f, 53.0f};
        splashBot.rig.position = splashBot.position;
        outside.position = Vector3{0.0f, 0.0f, 65.0f};
        outside.rig.position = outside.position;

        // Cooldown gate: the first launch works, an immediate second is
        // rejected, and the pod re-readies over kCooldown seconds. The aim
        // tilts up to the direct bot's torso — a flat y=2 rocket passes
        // between a giant robot's legs.
        const Vector3 torsoAim =
            Vector3Normalize(Vector3{0.0f, 1.7f, 50.0f});
        rocketCooldown =
            rockets.fire(Vector3{0.0f, 2.0f, 0.0f}, torsoAim, nullptr) &&
            !rockets.fire(Vector3{0.0f, 2.0f, 0.0f}, torsoAim, nullptr) &&
            rockets.cooldownReady() < 1.0f;
        for (int i = 0; i < 200 && rockets.rocketCount() > 0; ++i) {
            rockets.update(kSmokeDelta);
        }
        // Direct bot takes 30 (shield 100 -> 70); the splash bot inside 7
        // units of the impact takes 10 (-> 90); the bot 15 units out is
        // untouched.
        rocketDirectSplash =
            rockets.explosionCount() == 1 &&
            std::abs(direct.shield - 70.0f) < 1e-3f &&
            std::abs(splashBot.shield - 90.0f) < 1e-3f &&
            std::abs(outside.shield - 100.0f) < 1e-3f;

        // Flight profile: straight flight at cruise speed for the first 75
        // units, then burnout — drag bleeds momentum while gravity pulls the
        // rocket down until it detonates on the ground.
        DamageSystem flightDamage;
        RocketSystem flight(flightDamage, nullptr, nullptr);
        flight.fire(Vector3{0.0f, 2.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f}, nullptr);
        for (int i = 0; i < 60; ++i) flight.update(kSmokeDelta);
        const RocketSystem::RocketState cruise = flight.rocketState(0);
        const bool straightCruise =
            std::abs(cruise.position.y - 2.0f) < 0.05f &&
            std::abs(cruise.traveled - 60.0f) < 2.0f;
        for (int i = 0; i < 30 && flight.rocketCount() > 0; ++i) {
            flight.update(kSmokeDelta);
        }
        const RocketSystem::RocketState burnout = flight.rocketState(0);
        const bool falling =
            flight.rocketCount() == 0 ||
            (burnout.traveled > 75.0f && burnout.velocity.y < 0.0f &&
             Vector3Length(burnout.velocity) < RocketSystem::kCruiseSpeed);
        for (int i = 0; i < 400 && flight.rocketCount() > 0; ++i) {
            flight.update(kSmokeDelta);
        }
        rocketStraightThenFall = straightCruise && falling;
        rocketGroundBlast = flight.rocketCount() == 0 && flight.explosionCount() == 1;
    }

    // --- Ray-grid registration regression ------------------------------------
    // Pieces added through the DamageSystem-taking overload must block beams.
    // (It once pre-marked them raySpatiallyIndexed, which made their ray-grid
    // insertion skip — AI lasers passed straight through world walls without
    // damaging them.)
    bool wallBlocksAiBeam = false;
    {
        DamageSystem damage;
        Arena arena;
        LaserSystem laser(damage, &arena);
        std::vector<std::unique_ptr<BuildingPiece>> wallPieces;
        auto wall = std::make_unique<BuildingPiece>();
        wall->type = PieceType::WallPanel;
        wall->center = Vector3{0.0f, 2.0f, 20.0f};
        wall->half = Vector3{6.0f, 2.5f, 0.5f};
        wall->health = wall->maxHealth = 1.0e6f;
        wall->baseColor = ColorHex(0xa8a8a8);
        damage.registerEntity(*wall);  // BuildingFactory registers every piece
        wallPieces.push_back(std::move(wall));
        arena.addBuildingPieces(wallPieces, damage);

        BuildingPiece target;
        target.type = PieceType::WallPanel;
        target.center = Vector3{0.0f, 2.0f, 40.0f};
        target.half = Vector3{2.0f, 2.0f, 0.5f};
        target.health = target.maxHealth = 100.0f;
        target.baseColor = ColorHex(0xcccccc);
        damage.registerEntity(target);

        AIRobot shooter{damage, nullptr, RobotClass::Standard};
        const Vector3 muzzle{0.0f, 2.0f, 10.0f};  // behind the wall
        const Vector3 aim{0.0f, 2.0f, 40.0f};     // target beyond the wall
        const LaserShot shot{muzzle, muzzle, aim, &shooter, true, false};
        const LaserSystem::BeamTrace trace = laser.traceBeam(muzzle, aim, &shooter);
        laser.fire(shot);

        BuildingPiece* wallPiece = wallPieces.front().get();
        // The wall absorbs the beam: it takes exactly one bolt of damage, the
        // trace stops at the wall, and the target beyond is untouched.
        wallBlocksAiBeam =
            trace.entity == wallPiece &&
            std::abs(trace.distance - 9.5f) < 0.05f &&
            wallPiece->health == wallPiece->maxHealth - LaserSystem::kBeamDamage &&
            target.health == target.maxHealth;
    }

    bool jumpArc = false;
    bool jumpjetThrust = false;
    bool jumpjetFuelDelay = false;
    bool oneLegJump = false;
    bool oneLegNoJet = false;
    bool noLegsNoJump = false;
    bool crouchSpeed = false;
    bool crouchStance = false;
    bool groundJumpCrouch = false;
    bool airNoCrouch = false;
    bool hipSwagger = false;
    bool hipNoSideStep = false;
    bool aimKillsSwagger = false;
    bool aimSideStep = false;
    bool idleAimSettles = false;
    bool idleSettles = false;
    bool crouchAimSideStep = false;
    bool aimSpeedPenalty = false;
    bool crouchAimNoStack = false;
    {
        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};

        DamageSystem damage;
        PlayerRobot player{damage, nullptr, nullptr};
        InputManager input;
        const auto step = [&](bool pressed, bool held, float dt) {
            input.setJumpState(pressed, held);
            player.update(dt, input, 0.0f, aim);
        };

        step(false, false, kSmokeDelta);
        step(true, true, kSmokeDelta);
        float peak = 0.0f;
        for (int i = 0; i < 120; ++i) {
            peak = std::max(peak, player.position.y);
            step(false, true, kSmokeDelta);
        }
        jumpArc = player.grounded() && peak > 1.30f && peak < 1.60f;

        DamageSystem jetDamage;
        PlayerRobot jetPlayer{jetDamage, nullptr, nullptr};
        InputManager jetInput;
        const auto jetStep = [&](bool pressed, bool held, float dt) {
            jetInput.setJumpState(pressed, held);
            jetPlayer.update(dt, jetInput, 0.0f, aim);
        };

        jetStep(true, true, kSmokeDelta);
        for (int i = 0; i < 12; ++i) jetStep(false, true, kSmokeDelta);
        jetStep(true, true, kSmokeDelta);
        const bool jetActivated = jetPlayer.jumpjetActive();
        const float fuelStart = jetPlayer.jumpjetFuel();
        float jetPeak = 0.0f;
        for (int i = 0; i < 60; ++i) {
            jetPeak = std::max(jetPeak, jetPlayer.position.y);
            jetStep(false, true, kSmokeDelta);
        }
        jumpjetThrust = jetActivated && jetPlayer.jumpjetActive() &&
                        fuelStart - jetPlayer.jumpjetFuel() > 0.75f && jetPeak > 3.0f;

        jetStep(false, false, kSmokeDelta);
        const float fuelReleased = jetPlayer.jumpjetFuel();
        for (int i = 0; i < 190; ++i) jetStep(false, false, 0.1f);
        const float fuelBeforeRegen = jetPlayer.jumpjetFuel();
        for (int i = 0; i < 20; ++i) jetStep(false, false, 0.1f);
        jumpjetFuelDelay = std::abs(fuelBeforeRegen - fuelReleased) < 0.02f &&
                           jetPlayer.jumpjetFuel() > fuelBeforeRegen + 0.15f;

        DamageSystem oneLegDamage;
        PlayerRobot oneLegPlayer{oneLegDamage, nullptr, nullptr};
        oneLegPlayer.takePartDamage(RobotPart::LegL, 1.0e6f, {});
        InputManager oneLegInput;
        const auto oneLegStep = [&](bool pressed, bool held, float dt) {
            oneLegInput.setJumpState(pressed, held);
            oneLegPlayer.update(dt, oneLegInput, 0.0f, aim);
        };
        oneLegStep(true, true, kSmokeDelta);
        float oneLegPeak = 0.0f;
        for (int i = 0; i < 90; ++i) {
            oneLegPeak = std::max(oneLegPeak, oneLegPlayer.position.y);
            oneLegStep(false, true, kSmokeDelta);
        }
        oneLegJump = oneLegPeak > 0.60f && oneLegPeak < 0.85f;

        oneLegStep(true, true, kSmokeDelta);
        oneLegNoJet = !oneLegPlayer.jumpjetActive();

        DamageSystem noLegDamage;
        PlayerRobot noLegPlayer{noLegDamage, nullptr, nullptr};
        noLegPlayer.takePartDamage(RobotPart::LegL, 1.0e6f, {});
        noLegPlayer.takePartDamage(RobotPart::LegR, 1.0e6f, {});
        InputManager noLegInput;
        noLegInput.setJumpState(true, true);
        noLegPlayer.update(kSmokeDelta, noLegInput, 0.0f, aim);
        float noLegPeak = 0.0f;
        for (int i = 0; i < 60; ++i) {
            noLegPeak = std::max(noLegPeak, noLegPlayer.position.y);
            noLegInput.setJumpState(false, true);
            noLegPlayer.update(kSmokeDelta, noLegInput, 0.0f, aim);
        }
        noLegsNoJump = noLegPeak < 0.01f;

        // Holding C on the ground slows walking to one quarter speed and holds
        // the crouched stance; airborne C crouch is suppressed, and a mid-air
        // Space press ignites the jumpjets without adding any crouch.
        DamageSystem normalWalkDamage;
        PlayerRobot normalWalkPlayer{normalWalkDamage, nullptr, nullptr};
        InputManager normalWalkInput;
        normalWalkInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 60; ++i) {
            normalWalkPlayer.update(kSmokeDelta, normalWalkInput, 0.0f, aim);
        }
        const float normalWalkDistance =
            std::abs(normalWalkPlayer.position.z - (-40.0f));

        DamageSystem crouchWalkDamage;
        PlayerRobot crouchWalkPlayer{crouchWalkDamage, nullptr, nullptr};
        InputManager crouchWalkInput;
        crouchWalkInput.setMoveState(true, false, false, false);
        crouchWalkInput.setCrouchState(true);
        for (int i = 0; i < 60; ++i) {
            crouchWalkPlayer.update(kSmokeDelta, crouchWalkInput, 0.0f, aim);
        }
        const float crouchWalkDistance =
            std::abs(crouchWalkPlayer.position.z - (-40.0f));
        crouchSpeed = crouchWalkPlayer.crouched() && crouchWalkPlayer.grounded() &&
                      normalWalkDistance > 1.0f &&
                      std::abs(crouchWalkDistance / normalWalkDistance - 0.25f) < 0.02f;

        const bool stanceHeld = crouchWalkPlayer.rig.crouchBlend > 0.95f &&
                                crouchWalkPlayer.rig.visualYOffset < -0.15f;
        crouchWalkInput.setCrouchState(false);
        for (int i = 0; i < 60; ++i) {
            crouchWalkPlayer.update(kSmokeDelta, crouchWalkInput, 0.0f, aim);
        }
        const bool stanceReleased = !crouchWalkPlayer.crouched() &&
                                    crouchWalkPlayer.rig.crouchBlend < 0.05f &&
                                    std::abs(crouchWalkPlayer.rig.visualYOffset) < 0.01f;
        crouchStance = stanceHeld && stanceReleased;

        // A ground Space press still plays the brief launch crouch.
        DamageSystem launchDamage;
        PlayerRobot launchPlayer{launchDamage, nullptr, nullptr};
        InputManager launchInput;
        launchInput.setJumpState(true, true);
        launchPlayer.update(kSmokeDelta, launchInput, 0.0f, aim);
        groundJumpCrouch = !launchPlayer.grounded() &&
                           launchPlayer.rig.jumpCrouch > 0.8f &&
                           launchPlayer.rig.visualYOffset < -0.05f;

        DamageSystem airDamage;
        PlayerRobot airPlayer{airDamage, nullptr, nullptr};
        InputManager airInput;
        airInput.setCrouchState(true);
        for (int i = 0; i < 30; ++i) {
            airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        }
        const bool groundCrouched = airPlayer.crouched() &&
                                    airPlayer.rig.crouchBlend > 0.9f;
        airInput.setJumpState(true, true);
        airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        airInput.setJumpState(false, false);
        for (int i = 0; i < 6; ++i) {
            airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        }
        const bool airborneBeforeJet = !airPlayer.grounded() && !airPlayer.crouched();
        const float jumpCrouchBeforeJet = airPlayer.rig.jumpCrouch;
        airInput.setJumpState(true, true);
        airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        const bool jetStarted = airPlayer.jumpjetActive();
        const bool jetDidNotCrouch =
            airPlayer.rig.jumpCrouch <= jumpCrouchBeforeJet + 1e-5f;
        airInput.setJumpState(false, true);
        for (int i = 0; i < 8; ++i) {
            airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        }
        airNoCrouch = groundCrouched && airborneBeforeJet && jetStarted &&
                      jetDidNotCrouch && !airPlayer.grounded() &&
                      !airPlayer.crouched() &&
                      std::abs(airPlayer.rig.visualYOffset) < 0.01f;

        // --- Walk swagger / aiming side-step / aim walk speed -----------------
        // Hip-fire walking sways the upper body and the aim ray with no leg
        // abduction; holding Shift collapses the swagger to ~0, switches the
        // gait to the lateral side-step shuffle (also crouched), and slows
        // walking to 75% without stacking the crouch multiplier.
        {
            DamageSystem swaggerDamage;
            PlayerRobot walker{swaggerDamage, nullptr, nullptr};
            InputManager walkerInput;

            float prevZ = walker.position.z;
            walkerInput.setMoveState(true, false, false, false);
            float maxRoll = 0.0f;
            float maxAimYaw = 0.0f;
            float maxLegZ = 0.0f;
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
                maxRoll = std::max(maxRoll, std::abs(walker.rig.swaggerRoll));
                maxAimYaw = std::max(maxAimYaw, std::abs(walker.rig.swaggerAimYaw));
                maxLegZ = std::max(maxLegZ, std::abs(walker.rig.legLeftZ) +
                                                 std::abs(walker.rig.legRightZ));
            }
            const float hipWalkDelta = std::abs(walker.position.z - prevZ);
            hipSwagger = maxRoll > 0.01f && maxAimYaw > 0.01f;
            hipNoSideStep = maxLegZ < 1e-4f;

            // Aiming + walking forward uses a steady forward stride (no
            // lateral side-step), kills swagger, and slows to 75%.
            prevZ = walker.position.z;
            walkerInput.setAimState(true);
            maxRoll = maxAimYaw = maxLegZ = 0.0f;
            float maxLegX = 0.0f;
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
                if (i >= 30) {  // after the raise blend has settled
                    maxRoll = std::max(maxRoll, std::abs(walker.rig.swaggerRoll));
                    maxAimYaw = std::max(maxAimYaw, std::abs(walker.rig.swaggerAimYaw));
                    maxLegX = std::max(maxLegX, std::abs(walker.rig.legLeftX) +
                                                     std::abs(walker.rig.legRightX));
                }
                maxLegZ = std::max(maxLegZ, std::abs(walker.rig.legLeftZ) +
                                                 std::abs(walker.rig.legRightZ));
            }
            const float aimWalkDelta = std::abs(walker.position.z - prevZ);
            aimKillsSwagger = maxRoll < 0.005f && maxAimYaw < 0.003f;
            const bool aimForwardNoSideStep = maxLegZ < 0.01f && maxLegX > 0.1f;
            aimSpeedPenalty = hipWalkDelta > 1.0f &&
                              std::abs(aimWalkDelta / hipWalkDelta - 0.75f) < 0.02f;

            // Aiming + lateral strafe triggers the side-step shuffle.
            walkerInput.setMoveState(false, false, false, true);
            maxLegZ = 0.0f;
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
                maxLegZ = std::max(maxLegZ, std::abs(walker.rig.legLeftZ) +
                                                 std::abs(walker.rig.legRightZ));
            }
            aimSideStep = aimForwardNoSideStep && maxLegZ > 0.1f;

            // Idle while aiming: feet planted, everything settled.
            walkerInput.setMoveState(false, false, false, false);
            for (int i = 0; i < 45; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
            }
            idleAimSettles =
                std::abs(walker.rig.legLeftZ) + std::abs(walker.rig.legRightZ) < 0.01f &&
                std::abs(walker.rig.swaggerRoll) < 0.001f &&
                std::abs(walker.rig.swaggerAimYaw) < 0.001f;

            // Crouch + aim strafing keeps the side-step shuffle going, and the
            // aim penalty must not stack with the crouch multiplier.
            const float prevX = walker.position.x;
            walkerInput.setMoveState(false, false, false, true);
            walkerInput.setCrouchState(true);
            maxLegZ = 0.0f;
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
                if (i >= 30) {
                    maxLegZ = std::max(maxLegZ, std::abs(walker.rig.legLeftZ) +
                                                     std::abs(walker.rig.legRightZ));
                }
            }
            const float crouchAimDelta = std::abs(walker.position.x - prevX);
            crouchAimSideStep = walker.crouched() && maxLegZ > 0.05f;
            crouchAimNoStack = crouchAimDelta > 1.0f &&
                               std::abs(crouchAimDelta /
                                            (PlayerRobot::kPlayerSpeed * kSmokeDelta * 60) -
                                        PlayerRobot::kCrouchSpeedScale) < 0.02f;

            // Releasing everything settles the gait and the swagger to zero.
            walkerInput.setAimState(false);
            walkerInput.setCrouchState(false);
            walkerInput.setMoveState(false, false, false, false);
            for (int i = 0; i < 45; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
            }
            idleSettles =
                std::abs(walker.rig.legLeftZ) + std::abs(walker.rig.legRightZ) < 0.01f &&
                std::abs(walker.rig.swaggerRoll) < 0.001f &&
                std::abs(walker.rig.swaggerAimYaw) < 0.001f;
        }
    }

    // --- Dash: Ctrl + movement key, 2.5x speed for 1 s, 3 s cooldown --------
    bool dashHalfDistance = false;
    bool dashDuration = false;
    bool dashCooldown = false;
    bool dashNeedsMoveKey = false;
    bool dashAirWorks = false;
    bool dashSuppressesJump = false;
    bool noLegsNoDash = false;
    bool walkRamDamage = false;
    bool ramIdleNoDamage = false;
    bool dashRamSmashes = false;
    bool ramOpensLaserGap = false;
    {
        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};

        // Baseline: 60 frames of forward walking at 12 u/s.
        DamageSystem dashDamage;
        PlayerRobot dasher{dashDamage, nullptr, nullptr};
        InputManager dashInput;
        const auto dashStep = [&](float dt) { dasher.update(dt, dashInput, 0.0f, aim); };
        dashInput.setMoveState(true, false, false, false);
        const float walkStart = dasher.position.z;
        for (int i = 0; i < 60; ++i) dashStep(kSmokeDelta);
        const float walkDistance = dasher.position.z - walkStart;

        // Ctrl edge + W: dash covers exactly 2.5x the walk distance in 60
        // frames, then hands control back to the walk keys.
        const float dashStart = dasher.position.z;
        const float fuelFull = dasher.dashFuel();
        dashInput.setDashState(true);
        dashStep(kSmokeDelta);
        dashInput.setDashState(false);
        const bool ignited = dasher.dashing() &&
                             std::abs(fuelFull - dasher.dashFuel() -
                                      PlayerRobot::kDashFuelCost) < 1e-4f;
        for (int i = 0; i < 59; ++i) dashStep(kSmokeDelta);
        const float dashDistance = dasher.position.z - dashStart;
        dashHalfDistance = ignited &&
                           std::abs(dashDistance / walkDistance -
                                    PlayerRobot::kDashSpeedScale) < 0.05f;
        for (int i = 0; i < 3; ++i) dashStep(kSmokeDelta);  // dash expires here
        dashDuration = !dasher.dashing();
        const float afterStart = dasher.position.z;
        for (int i = 0; i < 30; ++i) dashStep(kSmokeDelta);
        const float afterDistance = dasher.position.z - afterStart;
        dashDuration = dashDuration &&
                       std::abs(afterDistance -
                                PlayerRobot::kPlayerSpeed * kSmokeDelta * 30.0f) < 0.05f;

        // Cooldown: the single charge drains at ignition, then refills over
        // 3 s once the dash ends; presses before that are rejected.
        DamageSystem fuelDamage;
        PlayerRobot fueler{fuelDamage, nullptr, nullptr};
        InputManager fuelInput;
        const auto fuelStep = [&](float dt) { fueler.update(dt, fuelInput, 0.0f, aim); };
        const auto dashOnce = [&]() {
            fuelInput.setDashState(true);
            fuelStep(kSmokeDelta);
            fuelInput.setDashState(false);
        };
        fuelInput.setMoveState(true, false, false, false);
        dashOnce();  // spend the only charge
        for (int i = 0; i < 65; ++i) fuelStep(kSmokeDelta);  // dash expires
        const bool chargeSpent = !fueler.dashing() && fueler.dashFuel() < 0.05f;
        dashOnce();  // an immediate re-dash waits out the cooldown
        const bool blockedAfterDash =
            !fueler.dashing() && fueler.dashFuel() < 0.05f;
        for (int i = 0; i < 170; ++i) fuelStep(kSmokeDelta);  // ~2.8 s in
        const bool stillCooling = fueler.dashFuel() < PlayerRobot::kDashFuelMax - 0.005f;
        dashOnce();  // still blocked just before the 3 s mark
        const bool blockedBeforeReady = !fueler.dashing();
        for (int i = 0; i < 15; ++i) fuelStep(kSmokeDelta);  // crosses 3 s
        const bool readyAgain =
            std::abs(fueler.dashFuel() - PlayerRobot::kDashFuelMax) < 1e-4f;
        dashOnce();
        const bool rechargedDash = fueler.dashing() && fueler.dashFuel() < 0.05f;
        dashCooldown = chargeSpent && blockedAfterDash && stillCooling &&
                       blockedBeforeReady && readyAgain && rechargedDash;

        // Ctrl with no movement key held must not dash or spend fuel.
        DamageSystem nkDamage;
        PlayerRobot nk{nkDamage, nullptr, nullptr};
        InputManager nkInput;
        nkInput.setDashState(true);
        nk.update(kSmokeDelta, nkInput, 0.0f, aim);
        dashNeedsMoveKey = !nk.dashing() &&
                           std::abs(nk.dashFuel() - PlayerRobot::kDashFuelMax) < 1e-5f;

        // The dash also ignites mid-air and keeps its 2.5x speed after landing.
        DamageSystem airDashDamage;
        PlayerRobot airDasher{airDashDamage, nullptr, nullptr};
        InputManager airDasherInput;
        const auto airDashStep = [&](float dt) {
            airDasher.update(dt, airDasherInput, 0.0f, aim);
        };
        airDasherInput.setMoveState(true, false, false, false);
        airDasherInput.setJumpState(true, true);
        airDashStep(kSmokeDelta);
        airDasherInput.setJumpState(false, false);
        for (int i = 0; i < 10; ++i) airDashStep(kSmokeDelta);
        const bool airborneAtDash = !airDasher.grounded();
        const float airDashStart = airDasher.position.z;
        airDasherInput.setDashState(true);
        airDashStep(kSmokeDelta);
        airDasherInput.setDashState(false);
        for (int i = 0; i < 59; ++i) airDashStep(kSmokeDelta);
        const float airDashDistance = airDasher.position.z - airDashStart;
        dashAirWorks = airborneAtDash &&
                       airDasher.dashFuel() < PlayerRobot::kDashFuelMax - 0.9f &&
                       std::abs(airDashDistance - PlayerRobot::kPlayerSpeed *
                                                          PlayerRobot::kDashSpeedScale *
                                                          1.0f) < 1.0f;

        // Space is ignored while dashing; it works again right after.
        DamageSystem sjDamage;
        PlayerRobot sj{sjDamage, nullptr, nullptr};
        InputManager sjInput;
        sjInput.setMoveState(true, false, false, false);
        sjInput.setDashState(true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        sjInput.setDashState(false);
        sjInput.setJumpState(true, true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        const bool noJumpMidDash = sj.grounded() && std::abs(sj.position.y) < 1e-5f;
        sjInput.setJumpState(false, false);
        for (int i = 0; i < 61; ++i) sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        const bool dashOver = !sj.dashing();
        sjInput.setJumpState(true, true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        dashSuppressesJump = noJumpMidDash && dashOver && !sj.grounded();

        // Destroyed legs (immobilized) cannot dash at all.
        DamageSystem nlDashDamage;
        PlayerRobot nlDasher{nlDashDamage, nullptr, nullptr};
        nlDasher.takePartDamage(RobotPart::LegL, 1.0e6f, {});
        nlDasher.takePartDamage(RobotPart::LegR, 1.0e6f, {});
        InputManager nlDashInput;
        nlDashInput.setMoveState(true, false, false, false);
        nlDashInput.setDashState(true);
        nlDasher.update(kSmokeDelta, nlDashInput, 0.0f, aim);
        noLegsNoDash = !nlDasher.dashing() &&
                       std::abs(nlDasher.dashFuel() - PlayerRobot::kDashFuelMax) < 1e-5f;

        // --- Ram damage -------------------------------------------------------
        // Walking into a standing building piece grinds it down; dashing into
        // one smashes it almost instantly, and the dead piece stops blocking
        // both movement and laser rays.
        DamageSystem ramDamage;
        Arena ramArena;
        auto ramPiece = std::make_unique<BuildingPiece>();
        // Pillar: a ground-standing piece type, so it registers as a movement
        // obstacle (walls and upper pieces do not block a walking robot).
        ramPiece->type = PieceType::Pillar;
        ramPiece->center = Vector3{0.0f, 1.5f, 20.0f};
        ramPiece->half = Vector3{6.0f, 1.5f, 0.5f};
        ramPiece->health = ramPiece->maxHealth = 60.0f;
        ramPiece->baseColor = ColorHex(0xa8a8a8);
        ramDamage.registerEntity(*ramPiece);
        std::vector<std::unique_ptr<BuildingPiece>> ramPieces;
        ramPieces.push_back(std::move(ramPiece));
        ramArena.addBuildingPieces(ramPieces);
        BuildingPiece* ramPiecePtr = ramPieces.front().get();

        PlayerRobot walker{ramDamage, &ramArena, nullptr};
        walker.position = Vector3{0.0f, 0.0f, 10.0f};
        walker.rig.position = walker.position;
        InputManager walkerRamInput;
        walkerRamInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 60; ++i) {
            walker.update(kSmokeDelta, walkerRamInput, 0.0f, aim);
        }
        walkRamDamage = ramPiecePtr->health > 0.0f &&
                        ramPiecePtr->health < 60.0f - 5.0f;
        const float afterWalkHealth = ramPiecePtr->health;
        walkerRamInput.setMoveState(false, false, false, false);
        for (int i = 0; i < 30; ++i) {
            walker.update(kSmokeDelta, walkerRamInput, 0.0f, aim);
        }
        ramIdleNoDamage = std::abs(ramPiecePtr->health - afterWalkHealth) < 1e-4f;

        PlayerRobot dashSmasher{ramDamage, &ramArena, nullptr};
        dashSmasher.position = Vector3{0.0f, 0.0f, 10.0f};
        dashSmasher.rig.position = dashSmasher.position;
        InputManager smasherInput;
        smasherInput.setMoveState(true, false, false, false);
        smasherInput.setDashState(true);
        dashSmasher.update(kSmokeDelta, smasherInput, 0.0f, aim);
        smasherInput.setDashState(false);
        // Dash ram: the piece must be obliterated on the first contact frame
        // (contact at z ~= 18.8 -> ~18 dash frames from the spawn at the
        // 2.5x dash speed), not ground down over the dash.
        int contactFrame = -1;
        for (int i = 0; i < 40 && contactFrame < 0; ++i) {
            dashSmasher.update(kSmokeDelta, smasherInput, 0.0f, aim);
            if (ramPiecePtr->health <= 0.0f) contactFrame = i;
        }
        // Keep dashing past the rubble so the robot clears the footprint.
        for (int i = 0; i < 10; ++i) {
            dashSmasher.update(kSmokeDelta, smasherInput, 0.0f, aim);
        }
        dashRamSmashes = contactFrame >= 0 && contactFrame <= 20 &&
                         dashSmasher.position.z > 21.0f;

        // With both robots and the piece unregistered, the laser ray through
        // where the piece stood flies to the boundary wall unimpeded.
        ramDamage.unregister(walker);
        ramDamage.unregister(dashSmasher);
        LaserSystem ramLaser{ramDamage, &ramArena};
        const Vector3 ramMuzzle{0.0f, 1.5f, 10.0f};
        const Vector3 ramAim{0.0f, 1.5f, 40.0f};
        const LaserSystem::BeamTrace ramTrace =
            ramLaser.traceBeam(ramMuzzle, ramAim, nullptr);
        ramOpensLaserGap = ramTrace.entity == nullptr && ramTrace.distance > 30.0f;
    }

    // --- Walkable building floors --------------------------------------------
    // FloorPanels act as elevated slabs: bodies stand/land on their tops
    // without damaging them, walk off edges and fall, side-ram/dash them as
    // obstacles, and break them at once when jumping into the underside from
    // below (continuing the climb / jumpjets). A real 2-floor building's roof
    // is landable at its slab top.
    bool floorStandLand = false;
    bool floorTopWalk = false;
    bool floorTopJumpSafe = false;
    bool floorWalkOffFalls = false;
    bool floorSideRam = false;
    bool floorDashBreak = false;
    bool floorJumpBreak = false;
    bool floorJumpJetPass = false;
    bool floorBuildRoofLand = false;
    {
        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};
        const auto makeSlab = [](const Vector3& center, const Vector3& half) {
            auto piece = std::make_unique<BuildingPiece>();
            piece->type = PieceType::FloorPanel;
            piece->floorIndex = 0;
            piece->center = center;
            piece->half = half;
            piece->health = piece->maxHealth = 60.0f;
            piece->baseColor = ColorHex(0x43464a);
            piece->scorch = 1.0f;
            return piece;
        };

        // Landing and standing on a slab top never damages it.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 4.0f, 30.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot lander{damage, &arena, nullptr};
            lander.position = Vector3{0.0f, 8.0f, 30.0f};
            lander.rig.position = lander.position;
            InputManager input;
            for (int i = 0; i < 120; ++i) {
                lander.update(kSmokeDelta, input, 0.0f, aim);
            }
            const float top = 4.0f + 0.125f;
            floorStandLand =
                lander.grounded() && std::abs(lander.position.y - top) < 0.01f &&
                std::abs(slab->health - slab->maxHealth) < 1e-4f;
        }

        // Walking across a slab top stays supported and leaves it intact.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 3.0f, 30.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            const float top = 3.0f + 0.125f;
            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, top, 28.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 15; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
            floorTopWalk =
                walker.grounded() && std::abs(walker.position.y - top) < 0.01f &&
                walker.position.z > 30.5f &&
                std::abs(slab->health - slab->maxHealth) < 1e-4f;
        }

        // Jumping while standing on a slab lands back on it undamaged.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 3.0f, 30.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            const float top = 3.0f + 0.125f;
            PlayerRobot jumper{damage, &arena, nullptr};
            jumper.position = Vector3{0.0f, top, 30.0f};
            jumper.rig.position = jumper.position;
            InputManager input;
            const auto step = [&](bool pressed, bool held) {
                input.setJumpState(pressed, held);
                jumper.update(kSmokeDelta, input, 0.0f, aim);
            };
            step(false, false);
            step(true, true);
            float peak = jumper.position.y;
            for (int i = 0; i < 90; ++i) {
                step(false, true);
                peak = std::max(peak, jumper.position.y);
            }
            floorTopJumpSafe =
                peak > top + 1.0f && jumper.grounded() &&
                std::abs(jumper.position.y - top) < 0.01f &&
                std::abs(slab->health - slab->maxHealth) < 1e-4f;
        }

        // Walking off a slab edge drops the robot back to the arena floor.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 3.0f, 30.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            const float top = 3.0f + 0.125f;
            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, top, 31.5f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
                if (i == 8 || i == 15 || i == 20 || i == 59) {
                    TraceLog(LOG_INFO,
                             "walkOffDiag: frame=%d z=%.3f y=%.3f grounded=%d "
                             "slabHealth=%.1f",
                             i, walker.position.z, walker.position.y,
                             walker.grounded() ? 1 : 0, slab->health);
                }
            }
            floorWalkOffFalls =
                walker.grounded() && std::abs(walker.position.y) < 0.01f &&
                walker.position.z > 33.5f &&
                slab->health > slab->maxHealth - 1.0f;
        }

        // Side contact rams the slab edge: walking grinds it without killing
        // the robot through it.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 2.875f, 20.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, 0.0f, 14.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
            floorSideRam = slab->health > 0.0f && slab->health < 55.0f &&
                           walker.position.z > 15.5f &&
                           walker.position.z < 17.0f &&
                           std::abs(walker.position.y) < 1e-4f;
        }

        // Dash side contact obliterates the slab on the first contact frame.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 2.875f, 20.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot dasher{damage, &arena, nullptr};
            dasher.position = Vector3{0.0f, 0.0f, 12.0f};
            dasher.rig.position = dasher.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            input.setDashState(true);
            for (int i = 0; i < 60; ++i) {
                if (i > 0) input.setDashState(false);
                dasher.update(kSmokeDelta, input, 0.0f, aim);
            }
            floorDashBreak =
                slab->health <= 0.0f && dasher.position.z > 23.0f;
        }

        // Jumping into a slab underside breaks it at once and does not clamp
        // the jump; a mid-air jumpjet press then carries the robot past the
        // old slab top through the opening.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 3.725f, 40.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            bool died = false;
            damage.addDeathListener(
                [&](Damageable& entity) {
                    if (&entity == slab) died = true;
                });
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot robot{damage, &arena, nullptr};
            robot.position = Vector3{0.0f, 0.0f, 40.0f};
            robot.rig.position = robot.position;
            InputManager input;
            const auto step = [&](bool pressed, bool held) {
                input.setJumpState(pressed, held);
                robot.update(kSmokeDelta, input, 0.0f, aim);
            };
            step(true, true);
            for (int i = 0; i < 10; ++i) step(false, true);
            floorJumpBreak = died && slab->health <= 0.0f && !robot.grounded() &&
                             robot.position.y > 0.75f;

            step(true, true);  // mid-air press ignites the jumpjets
            const bool jetOn = robot.jumpjetActive();
            float peak = robot.position.y;
            for (int i = 0; i < 60; ++i) {
                step(false, true);
                peak = std::max(peak, robot.position.y);
            }
            floorJumpJetPass = jetOn && peak > 4.2f;
        }

        // A real 2-floor building's roof slab (top 0.6 + 2*3 + 0.25 = 6.85)
        // is landable and stays undamaged.
        {
            DamageSystem damage;
            Arena arena;
            BuildingSpec spec;
            spec.position = Vector3{0.0f, 0.0f, 0.0f};
            spec.seed = 5;
            spec.floorsOverride = 2;
            Building building = createBuilding(spec, damage);
            arena.addBuildingPieces(building.pieces);

            const float roofTop = 0.6f + 2.0f * kFloorHeight + 0.25f;
            PlayerRobot lander{damage, &arena, nullptr};
            lander.position = Vector3{0.0f, roofTop + 3.0f, 0.0f};
            lander.rig.position = lander.position;
            InputManager input;
            for (int i = 0; i < 120; ++i) {
                lander.update(kSmokeDelta, input, 0.0f, aim);
            }
            bool roofSlabFound = false;
            bool roofIntact = true;
            for (const auto& piece : building.pieces) {
                if (!piece || piece->type != PieceType::FloorPanel ||
                    piece->floorIndex != 1) {
                    continue;
                }
                roofSlabFound = true;
                if (std::abs(piece->health - piece->maxHealth) > 1e-4f) {
                    roofIntact = false;
                }
            }
            floorBuildRoofLand =
                roofSlabFound && roofIntact && lander.grounded() &&
                std::abs(lander.position.y - roofTop) < 0.01f;
        }
    }

    // --- Ramming upright facade pieces --------------------------------------
    // Walls, glass and frames are vertical side obstacles: walking into one
    // grinds it while blocking the robot, dashing obliterates it and passes
    // through the opening, and ground-floor pieces block ground nav only when
    // Standing within the body's vertical span.
    bool facadeWallRam = false;
    bool facadeDashBreak = false;
    bool facadeCladding = false;
    bool facadeGlassFrame = false;
    bool facadeUpperClear = false;
    bool facadeNavRefresh = false;
    bool facadeBuildingRam = false;
    {
        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};
        const auto makeFacade = [](PieceType type, int floor, const Vector3& center,
                                   const Vector3& half, float health) {
            auto piece = std::make_unique<BuildingPiece>();
            piece->type = type;
            piece->floorIndex = floor;
            piece->center = center;
            piece->half = half;
            piece->health = piece->maxHealth = health;
            piece->baseColor = ColorHex(0x565c60);
            piece->scorch = 1.0f;
            return piece;
        };

        // Walking into a ground-floor wall grinds it yet stays blocked.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeFacade(PieceType::WallPanel, 0,
                                    Vector3{0.0f, 2.1f, 20.0f},
                                    Vector3{1.0f, 1.5f, 0.1f}, 50.0f);
            BuildingPiece* wall = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, 0.0f, 14.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
            TraceLog(LOG_INFO,
                     "wallRamDiag: z=%.3f y=%.4f health=%.1f",
                     walker.position.z, walker.position.y, wall->health);
            facadeWallRam = wall->health > 0.0f && wall->health < 45.0f &&
                            std::abs(walker.position.z - 18.4f) < 0.3f &&
                            std::abs(walker.position.y) < 1e-4f;
        }

        // Dashing through the wall destroys it and clears the nav footprint.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeFacade(PieceType::WallPanel, 0,
                                    Vector3{0.0f, 2.1f, 20.0f},
                                    Vector3{1.0f, 1.5f, 0.1f}, 50.0f);
            BuildingPiece* wall = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            const Vector3 probe{0.0f, 0.0f, 20.0f};
            const bool blockedBefore = arena.isBlockedXZ(probe, kRobotRadius);
            PlayerRobot dasher{damage, &arena, nullptr};
            dasher.position = Vector3{0.0f, 0.0f, 14.0f};
            dasher.rig.position = dasher.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            input.setDashState(true);
            for (int i = 0; i < 60; ++i) {
                if (i > 0) input.setDashState(false);
                dasher.update(kSmokeDelta, input, 0.0f, aim);
            }
            facadeDashBreak = wall->health <= 0.0f && dasher.position.z > 23.0f;
            facadeNavRefresh =
                blockedBefore && !arena.isBlockedXZ(probe, kRobotRadius);
        }

        // Cladding behind a wall is registered too: a dash breaks the wall and
        // the exposed cladding sheet, while walking grinds through the sheet.
        {
            auto makeCladTest = [&](bool layered) {
                DamageSystem damage;
                Arena arena;
                std::vector<std::unique_ptr<BuildingPiece>> pieces;
                BuildingPiece* wall = nullptr;
                if (layered) {
                    auto wallPiece = makeFacade(PieceType::WallPanel, 0,
                                                Vector3{0.0f, 2.1f, 20.0f},
                                                Vector3{1.0f, 1.5f, 0.1f}, 50.0f);
                    wall = wallPiece.get();
                    damage.registerEntity(*wallPiece);
                    pieces.push_back(std::move(wallPiece));
                }
                auto cladPiece = makeFacade(PieceType::Cladding, 0,
                                            Vector3{0.0f, 1.95f, 19.96f},
                                            Vector3{3.0f, 1.35f, 0.04f}, 25.0f);
                BuildingPiece* cladding = cladPiece.get();
                damage.registerEntity(*cladPiece);
                pieces.push_back(std::move(cladPiece));
                arena.addBuildingPieces(pieces);

                const Vector3 probe{0.0f, 0.0f, 19.96f};
                const bool blockedBefore = arena.isBlockedXZ(probe, kRobotRadius);
                PlayerRobot robot{damage, &arena, nullptr};
                robot.position = Vector3{0.0f, 0.0f, 14.0f};
                robot.rig.position = robot.position;
                InputManager input;
                input.setMoveState(true, false, false, false);
                if (layered) input.setDashState(true);
                const int frames = layered ? 60 : 105;
                for (int i = 0; i < frames; ++i) {
                    if (i > 0) input.setDashState(false);
                    robot.update(kSmokeDelta, input, 0.0f, aim);
                }
                const bool wallGone = !layered || wall->health <= 0.0f;
                return blockedBefore && wallGone && cladding->health <= 0.0f &&
                       robot.position.z > 23.0f &&
                       !arena.isBlockedXZ(probe, kRobotRadius);
            };
            facadeCladding = makeCladTest(true) && makeCladTest(false);
        }

        // Glass on the outside of a window frame shatters first; the frame
        // then grinds and keeps the robot from passing.
        {
            DamageSystem damage;
            Arena arena;
            auto framePiece = makeFacade(PieceType::WindowFrame, 0,
                                         Vector3{0.0f, 2.1f, 20.0f},
                                         Vector3{1.0f, 1.2f, 0.075f}, 30.0f);
            auto glassPiece = makeFacade(PieceType::WindowGlass, 0,
                                         Vector3{0.0f, 2.1f, 19.88f},
                                         Vector3{0.85f, 0.9f, 0.0375f}, 10.0f);
            BuildingPiece* frame = framePiece.get();
            BuildingPiece* glass = glassPiece.get();
            damage.registerEntity(*framePiece);
            damage.registerEntity(*glassPiece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(framePiece));
            pieces.push_back(std::move(glassPiece));
            arena.addBuildingPieces(pieces);

            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, 0.0f, 14.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
            facadeGlassFrame =
                glass->health <= 0.0f && frame->health > 0.0f &&
                frame->health < 28.0f && walker.position.z > 18.2f &&
                walker.position.z < 18.7f;
        }

        // A wall above a robot's head does not block its ground-level body or
        // ground nav (giants tower over the top two storeys, so use the 4th).
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeFacade(PieceType::WallPanel, 3,
                                    Vector3{0.0f, 11.1f, 20.0f},
                                    Vector3{1.0f, 1.5f, 0.1f}, 50.0f);
            BuildingPiece* wall = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, 0.0f, 14.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
              facadeUpperClear =
                  wall->health == wall->maxHealth && walker.position.z > 25.0f &&
                  !arena.isBlockedXZ(Vector3{0.0f, 0.0f, 20.0f}, kRobotRadius,
                                     walker.rig.build().topHeight);
        }

        // A real generated building's ground-floor facade is registered: after
        // clearing the foundation, walking into a south wall grinds it and is
        // held outside the building.
        {
            DamageSystem damage;
            Arena arena;
            BuildingSpec spec;
            spec.position = Vector3{0.0f, 0.0f, 0.0f};
            spec.seed = 5;
            spec.floorsOverride = 2;
            Building building = createBuilding(spec, damage);
            arena.addBuildingPieces(building.pieces);

              for (const auto& p : building.pieces) {
                  if (p && (p->type == PieceType::Foundation ||
                            p->type == PieceType::FoundationStep ||
                            p->type == PieceType::RoofEdge ||
                            p->type == PieceType::Cladding)) {
                      damage.applyDamage(*p, 1.0e6f, p->center, RobotPart::None);
                  }
              }
              BuildingPiece* target = nullptr;
              for (const auto& p : building.pieces) {
                  if (p && p->type == PieceType::WallPanel && p->floorIndex == 0 &&
                      p->center.z < -4.0f && p->center.x > -4.0f && p->health > 0.0f) {
                      target = p.get();
                      break;
                  }
              }
              // Giants tower over the whole facade: trim, frames, ledges,
              // parapets and pillars all protrude past the ground-floor wall
              // face and would block first. Clear everything but the target
              // wall and the floor slabs (ground support) so the grind lands
              // on the wall itself.
              if (target != nullptr) {
                  for (const auto& p : building.pieces) {
                      if (p && p.get() != target && p->type != PieceType::FloorPanel) {
                          damage.applyDamage(*p, 1.0e6f, p->center, RobotPart::None);
                      }
                  }
              }
            if (target != nullptr) {
              PlayerRobot walker{damage, &arena, nullptr};
              walker.position =
                  Vector3{target->center.x, 0.0f, target->center.z - 2.5f};
              walker.rig.position = walker.position;
              InputManager input;
              input.setMoveState(true, false, false, false);
              for (int i = 0; i < 60; ++i) {
                  walker.update(kSmokeDelta, input, 0.0f, aim);
                  if (i == 4 || i == 9 || i == 19 || i == 39 || i == 59) {
                      TraceLog(LOG_INFO, "walkDiag: frame=%d z=%.3f y=%.3f", i,
                               walker.position.z, walker.position.y);
                  }
              }
              {
                  Vector3 probe = walker.position;
                  probe.z += 0.2f;
                  BuildingPiece* hit =
                      arena.collide(probe, walker.rig.build().radius,
                                    walker.rig.build().topHeight);
                  (void)hit;
              }
              facadeBuildingRam =
                    target->health > 0.0f && target->health < 45.0f &&
                    walker.position.z > target->center.z - 2.1f &&
                    walker.position.z < target->center.z - 1.1f &&
                    std::abs(walker.position.y) < 1e-4f;
            }
        }
    }

    // Reticle sway pixels: hip-fire walking drifts the crosshair by several
    // pixels; aiming settles it back onto the view center.
    bool reticleHipSway = false;
    bool reticleAimSteady = false;
    {
        Game game(MatchConfig::duel());
        game.smokeMode = true;

        game.input.setMoveState(true, false, false, false);
        float maxSway = 0.0f;
        for (int i = 0; i < 60; ++i) {
            game.frame(kSmokeDelta);
            maxSway = std::max(maxSway, std::abs(game.cameraController.aimSwayPixels.x));
            maxSway = std::max(maxSway, std::abs(game.cameraController.aimSwayPixels.y));
        }
        reticleHipSway = maxSway > 3.0f;

        game.input.setAimState(true);
        maxSway = 0.0f;
        for (int i = 0; i < 45; ++i) {
            game.frame(kSmokeDelta);
            if (i >= 25) {  // after the raise blend has settled
                maxSway = std::max(maxSway, std::abs(game.cameraController.aimSwayPixels.x));
                maxSway = std::max(maxSway, std::abs(game.cameraController.aimSwayPixels.y));
            }
        }
        reticleAimSteady = maxSway < 0.5f;
    }

    bool aiReposition = false;
    bool guardBlocked = false;
    bool allyUnharmed = false;
    bool allyCleared = false;
    bool enemyHit = false;
    {
        Game game(MatchConfig::team(3, 3));
        game.smokeMode = true;

        AIRobot* shooter = game.aiRobots[0].get();
        AIRobot* ally = game.aiRobots[1].get();
        AIRobot* enemy = game.aiRobots[3].get();

        const auto place = [](AIRobot* robot, const Vector3& position, float yaw) {
            robot->position = position;
            robot->rig.position = position;
            robot->rig.yaw = yaw;
            robot->rig.pelvisYaw = yaw;
        };
        place(shooter, Vector3{0.0f, 0.0f, -30.0f}, PI);
        place(ally, Vector3{0.0f, 0.0f, -40.0f}, PI);
        place(enemy, Vector3{0.0f, 0.0f, -52.0f}, 0.0f);

        game.tacticalMap.refreshIfNeeded(game.damageSystem.navigationRevision());
        const std::vector<AiTargetSnapshot>& targets = game.buildTargets();
        shooter->update(kSmokeDelta, targets);
        aiReposition = shooter->debugInfo().state == AiState::Reposition &&
                       shooter->debugInfo().shotBlocked;

        const Vector3 shooterChest{0.0f, 3.7f, -30.0f};  // giant torso band
        const Vector3 enemyChest{0.0f, 3.7f, -52.0f};
        const LaserShot shot{shooterChest, shooterChest, enemyChest, shooter, true, false};

        const float allyBefore = ally->totalPartsHealth() + game.damageSystem.getShield(*ally);
        guardBlocked = game.laserSystem.wouldHitFriendly(shot);
        game.handleAiShot(*shooter, shot);
        allyUnharmed = game.damageSystem.isAlive(*ally) &&
                       ally->totalPartsHealth() + game.damageSystem.getShield(*ally) ==
                           allyBefore;

          game.damageSystem.applyDamage(*ally, 1.0e6f, ally->position, RobotPart::Torso);
          const LaserSystem::BeamTrace clearTrace =
              game.laserSystem.traceBeam(shooterChest, enemyChest, shooter);
          allyCleared = !game.laserSystem.wouldHitFriendly(shot) &&
                        clearTrace.entity == enemy;

        const float enemyBefore =
            enemy->totalPartsHealth() + game.damageSystem.getShield(*enemy);
        game.laserSystem.fire(shot);
        enemyHit = enemy->totalPartsHealth() + game.damageSystem.getShield(*enemy) <
                   enemyBefore - 1.0e-3f;
    }

    // --- Floor collapse -------------------------------------------------------
    // Killing >40% of a floor's metric pieces (Pillar/WallPanel/WindowFrame/
    // WindowGlass) collapses every floor above into falling pieces that settle
    // into resting rubble, damage robots they land on, and crumble when shot
    // or stepped on.
    bool collapseNoTriggerBelow = false;
    bool collapseTriggered = false;
    bool collapseSettles = false;
    bool collapseFallDamage = false;
    bool collapseCrumbleShot = false;
    bool collapseCrumbleStep = false;
    {
        const auto metricPieces = [](Building& building, int floor) {
            std::vector<BuildingPiece*> out;
            for (const auto& piece : building.pieces) {
                if (!piece) continue;
                if (piece->type == PieceType::Pillar ||
                    (piece->floorIndex == floor &&
                     (piece->type == PieceType::WallPanel ||
                      piece->type == PieceType::WindowFrame ||
                      piece->type == PieceType::WindowGlass))) {
                    out.push_back(piece.get());
                }
            }
            return out;
        };

        // 1. Below-threshold kills must not collapse anything.
        DamageSystem damage;
        DebrisSystem debris(damage);
        std::vector<Building> buildings;
        buildings.push_back(createBuilding(Vector3{0.0f, 0.0f, 0.0f}, damage, 7));
        CollapseSystem collapse(&buildings, damage);
        Building& building = buildings.front();

        const std::vector<BuildingPiece*> metric = metricPieces(building, 0);
        const size_t belowCount =
            static_cast<size_t>(static_cast<float>(metric.size()) * 0.3f);
        for (size_t i = 0; i < belowCount; ++i) {
            damage.applyDamage(*metric[i], 1.0e6f, metric[i]->center, RobotPart::None);
        }
        bool anyAboveMoving = false;
        for (const auto& piece : building.pieces) {
            if (piece && piece->floorIndex > 0 && piece->state != PieceState::Standing) {
                anyAboveMoving = true;
            }
        }
        collapseNoTriggerBelow = !anyAboveMoving;

        // 2. Crossing 40% of floor 0 collapses every floor above (and the roof).
        size_t idx = belowCount;
        while (building.structuralRatio(0) <= CollapseSystem::kCollapseRatio &&
               idx < metric.size()) {
            damage.applyDamage(*metric[idx], 1.0e6f, metric[idx]->center, RobotPart::None);
            ++idx;
        }
        bool upperAllFalling = true;
        for (const auto& piece : building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            const bool mustStay = piece->type == PieceType::Foundation ||
                                  piece->type == PieceType::FoundationStep ||
                                  piece->type == PieceType::Pillar ||
                                  piece->floorIndex == 0;
            const bool roofPiece = piece->floorIndex < 0 && !mustStay;
            if (mustStay && piece->state != PieceState::Standing) upperAllFalling = false;
            if ((piece->floorIndex > 0 || roofPiece) &&
                piece->state == PieceState::Standing) {
                upperAllFalling = false;
            }
        }
        collapseTriggered = building.collapsedFloors[0] != 0 && upperAllFalling;

        // 3. Falling pieces settle into resting rubble near the ground.
        const std::vector<CollapseSystem::RobotTarget> noRobots;
        for (int i = 0; i < 300; ++i) collapse.update(1.0f / 60.0f, noRobots);
        bool allSettled = true;
        bool allRestingLow = true;
        for (const auto& piece : building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->state == PieceState::Falling) allSettled = false;
            if (piece->state == PieceState::Fallen && piece->center.y > 3.0f) {
                allRestingLow = false;
            }
        }
        collapseSettles = allSettled && allRestingLow;

        // 4. A falling piece damages a robot it lands on (shield absorbs first).
        DamageSystem fallDamageSys;
        DebrisSystem fallDebris(fallDamageSys);
        std::vector<Building> fallBuildings;
        fallBuildings.push_back(
            createBuilding(Vector3{50.0f, 0.0f, 0.0f}, fallDamageSys, 11));
        CollapseSystem fallCollapse(&fallBuildings, fallDamageSys);
        Building& fallBuilding = fallBuildings.front();

        BuildingPiece* landingPiece = nullptr;
        for (const auto& piece : fallBuilding.pieces) {
            if (piece && piece->floorIndex == 1 && piece->type == PieceType::WallPanel) {
                landingPiece = piece.get();
                break;
            }
        }
        PlayerRobot victim{fallDamageSys, nullptr, nullptr};
        if (landingPiece != nullptr) {
            victim.position = Vector3{landingPiece->center.x, 0.0f, landingPiece->center.z};
            victim.rig.position = victim.position;
        }
        const std::vector<BuildingPiece*> fallMetric = metricPieces(fallBuilding, 0);
        for (size_t i = 0;
             i < fallMetric.size() &&
             fallBuilding.structuralRatio(0) <= CollapseSystem::kCollapseRatio;
             ++i) {
            fallDamageSys.applyDamage(*fallMetric[i], 1.0e6f, fallMetric[i]->center,
                                      RobotPart::None);
        }
        const float effectiveBefore =
            victim.totalPartsHealth() + fallDamageSys.getShield(victim);
        const std::vector<CollapseSystem::RobotTarget> victimRobots{
            CollapseSystem::RobotTarget{&victim, &victim.position}};
        for (int i = 0; i < 300; ++i) fallCollapse.update(1.0f / 60.0f, victimRobots);
        const float effectiveAfter =
            victim.totalPartsHealth() + fallDamageSys.getShield(victim);
        collapseFallDamage = landingPiece != nullptr && landingPiece->hasHitRobot &&
                             effectiveAfter < effectiveBefore - 1.0e-3f;

        // 5. Shooting resting rubble crumbles it (death -> debris burst).
        BuildingPiece* rubble = nullptr;
        for (const auto& piece : fallBuilding.pieces) {
            if (piece && piece->state == PieceState::Fallen && piece->health > 0.0f) {
                rubble = piece.get();
                break;
            }
        }
        if (rubble != nullptr) {
            const int chunksBeforeShot = fallDebris.chunkCount();
            fallDamageSys.applyDamage(*rubble, LaserSystem::kBeamDamage, rubble->center,
                                      RobotPart::None);
            // Chunks spawn unless the DebrisSystem cap evicted one-for-one.
            const bool chunksSpawned = fallDebris.chunkCount() > chunksBeforeShot ||
                                       fallDebris.chunkCount() >= DebrisSystem::kMaxChunks;
            collapseCrumbleShot = rubble->health <= 0.0f && chunksSpawned;
        }

        // 6. Stepping on resting rubble crumbles it (at least one piece goes).
        BuildingPiece* rubble2 = nullptr;
        for (const auto& piece : fallBuilding.pieces) {
            if (piece && piece->state == PieceState::Fallen && piece->health > 0.0f &&
                piece.get() != rubble) {
                rubble2 = piece.get();
                break;
            }
        }
        if (rubble2 != nullptr) {
            int fallenAliveBefore = 0;
            for (const auto& piece : fallBuilding.pieces) {
                if (piece && piece->state == PieceState::Fallen && piece->health > 0.0f) {
                    ++fallenAliveBefore;
                }
            }
            victim.position = Vector3{rubble2->center.x, 0.0f, rubble2->center.z};
            const int chunksBeforeStep = fallDebris.chunkCount();
            fallCollapse.update(1.0f / 60.0f, victimRobots);
            int fallenAliveAfter = 0;
            for (const auto& piece : fallBuilding.pieces) {
                if (piece && piece->state == PieceState::Fallen && piece->health > 0.0f) {
                    ++fallenAliveAfter;
                }
            }
            const bool chunksSpawnedStep =
                fallDebris.chunkCount() > chunksBeforeStep ||
                fallDebris.chunkCount() >= DebrisSystem::kMaxChunks;
            collapseCrumbleStep =
                fallenAliveAfter < fallenAliveBefore && chunksSpawnedStep;
        }
    }

    // --- Dystopian decay presets + flickering lights -------------------------
    bool decayRuin = false;
    bool decayTopHalf = false;
    bool decayTopFloor = false;
    bool decayWeathered = false;
    bool decayRubblePlacement = false;
    bool flickerPattern = false;
    bool flickerSelection = false;
    bool cityDecayLayout = false;
    {
        DamageSystem decayDamage;
        Building ruin = createBuilding(Vector3{0.0f, 0.0f, 0.0f}, decayDamage, 101,
                                       BuildingDecay::TotalRuin);
        Building half = createBuilding(Vector3{40.0f, 0.0f, 0.0f}, decayDamage, 102,
                                       BuildingDecay::TopHalfLost);
        Building top = createBuilding(Vector3{80.0f, 0.0f, 0.0f}, decayDamage, 103,
                                      BuildingDecay::TopFloorLost);
        Building worn = createBuilding(Vector3{-40.0f, 0.0f, 0.0f}, decayDamage, 104,
                                       BuildingDecay::Weathered);
        Building intact = createBuilding(Vector3{-80.0f, 0.0f, 0.0f}, decayDamage, 104,
                                         BuildingDecay::None);

        const auto rubbleStats = [](const Building& b, int floorIndex, int& count,
                                    float& minY, float& maxY) {
            count = 0;
            minY = 1.0e9f;
            maxY = -1.0e9f;
            for (const auto& piece : b.pieces) {
                if (!piece || piece->type != PieceType::Rubble ||
                    piece->floorIndex != floorIndex) {
                    continue;
                }
                ++count;
                minY = std::min(minY, piece->center.y);
                maxY = std::max(maxY, piece->center.y);
            }
        };
        const auto metricCount = [](const Building& b, int floor) {
            int total = 0;
            for (const auto& piece : b.pieces) {
                if (!piece) continue;
                if (piece->type == PieceType::Pillar ||
                    (piece->floorIndex == floor &&
                     (piece->type == PieceType::WallPanel ||
                      piece->type == PieceType::WindowFrame ||
                      piece->type == PieceType::WindowGlass))) {
                    ++total;
                }
            }
            return total;
        };
        const auto totalMetric = [&](const Building& b) {
            int total = 0;
            for (int f = 0; f < b.floors; ++f) total += metricCount(b, f);
            return total;
        };
        const auto floorWearOk = [&](const Building& b) {
            for (int f = 0; f < b.floors; ++f) {
                // Upper storeys carry 8 open window frames (door-side walls
                  // included) so a full floor is 24 metric pieces, 23 on the
                  // door storey; wear budgets remove up to 7, and missing
                  // flanking walls drop their windows too.
                  const int metric = metricCount(b, f);
                  if (metric < 9 || metric > 24) return false;
                if (b.structuralRatio(f) >= 0.25f) return false;
            }
            return true;
        };
        const auto fixtureSplit = [](const Building& b, int& total, int& flick) {
            total = 0;
            flick = 0;
            for (const auto& piece : b.pieces) {
                if (!piece || piece->type != PieceType::LightFixture) continue;
                ++total;
                if (piece->flickers) ++flick;
            }
        };

        // TotalRuin: foundation + pillar stumps + one big ground rubble mound.
        int ruinRubble = 0;
        float ruinMinY = 0.0f;
        float ruinMaxY = 0.0f;
        rubbleStats(ruin, 0, ruinRubble, ruinMinY, ruinMaxY);
        int ruinAbove = 0;
        int ruinStubs = 0;
        bool ruinHeightOk = true;
        for (const auto& piece : ruin.pieces) {
            if (!piece) continue;
            if (piece->type == PieceType::Pillar) {
                ++ruinStubs;
                if (piece->center.y + piece->half.y > 3.0f) ruinHeightOk = false;
            } else if (piece->type != PieceType::Foundation &&
                       piece->type != PieceType::FoundationStep &&
                       piece->type != PieceType::Rubble) {
                ++ruinAbove;
            }
            if (piece->type == PieceType::Rubble &&
                piece->center.y + piece->half.y > 6.5f) {
                ruinHeightOk = false;
            }
        }
        decayRuin = ruin.decay == BuildingDecay::TotalRuin && ruin.floors == 0 &&
                    ruin.plannedFloors >= 4 && ruinAbove == 0 && ruinStubs == 4 &&
                    ruinRubble >= 60 && ruinHeightOk && ruinMaxY < 6.5f &&
                    ruinMinY >= 0.0f;

        // TopHalfLost: top half of the storeys replaced by a roof rubble pile.
        int halfRoofRubble = 0;
        int halfBaseRubble = 0;
        float halfRoofMinY = 0.0f;
        float halfRoofMaxY = 0.0f;
        float halfBaseMinY = 0.0f;
        float halfBaseMaxY = 0.0f;
        rubbleStats(half, half.floors, halfRoofRubble, halfRoofMinY, halfRoofMaxY);
        rubbleStats(half, 0, halfBaseRubble, halfBaseMinY, halfBaseMaxY);
        const float halfRoofTop = 0.6f + half.floors * 3.0f + 0.25f;
        bool halfNoUpper = true;
        for (const auto& piece : half.pieces) {
            if (piece && piece->type != PieceType::Rubble &&
                piece->type != PieceType::Pillar && piece->floorIndex >= half.floors) {
                halfNoUpper = false;
            }
        }
        decayTopHalf = half.decay == BuildingDecay::TopHalfLost &&
                       half.floors == half.plannedFloors - half.plannedFloors / 2 &&
                       half.floors > 0 && half.floors < half.plannedFloors &&
                       halfRoofRubble >= 40 && halfBaseRubble >= 30 &&
                       halfRoofMinY > halfRoofTop - 1.0f &&
                       halfRoofMaxY < halfRoofTop + 4.5f && halfNoUpper &&
                       floorWearOk(half);

        // TopFloorLost: only the top storey is gone, with its rubble on the roof.
        int topRoofRubble = 0;
        int topBaseRubble = 0;
        float topRoofMinY = 0.0f;
        float topRoofMaxY = 0.0f;
        float topBaseMinY = 0.0f;
        float topBaseMaxY = 0.0f;
        rubbleStats(top, top.floors, topRoofRubble, topRoofMinY, topRoofMaxY);
        rubbleStats(top, 0, topBaseRubble, topBaseMinY, topBaseMaxY);
        const float topRoofTop = 0.6f + top.floors * 3.0f + 0.25f;
        bool topNoUpper = true;
        for (const auto& piece : top.pieces) {
            if (piece && piece->type != PieceType::Rubble &&
                piece->type != PieceType::Pillar && piece->floorIndex >= top.floors) {
                topNoUpper = false;
            }
        }
        decayTopFloor = top.decay == BuildingDecay::TopFloorLost &&
                        top.floors == top.plannedFloors - 1 &&
                        top.plannedFloors >= 4 &&
                        topRoofRubble >= 30 && topBaseRubble >= 18 &&
                        topRoofMinY > topRoofTop - 1.0f &&
                        topRoofMaxY < topRoofTop + 4.0f && topNoUpper &&
                        floorWearOk(top);

        decayRubblePlacement =
            halfRoofMinY > halfRoofTop - 1.0f &&
            halfRoofMaxY < halfRoofTop + 4.5f &&
            halfBaseMinY >= 0.0f && halfBaseMinY < 1.0f &&
            topRoofMinY > topRoofTop - 1.0f &&
            topRoofMaxY < topRoofTop + 4.0f &&
            topBaseMinY >= 0.0f && topBaseMinY < 1.0f &&
            ruinMinY >= 0.0f && ruinMaxY < 6.5f;

        // Weathered: same height as intact, missing facade pieces, base piles only.
        int wornBaseRubble = 0;
        float wornBaseMinY = 0.0f;
        float wornBaseMaxY = 0.0f;
        rubbleStats(worn, 0, wornBaseRubble, wornBaseMinY, wornBaseMaxY);
        int wornUpperRubble = 0;
        float wornUpperMinY = 0.0f;
        float wornUpperMaxY = 0.0f;
        rubbleStats(worn, 1, wornUpperRubble, wornUpperMinY, wornUpperMaxY);
        decayWeathered =
            worn.decay == BuildingDecay::Weathered &&
            worn.floors == worn.plannedFloors &&
            intact.floors == worn.plannedFloors && metricCount(intact, 0) == 23 &&
            wornBaseRubble >= 16 && wornBaseMinY >= 0.0f && wornBaseMaxY < 3.0f &&
            wornUpperRubble == 0 &&
            totalMetric(worn) < totalMetric(intact) &&
            totalMetric(worn) >= worn.floors * 11 &&
            floorWearOk(worn) && floorWearOk(intact);

        // Flicker pattern: mostly steady, occasional short dim/bright bursts.
        int dips = 0;
        int bright = 0;
        int steady = 0;
        float minLevel = 2.0f;
        float maxLevel = -1.0f;
        for (int i = 0; i < 7200; ++i) {
            const float level = LightingSystem::flickerLevel(0x5EED1234u, i / 60.0f);
            if (level < 0.5f) ++dips;
            else if (level > 1.0f) ++bright;
            if (level == 1.0f) ++steady;
            minLevel = std::min(minLevel, level);
            maxLevel = std::max(maxLevel, level);
        }
        const float repeatA = LightingSystem::flickerLevel(0x5EED1234u, 12.5f);
        const float repeatB = LightingSystem::flickerLevel(0x5EED1234u, 12.5f);
        const float other = LightingSystem::flickerLevel(0x0BADF00Du, 7.25f);
        flickerPattern = dips > 0 && bright > 0 && steady > 5000 &&
                         minLevel >= 0.059f && maxLevel <= 1.26f &&
                         repeatA == repeatB && other >= 0.059f && other <= 1.26f;

        // Half the fixtures per building + half the city's street lamps flicker,
        // and the live city carries the expected decay profile distribution.
        int wornFixtures = 0;
        int wornFlicker = 0;
        fixtureSplit(worn, wornFixtures, wornFlicker);
        int intactFixtures = 0;
        int intactFlicker = 0;
        fixtureSplit(intact, intactFixtures, intactFlicker);
        flickerSelection = wornFixtures > 0 && intactFixtures > 0 &&
                           wornFlicker == wornFixtures / 2 &&
                           intactFlicker == intactFixtures / 2;
        const int ruinFixtures = [&]() {
            int total = 0;
            for (const auto& piece : ruin.pieces) {
                if (piece && piece->type == PieceType::LightFixture) ++total;
            }
            return total;
        }();
        flickerSelection = flickerSelection && ruinFixtures == 0;

        Game game(MatchConfig::duel());
        game.smokeMode = true;
        int ruinCount = 0;
        int halfCount = 0;
        int topCount = 0;
        int weatheredCount = 0;
        int intactCount = 0;
        bool fixtureHalvesOk = true;
        for (const Building& b : game.buildings) {
            switch (b.decay) {
                case BuildingDecay::TotalRuin: ++ruinCount; break;
                case BuildingDecay::TopHalfLost: ++halfCount; break;
                case BuildingDecay::TopFloorLost: ++topCount; break;
                case BuildingDecay::Weathered: ++weatheredCount; break;
                case BuildingDecay::None: ++intactCount; break;
            }
            int total = 0;
            int flick = 0;
            fixtureSplit(b, total, flick);
            if (flick != total / 2) fixtureHalvesOk = false;
        }
        const int lamps = game.streetLights.lightCount();
        const int flickerLamps = game.streetLights.flickeringLightCount();
        const Building& landmark = game.buildings.front();
        bool noHighwayOverlap = true;
        for (const BuildingSpec& spec : game.cityLayout.buildings) {
            if (buildingOverlapsHighway(spec, game.cityLayout.highway, 2.0f)) {
                noHighwayOverlap = false;
                break;
            }
        }
        const bool landmarkOk =
            landmark.plannedFloors == 10 && landmark.floors == 10 &&
            std::abs(landmark.floorHeight - kFloorHeight * 2.0f) < 1e-3f &&
            landmark.boundsMax.y >= 60.0f &&
            std::abs(landmark.origin.x) < 1e-3f &&
            std::abs(landmark.origin.z) < 1e-3f &&
            (landmark.boundsMax.x - landmark.boundsMin.x) >= 50.0f &&
            (landmark.boundsMax.z - landmark.boundsMin.z) >= 32.0f;
        const bool noGrass = game.cityLayout.grass.empty();
        cityDecayLayout =
            game.buildings.size() >= 85 &&
            ruinCount >= 2 && halfCount >= 4 && topCount >= 4 &&
            weatheredCount >= 40 && intactCount == 1 &&
            landmarkOk && noHighwayOverlap && noGrass;
        flickerSelection = flickerSelection && fixtureHalvesOk && lamps > 0 &&
                           flickerLamps == (lamps + 1) / 2;
    }

    // --- Raised highway -------------------------------------------------------
    // Deck/ramps/rails/pillars at 3-storey height with walkable ramps: ground
    // heights resolve, the ramp climbs, ramp sides wall the player off,
    // pillars block at ground level but not under a body on the deck, and
    // destroying >40% of the pillars drops the whole elevated structure.
    bool highwayGround = false;
    bool highwayClimb = false;
    bool highwaySideBlocked = false;
    bool highwayPillarsBlock = false;
    bool highwayDeckWalk = false;
    bool highwayCollapse = false;
    {
        DamageSystem damage;
        DebrisSystem debris(damage);
        Arena arena;
        Highway highway = createHighway(Vector3{50.0f, 0.0f, 0.0f}, 150.0f, damage);
        arena.addBuildingPieces(highway.building.pieces);

        // Surface queries: deck top, under-deck ground, ramp slope, bare side.
        const bool deckTop =
            std::abs(highway.groundHeight(Vector3{50.0f, 0.0f, 0.0f}, 12.0f, 0.5f) -
                     9.6f) < 0.01f;
        const bool underDeck =
            highway.groundHeight(Vector3{50.0f, 0.0f, 0.0f}, 0.0f, 0.5f) < 1e-4f;
        const bool rampSlope =
            std::abs(highway.groundHeight(Vector3{50.0f, 0.0f, -129.25f}, 12.0f, 0.5f) -
                     4.8f) < 0.05f;
        const bool besideRamp =
            highway.groundHeight(Vector3{30.0f, 0.0f, -129.25f}, 12.0f, 0.5f) < 1e-4f;
        highwayGround = deckTop && underDeck && rampSlope && besideRamp;

        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};

        // Climb the south on-ramp and walk the deck north (over the pillars).
        DamageSystem climbDamage;
        PlayerRobot climber{climbDamage, &arena, nullptr};
        climber.setHighway(&highway);
        climber.position = Vector3{50.0f, 0.0f, -148.0f};
        climber.rig.position = climber.position;
        InputManager climbInput;
        climbInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 400; ++i) {
            climber.update(kSmokeDelta, climbInput, 0.0f, aim);
        }
        highwayClimb = climber.grounded() &&
                       std::abs(climber.position.y - 9.6f) < 0.2f &&
                       climber.position.z > -90.0f;

        // A ground-level approach into the ramp side walls off the move.
        DamageSystem sideDamage;
        PlayerRobot sider{sideDamage, &arena, nullptr};
        sider.setHighway(&highway);
        sider.position = Vector3{38.0f, 0.0f, -130.0f};
        sider.rig.position = sider.position;
        InputManager sideInput;
        sideInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 60; ++i) {
            sider.update(kSmokeDelta, sideInput, PI * 0.5f, aim);
        }
        highwaySideBlocked = sider.position.x < 44.0f && sider.position.x > 40.0f &&
                             sider.position.y < 1e-4f;

        // Pillars block navigation at ground level...
        highwayPillarsBlock =
            arena.isBlockedXZ(Vector3{50.0f, 0.0f, -100.0f}, 0.7f) &&
            !arena.isBlockedXZ(Vector3{20.0f, 0.0f, -100.0f}, 0.7f);

        // ...but a body on the deck walks right over them (y-aware collide).
        DamageSystem deckDamage;
        PlayerRobot deckWalker{deckDamage, &arena, nullptr};
        deckWalker.setHighway(&highway);
        deckWalker.position = Vector3{50.0f, 9.6f, -85.0f};
        deckWalker.rig.position = deckWalker.position;
        InputManager deckInput;
        deckInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 60; ++i) {
            deckWalker.update(kSmokeDelta, deckInput, 0.0f, aim);
        }
        highwayDeckWalk = deckWalker.position.z > -80.0f && deckWalker.grounded() &&
                          std::abs(deckWalker.position.y - 9.6f) < 0.2f;

        // Pillar collapse: 4/11 (36%) keeps the deck up; the 5th (45%) drops
        // deck, ramps and rails while the pillars stay standing.
        std::vector<BuildingPiece*> pillars;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::Pillar) pillars.push_back(piece.get());
        }
        CollapseSystem collapse(nullptr, damage);
        collapse.setHighway(&highway);
        const std::vector<CollapseSystem::RobotTarget> noRobots;
        for (size_t i = 0; i < 4; ++i) {
            damage.applyDamage(*pillars[i], 1.0e6f, pillars[i]->center, RobotPart::None);
        }
        bool deckStandingBelowThreshold = true;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::HighwayDeck &&
                piece->state != PieceState::Standing) {
                deckStandingBelowThreshold = false;
            }
        }
        damage.applyDamage(*pillars[4], 1.0e6f, pillars[4]->center, RobotPart::None);
        bool upperAllFalling = true;
        for (const auto& piece : highway.building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->type == PieceType::Pillar) {
                if (piece->state != PieceState::Standing) upperAllFalling = false;
            } else if (piece->state == PieceState::Standing) {
                upperAllFalling = false;
            }
        }
        for (int i = 0; i < 300; ++i) collapse.update(kSmokeDelta, noRobots);
        bool deckSettled = true;
        for (const auto& piece : highway.building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->state == PieceState::Falling) deckSettled = false;
            if (piece->state == PieceState::Fallen && piece->center.y > 4.0f) {
                deckSettled = false;
            }
        }
        highwayCollapse = pillars.size() == 11 && deckStandingBelowThreshold &&
                          upperAllFalling && deckSettled;
    }

    // --- Oval city highway -----------------------------------------------------
    // The 96-chord ring loses 20 chords in four cardinal gaps (with ground
    // rubble piles), keeps 28 full pillars (20 broken stubs), and carries four
    // 16-segment diagonal ramps; 12 of 28 pillar kills (43%) collapse it.
    bool highwayOvalStructure = false;
    bool highwayOvalGaps = false;
    bool highwayOvalRamps = false;
    bool highwayOvalCollapse = false;
    {
        DamageSystem damage;
        Highway highway = createHighway(makeOvalHighwaySpec(), damage);

        int deckCount = 0;
        int railCount = 0;
        int pillarCount = 0;
        int rampCount = 0;
        for (const auto& piece : highway.building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            switch (piece->type) {
                case PieceType::HighwayDeck: ++deckCount; break;
                case PieceType::HighwayRail: ++railCount; break;
                case PieceType::HighwayRamp: ++rampCount; break;
                case PieceType::Pillar: ++pillarCount; break;
                default: break;
            }
        }
        highwayOvalStructure =
            deckCount == 76 && railCount == 136 && pillarCount == 28 &&
            rampCount == 64 && static_cast<int>(highway.ramps().size()) == 64;

        // Gaps: no deck surface above the destroyed chords; a surviving chord
        // still resolves to the deck top.
        bool gapClear = true;
        for (int seg : makeHighwayDestroyedSegments(96)) {
            const float angle =
                2.0f * PI * (static_cast<float>(seg) + 0.5f) / 96.0f;
            const Vector3 p{252.0f * std::cos(angle), 0.0f, 160.0f * std::sin(angle)};
            if (highway.groundHeight(p, 12.0f, 0.5f) > 1e-4f) gapClear = false;
        }
        const bool deckResolves =
            std::abs(highway.groundHeight(Vector3{193.04f, 0.0f, 102.85f}, 12.0f, 0.5f) -
                     9.6f) < 0.01f;
        highwayOvalGaps = gapClear && deckResolves;

        // Ramp: the middle NE ramp segment resolves to its analytic midpoint.
        const Highway::RampSurface& mid = highway.ramps()[8];
        const Vector3 midPoint{(mid.p0.x + mid.p1.x) * 0.5f, 0.0f,
                               (mid.p0.z + mid.p1.z) * 0.5f};
        highwayOvalRamps =
            std::abs(highway.groundHeight(midPoint, 12.0f, 0.5f) -
                     (mid.h0 + mid.h1) * 0.5f) < 0.05f;

        // Pillar collapse: 11/28 (39%) keeps the deck up; the 12th (43%) drops
        // every deck/ramp/rail while the remaining pillars stand (rubble stays).
        std::vector<BuildingPiece*> pillars;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::Pillar) pillars.push_back(piece.get());
        }
        CollapseSystem collapse(nullptr, damage);
        collapse.setHighway(&highway);
        const std::vector<CollapseSystem::RobotTarget> noRobots;
        for (size_t i = 0; i < 11; ++i) {
            damage.applyDamage(*pillars[i], 1.0e6f, pillars[i]->center, RobotPart::None);
        }
        bool deckStandingBelowThreshold = true;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::HighwayDeck &&
                piece->state != PieceState::Standing) {
                deckStandingBelowThreshold = false;
            }
        }
        damage.applyDamage(*pillars[11], 1.0e6f, pillars[11]->center, RobotPart::None);
        bool upperAllFalling = true;
        for (const auto& piece : highway.building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->type == PieceType::Pillar) {
                if (piece->state != PieceState::Standing) upperAllFalling = false;
            } else if (piece->type != PieceType::Rubble &&
                       piece->type != PieceType::Foundation &&
                       piece->type != PieceType::FoundationStep &&
                       piece->state == PieceState::Standing) {
                upperAllFalling = false;
            }
        }
        highwayOvalCollapse =
            pillars.size() == 28 && deckStandingBelowThreshold && upperAllFalling;
    }

    // --- Strategic AI mobility -------------------------------------------------
    // The tactics layer spends dash/jump/jet/crouch deliberately: dodge-dash
    // (or dodge-jump when dry) when the player's aim lands on it, jet retreat
    // when cornered at low shield, crouch while waiting at cover/recharge,
    // lead moving targets, hunt heads on still ones, and climb to the highway
    // deck when the player holds the high ground.
    bool aiDodgeDash = false;
    bool aiDodgeJump = false;
    bool aiJetRetreat = false;
    bool aiRechargeCrouch = false;
    bool aiLeadAim = false;
    bool aiHeadHunt = false;
    bool aiChasesElevatedPlayer = false;
    {
        const auto craftSelf = [](float x, float z, float shield, float dashFuel,
                                  float jetFuel, bool grounded) {
            AiSelfSnapshot self{};
            self.position = Vector3{x, 0.0f, z};
            self.health = self.maxHealth = 100.0f;
            self.shield = shield;
            self.maxShield = 100.0f;
            self.speedScale = 1.0f;
            self.teamId = 1;
            self.grounded = grounded;
            self.dashFuel = dashFuel;
            self.jetFuel = jetFuel;
            return self;
        };

        DamageSystem aiDamage;
        Arena aiArena;
        std::vector<Building> aiBuildings;  // empty: open-field LOS everywhere
        TacticalMap aiMap;
        aiMap.configure(&aiArena, &aiBuildings, nullptr);
        // A fresh brain per scenario: the state machine carries cooldowns and
        // timers between updates, so tests must not share one.
        const auto freshTactics = [&aiMap]() {
            AiTactics tactics;
            tactics.setMap(&aiMap);
            return tactics;
        };

        Damageable dummyTarget{};
        const auto aimedAtSelf = [&dummyTarget](float x, float z) {
            AiTargetSnapshot target{};
            target.entity = &dummyTarget;
            target.position = Vector3{x, 0.0f, z};
            target.health = target.maxHealth = 100.0f;
            target.shield = target.maxShield = 100.0f;
            target.teamId = 2;
            target.aimDirection = Vector3{0.0f, 0.0f, -1.0f};  // toward self at origin
            target.isPlayer = true;
            return target;
        };

        // 1. Dodge-dash: the player's aim ray lands on the AI at close range.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, PlayerRobot::kDashFuelMax, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            aiDodgeDash = intent.dash && intent.evading;
        }

        // 2. Dodge-jump: same threat, dry dash tank.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, 0.0f, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            aiDodgeJump = intent.jump && !intent.dash;
        }

        // 3. Jet retreat: low shield, cornered in Recharge -> hop, then burn.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 20.0f, 0.0f, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 5.0f)};
            bool jumped = false;
            bool jetting = false;
            for (int i = 0; i < 10; ++i) {
                self.grounded = i == 0;
                const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
                jumped = jumped || intent.jump;
                jetting = jetting || intent.jetting;
            }
            aiJetRetreat = jumped && jetting;
        }

        // 4. Recharge crouch: after retreating, plant and wait out the shield.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 20.0f, 0.0f, 0.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            bool crouched = false;
            for (int i = 0; i < 300; ++i) {
                const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
                crouched = crouched || intent.crouch;
            }
            aiRechargeCrouch = crouched;
        }

        // 5. Aim leading: the aim point shifts ahead of a moving target.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, PlayerRobot::kDashFuelMax, 5.0f, true);
            AiTargetSnapshot target = aimedAtSelf(0.0f, 20.0f);
            target.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
            target.velocity = Vector3{12.0f, 0.0f, 0.0f};
            std::vector<AiTargetSnapshot> targets{target};
            tactics.update(kSmokeDelta, self, targets);  // settle into Engage
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            const float lead = intent.aimPoint.x - target.position.x;
            aiLeadAim = lead > 1.2f && lead < 3.0f;
        }

        // 6. Head hunting: a still close target draws aim to the head box.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, PlayerRobot::kDashFuelMax, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            for (int i = 0; i < 100; ++i) tactics.update(kSmokeDelta, self, targets);
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            aiHeadHunt = intent.aimPoint.y > 2.6f;
        }

        // 7. Execution: an AI whose target holds the highway deck paths up the
        //    ramp and fights from the elevated surface.
        {
            Game game(MatchConfig::duel());
            game.smokeMode = true;
            // Player holds the deck at the NE outer ramp merge (angle 45°).
            game.player.position = Vector3{178.2f, 9.6f, 113.1f};
            game.player.rig.position = game.player.position;
            AIRobot* bot = game.aiRobots.front().get();
            // Bot starts on the ground just inside the NE outer ramp base.
            bot->position = Vector3{224.0f, 0.0f, 76.0f};
            bot->rig.position = bot->position;
            // The deck hides an elevated player from ground sightlines, so the
            // AI hears the shot and climbs after the shooter.
            bot->notifyHostileShot(game.player.position, game.player.teamId);
            bool climbed = false;
            for (int i = 0; i < 1500; ++i) {
                game.frame(kSmokeDelta);
                if (bot->position.y > 8.0f) {
                    climbed = true;
                    break;
                }
            }
            aiChasesElevatedPlayer = climbed && bot->grounded();
        }
    }

    // --- Minimap + AI sensor/search ------------------------------------------
    // The minimap shows buildings and moving robots only, within the sensor
    // range, rotated so the player faces up. The AI mirrors that awareness: a
    // moving hostile inside the sensor range is detected even through walls, a
    // still one is not; while searching the AI randomly moves and stops within
    // its search radius of its (team-shared) search center, which team matches
    // relocate to a mirrored-random opposite-side spot every 30 seconds.
    bool minimapMovingOnly = false;
    bool minimapMapping = false;
    bool aiSensorMoving = false;
    bool aiSensorStill = false;
    bool aiSensorRange = false;
    bool aiSensorLos = false;
    bool aiSearchWander = false;
    bool aiTeamRelocation = false;
    {
        // 1. Minimap blips: only moving robots appear, flagged ally/enemy.
        {
            Game game(MatchConfig::duel());
            game.smokeMode = true;
            for (const auto& pinned : game.aiRobots) {
                pinned->takePartDamage(RobotPart::LegL, 1.0e6f, {});
                pinned->takePartDamage(RobotPart::LegR, 1.0e6f, {});  // never moves
            }
            AIRobot* bot = game.aiRobots.front().get();
            game.frame(kSmokeDelta);                           // seed the diff
            const Vector3 start = bot->position;
            bot->position = Vector3{start.x + 2.0f, 0.0f, start.z};
            game.frame(kSmokeDelta);
            const bool movingBlip = game.hud.lastMinimapBlips().size() == 1 &&
                                    !game.hud.lastMinimapBlips()[0].ally;
            // Same spot next frame: the velocity diff drops to ~zero.
            game.frame(kSmokeDelta);
            game.frame(kSmokeDelta);
            minimapMovingOnly = movingBlip && game.hud.lastMinimapBlips().empty();
        }

        // 2. Rotation math: a target straight ahead of the focus maps up.
        {
            // Half the sensor range lands mid-disc at any sensor scale.
            const Vector2 ahead = HUD::mapWorldToMinimap(
                Vector2{0.0f, kSensorRange * 0.5f}, Vector2{0.0f, 0.0f}, 0.0f);
            const bool forwardUp = std::abs(ahead.x - 110.0f) < 0.6f &&
                                   ahead.y < 80.0f && ahead.y > 40.0f;
            const Vector2 east = HUD::mapWorldToMinimap(
                Vector2{kSensorRange * 0.5f, 0.0f}, Vector2{0.0f, 0.0f}, PI * 0.5f);
            const bool rotated = std::abs(east.x - 110.0f) < 0.6f &&
                                 east.y < 80.0f && east.y > 40.0f;
            minimapMapping = forwardUp && rotated;
        }

        // 3-6. Sensor + search (a wall hides a hostile from line of sight).
        DamageSystem sensorDamage;
        Arena sensorArena;
        std::vector<Building> sensorBuildings;
        {
            Building wallBuilding;
            auto wallPiece = std::make_unique<BuildingPiece>();
            wallPiece->type = PieceType::WallPanel;
            wallPiece->center = Vector3{0.0f, 2.0f, 10.0f};
            wallPiece->half = Vector3{12.0f, 2.0f, 0.5f};
            wallPiece->health = wallPiece->maxHealth = 1.0e6f;
            wallPiece->baseColor = ColorHex(0xa8a8a8);
            wallBuilding.pieces.push_back(std::move(wallPiece));
            sensorBuildings.push_back(std::move(wallBuilding));
            sensorArena.addBuildingPieces(sensorBuildings.back().pieces);
        }
        Arena sensorIndexedArena;
        TacticalMap sensorMap;
        sensorMap.configure(&sensorArena, &sensorBuildings, nullptr);
        Damageable dummySensorTarget{};

        const auto sensorSelf = [](float shield) {
            AiSelfSnapshot self{};
            self.position = Vector3{0.0f, 0.0f, 0.0f};
            self.health = self.maxHealth = 100.0f;
            self.shield = shield;
            self.maxShield = 100.0f;
            self.teamId = 1;
            self.grounded = true;
            self.dashFuel = 3.0f;
            self.jetFuel = 5.0f;
            return self;
        };
        const auto sensorTarget = [&dummySensorTarget](float x, float z, float vx,
                                                       bool moving) {
            AiTargetSnapshot target{};
            target.entity = &dummySensorTarget;
            target.position = Vector3{x, 0.0f, z};
            target.health = target.maxHealth = 100.0f;
            target.shield = target.maxShield = 100.0f;
            target.teamId = 2;
            target.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
            target.velocity = moving ? Vector3{vx, 0.0f, 0.0f} : Vector3{};
            target.isPlayer = true;
            return target;
        };

        // 3. Moving hostile behind the wall, inside the sensor: battle mode.
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            std::vector<AiTargetSnapshot> targets{sensorTarget(0.0f, 20.0f, 8.0f, true)};
            const AiIntent intent = tactics.update(kSmokeDelta, sensorSelf(100.0f), targets);
            aiSensorMoving = intent.state != AiState::Search;
        }

        // 4. Stationary hostile behind the wall: hidden.
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            std::vector<AiTargetSnapshot> targets{sensorTarget(0.0f, 20.0f, 0.0f, false)};
            const AiIntent intent = tactics.update(kSmokeDelta, sensorSelf(100.0f), targets);
            aiSensorStill = intent.state == AiState::Search;
        }

        // 5. Moving hostile beyond sensor range: hidden.
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            std::vector<AiTargetSnapshot> targets{sensorTarget(0.0f, 200.0f, 8.0f, true)};
            const AiIntent intent = tactics.update(kSmokeDelta, sensorSelf(100.0f), targets);
            aiSensorRange = intent.state == AiState::Search;
        }

        // 6. Stationary hostile with line of sight: still detected (LOS).
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            std::vector<AiTargetSnapshot> targets{sensorTarget(30.0f, 5.0f, 0.0f, false)};
            const AiIntent intent = tactics.update(kSmokeDelta, sensorSelf(100.0f), targets);
            aiSensorLos = intent.state != AiState::Search;
        }

        // 7. Search wander: random moving + stopping, all inside the radius.
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            AiSelfSnapshot self = sensorSelf(100.0f);
            std::vector<AiTargetSnapshot> targets{};
            bool moved = false;
            bool paused = false;
            bool inRange = true;
            for (int i = 0; i < 1500; ++i) {
                const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
                // Fake locomotion: the snapshot follows the commanded move so
                // the AI can actually arrive at its wander spots.
                self.position.x += intent.moveDir.x * 12.0f * kSmokeDelta;
                self.position.z += intent.moveDir.z * 12.0f * kSmokeDelta;
                if (Vector3LengthSqr(intent.moveDir) > 1e-6f) moved = true;
                else paused = true;
                const Vector3& dest = tactics.debug().destination;
                if (dest.x != 0.0f || dest.z != 0.0f) {
                    if (std::sqrt(dest.x * dest.x + dest.z * dest.z) >
                        AiTactics::kDefaultSearchRadius + 1.0f) {
                        inRange = false;
                    }
                }
            }
            aiSearchWander = moved && paused && inRange;
        }

        // 8. Team relocation: one shared, opposite-side search area per team.
        {
            Game game(MatchConfig::team(3, 3));
            game.smokeMode = true;
            game.teamSearchRelocateTimer_[0] = 0.0f;  // fire on the next frame
            game.teamSearchRelocateTimer_[1] = 1.0e9f;
            game.frame(kSmokeDelta);
            const Vector3 allyCenter = game.aiRobots.front()->searchCenter();
            bool shared = true;
            for (const auto& robot : game.aiRobots) {
                if (robot->teamId != kPlayerTeam) continue;
                if (Vector3LengthSqr(Vector3Subtract(robot->searchCenter(), allyCenter)) >
                    1e-4f) {
                    shared = false;
                }
            }
            aiTeamRelocation = shared && allyCenter.z > 0.0f;
        }
    }

    // --- Render LOD: frustum culling, building tiers, lamp light pool ---------
    bool frustumCulling = false;
    bool lodTiers = false;
    bool lodSilhouette = false;
    bool lodDetailFallback = false;
    bool lodDamagedFallback = false;
    bool lodFrameHollow = false;
    bool lodCollapseFallback = false;
    bool lodDecayFallback = false;
    bool lodHighwayFallback = false;
    bool lightLodPool = false;
    bool lightEviction = false;
    {
        // 1. Frustum extraction: behind/off-axis spheres culled, front kept.
        Camera3D lodCamera{};
        lodCamera.position = Vector3{0.0f, 0.0f, 0.0f};
        lodCamera.target = Vector3{0.0f, 0.0f, 10.0f};
        lodCamera.up = Vector3{0.0f, 1.0f, 0.0f};
        lodCamera.fovy = 70.0f;
        lodCamera.projection = CAMERA_PERSPECTIVE;
        const geom::Frustum lodFrustum = geom::Frustum::fromCamera(lodCamera);
        const bool behind = !lodFrustum.intersectsSphere(Vector3{0.0f, 0.0f, -5.0f}, 1.0f);
        const bool front = lodFrustum.intersectsSphere(Vector3{0.0f, 0.0f, 5.0f}, 1.0f);
        const bool offAxis = !lodFrustum.intersectsSphere(Vector3{100.0f, 0.0f, 5.0f}, 1.0f);
        frustumCulling = behind && front && offAxis;

        // 2. LOD tiers: classification by type and distance.
        BuildingPiece glassPiece;
        glassPiece.type = PieceType::WindowGlass;
        BuildingPiece wallPiece;
        wallPiece.type = PieceType::WallPanel;
        lodTiers = pieceVisibleInTier(glassPiece, BuildingLodTier::Near) &&
                   !pieceVisibleInTier(glassPiece, BuildingLodTier::Mid) &&
                   !pieceVisibleInTier(glassPiece, BuildingLodTier::Far) &&
                   pieceVisibleInTier(wallPiece, BuildingLodTier::Mid) &&
                   pieceVisibleInTier(wallPiece, BuildingLodTier::Far) &&
                   buildingLodTier(30.0f) == BuildingLodTier::Near &&
                   buildingLodTier(90.0f) == BuildingLodTier::Mid &&
                   buildingLodTier(150.0f) == BuildingLodTier::Far &&
                   buildingLodTier(250.0f) == BuildingLodTier::Silhouette;

        // 3. Draw counts: a near building draws many pieces, a far one only
        //    its single silhouette box.
        DamageSystem lodDamage;
        std::vector<Building> lodBuildings;
        lodBuildings.reserve(2);
        lodBuildings.push_back(createBuilding(Vector3{0.0f, 0.0f, 0.0f}, lodDamage, 3));
        CollapseSystem lodCollapse(&lodBuildings, lodDamage);
        Building& lodBuilding = lodBuildings.front();
        const Vector3 nearPos{0.0f, 0.0f, 30.0f};
        const Vector3 farPos{0.0f, 0.0f, 250.0f};
        const int nearCount = lodBuilding.draw(nullptr, nullptr, &nearPos);
        const int farCount = lodBuilding.draw(nullptr, nullptr, &farPos);
        lodSilhouette = nearCount > 100 && farCount == 1;

        // 3b. Damage-aware silhouette: ANY facade loss (window frames, walls)
        //     drops the one-box fast path and renders full Near-tier geometry
        //     so the destroyed pieces are visibly missing. Pre-decayed layouts
        //     keep the cheaper Far fallback, and collapse also drops the box.
        const auto alivePieces = [](const Building& building) {
            int count = 0;
            for (const auto& piece : building.pieces) {
                if (piece && piece->health > 0.0f) ++count;
            }
            return count;
        };
        const auto farVisibleAlive = [](const Building& building) {
            int count = 0;
            for (const auto& piece : building.pieces) {
                // Light fixtures draw at every piece-list tier now (glow orbs
                // in the game, plain cubes in these lighting-free tests), so
                // they count as far-visible like the structural pieces.
                if (piece && piece->health > 0.0f &&
                    (!isFarDetailPiece(piece->type) ||
                     piece->type == PieceType::LightFixture)) {
                    ++count;
                }
            }
            return count;
        };
        BuildingPiece* lodFrame = nullptr;
        BuildingPiece* lodWall = nullptr;
        for (const auto& piece : lodBuilding.pieces) {
            if (!piece) continue;
            if (lodFrame == nullptr && piece->type == PieceType::WindowFrame) {
                lodFrame = piece.get();
            }
            if (lodWall == nullptr && piece->type == PieceType::WallPanel) {
                lodWall = piece.get();
            }
        }
        if (lodFrame != nullptr && lodWall != nullptr) {
            lodDamage.applyDamage(*lodFrame, 1.0e6f, lodFrame->center, RobotPart::None);
            const int detailFarCount = lodBuilding.draw(nullptr, nullptr, &farPos);
            lodDetailFallback = lodFrame->health <= 0.0f &&
                                !lodBuilding.silhouetteValid &&
                                detailFarCount > 1 &&
                                detailFarCount == alivePieces(lodBuilding);

            lodDamage.applyDamage(*lodWall, 1.0e6f, lodWall->center, RobotPart::None);
            const int damagedFarCount = lodBuilding.draw(nullptr, nullptr, &farPos);
            lodDamagedFallback = lodWall->health <= 0.0f &&
                                 damagedFarCount == alivePieces(lodBuilding) &&
                                 damagedFarCount == detailFarCount - 1;
        }

        // Collapse moves pieces while they stay alive: the box must still go.
        {
            lodBuildings.push_back(
                createBuilding(Vector3{60.0f, 0.0f, 0.0f}, lodDamage, 9));
            Building& collapseBuilding = lodBuildings.back();
            const Vector3 collapseFar{60.0f, 0.0f, 250.0f};
            const int before = collapseBuilding.draw(nullptr, nullptr, &collapseFar);
            collapseBuilding.triggerCollapse(0);
            const int after = collapseBuilding.draw(nullptr, nullptr, &collapseFar);
            lodCollapseFallback = before == 1 && after > 1 &&
                                  after == farVisibleAlive(collapseBuilding);
        }

        // Pre-decayed facade/floor gaps must show at silhouette range.
        {
            std::vector<Building> decayBuildings;
            decayBuildings.reserve(1);
            decayBuildings.push_back(createBuilding(Vector3{0.0f, 0.0f, 0.0f}, lodDamage,
                                                    17, BuildingDecay::Weathered));
            const Building& decayBuilding = decayBuildings.front();
            const int farDrawn = decayBuilding.draw(nullptr, nullptr, &farPos);
            lodDecayFallback =
                farDrawn > 1 && farDrawn == farVisibleAlive(decayBuilding);
        }

        // The oval highway bounds span the city: must use Far-tier pieces.
        {
            Highway oval = createHighway(makeOvalHighwaySpec(), lodDamage);
            const Vector3 highwayFar{0.0f, 0.0f, 250.0f};
            const int farDrawn = oval.building.draw(nullptr, nullptr, &highwayFar);
            lodHighwayFallback =
                farDrawn > 1 && farDrawn == farVisibleAlive(oval.building);
        }

        // Window/door frames are hollow: rays through the opening pass, rays
        // at the border bars still hit. This keeps window openings passable.
        {
            BuildingPiece frame;
            frame.type = PieceType::WindowFrame;
            frame.center = Vector3{0.0f, 2.0f, 0.0f};
            frame.half = Vector3{1.4f, 1.5f, 0.075f};
            frame.health = frame.maxHealth = 30.0f;
            frame.baseColor = pieceColor(PieceType::WindowFrame);
            frame.scorch = 1.0f;
            const Ray through{{0.0f, 2.0f, -10.0f}, {0.0f, 0.0f, 1.0f}};
            const Ray border{{1.25f, 2.0f, -10.0f}, {0.0f, 0.0f, 1.0f}};
            lodFrameHollow = frame.rayHit(through, 100.0f, nullptr) < 0.0f &&
                             frame.rayHit(border, 100.0f, nullptr) >= 0.0f;
        }

        // 4. Lamp light pool: only the nearest budget lamps stay registered.
        LightingSystem lodLights;
        lodLights.init();
        StreetLightSystem lodStreet(&lodLights);
        Arena lodArena;
        lodArena.configureLayout(makeCityLayout());
        lodStreet.init(lodArena.roads(), &lodArena);
        const bool noneAtInit = lodStreet.activeLampCount() == 0 &&
                                lodLights.activeLightCount() == 0;
        lodStreet.update(0.3f, Vector3{0.0f, 0.0f, 0.0f});  // immediate refresh
        TraceLog(LOG_INFO,
                 "lamppool placed=%d active=%d lightsActive=%d lightsDynamic=%d "
                 "ready=%d",
                 lodStreet.lightCount(), lodStreet.activeLampCount(),
                 lodLights.activeLightCount(), lodLights.dynamicLightCount(),
                 lodLights.isReady() ? 1 : 0);
        lightLodPool = noneAtInit &&
                       lodStreet.activeLampCount() > 0 &&
                       lodStreet.activeLampCount() <= lodStreet.lightCount() &&
                       lodLights.activeLightCount() == lodStreet.activeLampCount();

        // 5. Eviction: more dynamic lights than the pool capacity (already
        //    holding the managed in-radius lamps) never fail registration;
        //    the pool never exceeds its measured capacity and the cube
        //    counter tracks draws.
        bool allRegistered = true;
        int registered = 0;
        const int floodCount = lodLights.lightCapacity() + 8;
        for (int i = 0; i < floodCount; ++i) {
            const int id = lodLights.registerPointLight(
                Vector3{0.0f, 5.0f, static_cast<float>(i)}, Vector3{1.0f, 1.0f, 1.0f},
                1.0f, 5.0f);
            if (id < 0) allRegistered = false;
            else ++registered;
        }
        lodLights.beginLighting(lodCamera);
        lodLights.drawCube(Vector3{0.0f, 2.0f, 0.0f}, Vector3{1.0f, 1.0f, 1.0f}, WHITE);
        lodLights.drawCube(Vector3{1.0f, 2.0f, 0.0f}, Vector3{1.0f, 1.0f, 1.0f}, WHITE);
        lightEviction = allRegistered && registered == floodCount &&
                        lodLights.activeLightCount() <=
                            lodLights.lightCapacity() &&
                        lodLights.dynamicLightCount() >= 1 &&
                        lodLights.cubesDrawn() == 2;
    }

    // --- Non-square footprint geometry -----------------------------------------
    // Chamfered vertices used to spike foundation/parapet slabs outside the
    // footprint and expose floor rim at acute corners. The strips now align
    // with the wall span and jitter their height to avoid coplanar overlap.
    bool octagonCornerFit = false;
    bool octagonFloorNoZFight = false;
    {
        const auto cornerFits = [](const Building& building) {
            struct EdgeFrame {
                Vector2 mid, tangent, outward;
                float len;
            };
            std::vector<EdgeFrame> frames;
            const auto& poly = building.footprint;
            for (size_t i = 0; i < poly.size(); ++i) {
                const Vector2 a = poly[i];
                const Vector2 b = poly[(i + 1) % poly.size()];
                const float dx = b.x - a.x;
                const float dz = b.y - a.y;
                const float len = std::sqrt(dx * dx + dz * dz);
                if (len < 1e-4f) continue;
                const Vector2 tangent{dx / len, dz / len};
                const Vector2 outward{tangent.y, -tangent.x};
                frames.push_back(EdgeFrame{
                    Vector2{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f}, tangent,
                    outward, len});
            }

            for (const auto& piece : building.pieces) {
                if (!piece) continue;
                const bool isFoundation = piece->type == PieceType::Foundation;
                const bool isRoof = piece->type == PieceType::RoofEdge;
                const bool isFloor = piece->type == PieceType::FloorPanel;
                if (!isFoundation && !isRoof && !isFloor) continue;
                const float skirt = isFloor ? 0.20f : 1.15f;

                const float cy = std::cos(piece->yaw);
                const float sy = std::sin(piece->yaw);
                for (const float sx : {-1.0f, 1.0f}) {
                    for (const float sz : {-1.0f, 1.0f}) {
                        const float lx = sx * piece->half.x;
                        const float lz = sz * piece->half.z;
                        const float wx = piece->center.x + lx * cy + lz * sy;
                        const float wz = piece->center.z - lx * sy + lz * cy;
                        bool insideSomeFrame = false;
                        for (const EdgeFrame& f : frames) {
                            const float rx = wx - f.mid.x;
                            const float rz = wz - f.mid.y;
                            const float along =
                                rx * f.tangent.x + rz * f.tangent.y;
                            const float outward =
                                rx * f.outward.x + rz * f.outward.y;
                            // Corner must not poke past an edge's span along
                            // the edge, nor exceed the allowed outward skirt.
                            if (std::abs(along) <= f.len * 0.5f + 0.15f &&
                                outward <= skirt) {
                                insideSomeFrame = true;
                                break;
                            }
                        }
                        if (!insideSomeFrame) return false;
                    }
                }
            }
            return true;
        };

        const auto distinctFloorHeights = [](const Building& building) {
            // The jitter should spread strip heights within each floor; before
            // the fix every strip shared one exact y (coplanar z-fighting).
            std::vector<float> heights;
            for (const auto& piece : building.pieces) {
                if (piece && piece->type == PieceType::FloorPanel) {
                    heights.push_back(piece->center.y);
                }
            }
            if (heights.empty()) return false;
            const auto minmax = std::minmax_element(heights.begin(), heights.end());
            return (*minmax.second - *minmax.first) > 0.008f;
        };

        DamageSystem damage;
        bool allFit = true;
        bool allDistinct = true;
        for (const BuildingShape shape :
             {BuildingShape::Octagon, BuildingShape::HalfSquareHalfOctagon,
              BuildingShape::Quadrilateral}) {
            BuildingSpec spec;
            spec.position = Vector3{0.0f, 0.0f, 0.0f};
            spec.shape = shape;
            spec.variant = 3;
            spec.seed = 5;
            Building building = createBuilding(spec, damage);
            allFit = allFit && cornerFits(building);
            allDistinct = allDistinct && distinctFloorHeights(building);
        }
        octagonCornerFit = allFit;
        octagonFloorNoZFight = allDistinct;
    }

      bool surfaceTextures = false;
    bool surfaceBatching = false;
    bool headlightsOk = false;
    bool fpArmLightOk = false;
    bool lightCapacityOk = false;
    bool beamConesOk = false;
    {
        Game game(MatchConfig::duel());
        game.smokeMode = true;
        surfaceTextures = surfaceTexturesValid(game.lighting, game.player.rig);
        for (const auto& robot : game.aiRobots) {
            surfaceTextures =
                surfaceTextures &&
                robot->rig.usesMetalTexture(game.lighting.robotMetalTexture());
        }
          // FP viewmodel arm lights: enter first person, run a frame with the
          // fixture refresh + headlight update, and verify both the cone and
          // the omni companion are alive and movable in the pool (logic only,
          // no capture).
          game.cameraController.firstPerson = true;
          game.frame(kSmokeDelta);
          game.frame(kSmokeDelta);
          fpArmLightOk = game.playerFpArmLightId_ >= 0 &&
                         game.playerFpArmOmniId_ >= 0 &&
                         game.lighting.lightCapacity() >=
                             LightingSystem::kMinPointLights &&
                         game.lighting.moveSpotLight(
                             game.playerFpArmLightId_,
                             game.camera.position,
                             Vector3{0.0f, 0.0f, 1.0f}) &&
                         game.lighting.moveSpotLight(
                             game.playerFpArmOmniId_,
                             Vector3Add(game.camera.position,
                                        Vector3{0.0f, 0.0f, 0.5f}),
                             Vector3{0.0f, 0.0f, 1.0f});
          TraceLog(LOG_INFO,
                   "fp-arm-light-smoke: cone=%d omni=%d capacity=%d active=%d up=%d dyn=%d ok=%d",
                   game.playerFpArmLightId_, game.playerFpArmOmniId_,
                   game.lighting.lightCapacity(),
                   game.lighting.activeLightCount(),
                   game.lighting.uploadedLights(),
                   game.lighting.dynamicLightCount(), fpArmLightOk);
          game.frame(kSmokeDelta);
          game.draw();
          surfaceBatching = game.lighting.lastFlushedSurfaceGroups() >= 2 &&
                            game.lighting.lastFlushedConcreteCubes() > 0 &&
                            game.lighting.lastFlushedMetalCubes() > 0;
          // Player headlight: a spot light registers on the first frame.
          headlightsOk = game.headlightActive() &&
                         game.lighting.activeLightCount() > 0;
          // Uniform-block pool: the doubled budget must at least cover the
          // old 256-light uniform-array hard cap on any GL 3.3 driver (spec
          // minimum block size 16 KB = 256 x 64-byte records).
          lightCapacityOk = game.lighting.lightCapacity() >= 256;
          TraceLog(LOG_INFO,
                   "light-smoke: capacity=%d",
                   game.lighting.lightCapacity());
    }

    passed = glassBlocked &&
             laserEnergyVolleys && laserEnergyPartial && laserEnergyRegen &&
             laserRangeClip && rocketDirectSplash && rocketCooldown &&
             rocketStraightThenFall && rocketGroundBlast && wallBlocksAiBeam &&
             headlightsOk && fpArmLightOk && lightCapacityOk &&
             destroyedGlassOpen && aiReposition && guardBlocked &&
             allyUnharmed && allyCleared && enemyHit && jumpArc && jumpjetThrust &&
             jumpjetFuelDelay && oneLegJump && oneLegNoJet && noLegsNoJump &&
             crouchSpeed && crouchStance && groundJumpCrouch && airNoCrouch &&
             hipSwagger && hipNoSideStep && aimKillsSwagger && aimSideStep &&
             idleAimSettles && idleSettles && crouchAimSideStep && aimSpeedPenalty &&
             crouchAimNoStack && reticleHipSway && reticleAimSteady &&
             dashHalfDistance && dashDuration && dashCooldown &&
             dashNeedsMoveKey && dashAirWorks &&
             dashSuppressesJump && noLegsNoDash && walkRamDamage && ramIdleNoDamage &&
              dashRamSmashes && ramOpensLaserGap && collapseNoTriggerBelow &&
              collapseTriggered && collapseSettles && collapseFallDamage &&
                collapseCrumbleShot && collapseCrumbleStep && highwayGround &&
                highwayClimb && highwaySideBlocked && highwayPillarsBlock &&
                highwayDeckWalk && highwayCollapse && highwayOvalStructure &&
                highwayOvalGaps && highwayOvalRamps && highwayOvalCollapse &&
                decayRuin && decayTopHalf &&
               decayTopFloor && decayWeathered && decayRubblePlacement &&
               flickerPattern && flickerSelection && cityDecayLayout &&
               aiDodgeDash && aiDodgeJump &&
               aiJetRetreat && aiRechargeCrouch && aiLeadAim && aiHeadHunt &&
               aiChasesElevatedPlayer && minimapMovingOnly && minimapMapping &&
               aiSensorMoving && aiSensorStill && aiSensorRange && aiSensorLos &&
               aiSearchWander && aiTeamRelocation && frustumCulling && lodTiers &&
               lodSilhouette && lodDetailFallback && lodDamagedFallback &&
               lodFrameHollow && lodCollapseFallback && lodDecayFallback &&
               lodHighwayFallback &&
               lightLodPool && lightEviction && octagonCornerFit &&
               octagonFloorNoZFight && floorStandLand && floorTopWalk &&
               floorTopJumpSafe && floorWalkOffFalls && floorSideRam &&
               floorDashBreak && floorJumpBreak && floorJumpJetPass &&
               floorBuildRoofLand && facadeWallRam && facadeDashBreak &&
               facadeCladding && facadeGlassFrame && facadeUpperClear &&
               facadeNavRefresh && facadeBuildingRam && surfaceTextures &&
               surfaceBatching;

    TraceLog(LOG_INFO,
             "surface-smoke: ready=%d textures=%d batching=%d",
             surfaceTextures, surfaceTextures, surfaceBatching);

    TraceLog(LOG_INFO,
             "combat-smoke: glassBlocked=%d destroyedGlassOpen=%d aiReposition=%d "
             "guardBlocked=%d allyUnharmed=%d allyCleared=%d enemyHit=%d",
             glassBlocked, destroyedGlassOpen, aiReposition, guardBlocked, allyUnharmed,
             allyCleared, enemyHit);
    TraceLog(LOG_INFO,
             "weapon-smoke: energyVolleys=%d energyPartial=%d energyRegen=%d "
             "rangeClip=%d rocketDirectSplash=%d rocketCooldown=%d "
             "rocketArc=%d rocketGround=%d wallBlocksBeam=%d",
             laserEnergyVolleys, laserEnergyPartial, laserEnergyRegen,
             laserRangeClip, rocketDirectSplash, rocketCooldown,
             rocketStraightThenFall, rocketGroundBlast, wallBlocksAiBeam);
    TraceLog(LOG_INFO,
             "dash-smoke: halfDist=%d duration=%d cooldown=%d needsMoveKey=%d air=%d "
             "noJump=%d noLegs=%d walkRam=%d idleRam=%d dashRam=%d gap=%d",
             dashHalfDistance, dashDuration, dashCooldown, dashNeedsMoveKey,
             dashAirWorks, dashSuppressesJump, noLegsNoDash, walkRamDamage,
             ramIdleNoDamage, dashRamSmashes, ramOpensLaserGap);
    TraceLog(LOG_INFO,
             "collapse-smoke: noTriggerBelow=%d triggered=%d settles=%d fallDamage=%d "
             "crumbleShot=%d crumbleStep=%d",
             collapseNoTriggerBelow, collapseTriggered, collapseSettles,
             collapseFallDamage, collapseCrumbleShot, collapseCrumbleStep);
    TraceLog(LOG_INFO,
             "decay-smoke: ruin=%d topHalf=%d topFloor=%d weathered=%d rubble=%d "
             "layout=%d",
             decayRuin, decayTopHalf, decayTopFloor, decayWeathered,
             decayRubblePlacement, cityDecayLayout);
    TraceLog(LOG_INFO, "flicker-smoke: pattern=%d selection=%d", flickerPattern,
             flickerSelection);
    TraceLog(LOG_INFO,
             "highway-smoke: ground=%d climb=%d sideBlock=%d pillars=%d deckWalk=%d "
             "collapse=%d",
             highwayGround, highwayClimb, highwaySideBlocked, highwayPillarsBlock,
             highwayDeckWalk, highwayCollapse);
    TraceLog(LOG_INFO,
             "highway-oval-smoke: structure=%d gaps=%d ramps=%d collapse=%d",
             highwayOvalStructure, highwayOvalGaps, highwayOvalRamps,
             highwayOvalCollapse);
    TraceLog(LOG_INFO,
             "ai-mobility-smoke: dodgeDash=%d dodgeJump=%d jetRetreat=%d "
             "rechargeCrouch=%d leadAim=%d headHunt=%d deckChase=%d",
             aiDodgeDash, aiDodgeJump, aiJetRetreat, aiRechargeCrouch, aiLeadAim,
             aiHeadHunt, aiChasesElevatedPlayer);
    TraceLog(LOG_INFO,
             "sensor-minimap-smoke: movingOnly=%d mapping=%d sensorMoving=%d "
             "sensorStill=%d sensorRange=%d sensorLos=%d wander=%d teamRelocate=%d",
             minimapMovingOnly, minimapMapping, aiSensorMoving, aiSensorStill,
             aiSensorRange, aiSensorLos, aiSearchWander, aiTeamRelocation);
    TraceLog(LOG_INFO,
             "lod-smoke: frustum=%d tiers=%d silhouette=%d detailFallback=%d damaged=%d "
             "frameHollow=%d collapse=%d decay=%d highway=%d lampPool=%d eviction=%d",
             frustumCulling, lodTiers, lodSilhouette, lodDetailFallback,
             lodDamagedFallback, lodFrameHollow, lodCollapseFallback,
             lodDecayFallback, lodHighwayFallback, lightLodPool, lightEviction);
    TraceLog(LOG_INFO, "octagon-smoke: cornerFit=%d floorNoZFight=%d",
             octagonCornerFit, octagonFloorNoZFight);
    TraceLog(LOG_INFO,
             "floor-smoke: standLand=%d topWalk=%d topJumpSafe=%d walkOff=%d "
             "sideRam=%d dashBreak=%d jumpBreak=%d jumpJetPass=%d buildRoof=%d",
             floorStandLand, floorTopWalk, floorTopJumpSafe, floorWalkOffFalls,
             floorSideRam, floorDashBreak, floorJumpBreak, floorJumpJetPass,
             floorBuildRoofLand);
    TraceLog(LOG_INFO,
             "facade-smoke: wallRam=%d dashBreak=%d cladding=%d glassFrame=%d "
             "upperClear=%d navRefresh=%d building=%d",
             facadeWallRam, facadeDashBreak, facadeCladding, facadeGlassFrame,
             facadeUpperClear, facadeNavRefresh, facadeBuildingRam);
    TraceLog(LOG_INFO,
             "jump-smoke: arc=%d jumpjetThrust=%d fuelDelay=%d oneLegJump=%d "
             "oneLegNoJet=%d noLegsNoJump=%d",
             jumpArc, jumpjetThrust, jumpjetFuelDelay, oneLegJump, oneLegNoJet,
             noLegsNoJump);
    TraceLog(LOG_INFO, "crouch-smoke: speed=%d stance=%d groundJump=%d airNoCrouch=%d",
             crouchSpeed, crouchStance, groundJumpCrouch, airNoCrouch);
    TraceLog(LOG_INFO,
             "swagger-smoke: hipSwagger=%d hipNoSideStep=%d aimKillsSwagger=%d "
             "aimSideStep=%d idleAimSettles=%d idleSettles=%d crouchAimSideStep=%d "
             "aimSpeedPenalty=%d crouchAimNoStack=%d reticleHipSway=%d "
             "reticleAimSteady=%d",
             hipSwagger, hipNoSideStep, aimKillsSwagger, aimSideStep, idleAimSettles,
             idleSettles, crouchAimSideStep, aimSpeedPenalty, crouchAimNoStack,
             reticleHipSway, reticleAimSteady);
    // --- Expanded 2x-wide, +20%-tall underground basement + side repair bay -
    bool basementSpecOk = false;
    bool basementRampWalkDown = false;
    bool basementRampWalkUp = false;
    bool basementCeilingBonk = false;
    bool basementRayOk = false;
    {
        CityLayout city = makeCityLayout();
        Arena basementArena(city.arenaSize);
        basementArena.configureLayout(city);
        const BasementSpec& b = basementArena.basement();
        basementSpecOk = b.enabled &&
                         std::fabs(b.halfX * 2.0f - 320.0f) < 0.1f &&
                         std::fabs(b.halfZ * 2.0f - 120.0f) < 0.1f &&
                         std::fabs(b.floorY - (-14.4f)) < 0.1f &&
                         b.pillars.size() >= 18;

        // Walk player robot smoothly down the ramp from street (x=86, y=0)
        // to basement floor (x=42, y=-14.4) and back up to street (x=86, y=0).
        DamageSystem damage;
        PlayerRobot walker(damage, &basementArena, nullptr);
        walker.position = Vector3{86.0f, 0.0f, 0.0f};
        walker.yaw = -PI * 0.5f;  // facing -X (west, down the ramp)
        InputManager input;
        input.setMoveState(true, false, false, false);
        for (int f = 0; f < 460; ++f) {
            walker.update(1.0f / 60.0f, input, -PI * 0.5f,
                          Vector3{walker.position.x - 10.0f, walker.position.y, 0.0f});
            if (walker.position.x <= 42.0f) break;
        }
        basementRampWalkDown = walker.position.x <= 44.0f &&
                               std::fabs(walker.position.y - (-14.4f)) < 0.15f;

        // Jump + jumpjet inside basement (away from ramp) must bonk at ceilingY.
        walker.position = Vector3{0.0f, -14.4f, 0.0f};
        input.setMoveState(false, false, false, false);
        bool capped = true;
        for (int f = 0; f < 110; ++f) {
            // Frame 0: jump press; frame 4: release; frame 8+: hold jumpjet.
            input.setJumpState(f == 0 || f == 8, f == 0 || f >= 8);
            walker.update(1.0f / 60.0f, input, 0.0f, Vector3{0.0f, -6.0f, 10.0f});
            if (walker.position.y + walker.rig.build().topHeight > b.ceilingY + 0.1f) {
                capped = false;
            }
        }
        input.setJumpState(false, false);
        basementCeilingBonk = capped;

        // Walk back east up the ramp from x=42, y=-14.4 to street x=86, y=0.
        walker.position = Vector3{42.0f, -14.4f, 0.0f};
        walker.yaw = PI * 0.5f;
        input.setMoveState(true, false, false, false);
        for (int f = 0; f < 420; ++f) {
            walker.update(1.0f / 60.0f, input, PI * 0.5f,
                          Vector3{walker.position.x + 10.0f, walker.position.y, 0.0f});
            if (walker.position.x >= 86.0f) break;
        }
        basementRampWalkUp = walker.position.x >= 84.0f &&
                             std::fabs(walker.position.y) < 0.15f;

        // Raycast down into open ramp trench hits ramp (around y=-7.2 at x=65),
        // while raycast straight up inside basement hits ceilingY (-0.8).
        float tRamp = 0.0f;
        const bool hitRamp = basementArena.rayHitBasement(
            Ray{Vector3{65.0f, 5.0f, 0.0f}, Vector3{0.0f, -1.0f, 0.0f}}, 30.0f, tRamp);
        float tCeil = 0.0f;
        const bool hitCeil = basementArena.rayHitBasement(
            Ray{Vector3{0.0f, -10.0f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f}}, 30.0f, tCeil);
        basementRayOk = hitRamp && tRamp > 9.0f && tRamp < 16.0f &&
                        hitCeil && std::fabs((-10.0f + tCeil) - b.ceilingY) < 0.25f;
    }
    passed = passed && basementSpecOk && basementRampWalkDown &&
             basementRampWalkUp && basementCeilingBonk && basementRayOk;
    TraceLog(LOG_INFO,
             "basement-smoke: spec=%d walkDown=%d walkUp=%d ceilBonk=%d ray=%d",
             basementSpecOk, basementRampWalkDown, basementRampWalkUp,
             basementCeilingBonk, basementRayOk);

    // --- Large 4-laser Siege Titan class & 2 wandering Titans in match ------
    bool largeStatsOk = false;
    bool largeFourLasersOk = false;
    bool largeSpawnsOk = false;
    {
        const RobotBuild smallB = standardBuild();
        const RobotBuild largeB = largeBuild();
        largeStatsOk =
            largeB.robotClass == RobotClass::Large &&
            std::fabs(largeB.topHeight - smallB.topHeight * 2.0f) < 0.05f &&
            std::fabs(largeB.speed - smallB.speed * 0.5f) < 1e-3f &&
            std::fabs(largeB.torsoHealth - smallB.torsoHealth * 2.0f) < 1e-3f &&
            std::fabs(largeB.headHealth - smallB.headHealth * 2.0f) < 1e-3f &&
            std::fabs(largeB.armHealth - smallB.armHealth * 2.0f) < 1e-3f &&
            std::fabs(largeB.legHealth - smallB.legHealth * 2.0f) < 1e-3f &&
            std::fabs(largeB.shield - smallB.shield * 2.0f) < 1e-3f &&
            std::fabs(largeB.maxEnergy - smallB.maxEnergy * 2.0f) < 1e-3f &&
            largeB.shoulderLasers;

        DamageSystem damage;
        LaserSystem laser(damage, nullptr);
        AIRobot titan(damage, nullptr, RobotClass::Large);
        titan.teamId = kEnemyTeam;
        titan.position = Vector3{0.0f, 0.0f, 0.0f};
        titan.rig.position = titan.position;
        const float energyBefore = titan.energy;
        LaserShot quadShot{
            titan.rig.muzzleWorld(true),
            titan.rig.muzzleWorld(false),
            Vector3{0.0f, 8.0f, 40.0f},
            &titan,
            true,
            true,
            titan.rig.muzzleShoulderWorld(true),
            titan.rig.muzzleShoulderWorld(false),
            true,
            true,
        };
        laser.fire(quadShot);
        const float expectedSpend = kLaserCostPerBolt * 4.0f;
        largeFourLasersOk =
            laser.boltCount() == 4 &&
            std::fabs((energyBefore - titan.energy) - expectedSpend) < 1e-3f &&
            std::fabs(titan.maxEnergy - kLaserEnergyMax * 2.0f) < 1e-3f;

        Game duelGame(MatchConfig::duel());
        int duelLarge = 0;
        for (const auto& bot : duelGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Large) ++duelLarge;
        }
        largeSpawnsOk = duelLarge == 2;
    }
    passed = passed && largeStatsOk && largeFourLasersOk && largeSpawnsOk;
    TraceLog(LOG_INFO, "large-titan-smoke: stats=%d fourLasers=%d spawns=%d",
             largeStatsOk, largeFourLasersOk, largeSpawnsOk);

    // --- RPG inventory, torso explosion vs head topple, and [E] salvage -----
    bool invStackAndCapOk = false;
    bool torsoExplodeSalvageOk = false;
    bool headToppleSalvageOk = false;
    {
        // 1. Inventory rules: 10 slots, 10.0 ton max weight, scrap stacks up to
        //    1.0 ton per slot (0.5 + 0.5 = 1 slot; +0.2 = 2 slots; cap at 10t).
        Inventory inv;
        const float a1 = inv.addItem(ItemId::ScrapMetal, 0.5f);
        const float a2 = inv.addItem(ItemId::ScrapMetal, 0.5f);
        const bool oneTonOneSlot =
            std::fabs(a1 - 0.5f) < 1e-4f && std::fabs(a2 - 0.5f) < 1e-4f &&
            inv.usedSlotCount() == 1 &&
            std::fabs(inv.totalWeightTons() - 1.0f) < 1e-4f;
        const float a3 = inv.addItem(ItemId::ScrapMetal, 0.2f);
        const bool spillToSecond =
            std::fabs(a3 - 0.2f) < 1e-4f && inv.usedSlotCount() == 2 &&
            std::fabs(inv.totalWeightTons() - 1.2f) < 1e-4f;
        const float rest = inv.addItem(ItemId::ScrapMetal, 20.0f);
        const float over = inv.addItem(ItemId::ScrapMetal, 0.5f);
        const bool cappedAtTenTons =
            std::fabs(rest - 8.8f) < 1e-3f && std::fabs(over) < 1e-4f &&
            inv.usedSlotCount() == Inventory::kSlotCount &&
            std::fabs(inv.totalWeightTons() - Inventory::kMaxWeightTons) < 1e-3f;
        invStackAndCapOk = oneTonOneSlot && spillToSecond && cappedAtTenTons;

        // 2. Torso explosion: spawns fallen legs + 2 flung arms; arms fling away;
        //    examining 1 arm or leg collects 0.2t from the entire robot once.
        Game rpgGame(MatchConfig::duel());
        rpgGame.smokeMode = true;
        rpgGame.input.setInventoryToggleState(true);
        rpgGame.frame(kSmokeDelta);
        const bool toggledOpen = rpgGame.inventory.isOpen();
        rpgGame.input.setInventoryToggleState(false);

        AIRobot* torsoBot = rpgGame.aiRobots[0].get();
        const Vector3 torsoStart = torsoBot->position;
        rpgGame.damageSystem.applyDamage(*torsoBot, 1.0e6f, torsoStart, RobotPart::Torso);
        for (int f = 0; f < 90; ++f) rpgGame.frame(kSmokeDelta);

        bool hasLegs = false;
        bool armFlung = false;
        size_t armCount = 0;
        for (const SalvageSystem::SalvagePiece& p : rpgGame.salvageSystem.pieces()) {
            if (p.kind == SalvageSystem::PieceKind::Legs &&
                std::fabs(p.fallPitch) > 1.2f) {
                hasLegs = true;
            }
            if (p.kind == SalvageSystem::PieceKind::ArmLeft ||
                p.kind == SalvageSystem::PieceKind::ArmRight) {
                ++armCount;
                if (distanceXz(p.position, torsoStart) > 3.0f) armFlung = true;
            }
        }
        // Walk player next to the fallen legs and press [E].
        rpgGame.player.position = Vector3{torsoStart.x, 0.0f, torsoStart.z - 2.0f};
        rpgGame.player.rig.position = rpgGame.player.position;
        rpgGame.input.setInteractState(true);
        rpgGame.frame(kSmokeDelta);
        rpgGame.input.setInteractState(false);
        const float afterTorsoCollect = rpgGame.inventory.totalWeightTons();
        // Examining again (or another limb of the same robot) must yield 0.
        rpgGame.input.setInteractState(true);
        rpgGame.frame(kSmokeDelta);
        rpgGame.input.setInteractState(false);
        const float afterSecondPress = rpgGame.inventory.totalWeightTons();
        torsoExplodeSalvageOk =
            toggledOpen && torsoBot->deathCause() == RobotDeathCause::TorsoExploded &&
            !torsoBot->rig.visible && hasLegs && armCount == 2 && armFlung &&
            std::fabs(afterTorsoCollect - Inventory::kTorsoExplosionScrapTons) < 1e-4f &&
            std::fabs(afterSecondPress - afterTorsoCollect) < 1e-4f;

        // 3. Head destroyed: intact headless body falls to ground; examining
        //    collects 0.5t of scrap metal from the entire robot.
        AIRobot* headBot = rpgGame.aiRobots[1].get();
        const Vector3 headStart = headBot->position;
        rpgGame.damageSystem.applyDamage(*headBot, 1.0e6f, headStart, RobotPart::Head);
        for (int f = 0; f < 90; ++f) rpgGame.frame(kSmokeDelta);

        bool hasFallenBody = false;
        for (const SalvageSystem::SalvagePiece& p : rpgGame.salvageSystem.pieces()) {
            if (p.kind == SalvageSystem::PieceKind::FallenBody &&
                std::fabs(p.fallPitch) > 1.2f) {
                hasFallenBody = true;
            }
        }
        rpgGame.player.position = Vector3{headStart.x, 0.0f, headStart.z - 8.5f};
        rpgGame.player.rig.position = rpgGame.player.position;
        rpgGame.player.yaw = 0.0f;
        rpgGame.cameraController.firstPerson = true;
        rpgGame.cameraController.yaw = 0.0f;
        rpgGame.cameraController.pitch = -0.22f;
        rpgGame.inventory.addItem(ItemId::ScrapMetal, 1.0f);  // show 1 full stack + partial stack
        rpgGame.frame(kSmokeDelta);
        rpgGame.draw();
        rpgGame.draw();
        TakeScreenshot("smoke-rpg-inventory.png");
        rpgGame.inventory.clear();
        rpgGame.inventory.addItem(ItemId::ScrapMetal, Inventory::kTorsoExplosionScrapTons);

        rpgGame.player.position = Vector3{headStart.x, 0.0f, headStart.z - 2.0f};
        rpgGame.player.rig.position = rpgGame.player.position;
        rpgGame.input.setInteractState(true);
        rpgGame.frame(kSmokeDelta);
        rpgGame.input.setInteractState(false);
        const float afterHeadCollect = rpgGame.inventory.totalWeightTons();
        headToppleSalvageOk =
            headBot->deathCause() == RobotDeathCause::HeadDestroyed &&
            !headBot->rig.visible && hasFallenBody &&
            std::fabs(afterHeadCollect -
                      (Inventory::kTorsoExplosionScrapTons +
                       Inventory::kHeadKillScrapTons)) < 1e-4f &&
            rpgGame.inventory.usedSlotCount() == 1;  // 0.2 + 0.5 = 0.7t stacks in 1 slot!
    }
    passed = passed && invStackAndCapOk && torsoExplodeSalvageOk && headToppleSalvageOk;
    TraceLog(LOG_INFO,
             "rpg-inventory-smoke: stackCap=%d torsoExplode=%d headTopple=%d",
             invStackAndCapOk, torsoExplodeSalvageOk, headToppleSalvageOk);

    // --- 10-slot Save / Load system + ESC Pause Menu + Startup Load Menu ----
    bool saveSlotsOk = false;
    bool saveLoadRoundTripOk = false;
    {
        const std::string testSaveDir = "build/test_saves";
        std::error_code ec;
        std::filesystem::remove_all(testSaveDir, ec);

        Game srcGame(MatchConfig::duel());
        srcGame.smokeMode = true;
        srcGame.player.position = Vector3{18.5f, 0.0f, -24.0f};
        srcGame.player.rig.position = srcGame.player.position;
        srcGame.player.health = 74.0f;
        srcGame.player.shield = 42.0f;
        srcGame.player.parts[static_cast<int>(RobotPart::Torso)].health = 74.0f;

        // Destroy enemy 0 via torso explosion and salvage 0.2t, destroy enemy 1
        // via head shot leaving its 0.5t fallen body ready to salvage after load.
        AIRobot* bot0 = srcGame.aiRobots[0].get();
        AIRobot* bot1 = srcGame.aiRobots[1].get();
        srcGame.damageSystem.applyDamage(*bot0, 1.0e6f, bot0->position, RobotPart::Torso);
        srcGame.damageSystem.applyDamage(*bot1, 1.0e6f, bot1->position, RobotPart::Head);
        for (int f = 0; f < 60; ++f) srcGame.frame(kSmokeDelta);
        srcGame.inventory.addItem(ItemId::ScrapMetal, 1.2f);
        // Destroy one building piece to verify world destruction persists.
        int destroyedB = -1, destroyedP = -1;
        for (size_t bi = 0; bi < srcGame.buildings.size() && destroyedB < 0; ++bi) {
            for (size_t pi = 0; pi < srcGame.buildings[bi].pieces.size(); ++pi) {
                if (srcGame.buildings[bi].pieces[pi] &&
                    srcGame.buildings[bi].pieces[pi]->type == PieceType::WallPanel) {
                    srcGame.damageSystem.applyDamage(
                        *srcGame.buildings[bi].pieces[pi], 1.0e6f,
                        srcGame.buildings[bi].pieces[pi]->center);
                    destroyedB = static_cast<int>(bi);
                    destroyedP = static_cast<int>(pi);
                    break;
                }
            }
        }

        const GameSaveData snap = srcGame.captureSaveData();
        const bool saved2 = SaveSystem::saveToSlot(2, snap, testSaveDir);
        const bool saved6 = SaveSystem::saveToSlot(6, snap, testSaveDir);
        const auto summaries = SaveSystem::listAllSlots(testSaveDir);
        int occupiedCount = 0;
        for (const SaveSlotSummary& s : summaries) {
            if (s.occupied) ++occupiedCount;
        }
        saveSlotsOk = saved2 && saved6 && summaries.size() == SaveSystem::kSlotCount &&
                      occupiedCount == 2 && summaries[2].occupied && summaries[6].occupied &&
                      !summaries[0].occupied &&
                      std::fabs(summaries[2].cargoTons - 1.2f) < 0.05f &&
                      summaries[2].aliveEnemies == 2;

        // Visual verification screenshots of Pause Menu, 10-slot Save Menu,
        // 10-slot Load Menu, and Startup Main Menu with Load Game button.
        {
            PauseMenu ui;
            ui.openPauseMenu();
            srcGame.draw(&ui);
            srcGame.draw(&ui);
            TakeScreenshot("smoke-menu-pause.png");

            ui.openLoadOnly(testSaveDir);
            srcGame.draw(&ui);
            srcGame.draw(&ui);
            TakeScreenshot("smoke-menu-load.png");

            MainMenu startMenu;
            BeginDrawing(); ClearBackground(kSkyColor); startMenu.draw(); EndDrawing();
            BeginDrawing(); ClearBackground(kSkyColor); startMenu.draw(); EndDrawing();
            TakeScreenshot("smoke-menu-main.png");
        }

        // Load slot 2 into a brand-new Game and verify every saved field.
        GameSaveData loaded;
        const bool loadedOk = SaveSystem::loadFromSlot(2, loaded, testSaveDir);
        Game dstGame(loaded.config);
        dstGame.smokeMode = true;
        dstGame.applySaveData(loaded);

        const bool playerRestored =
            Vector3Distance(dstGame.player.position, snap.playerPosition) < 0.05f &&
            std::fabs(dstGame.player.health - snap.playerHealth) < 0.1f &&
            std::fabs(dstGame.player.shield - snap.playerShield) < 0.1f &&
            std::fabs(dstGame.inventory.totalWeightTons() - 1.2f) < 1e-3f &&
            dstGame.inventory.usedSlotCount() == 2;
        const bool aiRestored =
            !dstGame.damageSystem.isAlive(*dstGame.aiRobots[0]) &&
            !dstGame.damageSystem.isAlive(*dstGame.aiRobots[1]) &&
            dstGame.aiRobots[0]->deathCause() == RobotDeathCause::TorsoExploded &&
            dstGame.aiRobots[1]->deathCause() == RobotDeathCause::HeadDestroyed &&
            dstGame.salvageSystem.wrecks().size() == srcGame.salvageSystem.wrecks().size() &&
            dstGame.salvageSystem.pieces().size() == srcGame.salvageSystem.pieces().size();
        const bool buildingRestored =
            destroyedB >= 0 &&
            dstGame.buildings[static_cast<size_t>(destroyedB)]
                    .pieces[static_cast<size_t>(destroyedP)]->health <= 0.0f;
        saveLoadRoundTripOk = loadedOk && playerRestored && aiRestored && buildingRestored;

        std::filesystem::remove_all(testSaveDir, ec);
    }
    passed = passed && saveSlotsOk && saveLoadRoundTripOk;
    TraceLog(LOG_INFO, "save-load-smoke: slots=%d roundTrip=%d",
             saveSlotsOk, saveLoadRoundTripOk);

    // --- Handheld weapons (pistols 200u/5dmg, rifles 350u/8dmg), 125u player
    //     detection, and immediate counter-attack when fired upon -------------
    bool weaponRangesDamageOk = false;
    bool rifleStanceOk = false;
    bool aiDetect125Ok = false;
    bool aiCounterAttackOk = false;
    {
        // 1. Pistol (200u, 5 dmg) vs Rifle (350u, 8 dmg) stats & range clipping.
        const RobotBuild smallB = standardBuild();
        const RobotBuild medB = heavyBuild();
        const RobotBuild largeB = largeBuild();
        DamageSystem wDamage;
        LaserSystem wLaser(wDamage, nullptr);
        BuildingPiece target190, target320, target380;
        target190.type = target320.type = target380.type = PieceType::WallPanel;
        target190.half = target320.half = target380.half = Vector3{2.0f, 2.0f, 0.5f};
        target190.health = target190.maxHealth = 100.0f;
        target320.health = target320.maxHealth = 100.0f;
        target380.health = target380.maxHealth = 100.0f;
        target190.center = Vector3{0.0f, 2.0f, 190.0f};
        target320.center = Vector3{10.0f, 2.0f, 320.0f};
        target380.center = Vector3{20.0f, 2.0f, 380.0f};
        wDamage.registerEntity(target190);
        wDamage.registerEntity(target320);
        wDamage.registerEntity(target380);

        const float pDmg190 = wLaser.fire(LaserShot{
            Vector3{0.0f, 2.0f, 0.0f}, Vector3{}, Vector3{0.0f, 2.0f, 250.0f},
            nullptr, true, false, Vector3{}, Vector3{}, false, false,
            smallB.weaponRange, smallB.weaponDamage});
        const float pDmg320 = wLaser.fire(LaserShot{
            Vector3{10.0f, 2.0f, 0.0f}, Vector3{}, Vector3{10.0f, 2.0f, 360.0f},
            nullptr, true, false, Vector3{}, Vector3{}, false, false,
            smallB.weaponRange, smallB.weaponDamage});
        const float rDmg320 = wLaser.fire(LaserShot{
            Vector3{10.0f, 2.0f, 0.0f}, Vector3{}, Vector3{10.0f, 2.0f, 360.0f},
            nullptr, true, false, Vector3{}, Vector3{}, false, false,
            medB.weaponRange, medB.weaponDamage});
        const float rDmg380 = wLaser.fire(LaserShot{
            Vector3{20.0f, 2.0f, 0.0f}, Vector3{}, Vector3{20.0f, 2.0f, 400.0f},
            nullptr, true, false, Vector3{}, Vector3{}, false, false,
            medB.weaponRange, medB.weaponDamage});
        weaponRangesDamageOk =
            smallB.weaponLoadout == WeaponLoadout::DualPistols &&
            medB.weaponLoadout == WeaponLoadout::TwoHandedRifle &&
            largeB.weaponLoadout == WeaponLoadout::DualRifles &&
            std::fabs(pDmg190 - 5.0f) < 1e-3f &&
            std::fabs(pDmg320) < 1e-3f &&
            std::fabs(rDmg320 - 8.0f) < 1e-3f &&
            std::fabs(rDmg380) < 1e-3f;

        // 2. Medium robot two-handed rifle stance: hip height when walking/idle,
        //    raised to shoulder height when aiming (armRaise = 1).
        RobotRig medRig(medB);
        medRig.aimArms(0.0f, 0.0f);
        const float hipMuzzleY = medRig.muzzleWorld(false).y;
        medRig.aimArms(0.0f, 1.0f);
        const float shoulderMuzzleY = medRig.muzzleWorld(false).y;
        rifleStanceOk = shoulderMuzzleY > hipMuzzleY + 0.8f;

        // 3. AI detects human player at 115u (<= 125u), ignores at 150u.
        Arena openArena(600.0f);
        TacticalMap openMap;
        std::vector<Building> noBuildings;
        openMap.configure(&openArena, &noBuildings);
        AiTactics detTactics;
        detTactics.setMap(&openMap);
        AiSelfSnapshot detSelf{};
        detSelf.position = Vector3{0.0f, 0.0f, 0.0f};
        detSelf.health = detSelf.maxHealth = 100.0f;
        detSelf.shield = detSelf.maxShield = 100.0f;
        detSelf.teamId = kEnemyTeam;
        detSelf.weaponRange = 200.0f;
        AiTargetSnapshot humanTarget{};
        int dummyPlayer = 1;
        humanTarget.entity = reinterpret_cast<const Damageable*>(&dummyPlayer);
        humanTarget.teamId = kPlayerTeam;
        humanTarget.isPlayer = true;
        humanTarget.health = humanTarget.maxHealth = 100.0f;
        humanTarget.position = Vector3{0.0f, 0.0f, 115.0f};
        const AiIntent at115 =
            detTactics.update(kSmokeDelta, detSelf, std::vector<AiTargetSnapshot>{humanTarget});
        AiTactics farTactics;
        farTactics.setMap(&openMap);
        humanTarget.position = Vector3{0.0f, 0.0f, 150.0f};
        const AiIntent at150 =
            farTactics.update(kSmokeDelta, detSelf, std::vector<AiTargetSnapshot>{humanTarget});
        aiDetect125Ok = at115.state != AiState::Search && at150.state == AiState::Search;

        // 4. Fired upon from 160u (past normal 125u range): immediately attacks!
        farTactics.noteAttackedBy(humanTarget.entity, humanTarget.position);
        const AiIntent provokedIntent =
            farTactics.update(kSmokeDelta, detSelf, std::vector<AiTargetSnapshot>{humanTarget});
        aiCounterAttackOk = provokedIntent.state != AiState::Search && provokedIntent.fire;

        // 5. Visual showcase of Small (dual pistols), Medium (2-handed hip &
        //    shoulder rifle), and Large (dual rifles + dorsal cannons).
        Game showGame(MatchConfig::duel());
        showGame.smokeMode = true;
        showGame.player.position = Vector3{-38.0f, 0.0f, -12.0f};
        showGame.player.rig.position = showGame.player.position;
        showGame.player.yaw = 0.0f;
        showGame.cameraController.firstPerson = true;
        showGame.cameraController.yaw = 0.0f;
        showGame.cameraController.pitch = 0.06f;
        showGame.cameraController.syncTransformAndAim();
        showGame.updateHeadlights();
        showGame.streetLights.update(0.5f, showGame.camera.position);
        showGame.lighting.update(kSmokeDelta);
        // Line up Medium (hip rifle), Small (dual pistols), and Large (dual rifles) ahead!
        showGame.aiRobots[0]->position = Vector3{-44.0f, 0.0f, 10.0f};
        showGame.aiRobots[0]->yaw = PI;
        showGame.aiRobots[0]->rig.position = showGame.aiRobots[0]->position;
        showGame.aiRobots[0]->rig.yaw = PI;
        showGame.aiRobots[0]->rig.pelvisYaw = PI;
        showGame.aiRobots[0]->rig.aimArms(0.0f, 0.0f);  // hip rifle stance

        showGame.aiRobots[1]->position = Vector3{-38.0f, 0.0f, 8.0f};
        showGame.aiRobots[1]->yaw = PI;
        showGame.aiRobots[1]->rig.position = showGame.aiRobots[1]->position;
        showGame.aiRobots[1]->rig.yaw = PI;
        showGame.aiRobots[1]->rig.pelvisYaw = PI;
        showGame.aiRobots[1]->rig.aimArms(0.0f, 1.0f);  // dual pistols aimed

        showGame.aiRobots[2]->position = Vector3{-29.0f, 0.0f, 15.0f};
        showGame.aiRobots[2]->yaw = PI;
        showGame.aiRobots[2]->rig.position = showGame.aiRobots[2]->position;
        showGame.aiRobots[2]->rig.yaw = PI;
        showGame.aiRobots[2]->rig.pelvisYaw = PI;
        showGame.aiRobots[2]->rig.aimArms(0.0f, 0.85f);  // dual rifles + dorsal cannons

        showGame.draw();
        showGame.draw();
        TakeScreenshot("smoke-weapons-hip.png");

        // Now raise Medium robot's two-handed rifle to shoulder-aim stance!
        showGame.aiRobots[0]->rig.aimArms(0.0f, 1.0f);
        showGame.draw();
        showGame.draw();
        TakeScreenshot("smoke-weapons-aim.png");
    }
    passed = passed && weaponRangesDamageOk && rifleStanceOk &&
             aiDetect125Ok && aiCounterAttackOk;
    TraceLog(LOG_INFO,
             "weapons-ai-smoke: rangeDmg=%d rifleStance=%d detect125=%d counterAttack=%d",
             weaponRangesDamageOk, rifleStanceOk, aiDetect125Ok, aiCounterAttackOk);

    // --- Walk-through Robot Repair Bays (North, South, Basement Side) -------
    //     Initially half-destroyed (10t scrap to restore), variable damage
    //     costs (5t destroyed limb, 1t @ 50%, 0.5t @ 25%), 0-100% slider,
    //     5-second repair cycle, opposite-side walk-out, and SaveSystem sync.
    bool repairPlacementOk = false;
    bool repairFacilityFlowOk = false;
    bool repairCostFormulaOk = false;
    bool repairCycleAndExitOk = false;
    bool repairSaveRoundTripOk = false;
    {
        Game bayGame(MatchConfig::survival());
        bayGame.smokeMode = true;

        // 1. Verify 3 bays (North, South, Basement side), all initially damaged.
        const auto& bays = bayGame.repairBays.bays();
        bool hasNorth = false, hasSouth = false, hasBasement = false, allDamaged = true;
        int northIdx = -1;
        for (size_t i = 0; i < bays.size(); ++i) {
            if (!bays[i].damaged) allDamaged = false;
            if (bays[i].position.y < -10.0f) {
                hasBasement = true;
            } else if (bays[i].position.z > 60.0f) {
                hasNorth = true;
                northIdx = static_cast<int>(i);
            } else if (bays[i].position.z < -60.0f) {
                hasSouth = true;
            }
        }
        repairPlacementOk = bays.size() == 3 && hasNorth && hasSouth &&
                            hasBasement && allDamaged && northIdx >= 0;

        const RepairBaySystem::Bay& northBay = bays[static_cast<size_t>(northIdx)];
        const Vector3 fwd = RepairBaySystem::bayForward(northBay.yaw);

        // Capture visual screenshot of the half-destroyed bay + Damaged popup!
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -11.5f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.player.yaw = std::atan2(fwd.x, fwd.z);
        bayGame.cameraController.firstPerson = true;
        bayGame.cameraController.yaw = bayGame.player.yaw;
        bayGame.cameraController.pitch = -0.04f;
        bayGame.cameraController.syncTransformAndAim();
        bayGame.updateHeadlights();
        bayGame.streetLights.update(0.5f, bayGame.camera.position);
        bayGame.lighting.update(kSmokeDelta);
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-bay-damaged-3d.png");

        // Approach damaged bay from -forward side and press [E].
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -4.6f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.frame(kSmokeDelta);
        bayGame.inventory.addItem(ItemId::ScrapMetal, 6.0f);  // insufficient (< 10t)
        const bool openedDamaged = bayGame.repairBays.tryInteract(bayGame.player, bayGame.inventory);
        const bool isDamagedModal =
            bayGame.repairBays.uiMode() == RepairBaySystem::UiMode::DamagedModal;
        const bool rejectUnder10t =
            !bayGame.repairBays.repairDamagedBay(northIdx, bayGame.inventory, &bayGame.lighting);

        // Screenshot the Damaged Facility popup with Repair + [Icon] 10.0t & Exit!
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-damaged.png");

        // Top up to 10.0 tons and repair the facility!
        bayGame.inventory.addItem(ItemId::ScrapMetal, 4.0f);
        const bool restoredOk =
            bayGame.repairBays.repairDamagedBay(northIdx, bayGame.inventory, &bayGame.lighting);
        repairFacilityFlowOk =
            openedDamaged && isDamagedModal && rejectUnder10t && restoredOk &&
            !bayGame.repairBays.bays()[static_cast<size_t>(northIdx)].damaged &&
            bayGame.inventory.totalWeightTons() < 1e-3f;

        // Capture visual screenshot of the operational repaired bay from outside!
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -11.5f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.cameraController.syncTransformAndAim();
        bayGame.updateHud();
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-bay-3d.png");

        // 3. Verify exact variable scrap metal repair cost formula:
        //    - Destroyed Left Arm  = 5.0t
        //    - 50% damaged Right Arm = 1.0t
        //    - 25% damaged Left Leg  = 0.5t
        //    Total full cost         = 6.5t
        bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].health = 0.0f;
        bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].destroyed = true;
        bayGame.player.rig.armDestroyed[0] = true;
        auto& armR = bayGame.player.parts[static_cast<int>(RobotPart::ArmR)];
        armR.health = armR.max * 0.50f;
        auto& legL = bayGame.player.parts[static_cast<int>(RobotPart::LegL)];
        legL.health = legL.max * 0.75f;
        bayGame.player.shield = 20.0f;

        const RepairBaySystem::RepairBreakdown br =
            RepairBaySystem::evaluateRepair(bayGame.player);
        repairCostFormulaOk =
            std::fabs(br.partFullCostTons[static_cast<int>(RobotPart::ArmL)] - 5.0f) < 1e-3f &&
            std::fabs(br.partFullCostTons[static_cast<int>(RobotPart::ArmR)] - 1.0f) < 1e-3f &&
            std::fabs(br.partFullCostTons[static_cast<int>(RobotPart::LegL)] - 0.5f) < 1e-3f &&
            std::fabs(br.fullCostTons - 6.5f) < 1e-3f;

        // 4. Approach from -forward side, walk inside bay, open Repair Slider popup,
        //    screenshot it with Inventory panel icon visible, then run 5s cycle at 100%!
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -5.2f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.frame(kSmokeDelta);  // registers approach from -forward side!

        bayGame.player.position = northBay.position;
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.inventory.addItem(ItemId::ScrapMetal, 7.5f);  // 6.5t needed -> 1.0t left
        bayGame.inventory.setOpen(true);
        const bool openedRepair = bayGame.repairBays.tryInteract(bayGame.player, bayGame.inventory);
        const bool isRepairModal =
            bayGame.repairBays.uiMode() == RepairBaySystem::UiMode::RepairModal;

        // Capture screenshot of the 0-100% Repair Slider overlay + Inventory with Scrap Icon!
        bayGame.repairBays.setSliderFraction(0.50f);
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-slider.png");
        bayGame.inventory.setOpen(false);

        // Start 100% repair cycle (5.0 seconds = 300 frames at 60Hz) + opposite-side walk-out!
        const bool started = bayGame.repairBays.startRobotRepair(
            northIdx, 1.0f, bayGame.player, bayGame.inventory);
        const float scrapAfterSpend = bayGame.inventory.totalWeightTons();
        bool stillRepairingAtMid = false;
        for (int f = 0; f < 305; ++f) {
            bayGame.frame(kSmokeDelta);
            if (f == 150) {
                stillRepairingAtMid =
                    bayGame.repairBays.cycleState() == RepairBaySystem::CycleState::Repairing;
            }
        }
        const bool enteredWalkOut =
            bayGame.repairBays.cycleState() == RepairBaySystem::CycleState::WalkingOut;
        for (int f = 0; f < 160; ++f) {
            bayGame.frame(kSmokeDelta);
            if (!bayGame.repairBays.isBusy()) break;
        }
        const Vector3 exitDelta = Vector3Subtract(bayGame.player.position, northBay.position);
        const float exitAlongFwd = Vector3DotProduct(exitDelta, fwd);
        const bool allRepaired =
            !bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].destroyed &&
            !bayGame.player.rig.armDestroyed[0] &&
            std::fabs(bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].health -
                      bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].max) < 1e-2f &&
            std::fabs(armR.health - armR.max) < 1e-2f &&
            std::fabs(legL.health - legL.max) < 1e-2f &&
            std::fabs(bayGame.player.shield - bayGame.player.maxShield) < 1e-2f;
        repairCycleAndExitOk =
            openedRepair && isRepairModal && started &&
            std::fabs(scrapAfterSpend - 1.0f) < 1e-2f &&
            stillRepairingAtMid && enteredWalkOut && !bayGame.repairBays.isBusy() &&
            allRepaired && exitAlongFwd > RepairBaySystem::kHalfLength + 2.0f;

        // 5. Save/Load persistence: North bay stays operational while South & Basement stay damaged.
        const std::string baySaveDir = "build/test_bay_saves";
        std::error_code ec;
        std::filesystem::remove_all(baySaveDir, ec);
        const GameSaveData baySnap = bayGame.captureSaveData();
        GameSaveData bayLoaded;
        const bool savedBay = SaveSystem::saveToSlot(0, baySnap, baySaveDir);
        const bool loadedBay = SaveSystem::loadFromSlot(0, bayLoaded, baySaveDir);
        Game reloadedGame(bayLoaded.config);
        reloadedGame.smokeMode = true;
        reloadedGame.applySaveData(bayLoaded);
        const auto& rb = reloadedGame.repairBays.bays();
        repairSaveRoundTripOk =
            savedBay && loadedBay && rb.size() == 3 &&
            !rb[static_cast<size_t>(northIdx)].damaged &&
            rb[(static_cast<size_t>(northIdx) + 1) % 3].damaged &&
            rb[(static_cast<size_t>(northIdx) + 2) % 3].damaged;
        std::filesystem::remove_all(baySaveDir, ec);
    }
    passed = passed && repairPlacementOk && repairFacilityFlowOk &&
             repairCostFormulaOk && repairCycleAndExitOk && repairSaveRoundTripOk;
    TraceLog(LOG_INFO,
             "repair-bay-smoke: placement=%d facility=%d costFormula=%d cycleExit=%d save=%d",
             repairPlacementOk, repairFacilityFlowOk, repairCostFormulaOk,
             repairCycleAndExitOk, repairSaveRoundTripOk);

    // --- Full-World 2D Map overlay ([M]) with 200u fog-of-war exploration ---
    bool mapToggleOk = false;
    bool mapRadius200Ok = false;
    bool mapTrailAndSaveOk = false;
    {
        Game mapGame(MatchConfig::survival());
        mapGame.smokeMode = true;

        // 1. Toggle open/close with [M] key.
        const bool initiallyClosed = !mapGame.worldMap.isOpen();
        mapGame.input.setWorldMapToggleState(true);
        mapGame.frame(kSmokeDelta);
        const bool openedOnM = mapGame.worldMap.isOpen();
        mapGame.frame(kSmokeDelta);
        const bool closedOnSecondM = !mapGame.worldMap.isOpen();
        mapGame.input.setWorldMapToggleState(false);
        mapToggleOk = initiallyClosed && openedOnM && closedOnSecondM;

        // 2. Verify exact 200-unit reveal radius around initial spawn.
        const Vector3 sp = mapGame.player.position;
        const bool inside185 = mapGame.worldMap.isExplored(sp.x + 185.0f, sp.z);
        const bool insideDiag = mapGame.worldMap.isExplored(sp.x - 130.0f, sp.z + 130.0f);
        const bool outside220 = !mapGame.worldMap.isExplored(sp.x + 220.0f, sp.z);
        const bool farCornerHidden = !mapGame.worldMap.isExplored(520.0f, 520.0f);
        mapRadius200Ok = inside185 && insideDiag && outside220 && farCornerHidden;

        // 3. Travel north/west across the city to reveal a corridor + repair bays,
        //    restore the North bay so both operational and damaged bays appear on
        //    the screenshot, and verify SaveSystem preserves explored map state!
        mapGame.inventory.addItem(ItemId::ScrapMetal, 10.0f);
        mapGame.repairBays.repairDamagedBay(0, mapGame.inventory, &mapGame.lighting);

        const Vector3 waypoints[5] = {
            {0.0f, 0.0f, -80.0f},
            {20.0f, 0.0f, 20.0f},
            {26.0f, 0.0f, 118.0f},
            {-80.0f, 0.0f, 140.0f},
            {-180.0f, 0.0f, 220.0f},
        };
        for (const Vector3& wp : waypoints) {
            mapGame.player.position = wp;
            mapGame.player.rig.position = wp;
            mapGame.worldMap.revealAround(wp);
        }
        mapGame.player.yaw = -0.55f;
        mapGame.worldMap.setOpen(true);
        mapGame.draw();
        mapGame.draw();
        TakeScreenshot("smoke-world-map.png");

        const bool northExplored = mapGame.worldMap.isExplored(26.0f, 118.0f);
        const bool trailEndExplored = mapGame.worldMap.isExplored(-180.0f, 220.0f);
        const bool originStillExplored = mapGame.worldMap.isExplored(sp.x, sp.z);
        const bool unvisitedStillHidden = !mapGame.worldMap.isExplored(460.0f, -460.0f);

        // Save/Load round-trip for explored map fog-of-war.
        const std::string mapSaveDir = "build/test_map_saves";
        std::error_code ec;
        std::filesystem::remove_all(mapSaveDir, ec);
        const GameSaveData snap = mapGame.captureSaveData();
        GameSaveData loaded;
        const bool savedMap = SaveSystem::saveToSlot(1, snap, mapSaveDir);
        const bool loadedMap = SaveSystem::loadFromSlot(1, loaded, mapSaveDir);
        Game loadedMapGame(loaded.config);
        loadedMapGame.smokeMode = true;
        loadedMapGame.applySaveData(loaded);
        const bool loadedFogMatch =
            loadedMapGame.worldMap.isExplored(-180.0f, 220.0f) &&
            loadedMapGame.worldMap.isExplored(sp.x, sp.z) &&
            !loadedMapGame.worldMap.isExplored(460.0f, -460.0f);
        std::filesystem::remove_all(mapSaveDir, ec);

        mapTrailAndSaveOk = northExplored && trailEndExplored && originStillExplored &&
                            unvisitedStillHidden && savedMap && loadedMap && loadedFogMatch;
    }
    passed = passed && mapToggleOk && mapRadius200Ok && mapTrailAndSaveOk;
    TraceLog(LOG_INFO, "world-map-smoke: toggle=%d radius200=%d trailSave=%d",
             mapToggleOk, mapRadius200Ok, mapTrailAndSaveOk);

    // --- 4-direction (360 deg) player headlight ground illumination test ----
    bool headlightAllDirsOk = true;
    {
        Game hlGame(MatchConfig::duel());
        hlGame.smokeMode = true;
        // Clear open street/sand spot away from buildings: (0, 0, -140).
        const Vector3 testPos{0.0f, 0.0f, -140.0f};
        const float yaws[4] = {0.0f, -PI * 0.5f, PI, PI * 0.5f};
        const char* names[4] = {"N", "E", "S", "W"};
        const char* files[4] = {
            "smoke-hl-N.png", "smoke-hl-E.png", "smoke-hl-S.png", "smoke-hl-W.png"};
        for (int i = 0; i < 4; ++i) {
            hlGame.player.position = testPos;
            hlGame.player.rig.position = testPos;
            hlGame.player.yaw = yaws[i];
            hlGame.player.rig.yaw = yaws[i];
            hlGame.player.rig.pelvisYaw = yaws[i];
            hlGame.cameraController.firstPerson = true;
            hlGame.cameraController.yaw = yaws[i];
            hlGame.cameraController.pitch = -0.18f;
            hlGame.cameraController.syncTransformAndAim();
            hlGame.updateHeadlights();
            hlGame.lighting.update(kSmokeDelta);
            hlGame.draw();
            hlGame.draw();
            TakeScreenshot(files[i]);
            Image img = LoadImageFromScreen();
            // Average brightness in lower-center ground patch (y: 55%..85%, x: 35%..65%).
            double sum = 0.0;
            int cnt = 0;
            for (int y = img.height * 55 / 100; y < img.height * 85 / 100; y += 2) {
                for (int x = img.width * 35 / 100; x < img.width * 65 / 100; x += 2) {
                    const Color c = GetImageColor(img, x, y);
                    sum += (c.r + c.g + c.b) / 3.0;
                    ++cnt;
                }
            }
            UnloadImage(img);
            const double luma = cnt > 0 ? sum / cnt : 0.0;
            if (luma < 25.0) headlightAllDirsOk = false;
            TraceLog(LOG_INFO,
                     "headlight-dir[%s]: yaw=%.2f aimDir=(%.2f,%.2f,%.2f) groundLuma=%.1f upLights=%d",
                     names[i], yaws[i],
                     hlGame.cameraController.aimDirection.x,
                     hlGame.cameraController.aimDirection.y,
                     hlGame.cameraController.aimDirection.z,
                     luma,
                     hlGame.lighting.uploadedLights());
        }
    }
    passed = passed && headlightAllDirsOk;
    TraceLog(LOG_INFO, "headlight-360-smoke: allDirs=%d", headlightAllDirsOk);

    // --- Visible Shoulder-Mounted Rockets (Player: 1 on right; Large: 2) ----
    bool playerMountOk = false;
    bool largeMountsOk = false;
    bool rocketNozzleOriginOk = false;
    {
        Game rktGame(MatchConfig::duel());
        rktGame.smokeMode = true;
        rktGame.player.position = Vector3{0.0f, 0.0f, -120.0f};
        rktGame.player.rig.position = rktGame.player.position;
        rktGame.player.yaw = 0.0f;
        rktGame.player.rig.yaw = 0.0f;
        rktGame.player.rig.pelvisYaw = 0.0f;
        rktGame.cameraController.firstPerson = true;
        rktGame.cameraController.yaw = 0.0f;
        rktGame.cameraController.pitch = 0.05f;
        rktGame.cameraController.syncTransformAndAim();
        rktGame.player.syncAimPitch(rktGame.cameraController.aimPoint);
        rktGame.updateHeadlights();
        rktGame.streetLights.update(0.5f, rktGame.camera.position);
        rktGame.lighting.update(kSmokeDelta);

        playerMountOk = rktGame.player.rig.hasShoulderRocket(true) &&
                        !rktGame.player.rig.hasShoulderRocket(false) &&
                        rktGame.player.rig.shoulderRocketLoaded;

        AIRobot* largeBot = nullptr;
        for (const auto& bot : rktGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Large) {
                largeBot = bot.get();
                break;
            }
        }
        const Vector3 largeR = largeBot ? largeBot->rig.rocketMuzzleWorld(true) : Vector3{};
        const Vector3 largeL = largeBot ? largeBot->rig.rocketMuzzleWorld(false) : Vector3{};
        largeMountsOk = largeBot != nullptr &&
                        largeBot->rig.hasShoulderRocket(true) &&
                        largeBot->rig.hasShoulderRocket(false) &&
                        Vector3Distance(largeR, largeL) > 5.0f;

        // Fire player rocket and verify it spawns at the exact visible nozzle tip!
        const Vector3 expectedNozzle = rktGame.player.rig.rocketMuzzleWorld(true);
        rktGame.fireRocket();
        const bool spawnedAtNozzle =
            rktGame.rocketSystem.rocketCount() == 1 &&
            Vector3Distance(rktGame.rocketSystem.rocketState(0).position, expectedNozzle) < 0.01f &&
            !rktGame.player.rig.shoulderRocketLoaded;
        rocketNozzleOriginOk = spawnedAtNozzle;

        // Advance 2 frames so the launched rocket is visibly streaking forward out of the nozzle!
        rktGame.rocketSystem.update(kSmokeDelta * 2.0f);
        rktGame.draw();
        rktGame.draw();
        TakeScreenshot("smoke-rocket-fp.png");

        // Third-person view of player showing visible shoulder-mounted rocket (reloaded).
        rktGame.player.rig.shoulderRocketLoaded = true;
        rktGame.cameraController.firstPerson = false;
        rktGame.cameraController.yaw = 0.45f;
        rktGame.cameraController.pitch = -0.10f;
        rktGame.cameraController.syncTransformAndAim();
        rktGame.player.yaw = 0.0f;
        rktGame.player.rig.yaw = 0.0f;
        rktGame.player.rig.pelvisYaw = 0.0f;
        rktGame.draw();
        rktGame.draw();
        TakeScreenshot("smoke-rocket-tp.png");

        // Close-up of Large Titan robot showing BOTH shoulder-mounted rockets (one per shoulder).
        if (largeBot != nullptr) {
            largeBot->position = Vector3{0.0f, 0.0f, -98.0f};
            largeBot->yaw = PI;
            largeBot->rig.position = largeBot->position;
            largeBot->rig.yaw = PI;
            largeBot->rig.pelvisYaw = PI;
            largeBot->rig.aimArms(0.0f, 0.85f);
            rktGame.player.position = Vector3{0.0f, 0.0f, -120.0f};
            rktGame.player.rig.position = rktGame.player.position;
            rktGame.player.yaw = 0.0f;
            rktGame.player.rig.yaw = 0.0f;
            rktGame.cameraController.firstPerson = true;
            rktGame.cameraController.yaw = 0.0f;
            rktGame.cameraController.pitch = 0.14f;
            rktGame.cameraController.syncTransformAndAim();
            rktGame.updateHeadlights();
            rktGame.lighting.update(kSmokeDelta);
            rktGame.draw();
            rktGame.draw();
            TakeScreenshot("smoke-rocket-large.png");
        }
    }
    passed = passed && playerMountOk && largeMountsOk && rocketNozzleOriginOk;
    TraceLog(LOG_INFO, "shoulder-rocket-smoke: playerMount=%d largeMounts=%d nozzleOrigin=%d",
             playerMountOk, largeMountsOk, rocketNozzleOriginOk);

    // --- Destroyed-building scrap metal (1.0t scattered on ruins & flung on collapse)
    bool ruinScrapScatteredOk = false;
    bool ruinScrapCollectOk = false;
    bool collapseFlingScrapOk = false;
    bool collapseCollectOk = false;
    {
        Game bScrapGame(MatchConfig::duel());
        bScrapGame.smokeMode = true;

        // 1. Verify already-destroyed (TotalRuin) buildings start with scattered
        //    1.0t scrap metal piles around them.
        int ruinBuildings = 0;
        const Building* firstRuin = nullptr;
        for (const Building& b : bScrapGame.buildings) {
            if (b.decay == BuildingDecay::TotalRuin) {
                ++ruinBuildings;
                if (firstRuin == nullptr) firstRuin = &b;
            }
        }
        int initialBuildingWrecks = 0;
        int initialBuildingChunks = 0;
        Vector3 sampleRuinChunk{};
        bool foundRuinChunk = false;
        for (const SalvageSystem::SalvageWreck& w : bScrapGame.salvageSystem.wrecks()) {
            if (w.owner == nullptr &&
                std::fabs(w.scrapRemaining - Inventory::kBuildingScrapTons) < 1e-4f) {
                ++initialBuildingWrecks;
            }
        }
        for (const SalvageSystem::SalvagePiece& p : bScrapGame.salvageSystem.pieces()) {
            if (p.kind == SalvageSystem::PieceKind::ScrapMetal) {
                ++initialBuildingChunks;
                if (!foundRuinChunk && p.settled) {
                    sampleRuinChunk = p.position;
                    foundRuinChunk = true;
                }
            }
        }
        ruinScrapScatteredOk =
            ruinBuildings > 0 && initialBuildingWrecks == ruinBuildings &&
            initialBuildingChunks == ruinBuildings * SalvageSystem::kBuildingScrapChunks &&
            foundRuinChunk;

        // Screenshot scattered scrap around an already-destroyed ruin!
        if (foundRuinChunk) {
            bScrapGame.player.position = Vector3{sampleRuinChunk.x, 0.0f, sampleRuinChunk.z - 8.5f};
            bScrapGame.player.rig.position = bScrapGame.player.position;
            bScrapGame.player.yaw = 0.0f;
            bScrapGame.player.rig.yaw = 0.0f;
            bScrapGame.cameraController.firstPerson = true;
            bScrapGame.cameraController.yaw = 0.0f;
            bScrapGame.cameraController.pitch = -0.35f;
            bScrapGame.cameraController.syncTransformAndAim();
            bScrapGame.updateHeadlights();
            bScrapGame.streetLights.update(0.5f, bScrapGame.camera.position);
            bScrapGame.lighting.update(kSmokeDelta);
            bScrapGame.draw();
            bScrapGame.draw();
            TakeScreenshot("smoke-building-scrap-ruin.png");

            // Stand next to the ruin scrap chunk and press [E] to collect 1.0 ton!
            bScrapGame.player.position = Vector3{sampleRuinChunk.x, 0.0f, sampleRuinChunk.z - 2.0f};
            bScrapGame.player.rig.position = bScrapGame.player.position;
            bScrapGame.cameraController.syncTransformAndAim();
            bScrapGame.input.setInteractState(true);
            bScrapGame.frame(kSmokeDelta);
            bScrapGame.input.setInteractState(false);
        }
        ruinScrapCollectOk =
            std::fabs(bScrapGame.inventory.totalWeightTons() - 1.0f) < 1e-3f &&
            bScrapGame.inventory.usedSlotCount() == 1;

        // 2. Destroy a standing building by knocking out its ground floor and
        //    verify 5 scrap metal chunks fling outward, settle on the ground,
        //    and yield another 1.0 ton of scrap metal!
        Building* targetBld = nullptr;
        for (Building& b : bScrapGame.buildings) {
            if (b.decay != BuildingDecay::TotalRuin && b.floors >= 2 && !b.scrapSpawned) {
                targetBld = &b;
                break;
            }
        }
        const size_t wrecksBefore = bScrapGame.salvageSystem.wrecks().size();
        const size_t piecesBefore = bScrapGame.salvageSystem.pieces().size();
        if (targetBld != nullptr) {
            // Destroy ground-floor structural pieces until collapse triggers.
            for (auto& piece : targetBld->pieces) {
                if (!piece || piece->health <= 0.0f) continue;
                if (piece->floorIndex == 0 &&
                    (piece->type == PieceType::WallPanel ||
                     piece->type == PieceType::WindowFrame ||
                     piece->type == PieceType::Pillar)) {
                    bScrapGame.damageSystem.applyDamage(*piece, 1.0e6f, piece->center);
                    if (targetBld->scrapSpawned) break;
                }
            }
        }
        const size_t wrecksAfter = bScrapGame.salvageSystem.wrecks().size();
        const size_t piecesAfter = bScrapGame.salvageSystem.pieces().size();
        bool flungAirborne = false;
        if (piecesAfter > piecesBefore) {
            const SalvageSystem::SalvagePiece& flung =
                bScrapGame.salvageSystem.pieces()[piecesBefore];
            flungAirborne = !flung.settled && Vector3Length(flung.velocity) > 8.0f;
        }
        // Step 200 frames (~3.3s) so flung scrap arcs, bounces, and settles on the ground.
        for (int f = 0; f < 200; ++f) {
            bScrapGame.salvageSystem.update(kSmokeDelta, &bScrapGame.arena);
        }
        bool settledNearBuilding = false;
        Vector3 settledChunk{};
        if (targetBld != nullptr && piecesAfter > piecesBefore) {
            int settledCnt = 0;
            for (size_t i = piecesBefore; i < piecesAfter; ++i) {
                const SalvageSystem::SalvagePiece& p = bScrapGame.salvageSystem.pieces()[i];
                const float d = distanceXz(p.position, targetBld->origin);
                if (p.settled && d > 5.0f && d < 55.0f) {
                    ++settledCnt;
                    settledChunk = p.position;
                }
            }
            settledNearBuilding = settledCnt == SalvageSystem::kBuildingScrapChunks;
        }
        collapseFlingScrapOk =
            wrecksAfter == wrecksBefore + 1 &&
            piecesAfter == piecesBefore + SalvageSystem::kBuildingScrapChunks &&
            flungAirborne && settledNearBuilding;

        if (settledNearBuilding) {
            bScrapGame.player.position = Vector3{settledChunk.x, 0.0f, settledChunk.z - 2.0f};
            bScrapGame.player.rig.position = bScrapGame.player.position;
            bScrapGame.player.yaw = 0.0f;
            bScrapGame.cameraController.yaw = 0.0f;
            bScrapGame.cameraController.pitch = -0.35f;
            bScrapGame.cameraController.syncTransformAndAim();
            bScrapGame.input.setInteractState(true);
            bScrapGame.frame(kSmokeDelta);
            bScrapGame.input.setInteractState(false);
        }
        collapseCollectOk =
            std::fabs(bScrapGame.inventory.totalWeightTons() - 2.0f) < 1e-3f &&
            bScrapGame.inventory.usedSlotCount() == 2;
    }
    passed = passed && ruinScrapScatteredOk && ruinScrapCollectOk &&
             collapseFlingScrapOk && collapseCollectOk;
    TraceLog(LOG_INFO,
             "building-scrap-smoke: ruinScatter=%d ruinCollect=%d collapseFling=%d collapseCollect=%d",
             ruinScrapScatteredOk, ruinScrapCollectOk, collapseFlingScrapOk, collapseCollectOk);

    // --- New Game Experience Point & Leveling System (Levels 1-50) ----------
    bool expTableOk = false;
    bool expProgressionCapOk = false;
    bool expNewGameKillsAndSaveOk = false;
    {
        // 1. Exact per-class EXP & strictly increasing Level 1 -> 50 thresholds.
        const bool rewardsOk =
            ExperienceSystem::expForRobotClass(RobotClass::Standard) == 25 &&
            ExperienceSystem::expForRobotClass(RobotClass::Heavy) == 35 &&
            ExperienceSystem::expForRobotClass(RobotClass::Large) == 50;
        const bool earlyThresholdsOk =
            ExperienceSystem::expRequiredForNextLevel(1) == 200 &&
            ExperienceSystem::expRequiredForNextLevel(2) == 500 &&
            ExperienceSystem::expRequiredForNextLevel(50) == 0;
        bool strictlyIncreasing = true;
        for (int lv = 1; lv < ExperienceSystem::kMaxLevel - 1; ++lv) {
            if (ExperienceSystem::expRequiredForNextLevel(lv + 1) <=
                ExperienceSystem::expRequiredForNextLevel(lv)) {
                strictlyIncreasing = false;
                break;
            }
        }
        expTableOk = rewardsOk && earlyThresholdsOk && strictlyIncreasing;

        // 2. Carry-over on level-up (190 + 50 -> L2 with 40/500), L2->L3 at +500,
        //    and hard cap at Max Level 50.
        ExperienceSystem xp;
        const auto g1 = xp.awardExp(190);
        const auto g2 = xp.awardForRobotKill(RobotClass::Large);  // +50 -> 240 -> L2 (40/500)
        const bool hitL2 = g1.levelsGained == 0 && xp.level() == 2 &&
                           g2.levelsGained == 1 && xp.currentExp() == 40 &&
                           xp.expToNextLevel() == 500;
        const auto g3 = xp.awardExp(460);  // 40 + 460 = 500 -> L3 (0/900)
        const bool hitL3 = g3.levelsGained == 1 && xp.level() == 3 &&
                           xp.currentExp() == 0 && xp.expToNextLevel() > 500;
        xp.awardExp(50000000);  // massive award must cap cleanly at Level 50
        const auto overCap = xp.awardForRobotKill(RobotClass::Large);
        const bool cappedAt50 = xp.level() == 50 && xp.isMaxLevel() &&
                                xp.currentExp() == 0 && overCap.levelsGained == 0 &&
                                overCap.reachedMaxLevel;
        expProgressionCapOk = hitL2 && hitL3 && cappedAt50;

        // 3. Live New Game (Survival) robot kills award 25 / 35 / 50 EXP,
        //    level up at 200 EXP, show HUD Level-Up banner, and persist in SaveSystem.
        Game xpGame(MatchConfig::survival());
        xpGame.smokeMode = true;
        AIRobot* smallBot = nullptr;
        AIRobot* medBot = nullptr;
        AIRobot* largeBot = nullptr;
        std::vector<AIRobot*> extraSmall;
        for (const auto& bot : xpGame.aiRobots) {
            const RobotClass cls = bot->build().robotClass;
            if (cls == RobotClass::Standard) {
                if (!smallBot) smallBot = bot.get();
                else extraSmall.push_back(bot.get());
            } else if (cls == RobotClass::Heavy && !medBot) {
                medBot = bot.get();
            } else if (cls == RobotClass::Large && !largeBot) {
                largeBot = bot.get();
            }
        }
        bool killsOk = smallBot != nullptr && medBot != nullptr &&
                       largeBot != nullptr && extraSmall.size() >= 4;
        if (killsOk) {
            xpGame.damageSystem.applyDamage(*smallBot, 1.0e6f, smallBot->position, RobotPart::Torso);
            const bool afterSmall = xpGame.experience.currentExp() == 25 && xpGame.experience.level() == 1;
            xpGame.damageSystem.applyDamage(*medBot, 1.0e6f, medBot->position, RobotPart::Torso);
            const bool afterMed = xpGame.experience.currentExp() == 60 && xpGame.experience.level() == 1;
            xpGame.damageSystem.applyDamage(*largeBot, 1.0e6f, largeBot->position, RobotPart::Torso);
            const bool afterLarge = xpGame.experience.currentExp() == 110 && xpGame.experience.level() == 1;
            // 4 more small kills (+100 EXP -> 210 EXP -> Level 2 with 10/500 EXP!).
            for (int i = 0; i < 4; ++i) {
                xpGame.damageSystem.applyDamage(*extraSmall[static_cast<size_t>(i)], 1.0e6f,
                                                extraSmall[static_cast<size_t>(i)]->position,
                                                RobotPart::Torso);
            }
            const bool leveledUpLive =
                xpGame.experience.level() == 2 && xpGame.experience.currentExp() == 10 &&
                xpGame.experience.expToNextLevel() == 500;

            xpGame.updateHud();
            xpGame.draw();
            xpGame.draw();
            TakeScreenshot("smoke-exp-levelup.png");

            // Save/Load round-trip for Level & EXP.
            const std::string xpSaveDir = "build/test_xp_saves";
            std::error_code ec;
            std::filesystem::remove_all(xpSaveDir, ec);
            const GameSaveData snap = xpGame.captureSaveData();
            GameSaveData loaded;
            const bool savedXp = SaveSystem::saveToSlot(3, snap, xpSaveDir);
            const bool loadedXp = SaveSystem::loadFromSlot(3, loaded, xpSaveDir);
            Game reloadedXp(loaded.config);
            reloadedXp.smokeMode = true;
            reloadedXp.applySaveData(loaded);
            const bool restoredXp =
                reloadedXp.experience.level() == 2 &&
                reloadedXp.experience.currentExp() == 10 &&
                reloadedXp.experience.totalExp() == 210;
            std::filesystem::remove_all(xpSaveDir, ec);

            killsOk = afterSmall && afterMed && afterLarge && leveledUpLive &&
                      savedXp && loadedXp && restoredXp;
        }
        expNewGameKillsAndSaveOk = killsOk;
    }
    passed = passed && expTableOk && expProgressionCapOk && expNewGameKillsAndSaveOk;
    TraceLog(LOG_INFO, "exp-level-smoke: table=%d progressionCap=%d newGameKillsSave=%d",
             expTableOk, expProgressionCapOk, expNewGameKillsAndSaveOk);

    // --- Verify all 6 faces (12 triangles) of writeCubeVertices have valid
    //     outward CCW winding (fixes bottom faces rendering as half-quad triangles)
    bool cubeFaceWindingOk = true;
    {
        Vector3 pos[LightingSystem::kCubeVertexCount];
        Vector3 nrm[LightingSystem::kCubeVertexCount];
        Vector2 uv[LightingSystem::kCubeVertexCount];
        LightingSystem::writeCubeVertices(
            Vector3{0.0f, 0.0f, 0.0f}, Vector3{4.0f, 2.0f, 6.0f},
            0.0f, 0.0f, 0.0f, 1.0f, 1.0f, pos, nrm, uv);
        for (int face = 0; face < 6; ++face) {
            const int b = face * 4;
            const Vector3 t1 = Vector3CrossProduct(
                Vector3Subtract(pos[b + 1], pos[b + 0]),
                Vector3Subtract(pos[b + 2], pos[b + 0]));
            const Vector3 t2 = Vector3CrossProduct(
                Vector3Subtract(pos[b + 2], pos[b + 0]),
                Vector3Subtract(pos[b + 3], pos[b + 0]));
            if (Vector3DotProduct(t1, nrm[b]) <= 0.0f ||
                Vector3DotProduct(t2, nrm[b]) <= 0.0f) {
                cubeFaceWindingOk = false;
            }
        }
    }
    passed = passed && cubeFaceWindingOk;
    TraceLog(LOG_INFO, "cube-winding-smoke: allSixFaces=%d", cubeFaceWindingOk);

    // --- Futuristic/Hybrid building variety + mid-map half-destroyed ruins --
    bool futStyleMixOk = false;
    bool futMidMapRuinsOk = false;
    {
        Game futGame(MatchConfig::survival());
        futGame.smokeMode = true;

        int classicCnt = 0, hybridCnt = 0, futCnt = 0;
        int midMapHalfDestroyedFut = 0;
        int futEmissivePieces = 0;
        const Building* sampleMidRuin = nullptr;
        for (const Building& b : futGame.buildings) {
            if (b.style == BuildingStyle::Classic) ++classicCnt;
            else if (b.style == BuildingStyle::Hybrid) ++hybridCnt;
            else if (b.style == BuildingStyle::Futuristic) ++futCnt;

            const float distCenter =
                std::hypot(b.origin.x, b.origin.z);
            if (b.style == BuildingStyle::Futuristic &&
                b.decay == BuildingDecay::TopHalfLost &&
                distCenter >= 55.0f && distCenter <= 285.0f) {
                ++midMapHalfDestroyedFut;
                if (sampleMidRuin == nullptr && b.floors >= 2) {
                    sampleMidRuin = &b;
                }
            }
            for (const auto& p : b.pieces) {
                if (p && p->emissiveStrip) ++futEmissivePieces;
            }
        }
        bool noHighwayHit = true;
        for (const BuildingSpec& spec : futGame.cityLayout.buildings) {
            if (buildingOverlapsHighway(spec, futGame.cityLayout.highway, 2.0f)) {
                noHighwayHit = false;
                break;
            }
        }
        futStyleMixOk = classicCnt > 20 && hybridCnt > 20 && futCnt > 20 &&
                        futEmissivePieces > 100 && noHighwayHit;
        futMidMapRuinsOk = midMapHalfDestroyedFut >= 8 && sampleMidRuin != nullptr;

        // Visual verification screenshots: close-up of a mid-map futuristic
        // half-destroyed building + aerial mid-map overview.
        if (sampleMidRuin != nullptr) {
            const float viewY = sampleMidRuin->boundsMax.y + 6.5f;
            const Vector3 camPos{sampleMidRuin->origin.x, viewY,
                                 sampleMidRuin->origin.z - 26.0f};
            futGame.player.position = camPos;
            futGame.player.rig.position = camPos;
            futGame.player.yaw = 0.0f;
            futGame.cameraController.firstPerson = true;
            futGame.cameraController.yaw = 0.0f;
            futGame.cameraController.pitch = -0.34f;
            futGame.cameraController.syncTransformAndAim();
            futGame.updateHeadlights();
            futGame.streetLights.update(0.5f, futGame.camera.position);
            futGame.lighting.update(kSmokeDelta);
            futGame.draw();
            futGame.draw();
            TakeScreenshot("smoke-futuristic-closeup.png");

            // Elevated mid-map skyline view overlooking the central landmark &
            // surrounding futuristic half-destroyed + mixed buildings.
            const Vector3 skyPos{-85.0f, 38.0f, -135.0f};
            futGame.player.position = skyPos;
            futGame.player.rig.position = skyPos;
            futGame.player.yaw = 0.45f;
            futGame.cameraController.yaw = 0.45f;
            futGame.cameraController.pitch = -0.22f;
            futGame.cameraController.syncTransformAndAim();
            futGame.updateHeadlights();
            futGame.streetLights.update(0.5f, futGame.camera.position);
            futGame.lighting.update(kSmokeDelta);
            futGame.draw();
            futGame.draw();
            TakeScreenshot("smoke-futuristic-skyline.png");
        }
    }
    passed = passed && futStyleMixOk && futMidMapRuinsOk;
    TraceLog(LOG_INFO, "futuristic-buildings-smoke: styleMix=%d midMapRuins=%d",
             futStyleMixOk, futMidMapRuinsOk);

    // --- [U] Mech Loadout + Dropped Rifle Loot + Player 2H Rifle Stances ---
    bool droppedRifleSpawnOk = false;
    bool droppedRiflePickupOk = false;
    bool loadoutEquip2hOk = false;
    bool playerRifleStanceOk = false;
    bool rifleCombatRangeOk = false;
    bool loadoutSaveLoadOk = false;
    {
        Game lGame(MatchConfig::survival());
        lGame.smokeMode = true;

        // Find one Medium (Heavy) and one Large AI robot to torso-destroy.
        AIRobot* heavyBot = nullptr;
        AIRobot* largeBot = nullptr;
        for (const auto& bot : lGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Heavy && heavyBot == nullptr) {
                heavyBot = bot.get();
            } else if (bot->build().robotClass == RobotClass::Large && largeBot == nullptr) {
                largeBot = bot.get();
            }
        }

        if (heavyBot != nullptr && largeBot != nullptr) {
            heavyBot->position = Vector3{0.0f, 0.0f, 18.0f};
            heavyBot->rig.position = heavyBot->position;
            heavyBot->shield = 0.0f;
            lGame.damageSystem.applyDamage(*heavyBot, 5000.0f, heavyBot->position,
                                           RobotPart::Torso);

            largeBot->position = Vector3{22.0f, 0.0f, 18.0f};
            largeBot->rig.position = largeBot->position;
            largeBot->shield = 0.0f;
            lGame.damageSystem.applyDamage(*largeBot, 5000.0f, largeBot->position,
                                           RobotPart::Torso);

            // Step salvage physics so the flung rifles arc and settle on the ground.
            for (int i = 0; i < 180; ++i) {
                lGame.salvageSystem.update(kSmokeDelta, &lGame.arena);
            }

            int droppedRifleCount = 0;
            Vector3 firstRiflePos{};
            for (const SalvageSystem::SalvagePiece& p : lGame.salvageSystem.pieces()) {
                if (p.kind == SalvageSystem::PieceKind::DroppedRifle) {
                    if (droppedRifleCount == 0) firstRiflePos = p.position;
                    ++droppedRifleCount;
                }
            }
            droppedRifleSpawnOk = droppedRifleCount == 2;

            // Walk next to the first dropped rifle, capture screenshot, then pick up [E].
            if (droppedRifleSpawnOk) {
                lGame.player.position = Vector3{firstRiflePos.x, 0.0f, firstRiflePos.z - 5.2f};
                lGame.player.rig.position = lGame.player.position;
                lGame.player.yaw = 0.0f;
                lGame.cameraController.firstPerson = true;
                lGame.cameraController.yaw = 0.0f;
                lGame.cameraController.pitch = -0.82f;
                lGame.cameraController.syncTransformAndAim();
                lGame.examineTarget_ = lGame.salvageSystem.findExamineTarget(
                    lGame.player.position, lGame.camera.position,
                    lGame.cameraController.aimDirection);
                lGame.hud.setPointerLocked(true);
                lGame.updateHud();
                lGame.updateHeadlights();
                lGame.lighting.update(kSmokeDelta);
                lGame.draw();
                lGame.draw();
                TakeScreenshot("smoke-dropped-rifle.png");

                if (lGame.examineTarget_.has_value() &&
                    lGame.examineTarget_->kind == SalvageSystem::PieceKind::DroppedRifle) {
                    std::string msg;
                    const float picked = lGame.salvageSystem.examine(
                        *lGame.examineTarget_, lGame.inventory, &msg);
                    droppedRiflePickupOk =
                        picked > 0.75f &&
                        lGame.inventory.totalWeightOf(ItemId::LaserRifle) > 0.75f;
                }
            }
        }

        // Open [U] Mech Loadout, equip LaserRifle from Inventory into LeftHand ->
        // must occupy BOTH hand slots and return BOTH replaced pistols to Inventory!
        if (droppedRiflePickupOk) {
            int rifleInvSlot = -1;
            for (int i = 0; i < Inventory::kSlotCount; ++i) {
                if (lGame.inventory.slots()[static_cast<size_t>(i)].id == ItemId::LaserRifle) {
                    rifleInvSlot = i;
                    break;
                }
            }
            std::string eqMsg;
            const bool equipped =
                rifleInvSlot >= 0 &&
                lGame.mechLoadout.equipFromInventorySlot(
                    rifleInvSlot, MechLoadout::Slot::LeftHand, lGame.inventory, &eqMsg);
            lGame.mechLoadout.syncToRobot(lGame.player);

            int pistolSlotsInInv = 0;
            for (const InventorySlot& s : lGame.inventory.slots()) {
                if (s.id == ItemId::LaserPistol) ++pistolSlotsInInv;
            }
            loadoutEquip2hOk =
                equipped &&
                lGame.mechLoadout.hasTwoHandedRifle() &&
                lGame.mechLoadout.leftHand() == ItemId::LaserRifle &&
                lGame.mechLoadout.rightHand() == ItemId::LaserRifle &&
                pistolSlotsInInv == 2 &&
                lGame.player.rig.build().weaponLoadout == WeaponLoadout::TwoHandedRifle &&
                std::abs(lGame.player.rig.build().weaponRange - 350.0f) < 1e-3f &&
                std::abs(lGame.player.rig.build().weaponDamage - 8.0f) < 1e-3f;

            // Screenshot [U] Mech Loadout overlay + Inventory + hover tooltip on Rifle slot.
            lGame.mechLoadout.setOpen(true);
            lGame.inventory.setOpen(true);
            lGame.mechLoadout.setForcedHoverSlot(static_cast<int>(MechLoadout::Slot::LeftHand));
            lGame.draw();
            lGame.draw();
            TakeScreenshot("smoke-mech-loadout.png");
            lGame.mechLoadout.setForcedHoverSlot(-1);
            lGame.mechLoadout.setOpen(false);
            lGame.inventory.setOpen(false);

            // Verify hip-carry vs shoulder-braced stance below right shoulder rocket!
            lGame.player.position = Vector3{0.0f, 0.0f, 0.0f};
            lGame.player.yaw = 0.0f;
            lGame.player.rig.position = lGame.player.position;
            lGame.player.rig.yaw = 0.0f;
            lGame.player.rig.pelvisYaw = 0.0f;
            lGame.player.rig.visible = true;
            lGame.player.rig.hideFace = false;

            // Hip stance (armRaise = 0).
            lGame.player.rig.aimArms(0.0f, 0.0f);
            const Vector3 hipGrip = lGame.player.rig.rifleGripWorld();
            lGame.camera.position = Vector3{-6.2f, 4.6f, 6.8f};
            lGame.camera.target = Vector3{0.0f, 3.8f, 0.4f};
            lGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            lGame.camera.fovy = 50.0f;
            lGame.updateHeadlights();
            lGame.lighting.update(kSmokeDelta);
            lGame.draw();
            lGame.draw();
            TakeScreenshot("smoke-player-rifle-hip.png");

            // Aiming stance (armRaise = 1): braced against shoulder below right rocket!
            lGame.player.rig.aimArms(0.0f, 1.0f);
            const Vector3 aimGrip = lGame.player.rig.rifleGripWorld();
            const Vector3 aimButt = lGame.player.rig.rifleButtstockWorld();
            const Vector3 rocketNozzle = lGame.player.rig.rocketMuzzleWorld(true);
            playerRifleStanceOk =
                aimGrip.y > hipGrip.y + 0.5f &&
                aimButt.y < rocketNozzle.y &&
                aimButt.y > rocketNozzle.y - 1.6f;

            lGame.draw();
            lGame.draw();
            TakeScreenshot("smoke-player-rifle-aim.png");

            // Rifle firing range & damage check in clear sky above rooftops:
            // hits a wall target 280u away (past 200u pistol range, inside 350u rifle) for 8 dmg.
            lGame.player.position = Vector3{0.0f, 120.0f, 0.0f};
            lGame.player.rig.position = lGame.player.position;
            lGame.player.rig.aimArms(0.0f, 1.0f);
            BuildingPiece farTarget;
            farTarget.type = PieceType::WallPanel;
            farTarget.center = Vector3{0.0f, 125.0f, 280.0f};
            farTarget.half = Vector3{8.0f, 8.0f, 1.0f};
            farTarget.health = farTarget.maxHealth = 100.0f;
            farTarget.baseColor = WHITE;
            lGame.damageSystem.registerEntity(farTarget);
            const Vector3 aimTarget{0.0f, 125.0f, 280.0f};
            lGame.firePlayerVolley(&aimTarget);
            rifleCombatRangeOk = std::abs(farTarget.health - 92.0f) < 1e-3f;

            // Save/Load persistence of equipped 2H rifle loadout.
            const std::string testSaveDir = "saves_loadout_smoke";
            const GameSaveData snap = lGame.captureSaveData();
            GameSaveData reloaded{};
            if (SaveSystem::saveToSlot(0, snap, testSaveDir) &&
                SaveSystem::loadFromSlot(0, reloaded, testSaveDir)) {
                Game loadedGame(reloaded.config);
                loadedGame.smokeMode = true;
                loadedGame.applySaveData(reloaded);
                loadoutSaveLoadOk =
                    loadedGame.mechLoadout.hasTwoHandedRifle() &&
                    loadedGame.player.rig.build().weaponLoadout == WeaponLoadout::TwoHandedRifle;
            }
            std::error_code ec;
            std::filesystem::remove_all(testSaveDir, ec);
        }
    }
    passed = passed && droppedRifleSpawnOk && droppedRiflePickupOk &&
             loadoutEquip2hOk && playerRifleStanceOk && rifleCombatRangeOk && loadoutSaveLoadOk;
    TraceLog(LOG_INFO,
             "loadout-rifle-smoke: drop=%d pickup=%d equip2h=%d stance=%d rangeDmg=%d saveLoad=%d",
             droppedRifleSpawnOk, droppedRiflePickupOk, loadoutEquip2hOk,
             playerRifleStanceOk, rifleCombatRangeOk, loadoutSaveLoadOk);
    return passed;
}

}  // namespace

int main(int argc, char** argv) {
    std::optional<MatchConfig> smokeConfig;
    bool aiDebugArg = false;
    bool combatSmokeArg = false;
    bool jumpSmokeArg = false;
    bool aimSmokeArg = false;
    bool dashSmokeArg = false;
    bool citySmokeArg = false;
    bool survivalSmokeArg = false;
    bool profileArg = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke") == 0) {
            smokeConfig = MatchConfig::duel();
        } else if (std::strcmp(argv[i], "--smoke-team") == 0) {
            smokeConfig = MatchConfig::team(3, 3);
        } else if (std::strcmp(argv[i], "--smoke-ffa") == 0) {
            smokeConfig = MatchConfig::ffa(kMaxAiRobots);
        } else if (std::strcmp(argv[i], "--smoke-combat") == 0) {
            combatSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-jump") == 0) {
            smokeConfig = MatchConfig::duel();
            jumpSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-aim") == 0) {
            smokeConfig = MatchConfig::duel();
            aimSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-dash") == 0) {
            smokeConfig = MatchConfig::duel();
            dashSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-city") == 0) {
            smokeConfig = MatchConfig::duel();
            citySmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-survival") == 0) {
            smokeConfig = MatchConfig::survival();
            survivalSmokeArg = true;
        } else if (std::strcmp(argv[i], "--ai-debug") == 0) {
            aiDebugArg = true;
        } else if (std::strcmp(argv[i], "--profile") == 0) {
            profileArg = true;
        }
    }

    InitWindow(kWindowWidth, kWindowHeight, "FPS Robot Duel");
    // Disable raylib's default ESC-to-close so ESC opens our in-game Main Menu
    // (Save / Load / Quit) and closes sub-menus cleanly.
    SetExitKey(KEY_NULL);
    // Raise near clip from 0.01 -> 0.15 (15x better 24-bit depth precision at
    // distance, eliminating visor/facade z-fighting) and extend far clip past
    // kVisorGlowRange (1200u).
    rlSetClipPlanes(0.15, 1400.0);
    SetTargetFPS(60);

    if (combatSmokeArg) {
        const bool passed = runCombatSmokeTests();
        CloseWindow();
        return passed ? 0 : 1;
    }

    enum class Screen {
        Main,
        Skirmish,
        Game,
    };

    Screen screen = Screen::Main;
    MainMenu menu;
    SkirmishMenu skirmishMenu;
    PauseMenu pauseMenu;
    MatchConfig activeConfig = MatchConfig::survival();
    std::optional<Game> game;
    bool shouldQuit = false;
    const bool smoke = smokeConfig.has_value();
    const int smokeStartFrames =
        survivalSmokeArg ? 360
                         : (smoke && !smokeConfig->isDuel() ? kSkirmishSmokeFrames
                                                            : kSmokeFrames);
    int smokeFrames = smokeStartFrames;
    float jumpSmokePeak = 0.0f;
    float jumpjetSmokePeak = 0.0f;
    // --smoke-dash capture metrics (per script phase).
    float dashGroundStartX = 0.0f;
    float dashGroundEndX = 0.0f;
    float dashAirStartX = 0.0f;
    float dashAirEndX = 0.0f;
    float dashGroundBlend = 0.0f;
    float dashSmokeFuel = PlayerRobot::kDashFuelMax;
    // --smoke-aim gait/swagger capture metrics (per script phase).
    float aimHipMaxSway = 0.0f;
    float aimHipMaxRoll = 0.0f;
    float aimStepMaxAbduct = 0.0f;
    float aimStepMaxRoll = 0.0f;
    float aimCrouchMaxAbduct = 0.0f;
    float aimIdleMaxSway = 0.0f;
    int cityShotsTaken = 0;
    // --smoke-survival render/AI LOD capture (taken 0.5s in, robots ~500u out).
    int survivalRigBoxesEarly = -1;
    int survivalDormantEarly = -1;

    if (smoke) {
        activeConfig = *smokeConfig;
        game.emplace(activeConfig);
        game->smokeMode = true;
        game->aiDebug = aiDebugArg;
        game->profileEnabled_ = profileArg;
        screen = Screen::Game;
    }

    const auto loadGameFromSlot = [&](int slotIndex) -> bool {
        GameSaveData data;
        if (!SaveSystem::loadFromSlot(slotIndex, data)) return false;
        activeConfig = data.config;
        game.emplace(activeConfig);
        game->aiDebug = aiDebugArg;
        game->profileEnabled_ = profileArg;
        game->applySaveData(data);
        pauseMenu.close();
        screen = Screen::Game;
        return true;
    };

    while (!WindowShouldClose() && !shouldQuit) {
        if (screen == Screen::Main) {
            if (pauseMenu.isOpen()) {
                const PauseMenuResult res = pauseMenu.update();
                if (res.kind == PauseMenuResultKind::LoadSlot) {
                    if (!loadGameFromSlot(res.slotIndex)) {
                        pauseMenu.setStatusMessage("FAILED TO LOAD SLOT");
                    }
                    continue;
                }
                if (res.kind == PauseMenuResultKind::BackToMainMenu) {
                    pauseMenu.close();
                }
            } else {
                const MainMenuAction action = menu.update();
                if (action == MainMenuAction::NewGame) {
                    activeConfig = MatchConfig::survival();
                    game.emplace(activeConfig);
                    game->aiDebug = aiDebugArg;
                    game->profileEnabled_ = profileArg;
                    pauseMenu.close();
                    screen = Screen::Game;
                    continue;
                }
                if (action == MainMenuAction::LoadGame) {
                    pauseMenu.openLoadOnly();
                    continue;
                }
                if (action == MainMenuAction::Skirmish) {
                    screen = Screen::Skirmish;
                    continue;
                }
                if (action == MainMenuAction::Quit) {
                    shouldQuit = true;
                    continue;
                }
            }

            BeginDrawing();
            ClearBackground(kSkyColor);
            menu.draw();
            if (pauseMenu.isOpen()) pauseMenu.draw();
            EndDrawing();
            continue;
        }

        if (screen == Screen::Skirmish) {
            const SkirmishAction action = skirmishMenu.update();
            if (action == SkirmishAction::Start) {
                activeConfig = skirmishMenu.config();
                game.emplace(activeConfig);
                game->aiDebug = aiDebugArg;
                game->profileEnabled_ = profileArg;
                screen = Screen::Game;
                continue;
            }
            if (action == SkirmishAction::Back) {
                menu = MainMenu{};
                screen = Screen::Main;
                continue;
            }

            BeginDrawing();
            ClearBackground(kSkyColor);
            skirmishMenu.draw();
            EndDrawing();
            continue;
        }

        if (!game) {
            screen = Screen::Main;
            continue;
        }

        // In-game ESC opens the Pause / Main Menu (Resume, Save, Load, Quit).
        if (!smoke && !game->gameOver) {
            if (pauseMenu.isOpen()) {
                const PauseMenuResult res = pauseMenu.update();
                if (res.kind == PauseMenuResultKind::SaveSlot) {
                    const GameSaveData snap = game->captureSaveData();
                    if (SaveSystem::saveToSlot(res.slotIndex, snap)) {
                        pauseMenu.refreshSlots();
                        pauseMenu.setStatusMessage(
                            TextFormat("SAVED TO SLOT %02d", res.slotIndex + 1));
                    } else {
                        pauseMenu.setStatusMessage("SAVE FAILED");
                    }
                } else if (res.kind == PauseMenuResultKind::LoadSlot) {
                    if (!loadGameFromSlot(res.slotIndex)) {
                        pauseMenu.setStatusMessage("FAILED TO LOAD SLOT");
                    }
                    continue;
                } else if (res.kind == PauseMenuResultKind::QuitGame) {
                    shouldQuit = true;
                    continue;
                }
                game->draw(&pauseMenu);
                continue;
            }
            if (IsKeyPressed(KEY_ESCAPE) && !game->repairBays.isModalOpen()) {
                if (game->mechLoadout.isOpen()) {
                    game->mechLoadout.setOpen(false);
                    game->inventory.setOpen(false);
                } else if (game->worldMap.isOpen()) {
                    game->worldMap.setOpen(false);
                } else {
                    game->input.releasePointerLock();
                    pauseMenu.openPauseMenu();
                    game->draw(&pauseMenu);
                    continue;
                }
            }
        }

        if (IsKeyPressed(KEY_F3)) game->aiDebug = !game->aiDebug;

        int smokeElapsed = 0;
        if (smoke) {
            smokeElapsed = smokeStartFrames - smokeFrames;
            if (!jumpSmokeArg && !dashSmokeArg && !aimSmokeArg && !survivalSmokeArg &&
                !game->config.isTeamMode() && !game->config.isFfa()) {
                // Chase the primary AI until well inside the 75-unit detection
                // envelope: a moving player lights up the wandering AI's
                // movement sensor, so closing the gap forces the engagement.
                if (const AIRobot* primary = game->primaryAi()) {
                    const Vector3 toAi =
                        Vector3Subtract(primary->position, game->player.position);
                    const float distance =
                        Vector3Length(Vector3{toAi.x, 0.0f, toAi.z});
                    const bool walking =
                        smokeElapsed < kSmokeFrames - 300 &&
                        distance > kSensorRange * 0.5f;
                    if (walking) {
                        game->cameraController.yaw = std::atan2(toAi.x, toAi.z);
                    }
                    game->input.setMoveState(walking, false, false, false);
                }
            }
            if (jumpSmokeArg) {
                game->cameraController.firstPerson = false;
                const bool crouchEarlier = smokeElapsed >= 20 && smokeElapsed < 56;
                game->input.setCrouchState(crouchEarlier);
                game->input.setMoveState(crouchEarlier, false, false, false);
                const bool jumpEdge = smokeElapsed == 60 || smokeElapsed == 82;
                const bool jumpHeld = smokeElapsed >= 60 && smokeElapsed < 150;
                game->input.setJumpState(jumpEdge, jumpHeld);
            }
            if (dashSmokeArg) {
                // Script: walk west, Ctrl-dash east-to-west along the clear
                // southern corridor, wait out the 3 s dash cooldown, then jump,
                // ignite the jets and dash again mid-air for the air pose
                // capture. Facing west (-X) keeps the path clear of the
                // building rows and the raised highway (x = 44..56).
                game->cameraController.firstPerson = false;
                game->cameraController.yaw = -PI * 0.5f;
                game->input.setMoveState(true, false, false, false);
                game->input.setDashState(smokeElapsed == 40 || smokeElapsed == 315);
                game->input.setJumpState(smokeElapsed == 285 || smokeElapsed == 305,
                                         smokeElapsed >= 285 && smokeElapsed < 390);
                if (smokeElapsed == 40) dashGroundStartX = game->player.position.x;
                if (smokeElapsed == 100) dashGroundEndX = game->player.position.x;
                if (smokeElapsed == 315) dashAirStartX = game->player.position.x;
                if (smokeElapsed == 375) dashAirEndX = game->player.position.x;
                if (smokeElapsed >= 40 && smokeElapsed < 100) {
                    dashGroundBlend = std::max(dashGroundBlend,
                                               game->player.rig.dashBlend);
                }
                if (smokeElapsed == 335) dashSmokeFuel = game->player.dashFuel();
            }
            if (citySmokeArg) {
                // Script: hold the player at a scripted aerial first-person
                // vantage per phase (re-pinned every frame so it stays aloft).
                const int phase =
                    std::min(smokeElapsed / kCityShotPhaseFrames, kCityShotCount - 1);
                const CityShot& shot = kCityShots[phase];
                game->cameraController.firstPerson = true;
                game->cameraController.yaw = shot.yaw;
                game->cameraController.pitch = shot.pitch;
                const Vector3 eyeBase{shot.position.x, shot.height, shot.position.z};
                game->player.position = eyeBase;
                game->player.rig.position = eyeBase;
                game->player.rig.yaw = shot.yaw;
                game->player.rig.pelvisYaw = shot.yaw;
                game->player.yaw = shot.yaw;
            }
            if (aimSmokeArg) {
                // Script: hip-fire swagger walk (first person, reticle sway),
                // aim side-step strafe (third person), crouch+aim side-step
                // strafe (third person), then idle aim (first person).
                if (smokeElapsed < 90) {
                    game->cameraController.firstPerson = true;
                    game->input.setAimState(false);
                    game->input.setCrouchState(false);
                    game->input.setMoveState(true, false, false, false);
                } else if (smokeElapsed < 180) {
                    game->cameraController.firstPerson = false;
                    game->input.setAimState(true);
                    game->input.setCrouchState(false);
                    game->input.setMoveState(false, false, false, true);
                } else if (smokeElapsed < 270) {
                    game->cameraController.firstPerson = false;
                    game->input.setAimState(true);
                    game->input.setCrouchState(true);
                    game->input.setMoveState(false, false, false, true);
                } else {
                    game->cameraController.firstPerson = true;
                    game->input.setAimState(true);
                    game->input.setCrouchState(false);
                    game->input.setMoveState(false, false, false, false);
                }
            }
        }

        if (!game->gameOver) {
            game->frame(smoke ? kSmokeDelta
                              : std::min(GetFrameTime(), kMaxFrameDelta));
        }
        game->draw();
        if (smoke && survivalSmokeArg && smokeElapsed == 30) {
            survivalRigBoxesEarly = game->lastFrameRigBoxes_;
            survivalDormantEarly = static_cast<int>(std::count_if(
                game->aiRobots.begin(), game->aiRobots.end(),
                [](const std::unique_ptr<AIRobot>& r) { return r->lod() == AiLod::Dormant; }));
        }

        if (smoke) {
            if (jumpSmokeArg) {
                if (smokeElapsed <= 82) {
                    jumpSmokePeak = std::max(jumpSmokePeak, game->player.position.y);
                }
                if (smokeElapsed >= 82) {
                    jumpjetSmokePeak = std::max(jumpjetSmokePeak, game->player.position.y);
                }
                if (smokeElapsed == 45) TakeScreenshot("smoke-crouch.png");
                if (smokeElapsed == 78) TakeScreenshot("smoke-jump.png");
                if (smokeElapsed == 125) TakeScreenshot("smoke-jumpjet.png");
            }
            if (dashSmokeArg) {
                if (smokeElapsed == 70) TakeScreenshot("smoke-dash.png");
                if (smokeElapsed == 335) TakeScreenshot("smoke-dash-air.png");
            }
            if (citySmokeArg) {
                const int phase =
                    std::min(smokeElapsed / kCityShotPhaseFrames, kCityShotCount - 1);
                if (smokeElapsed < kCityShotCount * kCityShotPhaseFrames &&
                    smokeElapsed % kCityShotPhaseFrames == 6) {
                    TakeScreenshot(kCityShots[phase].file);
                    ++cityShotsTaken;
                }
            }
            if (aimSmokeArg) {
                if (smokeElapsed == 60) TakeScreenshot("smoke-aim-hip.png");
                if (smokeElapsed == 160) TakeScreenshot("smoke-aim-step.png");
                if (smokeElapsed == 250) TakeScreenshot("smoke-aim-crouch.png");
                if (smokeElapsed == 320) TakeScreenshot("smoke-aim-fp-aim.png");
                const float swayPx = std::max(
                    std::abs(game->cameraController.aimSwayPixels.x),
                    std::abs(game->cameraController.aimSwayPixels.y));
                const float legZ = std::abs(game->player.rig.legLeftZ) +
                                   std::abs(game->player.rig.legRightZ);
                const float rollAbs = std::abs(game->player.rig.swaggerRoll);
                if (smokeElapsed < 90) {
                    aimHipMaxSway = std::max(aimHipMaxSway, swayPx);
                    aimHipMaxRoll = std::max(aimHipMaxRoll, rollAbs);
                } else if (smokeElapsed < 180) {
                    aimStepMaxAbduct = std::max(aimStepMaxAbduct, legZ);
                    if (smokeElapsed >= 120) {
                        aimStepMaxRoll = std::max(aimStepMaxRoll, rollAbs);
                    }
                } else if (smokeElapsed < 270) {
                    aimCrouchMaxAbduct = std::max(aimCrouchMaxAbduct, legZ);
                } else {
                    aimIdleMaxSway = std::max(aimIdleMaxSway, swayPx);
                }
            }
            if (smokeFrames == smokeStartFrames - kSmokeFriendlyFireDelay &&
                game->config.isTeamMode() && !game->gameOver) {
                if (AIRobot* ally = game->firstLivingAlly()) {
                    // Torso band center — y+2.0 is knee height on a giant.
                    const Vector3 aim = Vector3Add(
                        ally->position,
                        Vector3{0.0f, ally->rig.build().torsoBottomY + 0.5f, 0.0f});
                    game->firePlayerVolley(&aim);
                }
            }
            if (smokeFrames == smokeStartFrames - kSmokeFriendlyFireDelay -
                                   kSmokeSpectatorDeathDelay &&
                game->config.isTeamMode() && !game->gameOver && game->playerAlive() &&
                game->firstLivingAlly() != nullptr) {
                game->damageSystem.applyDamage(game->player, 1.0e6f,
                                               game->player.position, RobotPart::Torso);
                TraceLog(LOG_INFO, "smoke: forced player death for spectator test");
            }

            game->cameraController.firstPerson =
                (smokeFrames == kShotFpFrame + 1 || smokeFrames == kShotFpFrame + 2 ||
                 smokeFrames == kShotFpFrame + 3);
            if (smokeFrames == kShotFpFireFrame && !game->gameOver) {
                game->firePlayerVolley();
            }
            if (smokeFrames == kShotBeamFrame + 4 && !game->gameOver) {
                if (const AIRobot* target = game->primaryAi()) {
                    const Vector3 aim = Vector3Add(
                        target->rig.position,
                        Vector3{0.0f, target->rig.build().torsoBottomY + 0.5f, 0.0f});
                    game->firePlayerVolley(&aim);
                    TraceLog(LOG_INFO,
                             "smoke: forced shot, bolts=%d aim=(%.1f,%.1f,%.1f)",
                             game->laserSystem.boltCount(), aim.x, aim.y, aim.z);
                }
            }
            if (game->smokeAiBeamFrames_ > 0 && --game->smokeAiBeamFrames_ == 0) {
                TakeScreenshot("smoke-ai-beam.png");
                game->smokeAiBeamDone_ = true;
            }
            if (smokeFrames == kShotFpFrame) TakeScreenshot("smoke-fp.png");
            if (smokeFrames == kShotEarlyFrame) TakeScreenshot("smoke-early.png");
            if (smokeFrames == kShotBeamFrame) TakeScreenshot("smoke-beam.png");
            if (citySmokeArg &&
                smokeElapsed >= kCityShotCount * kCityShotPhaseFrames) {
                break;
            }
            if (--smokeFrames <= 0) break;
            continue;
        }

        const HudGameOverAction action = game->hud.consumeGameOverAction();
        if (action == HudGameOverAction::Restart) {
            game.emplace(activeConfig);
            game->aiDebug = aiDebugArg;
            game->profileEnabled_ = profileArg;
        } else if (action == HudGameOverAction::MainMenu) {
            game.reset();
            menu = MainMenu{};
            screen = Screen::Main;
        }
    }

    if (smoke && game) {
        bool anyMoved = false;
        for (size_t i = 0; i < game->aiRobots.size(); ++i) {
            if (Vector3Distance(game->aiRobots[i]->position,
                                game->aiSpawns[i]) > 1.0f) {
                anyMoved = true;
                break;
            }
        }

        const AIRobot* primary = game->primaryAi();
        const bool primaryMoved =
            primary != nullptr && !game->aiSpawns.empty() &&
            Vector3Distance(primary->position, game->aiSpawns.front()) > 1.0f;
        const int aiCount = static_cast<int>(game->aiRobots.size());
        const int aliveAllies =
            (game->playerAlive() ? 1 : 0) + game->aliveAiCount(kPlayerTeam);
        const int aliveEnemies = game->aliveAiCount(kEnemyTeam);
        const float playerHealth = game->damageSystem.getHealth(game->player);
        const float playerShield = game->damageSystem.getShield(game->player);
        const float primaryShield =
            primary != nullptr ? game->damageSystem.getShield(*primary) : 0.0f;
        const float primaryDistance =
            primary != nullptr
                ? distanceXz(primary->position, game->player.position)
                : 0.0f;

        const bool surfaceTextures = surfaceTexturesValid(game->lighting, game->player.rig);
        bool robotTexturesBound = surfaceTextures;
        for (const auto& robot : game->aiRobots) {
            robotTexturesBound =
                robotTexturesBound &&
                robot->rig.usesMetalTexture(game->lighting.robotMetalTexture());
        }

        bool passed = false;
        if (jumpSmokeArg) {
            passed = jumpSmokePeak > 1.30f && jumpSmokePeak < 1.60f &&
                     jumpjetSmokePeak > 3.0f;
        } else if (dashSmokeArg) {
            const float groundDash = std::abs(dashGroundEndX - dashGroundStartX);
            const float airDash = std::abs(dashAirEndX - dashAirStartX);
            passed = groundDash > 25.0f && groundDash < 35.0f &&
                     dashGroundBlend > 0.9f && airDash > 25.0f && airDash < 35.0f &&
                     dashSmokeFuel < PlayerRobot::kDashFuelMax - 0.5f;
        } else if (citySmokeArg) {
            passed = cityShotsTaken == kCityShotCount;
        } else if (aimSmokeArg) {
            passed = aimHipMaxSway > 3.0f && aimHipMaxRoll > 0.015f &&
                     aimStepMaxAbduct > 0.1f && aimStepMaxRoll < 0.001f &&
                     aimCrouchMaxAbduct > 0.05f && aimIdleMaxSway < 0.5f;
        } else if (game->config.isDuel()) {
            passed = primaryMoved && game->smokePlayerDamaged_;
        } else if (game->config.isTeamMode()) {
            passed = anyMoved && game->smokeFriendlyFire_ && game->smokeSpectatorEntered_;
        } else if (game->config.isSurvival()) {
            bool noHighwayOverlap = true;
            for (const BuildingSpec& spec : game->cityLayout.buildings) {
                if (buildingOverlapsHighway(spec, game->cityLayout.highway, 2.0f)) {
                    noHighwayOverlap = false;
                    break;
                }
            }
            const Building& landmark = game->buildings.front();
            const bool landmarkOk =
                landmark.floors == 10 &&
                std::abs(landmark.floorHeight - kFloorHeight * 2.0f) < 1e-3f &&
                landmark.boundsMax.y >= 60.0f;
            bool validSpawns = game->aiRobots.size() == kMaxSurvivalAiRobots &&
                               game->aiSpawns.size() == kMaxSurvivalAiRobots &&
                               std::abs(game->arena.size() - 1200.0f) < 1e-3f &&
                               game->buildings.size() >= 300 &&
                               noHighwayOverlap && landmarkOk &&
                               game->cityLayout.grass.empty();
            for (size_t i = 0; validSpawns && i < game->aiSpawns.size(); ++i) {
                validSpawns = game->tacticalMap.isWalkable(game->aiSpawns[i]) &&
                              distanceXz(game->aiSpawns[i], game->playerSpawn) > 100.0f;
                for (size_t j = 0; validSpawns && j < i; ++j) {
                    validSpawns = distanceXz(game->aiSpawns[i], game->aiSpawns[j]) > 20.0f;
                }
            }
            // The elevated ring must stay reachable on the big map: a nav path
            // has to exist from a ramp base up to its deck merge point (this
            // catches ramp/deck geometry drift on the scaled highway).
            bool rampClimb = false;
            for (const Highway::RampSurface& ramp : game->highway.ramps()) {
                if (ramp.piece == nullptr || ramp.piece->health <= 0.0f) continue;
                const auto base = game->tacticalMap.snapToWalkable(
                    Vector3{ramp.p0.x, 0.0f, ramp.p0.z});
                const auto top = game->tacticalMap.snapToWalkableElevated(
                    Vector3{ramp.p1.x, ramp.h1, ramp.p1.z});
                if (!base || !top) continue;
                std::vector<Vector3> path;
                if (game->tacticalMap.findPath(*base, *top, path) && !path.empty()) {
                    rampClimb = true;
                    break;
                }
            }
            // Spatial LOD sanity: with every robot spawned 470-540u out, the
            // far tier must engage - most robots dormant (slow think,
            // sensor-only) and nothing drawn: past the fog end even the
            // frustum-visible stand-in cubes are culled.
            const bool lodEngaged =
                survivalRigBoxesEarly == 0 && survivalDormantEarly > 10;
            // Street props: all four district groups carry a healthy piece
            // count (paths, markings, rocks, trees, craters, wrecks) and the
            // AI robots wear the red visor paint.
            size_t propPieces = 0;
            for (const Building& props : game->propsBuildings) {
                propPieces += props.pieces.size();
            }
            int largeCount = 0;
            int heavyCount = 0;
            int standardCount = 0;
            for (const auto& bot : game->aiRobots) {
                switch (bot->build().robotClass) {
                    case RobotClass::Large: ++largeCount; break;
                    case RobotClass::Heavy: ++heavyCount; break;
                    case RobotClass::Standard: ++standardCount; break;
                }
            }
            const bool classMixOk = largeCount == 2 && heavyCount > 0 && standardCount > 0;
            const bool propsPlaced =
                game->propsBuildings.size() == 4 && propPieces > 400 &&
                game->aiRobots.front()->rig.build().colors.accent != 0x4da3ff;
            passed = validSpawns && rampClimb && anyMoved && lodEngaged &&
                     propsPlaced && classMixOk;
        } else {
            passed = anyMoved;
        }
        passed = passed && robotTexturesBound;
        TraceLog(LOG_INFO, "smoke: surfaceTextures=%d robotTexturesBound=%d",
                 surfaceTextures, robotTexturesBound);

    TraceLog(LOG_INFO,
                 "smoke: mode=%d ai=%d anyMoved=%d friendlyFire=%d spectator=%d "
                 "gameOver=%d playerHurt=%d playerHealth=%.0f playerShield=%.0f "
                 "primaryShield=%.0f primaryDist=%.1f allies=%d enemies=%d",
                 static_cast<int>(game->config.mode), aiCount, anyMoved,
                 game->smokeFriendlyFire_, game->smokeSpectatorEntered_,
                 game->gameOver, game->smokePlayerDamaged_, playerHealth,
                 playerShield, primaryShield, primaryDistance, aliveAllies,
              aliveEnemies);
        if (survivalSmokeArg) {
            TraceLog(LOG_INFO,
                     "survival-smoke: arena=%.0f buildings=%zu ai=%zu spawns=%d "
                     "rigBoxes=%d dormant=%d",
                     game->arena.size(), game->buildings.size(), game->aiRobots.size(),
                     game->aiSpawns.size(), survivalRigBoxesEarly,
                     survivalDormantEarly);
        }
        if (primary != nullptr) {
            TraceLog(LOG_INFO, "smoke: primaryAiState=%s",
                     aiStateName(primary->debugInfo().state));
        }
        if (jumpSmokeArg) {
            TraceLog(LOG_INFO, "jump-smoke-visual: jumpPeak=%.2f jumpjetPeak=%.2f",
                     jumpSmokePeak, jumpjetSmokePeak);
        }
        if (dashSmokeArg) {
            TraceLog(LOG_INFO,
                     "dash-smoke-visual: groundDash=%.2f groundBlend=%.3f airDash=%.2f "
                     "fuel=%.2f",
                     std::abs(dashGroundEndX - dashGroundStartX), dashGroundBlend,
                     std::abs(dashAirEndX - dashAirStartX), dashSmokeFuel);
        }
        if (citySmokeArg) {
            TraceLog(LOG_INFO, "city-smoke-visual: shots=%d", cityShotsTaken);
        }
        if (aimSmokeArg) {
            TraceLog(LOG_INFO,
                     "aim-smoke-visual: hipSwayPx=%.2f hipRoll=%.4f stepAbduct=%.3f "
                     "stepRoll=%.4f crouchAbduct=%.3f idleSwayPx=%.2f",
                     aimHipMaxSway, aimHipMaxRoll, aimStepMaxAbduct, aimStepMaxRoll,
                     aimCrouchMaxAbduct, aimIdleMaxSway);
        }
        game.reset();  // release GPU resources while the context is still live
        CloseWindow();
        return passed ? 0 : 1;
    }

    game.reset();
    CloseWindow();
    return 0;
}
