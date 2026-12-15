/**
 * main.cpp — game shell for FPS Robot Duel (C++ / raylib port of src/main.js).
 *
 * The main menu shows first; once New Game is clicked it builds every
 * subsystem and starts the render loop:
 *
 *   raylib window + Camera3D
 *     -> DamageSystem + InputManager (WASD, mouse deltas, cursor lock)
 *     -> Arena (ground + roads + grass + boundary walls + collision)
 *     -> LightingSystem (PBR + VSM shadows + point lights + starfield sky)
 *     -> DebrisSystem (rubble chunks spawned when building pieces die)
 *     -> 8 buildings in 4 rows of 2 (variable height, detailed, destructible)
 *     -> PlayerRobot (registered with DamageSystem, sectional health)
 *     -> CameraController (FPS camera + center-screen aim raycast)
 *     -> LaserSystem (instant-hit beams, resolved against DamageSystem)
 *     -> AIRobot (tactical AI with cover, flanking; fire pulses call laserSystem)
 *     -> Reticle + HUD (2D overlays)
 *
 * Per frame: update shields, input, camera, player (fed aim + input), AI, lasers,
 * reticle (red when the aim ray hits the AI), and the HUD (sectional health
 * and shields straight from DamageSystem). Shields absorb damage before body
 * sections and recharge after 10s without taking damage. Holding a locked
 * left click fires the player's lasers at the camera's aim point on a fixed
 * cooldown.
 *
 * When DamageSystem reports a robot death the simulation stops, the cursor
 * is released, and the HUD shows the winner.
 *
 * `--smoke` runs a scripted headless match (no menu, no input) for a few
 * seconds to verify the whole pipeline, then exits 0/1. `--ai-debug` starts
 * with the AI diagnostics overlay enabled (F3 toggles it at any time).
 */

#include <algorithm>
#include <cstring>
#include <optional>

#include "ai/AIRobot.hpp"
#include "core/DamageSystem.hpp"
#include "core/Input.hpp"
#include "core/LaserShot.hpp"
#include "player/CameraController.hpp"
#include "player/PlayerRobot.hpp"
#include "raylib.h"
#include "ui/HUD.hpp"
#include "ui/MainMenu.hpp"
#include "ui/Reticle.hpp"
#include "weapons/LaserSystem.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/DebrisSystem.hpp"
#include "world/LightingSystem.hpp"

namespace {
    /** Vertical field of view of the game camera (degrees). */
    constexpr float kCameraFov = 70.0f;
    /** Clamp for the frame delta so a paused/minimized window can't teleport robots. */
    constexpr float kMaxFrameDelta = 0.1f;
    /** Deterministic step used by smoke runs (identical result at any frame rate). */
    constexpr float kSmokeDelta = 1.0f / 60.0f;
    /**
     * Smoke-run length in frames (28s at the fixed 60 Hz smoke step). The AI must
     * path around the city block, reach laser range and land a burst before any
     * player damage can register; a shorter run can end before it fires.
     */
    constexpr int kSmokeFrames = 1680;

    /** Window size. */
    constexpr int kWindowWidth = 1280;
    constexpr int kWindowHeight = 720;

    /** Minimum seconds between player volleys while the trigger is held. */
    constexpr float kPlayerFireCooldown = 0.2f;

    /** Seconds the AI target panel lingers after the last player hit on it. */
    constexpr float kAiTargetLinger = 4.0f;

    // Diagnostic screenshots (frames counted down from kSmokeFrames).
    constexpr int kShotFpFrame = kSmokeFrames - 20;      // first-person viewmodel capture
    constexpr int kShotFpFireFrame = kShotFpFrame + 2;   // fire once the FP camera is live
    constexpr int kShotEarlyFrame = kSmokeFrames - 60;   // third-person spawn view
    constexpr int kShotBeamFrame = kSmokeFrames - 1080;  // forced shot at +18s

    /** Scene background (pure black night sky). */
    constexpr Color kSkyColor{0x00, 0x00, 0x00, 255};
}  // namespace

/**
 * Every subsystem of one match, wired exactly like buildGame() in the JS
 * shell. Constructed only after the menu's New Game is clicked (member order
 * = construction order = JS wiring order).
 */
