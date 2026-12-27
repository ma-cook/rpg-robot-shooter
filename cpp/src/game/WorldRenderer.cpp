#include "game/WorldRenderer.hpp"

#include <algorithm>
#include <cmath>

#include "game/GameSession.hpp"

namespace worldRenderer {

void drawFrame(Game& game, const PauseMenu* overlayMenu) {
    const double drawStart = game.profileEnabled_ ? GetTime() : 0.0;
    const int screenW = std::max(1, GetScreenWidth());
    const int screenH = std::max(1, GetScreenHeight());

    RenderTexture2D* scaledTarget = nullptr;
    int renderW = screenW;
    int renderH = screenH;
    if (game.renderScale3D_ < 0.999f) {
        renderW = std::max(160, static_cast<int>(std::lround(screenW * game.renderScale3D_)));
        renderH = std::max(90, static_cast<int>(std::lround(screenH * game.renderScale3D_)));
        scaledTarget = game.ensureSceneTarget(renderW, renderH);
        if (scaledTarget == nullptr) {
            renderW = screenW;
            renderH = screenH;
        }
    } else if (game.sceneTarget_.id != 0) {
        game.unloadSceneTarget();
    }

    BeginDrawing();
    if (scaledTarget != nullptr) {
        BeginTextureMode(*scaledTarget);
    }
    ClearBackground(kSkyColor);

    const float aspect = static_cast<float>(renderW) / static_cast<float>(renderH);
    const geom::Frustum frustum = geom::Frustum::fromCamera(game.camera, aspect);
    game.lighting.beginLighting(game.camera, &frustum, renderW, renderH);
    BeginMode3D(game.camera);

    const Vector3 camPos = game.camera.position;
    beginBuildingCacheFrame();  // budget static-mesh bakes across frames

    // 1. Render all city buildings through merged 150u x 150u static VBO
    //    chunks (sorted front-to-back for Early-Z), automatically switching
    //    distant blocks (>= 155u) to textured Mid-LOD shells and detaching
    //    damaged/collapsing buildings to their exact per-piece path.
    game.lastFrameCachedBuildings_ =
        game.cityChunks.draw(game.buildings, game.lighting, &frustum, camPos);

    // Street props, oval highway, North Military Base, East Weapons Factory,
    // repair bays, and street lamps.
    for (const Building& props : game.propsBuildings) {
        props.draw(&game.lighting, &frustum, &camPos);
    }
    game.highway.building.draw(&game.lighting, &frustum, &camPos);
    game.militaryBase.draw(game.lighting, &frustum, camPos, game.lighting.time());
    game.weaponsFactory.draw(game.lighting, &frustum, camPos, game.lighting.time());
    game.repairBays.draw(game.lighting, &frustum, game.lighting.time());
    game.streetLights.draw(&frustum);
    game.billboards.queueFrames(game.lighting);

    // Flush all queued foreground static meshes grouped by SurfaceKind (<= 8
    // PBR/normal-map binds total) and GPU-instanced sculpted street props
    // (<= 10 DrawMeshInstanced calls) BEFORE drawing the Arena ground slab so
    // hardware Early-Z skips shading every ground pixel hidden behind buildings!
    game.lighting.flushStaticCubeMeshes();
    game.instancedProps.draw(game.lighting, &frustum, camPos);
    game.arena.draw(&game.lighting, &camPos);
    game.billboards.drawFaces(game.lighting, &frustum, camPos, game.lighting.time());

    game.drawPlayerJumpjet();
    game.drawDashTrails();
    game.drawVisorGlows();

    // Robots beyond the far rig tier render as one batched cube each, folded
    // into the world pass (squared-distance fog/LOD checks avoid sqrt).
    const float fogEndSq = LightingSystem::kFogEnd * LightingSystem::kFogEnd;
    const float boxLodSq = kRigLodFarDistance * kRigLodFarDistance;
    const float midLodSq = kRigLodMidDistance * kRigLodMidDistance;
    game.lastFrameRigBoxes_ = 0;
    for (const auto& robot : game.aiRobots) {
        if (!robot->rig.visible) continue;
        const Vector3 center = Vector3Add(
            robot->position, Vector3{0.0f, robot->build().topHeight * 0.5f, 0.0f});
        const float distSq = Vector3DistanceSqr(camPos, center);
        if (distSq > fogEndSq || distSq < boxLodSq) continue;
        if (!frustum.intersectsSphere(center, robot->build().topHeight)) continue;
        game.lighting.drawCube(
            center,
            Vector3{robot->build().radius * 2.0f, robot->build().topHeight,
                    robot->build().radius * 2.0f},
            robot->rig.baseColor(), robot->yaw, false, 1.0f, 0.0f, 0.0f,
            SurfaceKind::Metal);
        ++game.lastFrameRigBoxes_;
    }

    game.lighting.endWorldPass();
    if (game.profileEnabled_) {
        const double now = GetTime();
        game.profileDrawWorld_ += now - drawStart;
        game.profileSceneStart_ = now;
    }

    // 2. Dynamic articulated robot rigs, salvage, debris, lasers, and rockets.
    game.lighting.setMaterial(kRobotSurfaceMetallic, kRobotSurfaceRoughness, 1.0f);
    game.player.draw();
    for (const auto& robot : game.aiRobots) {
        if (!robot->rig.visible) continue;
        const Vector3 center = Vector3Add(
            robot->position, Vector3{0.0f, robot->build().topHeight * 0.5f, 0.0f});
        const float distSq = Vector3DistanceSqr(camPos, center);
        if (distSq > fogEndSq || distSq >= boxLodSq) continue;
        if (!frustum.intersectsSphere(center, robot->build().topHeight)) continue;
        const RigLod lod = (distSq < midLodSq) ? RigLod::Full : RigLod::Core;
        robot->draw(lod);
    }
    game.salvageSystem.draw(&frustum, &camPos);

    game.lighting.setMaterial();
    game.debrisSystem.draw(&frustum);
    game.laserSystem.draw();
    game.rocketSystem.draw();

    if (game.aiDebug) {
        for (const auto& robot : game.aiRobots) {
            const Vector3 center = Vector3Add(
                robot->position, Vector3{0.0f, robot->build().topHeight * 0.5f, 0.0f});
            if (frustum.intersectsSphere(center, robot->build().topHeight)) {
                robot->drawDebug3D();
            }
        }
    }

    game.lighting.endLighting();

    // 3. Unlit additive world effects (explosions, beacons, base coils, torch cones).
    game.salvageSystem.drawEffects(game.player.position, game.lighting.time());
    game.repairBays.drawEffects(game.lighting.time());
    game.militaryBase.drawEffects(camPos, game.lighting.time());
    game.drawVolumetricHeadlightCones(frustum);

    EndMode3D();

    if (scaledTarget != nullptr) {
        EndTextureMode();
        ClearBackground(kSkyColor);
        const Rectangle src{0.0f, 0.0f, static_cast<float>(renderW),
                            -static_cast<float>(renderH)};
        const Rectangle dst{0.0f, 0.0f, static_cast<float>(screenW),
                            static_cast<float>(screenH)};
        DrawTexturePro(scaledTarget->texture, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
    }

    // 4. Crisp native-resolution 2D HUD & modal overlays.
    game.reticle.draw();
    game.hud.draw();
    game.inventory.drawOverlay();
    game.mechLoadout.draw(game.player, game.inventory, &game.skills);
    game.worldMap.draw(game.player.position, game.player.yaw, game.repairBays);
    game.repairBays.drawUi(game.player, game.inventory);
    if (overlayMenu != nullptr && overlayMenu->isOpen()) {
        overlayMenu->draw();
    }
    if (game.aiDebug) {
        if (const AIRobot* focus = game.debugFocusAi()) focus->drawDebugHud();
    }

    if (game.profileEnabled_) {
        const double now = GetTime();
        game.profileDrawScene_ += now - game.profileSceneStart_;
        game.profilePresentStart_ = now;
    }
    EndDrawing();
    if (game.profileEnabled_) {
        const double now = GetTime();
        game.profileDrawPresent_ += now - game.profilePresentStart_;
        game.profileDrawTime_ += now - drawStart;
    }
}

}  // namespace worldRenderer
