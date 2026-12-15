#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

#include "ai/AIRobot.hpp"
#include "ai/TacticalMap.hpp"
#include "core/DamageSystem.hpp"
#include "core/Input.hpp"
#include "core/LaserShot.hpp"
#include "core/MatchConfig.hpp"
#include "player/CameraController.hpp"
#include "player/PlayerRobot.hpp"
#include "raylib.h"
#include "ui/HUD.hpp"
#include "ui/MainMenu.hpp"
#include "ui/Reticle.hpp"
#include "ui/SkirmishMenu.hpp"
#include "weapons/LaserSystem.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/DebrisSystem.hpp"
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

constexpr int kShotFpFrame = kSmokeFrames - 20;
constexpr int kShotFpFireFrame = kShotFpFrame + 2;
constexpr int kShotEarlyFrame = kSmokeFrames - 60;
constexpr int kShotBeamFrame = kSmokeFrames - 1080;

constexpr Color kSkyColor{0x00, 0x00, 0x00, 255};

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
}  // namespace

struct Game {
    MatchConfig config;
    DamageSystem damageSystem;
    InputManager input;
    Arena arena;
    mutable LightingSystem lighting;
    StreetLightSystem streetLights{&lighting};
    DebrisSystem debrisSystem{damageSystem};

    std::vector<Building> buildings;
    TacticalMap tacticalMap;
    PlayerRobot player{damageSystem, &arena, &debrisSystem};
    std::vector<std::unique_ptr<AIRobot>> aiRobots;
    std::vector<AIRobot*> aiTargets;

    Camera3D camera{};
    CameraController cameraController{camera, player, input, arena, &aiTargets, &buildings};
    LaserSystem laserSystem{damageSystem, &arena};

    Reticle reticle;
    HUD hud;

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

    AIRobot* hudTargetAi_ = nullptr;
    AIRobot* spectatorAi_ = nullptr;
    bool spectating_ = false;

    explicit Game(MatchConfig matchConfig) : config(matchConfig.normalized()) {
        arena.init(&lighting);
        lighting.init();

        player.rig.setShader(lighting.getShader());
        debrisSystem.setShader(lighting.getShader());

        constexpr float kRowSpacing = 40.0f;
        constexpr float kPairGap = 8.0f;
        constexpr float kBuildingWidth = 14.0f;
        constexpr float kRowStartZ = -100.0f;
        constexpr int kRowCount = 5;
        constexpr float kPairOffsetX = (kPairGap + kBuildingWidth) * 0.5f;

        int buildingIndex = 0;
        for (int row = 0; row < kRowCount; ++row) {
            const float z = kRowStartZ + row * kRowSpacing;
            for (int pair = 0; pair < 2; ++pair) {
                const float x = (pair == 0) ? -kPairOffsetX : kPairOffsetX;
                buildings.push_back(createBuilding(
                    {x, 0.0f, z}, damageSystem, buildingIndex));
                ++buildingIndex;
            }
        }

        for (Building& building : buildings) {
            arena.addBuildingPieces(building.pieces);
        }

        // Street-lamp placement needs the building footprints so poles are not
        // generated inside facades.
        streetLights.init(arena.roads(), &arena);

        player.teamId = kPlayerTeam;
        configureSpawns();

        if (config.isDuel()) {
            player.yaw = 0.0f;
        } else {
            player.yaw = std::atan2(-playerSpawn.x, -playerSpawn.z);
        }
        player.position = playerSpawn;
        player.rig.position = player.position;
        player.rig.yaw = player.yaw;
        player.rig.pelvisYaw = player.yaw;

        tacticalMap.configure(&arena, &buildings);

        std::vector<SpawnPoint> spawns;
        spawns.push_back(SpawnPoint{playerSpawn, kPlayerTeam, true});
        for (int i = 0; i < config.aiCount(); ++i) {
            spawns.push_back(
                SpawnPoint{aiSpawns[static_cast<size_t>(i)], config.aiTeam(i), false});
        }

        aiRobots.reserve(static_cast<size_t>(config.aiCount()));
        aiTargets.reserve(static_cast<size_t>(config.aiCount()));
        for (int i = 0; i < config.aiCount(); ++i) {
            auto robot = std::make_unique<AIRobot>(damageSystem, &debrisSystem);
            const Vector3 spawn = aiSpawns[static_cast<size_t>(i)];
            robot->teamId = config.aiTeam(i);
            robot->position = spawn;
            robot->rig.position = spawn;
            robot->rig.yaw = robot->yaw;
            robot->rig.pelvisYaw = robot->yaw;
            robot->rig.setShader(lighting.getShader());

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
            aiRobots.push_back(std::move(robot));
            aiTargets.push_back(aiRobots.back().get());
        }

        for (AIRobot* robot : aiTargets) {
            robot->onFire([this, robot](const LaserShot& shot) {
                handleAiShot(*robot, shot);
            });
        }

        camera.position = Vector3{player.position.x, kRobotEyeHeight,
                                  player.position.z - 8.0f};
        camera.target = Vector3{player.position.x, kRobotEyeHeight,
                                player.position.z + 10.0f};
        camera.up = Vector3{0.0f, 1.0f, 0.0f};
        camera.fovy = kCameraFov;
        camera.projection = CAMERA_PERSPECTIVE;
        cameraController.yaw = player.yaw;

        damageSystem.addDeathListener([this](Damageable& entity) { onRobotDeath(entity); });
    }