struct Game {
    DamageSystem damageSystem;
    InputManager input;
    Arena arena;
    mutable LightingSystem lighting;
    DebrisSystem debrisSystem{damageSystem};

    // City block: 4 rows × 2 buildings per row.
    // Row spacing: 40 units. Pair spacing: 8 units.
    // Building footprint: ~14×14 (with foundation).
    // DebrisSystem is constructed BEFORE the buildings (member order), so its
    // death listener fires before anything else observes a piece death.
    std::vector<Building> buildings;
    PlayerRobot player{damageSystem, &arena, &debrisSystem};
    AIRobot aiRobot{damageSystem, &debrisSystem};

    Camera3D camera{};
    CameraController cameraController{camera, player, input, arena, &aiRobot, &buildings};
    LaserSystem laserSystem{damageSystem, &arena};

    // UI overlays (2D).
    Reticle reticle;
    HUD hud;

    Vector3 playerSpawn{};
    Vector3 aiSpawn{};

    bool gameOver = false;
    /** Test hook: smoke runs hide the pointer-lock hint for clean captures. */
    bool smokeMode = false;
    /** F3 / --ai-debug: draw the tactical AI's state, path and cover points. */
    bool aiDebug = false;
    /** Countdown to the next held-fire volley (seconds). */
    float playerFireCooldown_ = 0.0f;
    /** Linger timer for the AI target panel (refreshed by player hits on it). */
    float aiTargetTimer_ = 0.0f;
    /** Smoke only: frames to wait before capturing an AI beam (0 = idle). */
    int smokeAiBeamFrames_ = 0;
    bool smokeAiBeamDone_ = false;
    /** Smoke only: the AI has damaged the player's shield or body. */
    bool smokePlayerDamaged_ = false;

