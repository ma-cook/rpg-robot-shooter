/**
 * main.cpp — game shell for FPS Robot Duel (C++ / raylib port of src/main.js).
 *
 * The main menu shows first; once New Game is clicked it builds every
 * subsystem and starts the render loop:
 *
 *   raylib window + Camera3D
 *     -> shared::State (lock-free AI bridge) + DamageSystem
 *     -> InputManager (WASD, mouse deltas, cursor lock)
 *     -> Arena (ground/walls/obstacles + collision)
 *     -> DebrisSystem (rubble chunks spawned when building pieces die)
 *     -> 4 destructible buildings (pieces registered with DamageSystem so
 *        lasers destroy individual pieces; standing pieces are pushed into
 *        the arena's AABB obstacle list)
 *     -> PlayerRobot (registered with DamageSystem, publishes to the buffer)
 *     -> CameraController (FPS camera + center-screen aim raycast)
 *     -> LaserSystem (instant-hit beams, resolved against DamageSystem)
 *     -> AIRobot (spawns the AI worker thread; its fire pulses call
 *        laserSystem.fire)
 *     -> Reticle + HUD (2D overlays)
 *
 * Per frame: update input camera, player (fed aim + input), AI, lasers,
 * reticle (red when the aim ray hits the AI), and the HUD (health straight
 * from DamageSystem). Holding a locked left click fires the player's lasers
 * at the camera's aim point on a fixed cooldown.
 *
 * When DamageSystem reports a robot death the simulation stops, the cursor
 * is released, and the HUD shows the winner.
 *
 * `--smoke` runs a scripted headless match (no menu, no input) for a few
 * seconds to verify the whole pipeline, then exits 0/1.
 */

#include <algorithm>
#include <cstring>
#include <optional>

#include "ai/AIRobot.hpp"
#include "core/DamageSystem.hpp"
#include "core/Input.hpp"
#include "core/LaserShot.hpp"
#include "core/SharedState.hpp"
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

namespace {
/** Vertical field of view of the game camera (degrees). */
constexpr float kCameraFov = 70.0f;
/** Clamp for the frame delta so a paused/minimized window can't teleport robots. */
constexpr float kMaxFrameDelta = 0.1f;
/** Window size. */
constexpr int kWindowWidth = 1280;
constexpr int kWindowHeight = 720;
/**
 * Smoke-run length in frames (~16s at 60fps). The AI hunts from 80 units out
 * at 6.5/s, and its beams stay blocked by the low z=-28 wall until it strafes
 * wide in the orbit zone (~12s) — so a shorter run would report no damage.
 */
constexpr int kSmokeFrames = 950;

/** Minimum seconds between player volleys while the trigger is held. */
constexpr float kPlayerFireCooldown = 0.2f;

// Diagnostic screenshots (frames counted down from kSmokeFrames).
constexpr int kShotFpFrame = 930;     // first-person viewmodel + beams capture
constexpr int kShotFpFireFrame = kShotFpFrame + 2;  // fire once the FP camera is live
constexpr int kShotEarlyFrame = 890;  // spawns, third person
constexpr int kShotBeamFrame = 250;   // one frame after a forced player shot

/** Scene background (JS: 0x0b0e14). */
constexpr Color kSkyColor{0x0b, 0x0e, 0x14, 255};
}  // namespace

/**
 * Every subsystem of one match, wired exactly like buildGame() in the JS
 * shell. Constructed only after the menu's New Game is clicked (member order
 * = construction order = JS wiring order).
 */
struct Game {
    shared::State shared;
    shared::Writer writer{shared};
    DamageSystem damageSystem;
    InputManager input;
    Arena arena;
    DebrisSystem debrisSystem{damageSystem};

    // Four buildings with 180° rotational symmetry (swap (x, z) signs),
    // placed between the spawns and clear of every fixed obstacle box, of
    // both robots' spawn points and of the fire line down the map center.
    // DebrisSystem is constructed BEFORE the buildings (member order), so its
    // death listener fires before anything else observes a piece death.
    Building buildings[4] = {
        createBuilding({-32, 0, -20}, damageSystem),
        createBuilding({32, 0, 20}, damageSystem),
        createBuilding({-14, 0, 30}, damageSystem),
        createBuilding({14, 0, -30}, damageSystem),
    };
    PlayerRobot player{writer, damageSystem, &arena};
    AIRobot aiRobot{shared, damageSystem};

