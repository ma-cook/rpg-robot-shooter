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
 * from DamageSystem). A locked left click fires the player's lasers at the
 * camera's aim point.
 *
 * When DamageSystem reports a robot death the simulation stops, the cursor
 * is released, and the HUD shows the winner.
 *
 * `--smoke` runs a scripted headless match (no menu, no input) for a few
 * seconds to verify the whole pipeline, then exits 0/1.
 */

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
        aiRobot.onFire([this](const LaserShot& shot) { laserSystem.fire(shot); });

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

    /** One simulated frame: input -> camera -> player -> AI -> debris -> lasers. */
    void frame(float dt) {
        input.update();

        // A locked left click fires the player's lasers at the camera's aim
        // point (the rig reports this frame's muzzle positions).
        if (!gameOver && input.firePressed()) {
            const LaserShot shot{player.rig.muzzleWorld(true), player.rig.muzzleWorld(false),
                                 cameraController.aimPoint, &player};
            laserSystem.fire(shot);
        }

        // Camera first: integrates mouse look and refreshes aimPoint/hitEnemy,
        // which the player rig and the firing handler both consume.
        cameraController.update(dt);
        player.update(dt, input, cameraController.yaw, cameraController.pitch);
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
        hud.setPointerLocked(input.isPointerLocked());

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

        if (smoke && --smokeFrames <= 0) break;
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