    Game() {
        // Initialize arena (generates roads, grass patches, boundary walls)
        arena.init(&lighting);

        // Initialize lighting system (loads shaders, creates shadow FBO, sky dome)
        lighting.init();

        // Configure lighting for night city atmosphere
        lighting.setDirLight({-0.3f, -1.0f, -0.2f}, {0.25f, 0.3f, 0.4f}, 0.12f);
        lighting.setAmbient({0.04f, 0.04f, 0.06f}, 1.0f);

        // --- Generate 4 rows × 2 buildings city block ---
        // Row Z positions: -100, -60, -20, +20 (40 unit spacing)
        // Pair X positions: offset by ±(pairGap/2 + buildingWidth/2) from center
        constexpr float kRowSpacing = 40.0f;
        constexpr float kPairGap = 8.0f;      // distance between the two buildings in a row
        constexpr float kBuildingWidth = 14.0f;  // 12 building + ~2 foundation extra
        constexpr float kRowStartZ = -100.0f;
        constexpr float kPairOffsetX = (kPairGap + kBuildingWidth) * 0.5f;  // ~11.0

        int buildingIndex = 0;
        for (int row = 0; row < 4; ++row) {
            const float z = kRowStartZ + row * kRowSpacing;
            for (int pair = 0; pair < 2; ++pair) {
                const float x = (pair == 0) ? -kPairOffsetX : kPairOffsetX;
                buildings.push_back(createBuilding(
                    {x, 0.0f, z}, damageSystem, &lighting, buildingIndex));
                ++buildingIndex;
            }
        }

        // Register each building's standing pieces as movement obstacles
        for (Building& building : buildings) {
            arena.addBuildingPieces(building.pieces);
        }

        // --- Spawn positions (SW and NE corners of the city) ---
        // Player at SW: near row 0, left building
        playerSpawn = {-kPairOffsetX - 6.0f, 0.0f, kRowStartZ - 20.0f};
        player.position = playerSpawn;
        player.rig.position = player.position;
        player.rig.pelvisYaw = player.yaw;

        // AI at NE: near row 3, right building
        aiSpawn = {kPairOffsetX + 6.0f, 0.0f, kRowStartZ + 3 * kRowSpacing + 20.0f};
        aiRobot.position = aiSpawn;
        aiRobot.yaw = std::atan2(player.position.x - aiRobot.position.x,
                                 player.position.z - aiRobot.position.z);
        aiRobot.rig.position = aiRobot.position;
        aiRobot.rig.yaw = aiRobot.yaw;
        aiRobot.rig.pelvisYaw = aiRobot.yaw;

        // Navigation/LOS need the finished building list. TacticalMap rebuilds
        // its grid once and then again whenever a ground blocker is destroyed.
        aiRobot.setWorld(&arena, &buildings);
        aiRobot.setSearchAnchor(playerSpawn);

        // Camera: 70° fov, positioned behind the player at their spawn.
        camera.position = Vector3{player.position.x, kRobotEyeHeight, player.position.z - 8.0f};
        camera.target = Vector3{player.position.x, kRobotEyeHeight, player.position.z + 10.0f};
        camera.up = Vector3{0.0f, 1.0f, 0.0f};
        camera.fovy = kCameraFov;
        camera.projection = CAMERA_PERSPECTIVE;

        // The AI's tactical fire intents become real lasers aimed at the
        // current target point — without this the AI can never shoot back.
        aiRobot.onFire([this](const LaserShot& shot) {
            // Damage can land on the shield or any body section; compare the
            // total effective health so a shield-only hit still registers.
            const float effectiveBefore =
                player.totalPartsHealth() + damageSystem.getShield(player);
            laserSystem.fire(shot);
            const float effectiveAfter =
                player.totalPartsHealth() + damageSystem.getShield(player);
            const bool hitPlayer = effectiveAfter < effectiveBefore - 1e-3f;
            if (smokeMode && hitPlayer) smokePlayerDamaged_ = true;
            if (smokeMode && hitPlayer && !smokeAiBeamDone_ && smokeAiBeamFrames_ == 0) {
                // Capture on the next frame so the screenshot is not empty
                // (TakeScreenshot reads the previous back buffer). Only capture
                // a shot that actually reached the player; early shots can be
                // blocked by buildings between the AI and the player.
                smokeAiBeamFrames_ = 2;
            }
        });

        // End the match when a ROBOT dies (deaths of building pieces and
        // debris chunks are ignored).
        damageSystem.addDeathListener([this](Damageable& entity) {
            if (gameOver) return;
            if (&entity != static_cast<Damageable*>(&player) &&
                &entity != static_cast<Damageable*>(&aiRobot)) {
                return;
            }
            gameOver = true;
            const bool playerWon = &entity != static_cast<Damageable*>(&player);
            hud.showGameOver(playerWon ? "YOU WIN" : "AI WINS");
            input.releasePointerLock();  // give the mouse back to the user
        });
    }

    /**
     * Fire one volley (one beam per surviving arm) at the current aim point.
     * Uses the visible first-person viewmodel muzzles while in first person.
     * Damaging the AI marks it as targeted for the HUD's health panel.
     * @param aimOverride test hook: fire at a scripted point instead.
     */
    void firePlayerVolley(const Vector3* aimOverride = nullptr) {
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
        LaserShot shot{muzzleLeft, muzzleRight, aim, &player, leftArmAlive, rightArmAlive};
        if (leftArmAlive || rightArmAlive) aiRobot.notifyPlayerShot(player.position);

        // Target the AI when this volley actually damages its shield or any
        // body section.
        const float aiPartsBefore = aiRobot.totalPartsHealth();
        const float aiShieldBefore = damageSystem.getShield(aiRobot);
        laserSystem.fire(shot);
        if (aiRobot.totalPartsHealth() < aiPartsBefore - 1e-3f ||
            damageSystem.getShield(aiRobot) < aiShieldBefore - 1e-3f) {
            aiTargetTimer_ = kAiTargetLinger;
        }
    }