    void configureSpawns() {
        aiSpawns.clear();

        if (config.isDuel()) {
            constexpr float kRowSpacing = 40.0f;
            constexpr float kPairGap = 8.0f;
            constexpr float kBuildingWidth = 14.0f;
            constexpr float kRowStartZ = -100.0f;
            constexpr float kPairOffsetX = (kPairGap + kBuildingWidth) * 0.5f;
            playerSpawn = {-kPairOffsetX - 6.0f, 0.0f, kRowStartZ - 20.0f};
            aiSpawns.push_back(
                {kPairOffsetX + 6.0f, 0.0f, kRowStartZ + 3 * kRowSpacing + 20.0f});
            return;
        }

        constexpr float kSouthZ = -124.0f;
        constexpr float kNorthZ = 88.0f;
        constexpr float kOffsets[] = {0.0f, -20.0f, 20.0f, -40.0f, 40.0f, -60.0f, 60.0f};

        if (config.isTeamMode()) {
            playerSpawn = {kOffsets[0], 0.0f, kSouthZ};
            for (int i = 0; i < config.alliedAiCount; ++i) {
                aiSpawns.push_back({kOffsets[i + 1], 0.0f, kSouthZ});
            }
            for (int i = 0; i < config.enemyAiCount; ++i) {
                aiSpawns.push_back({kOffsets[i], 0.0f, kNorthZ});
            }
            return;
        }

        const Vector3 ring[] = {
            {0.0f, 0.0f, -128.0f},   {96.0f, 0.0f, -96.0f},
            {128.0f, 0.0f, 0.0f},    {96.0f, 0.0f, 96.0f},
            {0.0f, 0.0f, 128.0f},    {-96.0f, 0.0f, 96.0f},
            {-128.0f, 0.0f, 0.0f},   {-96.0f, 0.0f, -96.0f},
        };
        playerSpawn = ring[0];
        for (int i = 0; i < config.ffaAiCount; ++i) {
            aiSpawns.push_back(ring[static_cast<size_t>(i + 1)]);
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

    std::vector<AiTargetSnapshot> buildTargets() const {
        std::vector<AiTargetSnapshot> targets;
        targets.reserve(aiRobots.size() + 1);
        targets.push_back(playerSnapshot());
        for (const auto& robot : aiRobots) {
            targets.push_back(robotSnapshot(*robot));
        }
        return targets;
    }

    std::vector<Vector3> robotPositions() const {
        std::vector<Vector3> positions;
        positions.reserve(aiRobots.size() + 1);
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
        bool aiDied = false;
        for (const auto& robot : aiRobots) {
            if (&entity == static_cast<Damageable*>(robot.get())) {
                aiDied = true;
                break;
            }
        }
        if (!playerDied && !aiDied) return;

        if (config.isDuel()) {
            if (playerDied) endMatch("AI WINS");
            else endMatch("YOU WIN");
            return;
        }

        if (config.isFfa()) {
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
        if (laserSystem.wouldHitFriendly(shot)) {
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

        const Vector3 muzzleLeft =
            cameraController.firstPerson ? player.rig.viewMuzzleWorld(true, camera)
                                         : player.rig.muzzleWorld(true);
        const Vector3 muzzleRight =
            cameraController.firstPerson ? player.rig.viewMuzzleWorld(false, camera)
                                         : player.rig.muzzleWorld(false);
        const Vector3 aim = aimOverride ? *aimOverride : cameraController.aimPoint;
        const bool leftArmAlive =
            !player.parts[static_cast<int>(RobotPart::ArmL)].destroyed;
        const bool rightArmAlive =
            !player.parts[static_cast<int>(RobotPart::ArmR)].destroyed;
        if (!leftArmAlive && !rightArmAlive) return;

        broadcastGunshot(player.position, player.teamId);

        std::vector<float> effectiveBefore;
        effectiveBefore.reserve(aiRobots.size());
        for (const auto& robot : aiRobots) {
            effectiveBefore.push_back(robot->totalPartsHealth() +
                                      damageSystem.getShield(*robot));
        }

        LaserShot shot{muzzleLeft, muzzleRight, aim, &player, leftArmAlive, rightArmAlive};
        laserSystem.fire(shot);

        for (size_t i = 0; i < aiRobots.size(); ++i) {
            AIRobot& robot = *aiRobots[i];
            const float effectiveAfter =
                robot.totalPartsHealth() + damageSystem.getShield(robot);
            if (effectiveAfter < effectiveBefore[i] - 1e-3f) {
                hudTargetAi_ = &robot;
                aiTargetTimer_ = kAiTargetLinger;
                if (smokeMode && robot.teamId == player.teamId) {
                    smokeFriendlyFire_ = true;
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
        hud.setJumpjetFuel(player.jumpjetFuel(), PlayerRobot::kJumpjetFuelMax,
                           player.jumpjetRegenerating());

        if (config.isTeamMode()) {
            const int alliesAlive =
                (playerAlive() ? 1 : 0) + aliveAiCount(kPlayerTeam);
            const int alliesTotal = 1 + config.alliedAiCount;
            const int enemiesAlive = aliveAiCount(kEnemyTeam);
            hud.setMatchStatus(true, true, alliesAlive, alliesTotal, enemiesAlive,
                               config.enemyAiCount, 0, 0);
        } else if (config.isFfa()) {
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
        if (!smokeMode) input.update();

        damageSystem.update(dt);
        cameraController.update(dt);

        if (playerAlive() && !spectating_) {
            player.update(dt, input, cameraController.yaw, cameraController.aimPoint);
        }

        playerFireCooldown_ = std::max(0.0f, playerFireCooldown_ - dt);
        if (!gameOver && playerAlive() && !spectating_ && input.fireHeld() &&
            playerFireCooldown_ <= 0.0f) {
            firePlayerVolley();
            playerFireCooldown_ = kPlayerFireCooldown;
        }

        aiTargetTimer_ = std::max(0.0f, aiTargetTimer_ - dt);
        if (aiTargetTimer_ <= 0.0f) hudTargetAi_ = nullptr;

        tacticalMap.refreshIfNeeded();

        if (!gameOver) {
            const std::vector<AiTargetSnapshot> targets = buildTargets();
            for (const auto& robot : aiRobots) {
                robot->update(dt, targets);
                if (gameOver) break;
            }
        }

        debrisSystem.update(dt, robotPositions());
        laserSystem.update(dt);

        reticle.update(cameraController.hitEnemy, cameraController.hitAlly);
        reticle.setFirstPerson(cameraController.firstPerson);
        hud.setPointerLocked(smokeMode || input.isPointerLocked());
        updateHud();
        jetFlamePhase_ += player.jumpjetActive() ? dt : 0.0f;
        lighting.update(dt);
        streetLights.update(dt);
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

    void draw() {
        BeginDrawing();
        ClearBackground(kSkyColor);

        lighting.beginLighting(camera);
        BeginMode3D(camera);

        arena.draw(&lighting);
        for (const Building& building : buildings) building.draw(&lighting);
        streetLights.draw();
        drawPlayerJumpjet();
        lighting.endWorldPass();

        player.draw();
        for (const auto& robot : aiRobots) robot->draw();

        debrisSystem.draw();
        laserSystem.draw();

        if (cameraController.firstPerson) player.rig.drawFirstPerson(camera);
        if (aiDebug) {
            for (const auto& robot : aiRobots) robot->drawDebug3D();
        }

        EndMode3D();
        lighting.endLighting();

        reticle.draw();
        hud.draw();
        if (aiDebug) {
            if (const AIRobot* focus = debugFocusAi()) focus->drawDebugHud();
        }
        EndDrawing();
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

    bool jumpArc = false;
    bool jumpjetThrust = false;
    bool jumpjetFuelDelay = false;
    bool oneLegJump = false;
    bool oneLegNoJet = false;
    bool noLegsNoJump = false;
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

        game.tacticalMap.refreshIfNeeded();
        const std::vector<AiTargetSnapshot> targets = game.buildTargets();
        shooter->update(kSmokeDelta, targets);
        aiReposition = shooter->debugInfo().state == AiState::Reposition &&
                       shooter->debugInfo().shotBlocked;

        const Vector3 shooterChest{0.0f, 2.0f, -30.0f};
        const Vector3 enemyChest{0.0f, 2.0f, -52.0f};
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

    passed = glassBlocked && destroyedGlassOpen && aiReposition && guardBlocked &&
             allyUnharmed && allyCleared && enemyHit && jumpArc && jumpjetThrust &&
             jumpjetFuelDelay && oneLegJump && oneLegNoJet && noLegsNoJump;

    TraceLog(LOG_INFO,
             "combat-smoke: glassBlocked=%d destroyedGlassOpen=%d aiReposition=%d "
             "guardBlocked=%d allyUnharmed=%d allyCleared=%d enemyHit=%d",
             glassBlocked, destroyedGlassOpen, aiReposition, guardBlocked, allyUnharmed,
             allyCleared, enemyHit);
    TraceLog(LOG_INFO,
             "jump-smoke: arc=%d jumpjetThrust=%d fuelDelay=%d oneLegJump=%d "
             "oneLegNoJet=%d noLegsNoJump=%d",
             jumpArc, jumpjetThrust, jumpjetFuelDelay, oneLegJump, oneLegNoJet,
             noLegsNoJump);
    return passed;
}

}  // namespace

int main(int argc, char** argv) {
    std::optional<MatchConfig> smokeConfig;
    bool aiDebugArg = false;
    bool combatSmokeArg = false;
    bool jumpSmokeArg = false;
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
        } else if (std::strcmp(argv[i], "--ai-debug") == 0) {
            aiDebugArg = true;
        }
    }

    InitWindow(kWindowWidth, kWindowHeight, "FPS Robot Duel");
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
    MatchConfig activeConfig = MatchConfig::duel();
    std::optional<Game> game;
    const bool smoke = smokeConfig.has_value();
    const int smokeStartFrames =
        smoke && !smokeConfig->isDuel() ? kSkirmishSmokeFrames : kSmokeFrames;
    int smokeFrames = smokeStartFrames;
    float jumpSmokePeak = 0.0f;
    float jumpjetSmokePeak = 0.0f;

    if (smoke) {
        activeConfig = *smokeConfig;
        game.emplace(activeConfig);
        game->smokeMode = true;
        game->aiDebug = aiDebugArg;
        screen = Screen::Game;
    }

    while (!WindowShouldClose()) {
        if (screen == Screen::Main) {
            const MainMenuAction action = menu.update();
            if (action == MainMenuAction::NewGame) {
                activeConfig = MatchConfig::duel();
                game.emplace(activeConfig);
                game->aiDebug = aiDebugArg;
                screen = Screen::Game;
                continue;
            }
            if (action == MainMenuAction::Skirmish) {
                screen = Screen::Skirmish;
                continue;
            }

            BeginDrawing();
            ClearBackground(kSkyColor);
            menu.draw();
            EndDrawing();
            continue;
        }

        if (screen == Screen::Skirmish) {
            const SkirmishAction action = skirmishMenu.update();
            if (action == SkirmishAction::Start) {
                activeConfig = skirmishMenu.config();
                game.emplace(activeConfig);
                game->aiDebug = aiDebugArg;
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

        if (IsKeyPressed(KEY_F3)) game->aiDebug = !game->aiDebug;

        int smokeElapsed = 0;
        if (smoke) {
            smokeElapsed = smokeStartFrames - smokeFrames;
            if (jumpSmokeArg) {
                game->cameraController.firstPerson = false;
                const bool jumpEdge = smokeElapsed == 60 || smokeElapsed == 82;
                const bool jumpHeld = smokeElapsed >= 60 && smokeElapsed < 150;
                game->input.setJumpState(jumpEdge, jumpHeld);
            }
        }

        if (!game->gameOver) {
            game->frame(smoke ? kSmokeDelta
                              : std::min(GetFrameTime(), kMaxFrameDelta));
        }
        game->draw();

        if (smoke) {
            if (jumpSmokeArg) {
                if (smokeElapsed <= 82) {
                    jumpSmokePeak = std::max(jumpSmokePeak, game->player.position.y);
                }
                if (smokeElapsed >= 82) {
                    jumpjetSmokePeak = std::max(jumpjetSmokePeak, game->player.position.y);
                }
                if (smokeElapsed == 78) TakeScreenshot("smoke-jump.png");
                if (smokeElapsed == 125) TakeScreenshot("smoke-jumpjet.png");
            }
            if (smokeFrames == smokeStartFrames - kSmokeFriendlyFireDelay &&
                game->config.isTeamMode() && !game->gameOver) {
                if (AIRobot* ally = game->firstLivingAlly()) {
                    const Vector3 aim =
                        Vector3Add(ally->position, Vector3{0.0f, 2.0f, 0.0f});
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
                    const Vector3 aim =
                        Vector3Add(target->rig.position, Vector3{0.0f, 2.0f, 0.0f});
                    game->firePlayerVolley(&aim);
                    TraceLog(LOG_INFO,
                             "smoke: forced shot, beams=%d aim=(%.1f,%.1f,%.1f)",
                             static_cast<int>(game->laserSystem.beamCount()), aim.x, aim.y,
                             aim.z);
                }
            }
            if (game->smokeAiBeamFrames_ > 0 && --game->smokeAiBeamFrames_ == 0) {
                TakeScreenshot("smoke-ai-beam.png");
                game->smokeAiBeamDone_ = true;
            }
            if (smokeFrames == kShotFpFrame) TakeScreenshot("smoke-fp.png");
            if (smokeFrames == kShotEarlyFrame) TakeScreenshot("smoke-early.png");
            if (smokeFrames == kShotBeamFrame) TakeScreenshot("smoke-beam.png");
            if (--smokeFrames <= 0) break;
            continue;
        }

        const HudGameOverAction action = game->hud.consumeGameOverAction();
        if (action == HudGameOverAction::Restart) {
            game.emplace(activeConfig);
            game->aiDebug = aiDebugArg;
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

        bool passed = false;
        if (jumpSmokeArg) {
            passed = jumpSmokePeak > 1.30f && jumpSmokePeak < 1.60f &&
                     jumpjetSmokePeak > 3.0f;
        } else if (game->config.isDuel()) {
            passed = primaryMoved && game->smokePlayerDamaged_;
        } else if (game->config.isTeamMode()) {
            passed = anyMoved && game->smokeFriendlyFire_ && game->smokeSpectatorEntered_;
        } else {
            passed = anyMoved;
        }

        TraceLog(LOG_INFO,
                 "smoke: mode=%d ai=%d anyMoved=%d friendlyFire=%d spectator=%d "
                 "gameOver=%d playerHurt=%d playerHealth=%.0f playerShield=%.0f "
                 "primaryShield=%.0f primaryDist=%.1f allies=%d enemies=%d",
                 static_cast<int>(game->config.mode), aiCount, anyMoved,
                 game->smokeFriendlyFire_, game->smokeSpectatorEntered_,
                 game->gameOver, game->smokePlayerDamaged_, playerHealth,
                 playerShield, primaryShield, primaryDistance, aliveAllies,
                 aliveEnemies);
        if (primary != nullptr) {
            TraceLog(LOG_INFO, "smoke: primaryAiState=%s",
                     aiStateName(primary->debugInfo().state));
        }
        if (jumpSmokeArg) {
            TraceLog(LOG_INFO, "jump-smoke-visual: jumpPeak=%.2f jumpjetPeak=%.2f",
                     jumpSmokePeak, jumpjetSmokePeak);
        }
        game.reset();  // release GPU resources while the context is still live
        CloseWindow();
        return passed ? 0 : 1;
    }

    game.reset();
    CloseWindow();
    return 0;
}
