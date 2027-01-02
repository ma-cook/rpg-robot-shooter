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

    const float aspect = static_cast<float>(renderW) / static_cast<float>(renderH);
    const geom::Frustum frustum = geom::Frustum::fromCamera(game.camera, aspect);
    const Vector3 camPos = game.camera.position;

    // Underground / outdoor portal visibility: when sealed deep inside the
    // concrete basement with the open South ramp skylight out of view, skip
    // all surface city chunks, facilities, outdoor lights, and the sky dome.
    // Conversely, when outdoors above ground, skip sealed subterranean rooms.
    const BasementSpec& bm = game.cityLayout.basement;
    const bool inSouthBasementBox =
        game.southMilitaryBase.hasBasement() &&
        game.southMilitaryBase.inBasementHorizontalBounds(camPos.x, camPos.z, 4.0f);
    const bool inBasementBox =
        bm.enabled && !inSouthBasementBox &&
        game.arena.inBasementHorizontalBounds(camPos.x, camPos.z, 2.0f);
    // Only consider the open South ramp skylight potentially visible when the
    // camera is actually near the ramp trench (beyond ~38u into the basement
    // halls or side rooms, the -11u concrete ceiling completely blocks the sky).
    bool rampSkylightVisible = false;
    if (bm.enabled && camPos.y < -1.0f &&
        camPos.z <= bm.rampBottomZ + 38.0f &&
        std::fabs(camPos.x - bm.rampX) <= bm.rampHalfWidth + 32.0f) {
        const Vector3 rampSkyCenter{bm.rampX, -2.0f, (bm.rampTopZ + bm.rampBottomZ) * 0.5f};
        const float rampSkyRadius = std::hypot(
            bm.rampHalfWidth + 6.0f, std::fabs(bm.rampBottomZ - bm.rampTopZ) * 0.55f + 12.0f);
        rampSkylightVisible = frustum.intersectsSphere(rampSkyCenter, rampSkyRadius);
    }
    const bool deepUnderground =
        inBasementBox && camPos.y < -3.0f &&
        !game.arena.inBasementRampOpening(camPos.x, camPos.z, 18.0f) &&
        !rampSkylightVisible;
    const bool hideBasementRooms =
        !bm.enabled ||
        (camPos.y >= 1.5f && !game.arena.inBasementRampOpening(camPos.x, camPos.z, 24.0f));

    // Real-time depth shadow atlas pass for robot cone spotlights (up to 9
    // persistent 3x3 tiles in a 1024x1024 depth texture): player/close lights
    // refresh at 60 Hz when moved, while AI lights only refresh when dirty
    // (staggered up to 2 tiles/frame) — cutting shadow GPU cost by ~65-80%.
    beginBuildingCacheFrame();
    beginFrameMeshBakeBudget();
    BeginDrawing();
    // Targeted shadow-atlas invalidation: only mark tiles overlapping destroyed
    // geometry or moving basement blast gates (keeping valid cached tiles usable
    // so AI spotlights refresh smoothly within the 2-tile/frame budget!).
    static std::vector<DamageSystem::NavDirtyBox> shadowNavBoxes;
    static std::vector<LightingSystem::DirtyBounds> shadowDirtyBounds;
    static int sLastCentralGateStep = -1;
    static int sLastSouthGateStep = -1;
    shadowNavBoxes.clear();
    shadowDirtyBounds.clear();
    bool shadowForceAll = false;
    game.damageSystem.consumeShadowDirtyBoxes(shadowNavBoxes, shadowForceAll);
    for (const auto& nb : shadowNavBoxes) {
        shadowDirtyBounds.push_back(LightingSystem::DirtyBounds{nb.min, nb.max});
    }
    const int centralGateStep = static_cast<int>(std::lround(game.arena.basementGateOpenFrac() * 20.0f));
    if (bm.enabled && centralGateStep != sLastCentralGateStep) {
        sLastCentralGateStep = centralGateStep;
        shadowDirtyBounds.push_back(LightingSystem::DirtyBounds{
            Vector3{bm.rampX - bm.rampHalfWidth - 4.0f, bm.floorY, bm.rampBottomZ - 6.0f},
            Vector3{bm.rampX + bm.rampHalfWidth + 4.0f, bm.ceilingY + 2.0f, bm.rampBottomZ + 6.0f}});
    }
    const int southGateStep =
        static_cast<int>(std::lround(game.southMilitaryBase.basementDoorOpenFrac() * 20.0f));
    if (game.southMilitaryBase.hasBasement() && southGateStep != sLastSouthGateStep) {
        sLastSouthGateStep = southGateStep;
        const auto& sb = game.southMilitaryBase.basement();
        const auto& sd = game.southMilitaryBase.basementDoor();
        shadowDirtyBounds.push_back(LightingSystem::DirtyBounds{
            Vector3{sd.center.x - sd.openingHalfW - 4.0f, sb.floorY, sd.center.z - 6.0f},
            Vector3{sd.center.x + sd.openingHalfW + 4.0f, sb.ceilingY + 2.0f, sd.center.z + 6.0f}});
    }
    const uint64_t shadowWorldRev =
        (static_cast<uint64_t>(game.damageSystem.navigationRevision()) << 8) ^
        static_cast<uint64_t>(centralGateStep) ^
        (static_cast<uint64_t>(southGateStep) << 5);
    const int shadowSlots = game.lighting.beginShadowAtlasPass(
        game.camera, &frustum, deepUnderground, shadowWorldRev,
        shadowDirtyBounds.empty() ? nullptr : shadowDirtyBounds.data(),
        static_cast<int>(shadowDirtyBounds.size()), shadowForceAll);
    for (int s = 0; s < shadowSlots; ++s) {
        if (!game.lighting.shadowSlotNeedsRender(s)) continue;
        const LightingSystem::SpotShadowSlotInfo& slot = game.lighting.shadowSlotInfo(s);
        game.lighting.beginShadowSlot(s);
        const bool slotInSouthBasement =
            game.southMilitaryBase.hasBasement() && slot.origin.y < -1.0f &&
            game.southMilitaryBase.inBasementHorizontalBounds(
                slot.origin.x, slot.origin.z, 24.0f);
        const bool slotInCentralBasement =
            bm.enabled && !slotInSouthBasement && slot.origin.y < -1.0f &&
            game.arena.inBasementHorizontalBounds(slot.origin.x, slot.origin.z, 14.0f);
        const bool slotUnderground = slotInSouthBasement || slotInCentralBasement;
        if (!slotUnderground) {
            game.cityChunks.drawShadowOccluders(
                game.buildings, game.lighting, slot.frustum, slot.origin, slot.radius);
            for (const Building& props : game.propsBuildings) {
                props.draw(&game.lighting, &slot.frustum, &slot.origin);
            }
            game.highway.draw(&game.lighting, &slot.frustum, &slot.origin);
            game.centralTower.draw(game.lighting, &slot.frustum, slot.origin);
            game.militaryBase.draw(game.lighting, &slot.frustum, slot.origin, game.lighting.time());
            game.southMilitaryBase.draw(game.lighting, &slot.frustum, slot.origin, game.lighting.time());
            game.weaponsFactory.draw(game.lighting, &slot.frustum, slot.origin, game.lighting.time());
            game.shippingContainers.draw(game.lighting, &slot.frustum, slot.origin, game.lighting.time());
            game.raisedRailway.draw(game.lighting, &slot.frustum, slot.origin, game.lighting.time());
            game.northFrontier.draw(game.lighting, &slot.frustum, slot.origin, game.lighting.time());
        } else if (slotInSouthBasement) {
            game.southMilitaryBase.draw(game.lighting, &slot.frustum, slot.origin,
                                        game.lighting.time());
        }
        game.repairBays.draw(game.lighting, &slot.frustum, game.lighting.time(), &slot.origin);
        if (!slotInSouthBasement) {
            game.arena.draw(&game.lighting, &slot.origin, &slot.frustum, /*flushImmediately=*/false);
        }
        game.lighting.flushShadowSlotMeshes();
    }
    if (shadowSlots > 0) {
        game.lighting.endShadowAtlasPass(screenW, screenH);
    }

    // Update the offscreen minimap FBO BEFORE binding the main 3D/backbuffer
    // pass so HUD::drawMinimap() never breaks the 2D HUD batch mid-frame!
    game.hud.prepareMinimapTarget();

    if (scaledTarget != nullptr) {
        BeginTextureMode(*scaledTarget);
    }
    ClearBackground(kSkyColor);

    BeginMode3D(game.camera);
    game.lighting.beginLighting(game.camera, &frustum, renderW, renderH, deepUnderground);

    // 1. Render city buildings, surface facilities, roads, and basement.
    if (!deepUnderground) {
        game.lastFrameCachedBuildings_ =
            game.cityChunks.draw(game.buildings, game.lighting, &frustum, camPos);

        // Street props, 8-sector oval highway, North/South Military Bases, East
        // Weapons Factory, chunked south railway & north frontier, and lamps.
        for (const Building& props : game.propsBuildings) {
            props.draw(&game.lighting, &frustum, &camPos);
        }
        game.highway.draw(&game.lighting, &frustum, &camPos);
        game.centralTower.draw(game.lighting, &frustum, camPos);
        game.militaryBase.draw(game.lighting, &frustum, camPos, game.lighting.time());
        game.southMilitaryBase.draw(game.lighting, &frustum, camPos, game.lighting.time());
        game.weaponsFactory.draw(game.lighting, &frustum, camPos, game.lighting.time());
        game.shippingContainers.draw(game.lighting, &frustum, camPos, game.lighting.time());
        game.raisedRailway.draw(game.lighting, &frustum, camPos, game.lighting.time());
        game.northFrontier.draw(game.lighting, &frustum, camPos, game.lighting.time());
        game.streetLights.draw(&frustum, &camPos);
        game.billboards.queueFrames(game.lighting, &frustum, &camPos);
    } else {
        game.lastFrameCachedBuildings_ = 0;
    }

    game.repairBays.draw(game.lighting, &frustum, game.lighting.time(), &camPos);
    bool allyFactoryVisible = false;
    bool basementStorageVisible = false;
    if (!hideBasementRooms) {
        allyFactoryVisible =
            frustum.intersectsSphere(game.allyFactory.factoryPos(), 28.0f);
        if (allyFactoryVisible) {
            game.allyFactory.drawScaffolding(game.lighting, game.lighting.time());
        }
        const Vector3 storageCenter{
            (bm.storageRoomMinX + (bm.center.x - bm.halfX)) * 0.5f,
            bm.floorY + 6.0f,
            (bm.storageRoomMinZ + bm.storageRoomMaxZ) * 0.5f};
        basementStorageVisible =
            !bm.hasStorageSideRoom || frustum.intersectsSphere(storageCenter, 46.0f);
        if (basementStorageVisible) {
            game.basementStorage.drawWorld(game.lighting, game.lighting.time());
        }
    }

    // Queue Arena ground & basement tiles BEFORE flushStaticCubeMeshes() so
    // ALL static opaque world geometry (city chunks, facilities, roads, terrain,
    // and basement) shares ONE unified Hardware Depth-Only Z-Prepass + Direct-VAO
    // Zero-Overdraw PBR Pass!
    game.arena.draw(&game.lighting, &camPos, &frustum, /*flushImmediately=*/false);
    game.lighting.flushStaticCubeMeshes();
    if (!deepUnderground) {
        game.instancedProps.draw(game.lighting, &frustum, camPos);
    }
    if (!deepUnderground) {
        game.billboards.drawFaces(game.lighting, &frustum, camPos, game.lighting.time());
    }

    game.drawPlayerJumpjet();
    game.drawDashTrails();
    game.drawVisorGlows(&frustum);

    // Single-pass AI visibility + crowd-adaptive LOD classification:
    // collect visible rigs, sort front-to-back (aids Early-Z and caps Full-LOD
    // to the nearest 6-8 fighters when 15+ robots swarm the player at once).
    const float fogEndSq = LightingSystem::kFogEnd * LightingSystem::kFogEnd;
    const float boxLodSq = kRigLodFarDistance * kRigLodFarDistance;
    const float midLodSq = kRigLodMidDistance * kRigLodMidDistance;
    game.lastFrameRigBoxes_ = 0;
    game.visibleRobotsScratch_.clear();
    game.visibleRobotsScratch_.reserve(game.aiRobots.size());
    for (const auto& robot : game.aiRobots) {
        if (!robot->rig.visible) continue;
        const float topH = robot->build().topHeight;
        const Vector3 center = Vector3Add(robot->position, Vector3{0.0f, topH * 0.5f, 0.0f});
        const float distSq = Vector3DistanceSqr(camPos, center);
        if (distSq > fogEndSq) continue;
        if (!frustum.intersectsSphere(center, topH)) continue;
        if (distSq >= boxLodSq) {
            game.lighting.drawCube(
                center,
                Vector3{robot->build().radius * 2.0f, topH, robot->build().radius * 2.0f},
                robot->rig.baseColor(), robot->yaw, false, 1.0f, 0.0f, 0.0f,
                SurfaceKind::Metal);
            ++game.lastFrameRigBoxes_;
        } else {
            game.visibleRobotsScratch_.push_back(
                Game::VisibleRobotRef{robot.get(), RigLod::Core, distSq});
        }
    }
    std::sort(game.visibleRobotsScratch_.begin(), game.visibleRobotsScratch_.end(),
              [](const Game::VisibleRobotRef& a, const Game::VisibleRobotRef& b) {
                  return a.distSq < b.distSq;
              });
    const int crowdCount = static_cast<int>(game.visibleRobotsScratch_.size());
    const int maxFullRigs = (crowdCount > 14) ? 6 : 8;
    const float crowdBoxSq =
        (crowdCount > 16) ? (115.0f * 115.0f) : boxLodSq;
    int fullAssigned = 0;
    size_t writeIdx = 0;
    for (size_t i = 0; i < game.visibleRobotsScratch_.size(); ++i) {
        Game::VisibleRobotRef vr = game.visibleRobotsScratch_[i];
        if (vr.distSq >= crowdBoxSq) {
            const float topH = vr.robot->build().topHeight;
            const Vector3 center =
                Vector3Add(vr.robot->position, Vector3{0.0f, topH * 0.5f, 0.0f});
            game.lighting.drawCube(
                center,
                Vector3{vr.robot->build().radius * 2.0f, topH, vr.robot->build().radius * 2.0f},
                vr.robot->rig.baseColor(), vr.robot->yaw, false, 1.0f, 0.0f, 0.0f,
                SurfaceKind::Metal);
            ++game.lastFrameRigBoxes_;
            continue;
        }
        if (vr.distSq < midLodSq && fullAssigned < maxFullRigs) {
            vr.lod = RigLod::Full;
            ++fullAssigned;
        } else {
            vr.lod = RigLod::Core;
        }
        game.visibleRobotsScratch_[writeIdx++] = vr;
    }
    game.visibleRobotsScratch_.resize(writeIdx);

    // Flush opaque world geometry first, then render the depth-tested sky dome
    // so hardware Early-Z rejects all occluded sky/star pixels behind buildings
    // and ground, then flush additive fixture/visor orbs cleanly over the sky!
    game.lighting.flushOpaqueWorldPass();
    if (!deepUnderground) {
        game.lighting.drawSky(game.camera);
        rlSetShader(game.lighting.getShader().id, game.lighting.getShader().locs);
    }
    game.lighting.endWorldPass();
    if (game.profileEnabled_) {
        const double now = GetTime();
        game.profileDrawWorld_ += now - drawStart;
        game.profileSceneStart_ = now;
    }

    // 2. Dynamic articulated robot rigs, salvage, debris, lasers, and rockets.
    game.lighting.bindRobotMetalMaterial(kRobotSurfaceMetallic, kRobotSurfaceRoughness,
                                         1.0f, 0.56f);
    RobotRig::beginFastBatch(game.lighting.getShader());
    game.player.draw();
    for (const Game::VisibleRobotRef& vr : game.visibleRobotsScratch_) {
        vr.robot->draw(vr.lod);
    }
    if (!hideBasementRooms && allyFactoryVisible) {
        game.allyFactory.drawRig();
    }
    if (game.southMilitaryBase.hasBasement() &&
        frustum.intersectsSphere(game.southMilitaryBase.basementInactiveSr1Pos(), 16.0f)) {
        game.southMilitaryBase.drawBasementRobot();
    }
    RobotRig::endFastBatch();
    game.salvageSystem.draw(&frustum, &camPos);

    game.lighting.clearNormalMap();
    game.lighting.setMaterial();
    game.debrisSystem.draw(&frustum, &game.lighting);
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

    // 3. Unlit additive world effects (lasers, explosions, beacons, base coils, torch cones).
    game.laserSystem.draw(camPos);
    game.salvageSystem.drawEffects(camPos, game.lighting.time(), &frustum);
    if (!deepUnderground) {
        game.shippingContainers.drawEffects(camPos, game.lighting.time());
    }
    game.repairBays.drawEffects(game.lighting.time(), &camPos);
    if (!hideBasementRooms) {
        if (allyFactoryVisible) game.allyFactory.drawEffects(game.lighting.time());
        game.basementJournal.drawEffects(game.lighting.time());
        if (basementStorageVisible) game.basementStorage.drawEffects(game.lighting.time());
    }
    if (!deepUnderground) {
        if (game.militaryBase.enabled() &&
            Vector3DistanceSqr(camPos, game.militaryBase.spec().center) < 420.0f * 420.0f) {
            game.militaryBase.drawEffects(camPos, game.lighting.time());
        }
        if (game.southMilitaryBase.enabled() &&
            Vector3DistanceSqr(camPos, game.southMilitaryBase.spec().center) < 420.0f * 420.0f) {
            game.southMilitaryBase.drawEffects(camPos, game.lighting.time());
        }
        if (game.northFrontier.enabled() && camPos.z > 180.0f) {
            game.northFrontier.drawEffects(camPos, game.lighting.time());
        }
    }
    game.drawThrusterEffects(&frustum);
    game.drawOpeningDoorExplosionFx();
    if (!hideBasementRooms) {
        game.drawBasementWarningLights();
    }
    game.drawVolumetricHeadlightCones(frustum);

    EndMode3D();

    if (scaledTarget != nullptr) {
        EndTextureMode();
        ClearBackground(kSkyColor);
        const Rectangle src{0.0f, 0.0f, static_cast<float>(renderW),
                            -static_cast<float>(renderH)};
        const Rectangle dst{0.0f, 0.0f, static_cast<float>(screenW),
                            static_cast<float>(screenH)};
        if (Shader* fxaa = game.ensureFxaaShader()) {
            const float res[2] = {static_cast<float>(renderW),
                                  static_cast<float>(renderH)};
            if (game.fxaaResLoc_ >= 0) {
                SetShaderValue(*fxaa, game.fxaaResLoc_, res, SHADER_UNIFORM_VEC2);
            }
            BeginShaderMode(*fxaa);
            DrawTexturePro(scaledTarget->texture, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
            EndShaderMode();
        } else {
            DrawTexturePro(scaledTarget->texture, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        }
    }

    // 4. Crisp native-resolution 2D HUD & modal overlays.
    game.drawFirstPersonMobilityOverlay();
    game.reticle.draw();
    game.hud.draw();
    game.inventory.drawOverlay();
    game.mechLoadout.draw(game.player, game.inventory, &game.skills);
    if (game.inventory.isContextMenuOpen()) {
        const int cSlot = game.inventory.contextMenuSlot();
        const ItemId cId =
            (cSlot >= 0 && cSlot < Inventory::kSlotCount)
                ? game.inventory.slots()[static_cast<size_t>(cSlot)].id
                : ItemId::None;
        game.inventory.drawContextMenu(game.mechLoadout.equipActionLabelFor(cId));
    }
    // Draw live status / equip toast above Loadout & Inventory panels so field
    // equip confirmations and factory-only warnings are always visible.
    if (!game.gameOver && (game.mechLoadout.isOpen() || game.inventory.isOpen()) &&
        game.salvageToastTimer_ > 0.01f && !game.salvageToast_.empty()) {
        const float alpha = std::clamp(game.salvageToastTimer_ / 0.5f, 0.0f, 1.0f);
        const int fontSize = 14;
        const int tw = MeasureText(game.salvageToast_.c_str(), fontSize);
        const float bw = static_cast<float>(tw + 28);
        const float bh = static_cast<float>(fontSize + 14);
        const Rectangle box{
            static_cast<float>(GetScreenWidth()) * 0.5f - bw * 0.5f,
            static_cast<float>(GetScreenHeight()) - bh - 18.0f, bw, bh};
        DrawRectangleRec(box, Fade(Color{10, 15, 22, 238}, alpha));
        DrawRectangleLinesEx(box, 1.5f, Fade(Color{232, 178, 84, 235}, alpha));
        DrawText(game.salvageToast_.c_str(), static_cast<int>(box.x + 14.0f),
                 static_cast<int>(box.y + (bh - fontSize) * 0.5f), fontSize,
                 Fade(Color{255, 226, 150, 255}, alpha));
    }
    game.worldMap.draw(game.player.position, game.player.yaw, game.repairBays);
    game.repairBays.drawUi(game.player, game.inventory);
    game.allyFactory.drawUi(game.inventory, game.companionAi_);
    game.drawSkirmishAllyMenu();
    game.basementJournal.drawUi();
    game.basementStorage.drawUi(game.inventory);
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
    // Amortize GPU VAO frees (max 2 per frame) so replacing damaged building/chunk
    // caches never causes multi-VAO driver stalls mid-frame.
    flushDeferredMeshUnloads(2);
    EndDrawing();
    if (game.profileEnabled_) {
        const double now = GetTime();
        game.profileDrawPresent_ += now - game.profilePresentStart_;
        game.profileDrawTime_ += now - drawStart;
    }
}

}  // namespace worldRenderer