    /** One simulated frame: shields -> input -> player -> AI -> debris -> lasers. */
    void frame(float dt) {
        // Smoke runs must be reproducible: ignore live keyboard/mouse state so
        // a stray click cannot lock the pointer or change the player's aim.
        if (!smokeMode) input.update();

        // Shield recharge runs once per simulated frame. A hit later this frame
        // resets the no-damage timer, so the 10s delay starts from the hit.
        damageSystem.update(dt);

        // Camera first: integrates mouse look and refreshes aimPoint/hitEnemy,
        // which the player rig and the firing handler both consume.
        cameraController.update(dt);
        player.update(dt, input, cameraController.yaw, cameraController.aimPoint);

        // Hold the trigger to keep firing volleys at a fixed cooldown. Firing
        // after the camera/player update means FP muzzles use this frame's
        // camera and TP muzzles use this frame's arm pose. The click that
        // acquires pointer lock only locks (InputManager handles that), so the
        // first shot always comes from a locked click.
        playerFireCooldown_ = std::max(0.0f, playerFireCooldown_ - dt);
        if (!gameOver && input.fireHeld() && playerFireCooldown_ <= 0.0f) {
            firePlayerVolley();
            playerFireCooldown_ = kPlayerFireCooldown;
        }
        // The AI target panel fades out when nothing hits the AI for a while.
        aiTargetTimer_ = std::max(0.0f, aiTargetTimer_ - dt);

        // The tactical brain runs on the game thread and receives read-only
        // snapshots. It may pulse onFire, which resolves lasers immediately.
        const AiPlayerSnapshot playerState{
            player.position,
            cameraController.yaw,
            cameraController.aimDirection,
            player.health,
            player.maxHealth,
            damageSystem.getShield(player),
            player.maxShield,
            !damageSystem.isAlive(player),
        };
        aiRobot.update(dt, playerState);
        // Rubble: tumble, bounce, despawn on robot contact. Runs before the
        // render so newly spawned chunks (piece deaths this frame) start moving.
        debrisSystem.update(dt, player.position, aiRobot.rig.position);
        laserSystem.update(dt);  // beam fade-out

        // Crosshair tint: red while the camera raycast is hitting the AI.
        reticle.update(cameraController.hitEnemy);
        reticle.setFirstPerson(cameraController.firstPerson);
        // "CLICK TO PLAY" hint tracks cursor-lock state (mouse look only works
        // while the window owns the pointer).
        hud.setPointerLocked(smokeMode || input.isPointerLocked());

        // Health diagrams read the robots' sectional vitals; the AI panel is
        // visible while the AI stays targeted (recently damaged by the player).
        hud.update(player.parts, damageSystem.getShield(player), player.maxShield,
                   aiRobot.parts, damageSystem.getShield(aiRobot), aiRobot.maxShield,
                   aiTargetTimer_ > 0.0f);

        // Update lighting (point light flicker)
        lighting.update(dt);
    }

    /** Draw one frame: 3D world with lighting, then 2D overlays. */
    void draw() const {
        BeginDrawing();
        ClearBackground(kSkyColor);

        // Render sky (simple black background)
        lighting.drawSky();

        // Begin lighting pass
        lighting.beginLighting(camera);

        BeginMode3D(camera);

        // Draw arena (ground, roads, grass, boundary walls) with lighting
        arena.draw(&lighting);

        // Draw buildings with lighting
        for (const Building& building : buildings) building.draw(&lighting);

        // Draw robots (using their own materials with default shader)
        player.draw();
        aiRobot.draw();

        // Draw debris (unlit for now)
        debrisSystem.draw();

        // Draw laser beams (emissive)
        laserSystem.draw();

        if (cameraController.firstPerson) player.rig.drawFirstPerson(camera);
        if (aiDebug) aiRobot.drawDebug3D();

        EndMode3D();
        lighting.endLighting();

        reticle.draw();
        hud.draw();
        if (aiDebug) aiRobot.drawDebugHud();
        EndDrawing();
    }
};