    Camera3D camera{};
    CameraController cameraController{camera, player, input, arena, &aiRobot};
    LaserSystem laserSystem{damageSystem, &arena};

    // UI overlays (2D).
    Reticle reticle;
    HUD hud;

    bool gameOver = false;
    /** Test hook: smoke runs hide the pointer-lock hint for clean captures. */
    bool smokeMode = false;
    /** Countdown to the next held-fire volley (seconds). */
    float playerFireCooldown_ = 0.0f;
    /** Smoke only: frames to wait before capturing an AI beam (0 = idle). */
    int smokeAiBeamFrames_ = 0;
    bool smokeAiBeamDone_ = false;

    Game() {
        // Register each building's standing pieces as movement obstacles
        // (JS: arena.addBuildingPieces right after the buildings are built).
        for (Building& building : buildings) {
            arena.addBuildingPieces(building.pieces);
        }

        // Camera: 70° fov (near/far planes use raylib's defaults).
        camera.position = Vector3{0.0f, kRobotEyeHeight, -40.0f};
        camera.target = Vector3{0.0f, kRobotEyeHeight, 0.0f};
        camera.up = Vector3{0.0f, 1.0f, 0.0f};
        camera.fovy = kCameraFov;
        camera.projection = CAMERA_PERSPECTIVE;

        // The AI's firing pulses (from the worker) become real lasers aimed
        // at the worker's target point — without this the AI can never shoot back.
        aiRobot.onFire([this](const LaserShot& shot) {
            const float healthBefore = damageSystem.getHealth(player);
            laserSystem.fire(shot);
            const bool hitPlayer = damageSystem.getHealth(player) < healthBefore;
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
     * Fire one volley (one beam per arm) at the current aim point. Uses the
     * visible first-person viewmodel muzzles while in first person.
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
        const LaserShot shot{muzzleLeft, muzzleRight, aim, &player};
        laserSystem.fire(shot);
    }

    /** One simulated frame: input -> camera -> player -> AI -> debris -> lasers. */
    void frame(float dt) {
        input.update();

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

        aiRobot.update(dt);  // polls the worker; may pulse onFire -> laserSystem.fire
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

        // Health bars read straight from the DamageSystem registry.
        hud.update(damageSystem.getHealth(player), damageSystem.getHealth(aiRobot));
    }

    /** Draw one frame: 3D world, then 2D overlays. */
    void draw() const {
        BeginDrawing();
        ClearBackground(kSkyColor);

        BeginMode3D(camera);
        arena.draw();
        for (const Building& building : buildings) building.draw();
        player.draw();
        aiRobot.draw();
        debrisSystem.draw();
        laserSystem.draw();
        if (cameraController.firstPerson) player.rig.drawFirstPerson(camera);
        EndMode3D();

        reticle.draw();
        hud.draw();
        EndDrawing();
    }
};

int main(int argc, char** argv) {
    const bool smoke = argc > 1 && std::strcmp(argv[1], "--smoke") == 0;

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
                continue;
            }
            if (menu.update()) game.emplace();  // New Game clicked
            BeginDrawing();
            ClearBackground(kSkyColor);
            menu.draw();
            EndDrawing();
            continue;
        }

        if (!game->gameOver) {
            game->frame(std::min(GetFrameTime(), kMaxFrameDelta));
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

    // Smoke verification: the AI must have left its spawn and hurt the player.
    if (smoke && game) {
        const bool aiMoved = Vector3Distance(game->aiRobot.rig.position, Vector3{0, 0, 40}) > 1.0f;
        const bool playerHurt = game->damageSystem.getHealth(game->player) < 100.0f;
        const float dist = Vector3Distance(
            Vector3{game->aiRobot.rig.position.x, 0, game->aiRobot.rig.position.z},
            Vector3{0, 0, -40});
        TraceLog(LOG_INFO, "smoke: aiMoved=%d playerHurt=%d playerHealth=%.0f aiDist=%.1f",
                 aiMoved, playerHurt, game->damageSystem.getHealth(game->player), dist);
        CloseWindow();
        return (aiMoved && playerHurt) ? 0 : 1;
    }

    CloseWindow();
    return 0;
}