int main(int argc, char** argv) {
    bool smoke = false;
    bool aiDebugArg = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke") == 0) smoke = true;
        else if (std::strcmp(argv[i], "--ai-debug") == 0) aiDebugArg = true;
    }

    InitWindow(kWindowWidth, kWindowHeight, "FPS Robot Duel");
    SetTargetFPS(60);

    MainMenu menu;
    std::optional<Game> game;
    int smokeFrames = kSmokeFrames;

    while (!WindowShouldClose()) {
        if (!game) {
            if (smoke) {
                game.emplace();  // smoke skips the menu and starts immediately
                game->smokeMode = true;
                game->aiDebug = aiDebugArg;
                continue;
            }
            if (menu.update()) {
                game.emplace();  // New Game clicked
                game->aiDebug = aiDebugArg;
            }
            BeginDrawing();
            ClearBackground(kSkyColor);
            menu.draw();
            EndDrawing();
            continue;
        }

        if (IsKeyPressed(KEY_F3)) game->aiDebug = !game->aiDebug;

        if (!game->gameOver) {
            game->frame(smoke ? kSmokeDelta : std::min(GetFrameTime(), kMaxFrameDelta));
        }
        game->draw();  // after a robot death the scene freezes under the overlay

        if (smoke) {
            // Third-person view so the player rig participates in screenshots.
            // First person is armed three frames before the FP capture so the
            // camera is already FP when the FP volley fires: TakeScreenshot can
            // read the previous back buffer on some drivers, so both the
            // capture frame and the two before it must be FP.
            game->cameraController.firstPerson =
                (smokeFrames == kShotFpFrame + 1 || smokeFrames == kShotFpFrame + 2 ||
                 smokeFrames == kShotFpFrame + 3);
            // Fire a volley once the FP camera is live; the beam is still bright
            // in the lagged capture buffer two frames later.
            if (smokeFrames == kShotFpFireFrame) game->firePlayerVolley();
            // Force a scripted player shot so a beam is guaranteed on screen.
            // Aim at the AI's torso (not the empty-space fallback, which points
            // above the camera in third person). Fired a few frames early so
            // the beam survives a one-frame screenshot lag.
            if (smokeFrames == kShotBeamFrame + 4) {
                const Vector3 aim = Vector3Add(game->aiRobot.rig.position,
                                               Vector3{0.0f, 2.0f, 0.0f});
                game->firePlayerVolley(&aim);
                TraceLog(LOG_INFO, "smoke: forced shot, beams=%d aim=(%.1f,%.1f,%.1f)",
                         static_cast<int>(game->laserSystem.beamCount()), aim.x, aim.y,
                         aim.z);
                TraceLog(LOG_INFO, "smoke: camera pos=(%.1f,%.1f,%.1f) yaw=%.2f pitch=%.2f fp=%d",
                         game->camera.position.x, game->camera.position.y,
                         game->camera.position.z, game->cameraController.yaw,
                         game->cameraController.pitch,
                         static_cast<int>(game->cameraController.firstPerson));
            }
            // Capture an AI shot one frame after it lands (see above).
            if (game->smokeAiBeamFrames_ > 0 && --game->smokeAiBeamFrames_ == 0) {
                TakeScreenshot("smoke-ai-beam.png");
                game->smokeAiBeamDone_ = true;
            }
            // raylib resolves screenshot names against the working directory.
            if (smokeFrames == kShotFpFrame) TakeScreenshot("smoke-fp.png");
            if (smokeFrames == kShotEarlyFrame) TakeScreenshot("smoke-early.png");
            if (smokeFrames == kShotBeamFrame) TakeScreenshot("smoke-beam.png");
            if (--smokeFrames <= 0) break;
        }
    }

    // Smoke verification: the AI must have left its spawn and damaged the
    // player's shield or body.
    if (smoke && game) {
        const bool aiMoved =
            Vector3Distance(game->aiRobot.rig.position, game->aiSpawn) > 1.0f;
        const bool playerHurt = game->smokePlayerDamaged_;
        const float playerHealth = game->damageSystem.getHealth(game->player);
        const float playerShield = game->damageSystem.getShield(game->player);
        const float aiShield = game->damageSystem.getShield(game->aiRobot);
        const float dist = Vector3Distance(
            Vector3{game->aiRobot.rig.position.x, 0, game->aiRobot.rig.position.z},
            Vector3{game->player.position.x, 0, game->player.position.z});
        TraceLog(LOG_INFO,
                 "smoke: aiMoved=%d playerHurt=%d playerHealth=%.0f playerShield=%.0f "
                 "aiShield=%.0f aiDist=%.1f aiState=%s",
                 aiMoved, playerHurt, playerHealth, playerShield, aiShield, dist,
                 aiStateName(game->aiRobot.debugInfo().state));
        CloseWindow();
        return (aiMoved && playerHurt) ? 0 : 1;
    }

    CloseWindow();
    return 0;
}