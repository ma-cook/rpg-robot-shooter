#include "game/GameSession.hpp"

void Game::setRenderScale3D(float scale, bool autoMode) {
    autoRenderScale_ = autoMode;
    renderScale3D_ = std::clamp(scale, 0.50f, 1.0f);
    if (renderScale3D_ >= 0.999f) {
        renderScale3D_ = 1.0f;
        unloadSceneTarget();
    }
}

void Game::updateAutoRenderScale(float rawDt) {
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
    // Responsive hysteresis band + cooldown calibrated for the 34 FPS cap
    // (~29.4 ms/frame) so Auto mode only scales down when dipping below ~29 FPS
    // and recovers smoothly once holding 34 FPS steady.
    if (avgFrameMs_ > 34.0f && curIdx < 3) {
        renderScale3D_ = kRenderScalePresets[curIdx + 1];
        autoScaleCooldown_ = 3.5f;
    } else if (avgFrameMs_ < 30.0f && curIdx > 0) {
        renderScale3D_ = kRenderScalePresets[curIdx - 1];
        if (renderScale3D_ >= 0.999f) {
            renderScale3D_ = 1.0f;
            unloadSceneTarget();
        }
        autoScaleCooldown_ = 4.5f;
    }
}

float Game::cycleRenderScale3D(bool showToast) {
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

RenderTexture2D* Game::ensureSceneTarget(int targetW, int targetH) {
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

namespace {
struct FxaaProcessCache {
    bool attempted = false;
    Shader shader{};
    int resLoc = -1;
};
FxaaProcessCache gFxaaCache;
}  // namespace

void Game::releaseProcessCache() {
    if (gFxaaCache.shader.id != 0 && IsWindowReady()) {
        UnloadShader(gFxaaCache.shader);
    }
    gFxaaCache = FxaaProcessCache{};
}

Shader* Game::ensureFxaaShader() {
    if (!fxaaLoadAttempted_) {
        fxaaLoadAttempted_ = true;
        if (!gFxaaCache.attempted) {
            gFxaaCache.attempted = true;
            static constexpr const char* kFxaaPaths[4] = {
                "src/shaders/fxaa.fs",
                "shaders/fxaa.fs",
                "../src/shaders/fxaa.fs",
                "cpp/src/shaders/fxaa.fs",
            };
            for (const char* path : kFxaaPaths) {
                if (!FileExists(path)) continue;
                gFxaaCache.shader = LoadShader(nullptr, path);
                if (gFxaaCache.shader.id != 0) {
                    gFxaaCache.resLoc = GetShaderLocation(gFxaaCache.shader, "resolution");
                    break;
                }
            }
        }
        fxaaShader_ = gFxaaCache.shader;
        fxaaResLoc_ = gFxaaCache.resLoc;
    }
    return fxaaShader_.id != 0 ? &fxaaShader_ : nullptr;
}

void Game::unloadSceneTarget() {
    if (sceneTarget_.id != 0) {
        UnloadRenderTexture(sceneTarget_);
        sceneTarget_ = RenderTexture2D{};
        sceneTargetWidth_ = 0;
        sceneTargetHeight_ = 0;
    }
}

Game::~Game() {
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
    // FXAA shader remains cached process-wide across match restarts.
    fxaaShader_ = Shader{};
    fxaaResLoc_ = -1;
    fxaaLoadAttempted_ = false;
    // Drain all deferred static-mesh VAO unloads cleanly on match teardown
    // rather than leaving stale handles queued between matches.
    flushAllDeferredMeshUnloads();
}

CityLayout Game::makeLayoutForConfig(const MatchConfig& cfg) {
    if (cfg.isSurvival()) return makeSurvivalCityLayout(/*southBaseRuined=*/true);
    if (cfg.isTeamMode() || cfg.isFfa()) {
        return makeSurvivalCityLayout(/*southBaseRuined=*/false);
    }
    return makeCityLayout();
}

bool Game::stepDeferredLoad(double maxStepSec) {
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
                collapseSystem.setArena(&arena);
            collapseSystem.onFloorCollapsed([this](const Building& bld, int /*floor*/) {
                if (!gameOver) {
                    const Vector3 collapsePos{
                        bld.origin.x,
                        (bld.boundsMin.y + bld.boundsMax.y) * 0.5f,
                        bld.origin.z};
                    soundSystem.playWeapon(WeaponSound::BuildingDestroyed,
                                           collapsePos, /*isPlayer=*/false);
                }
            });
            collapseSystem.onBuildingDestroyed([this](const Building& bld) {
                salvageSystem.spawnFromDestroyedBuilding(bld, &arena, &lighting,
                                                         /*preDestroyed=*/false);
                // If destroyed via >45% multi-floor structural loss without a
                // single-floor collapse already triggering building_collapse.ogg,
                // fire the building-destroyed collapse sound here too.
                bool anyFloorCollapsed = false;
                for (uint8_t flag : bld.collapsedFloors) {
                    if (flag != 0) {
                        anyFloorCollapsed = true;
                        break;
                    }
                }
                if (!anyFloorCollapsed && !gameOver) {
                    const Vector3 collapsePos{
                        bld.origin.x,
                        (bld.boundsMin.y + bld.boundsMax.y) * 0.5f,
                        bld.origin.z};
                    soundSystem.playWeapon(WeaponSound::BuildingDestroyed,
                                           collapsePos, /*isPlayer=*/false);
                }
            });
            for (Building& bld : buildings) {
                if (bld.decay == BuildingDecay::TotalRuin) {
                    bld.scrapSpawned = true;
                    salvageSystem.spawnFromDestroyedBuilding(bld, &arena, &lighting,
                                                             /*preDestroyed=*/true);
                }
            }
            player.setHighway(&highway);
            propsBuildings.reserve(cityLayout.props.size() +
                                   (cityLayout.skyBridges.empty() ? 0u : 1u));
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
            if (!cityLayout.skyBridges.empty()) {
                propsBuildings.push_back(
                    makeSkyBridgesBuilding(cityLayout.skyBridges, damageSystem));
                arena.addBuildingPieces(propsBuildings.back().pieces, damageSystem);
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
                arena.addRayOnlyPieces(militaryBase.destructiblePieces(), damageSystem);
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
                arena.addRayOnlyPieces(southMilitaryBase.destructiblePieces(), damageSystem);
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
                                        &lighting, cityLayout.eastExtension,
                                        cityLayout.westExtension);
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
                    const int ringEnd = static_cast<int>(loadFactoryPatrolStart_);
                    const bool hasSpecialVariants = (ringEnd >= 16);
                    if (i == 0) {
                        robotClass = RobotClass::Titan;
                    } else if (i == 8 || i == ringEnd / 2 ||
                               (hasSpecialVariants && (i == ringEnd - 7 || i == ringEnd - 6))) {
                        robotClass = RobotClass::Large;
                    } else if (hasSpecialVariants && i == ringEnd - 5) {
                        robotClass = RobotClass::MediumMR1;
                    } else if (hasSpecialVariants && i == ringEnd - 4) {
                        robotClass = RobotClass::MediumMR3;
                    } else if (hasSpecialVariants &&
                               (i == ringEnd - 3 || i == ringEnd - 2 || i == ringEnd - 1)) {
                        robotClass = RobotClass::SmallSR3;
                    } else if (i == 3 || i == 10 || i == 18 || i == 26 || i == 32) {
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
                bool isNorthGateGuard = false;
                if (config.isSurvival() && robotClass == RobotClass::Titan) {
                    spawn = cityLayout.survivalTitanSpawn;
                } else if (config.isSurvival() && robotClass == RobotClass::Large) {
                    if (loadLargeIndex_ == 0) {
                        spawn = cityLayout.survivalLargeEastSpawn;
                    } else if (loadLargeIndex_ == 1) {
                        spawn = cityLayout.survivalLargeWestSpawn;
                    } else if (loadLargeIndex_ == 2) {
                        spawn = cityLayout.survivalLargeWestWastelandNorthSpawn;
                    } else {
                        spawn = cityLayout.survivalLargeWestWastelandSouthSpawn;
                    }
                } else if (config.isSurvival() && robotClass == RobotClass::MediumMR1) {
                    spawn = cityLayout.survivalNorthBaseGateMR1Spawn;
                    isNorthGateGuard = true;
                } else if (config.isSurvival() && robotClass == RobotClass::MediumMR3) {
                    spawn = cityLayout.survivalNorthBaseGateMR3Spawn;
                    isNorthGateGuard = true;
                } else if (config.isSurvival() && robotClass == RobotClass::SmallSR3) {
                    const int ringEnd = static_cast<int>(loadFactoryPatrolStart_);
                    if (i == ringEnd - 3) {
                        spawn = cityLayout.survivalSR3EastNorthSpawn;
                    } else if (i == ringEnd - 2) {
                        spawn = cityLayout.survivalSR3EastSouthSpawn;
                    } else {
                        spawn = cityLayout.survivalSR3WestSpawn;
                    }
                }
                if (!arena.inBasementHorizontalBounds(spawn.x, spawn.z, 2.0f) ||
                    spawn.y >= -0.45f) {
                    spawn.y = arena.terrainGroundHeight(spawn);
                }
                robot->teamId = config.aiTeam(i);
                robot->position = spawn;
                if (config.isSurvival() && robotClass == RobotClass::Titan) {
                    robot->yaw = PI * 0.5f;  // face West (+X) toward the Weapons Factory & city
                } else if (config.isSurvival() &&
                           (robotClass == RobotClass::Large || isNorthGateGuard)) {
                    robot->yaw = PI;  // face South guarding the North Robot Base gates & flanks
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
                } else if (robotClass == RobotClass::SmallSR3) {
                    robot->rig.setColors(isTeamAlly ? 0x1a2e3cu : 0x262c22u,
                                         isTeamAlly ? 0x52c8ffu : 0xe8642cu);
                } else if (robotClass == RobotClass::MediumMR1) {
                    robot->rig.setColors(isTeamAlly ? 0x182c3eu : 0x1a2a36u,
                                         isTeamAlly ? 0x58e4ffu : 0x42e2ffu);
                } else if (robotClass == RobotClass::MediumMR3) {
                    robot->rig.setColors(isTeamAlly ? 0x1b2638u : 0x2c2220u,
                                         isTeamAlly ? 0x48beffu : 0xf24e2cu);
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
                } else if (isNorthGateGuard) {
                    // Station MR1 & MR3 right outside the North Robot Base South Gate facing South.
                    robot->setStationaryGuard(true);
                    robot->yaw = PI;
                    robot->rig.yaw = PI;
                    robot->rig.pelvisYaw = PI;
                }
                robot->setThinkPhase(static_cast<float>(i) /
                                     static_cast<float>(std::max<size_t>(1, aiRobots.capacity())));
                robot->setPanicEnabled(config.isSurvival());
                robot->rig.prewarmMeshes();
                aiRobots.push_back(std::move(robot));
                aiTargets.push_back(aiRobots.back().get());
                ++loadCursor_;
                if ((loadCursor_ & 3u) == 0u && !withinBudget()) return false;
            }
            player.rig.prewarmMeshes();
            collapseSystem.indexBuildingOwners();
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
                        // Patrol around each Large robot's sector (North Base flanks +
                        // West Cratered Wasteland north & south patrol sectors).
                        robot->setSearchCenter(robot->position);
                        const bool inWestWasteland =
                            robot->position.x > cityLayout.arenaSize * 0.5f;
                        robot->setSearchRadius(inWestWasteland ? 220.0f : 260.0f);
                    } else if (robot->build().robotClass == RobotClass::SmallSR3) {
                        // Patrol around each SR3's East or West Cratered Wasteland sector.
                        robot->setSearchCenter(robot->position);
                        robot->setSearchRadius(215.0f);
                    } else if (robot->build().robotClass == RobotClass::MediumMR1 ||
                               robot->build().robotClass == RobotClass::MediumMR3) {
                        robot->setSearchCenter(robot->position);
                        robot->setSearchRadius(120.0f);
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
            damageSystem.addDeathListener([this](Damageable& entity) {
                if (gameOver) return;
                if (const auto* piece = dynamic_cast<const BuildingPiece*>(&entity)) {
                    soundSystem.playWeapon(WeaponSound::BuildingPieceDestroyed,
                                           piece->center, /*isPlayer=*/false);
                }
            });
            // Pre-bake the static ground/road/pathway/basement VAO tiles
            // during loading so the first gameplay frame has zero bake hitch.
            arena.prewarmDrawCaches(&lighting);
            loadCursor_ = 0;
            loadStage_ = 10;
            if (!withinBudget()) return false;
        } else if (loadStage_ == 10) {
            // Incrementally pre-bake all facility, highway, streetlight,
            // repair bay, storage, and street-prop static VAOs during
            // match loading so walking into new districts never pauses.
            while (true) {
                if (loadCursor_ == 0) {
                    highway.prewarmDrawCaches();
                } else if (loadCursor_ == 1) {
                    centralTower.prewarmDrawCaches();
                } else if (loadCursor_ == 2) {
                    militaryBase.prewarmDrawCaches(lighting);
                } else if (loadCursor_ == 3) {
                    southMilitaryBase.prewarmDrawCaches(lighting);
                } else if (loadCursor_ == 4) {
                    weaponsFactory.prewarmDrawCaches();
                } else if (loadCursor_ == 5) {
                    raisedRailway.prewarmDrawCaches();
                } else if (loadCursor_ == 6) {
                    northFrontier.prewarmDrawCaches();
                } else if (loadCursor_ == 7) {
                    shippingContainers.prewarmDrawCaches(lighting);
                } else if (loadCursor_ == 8) {
                    streetLights.prewarmDrawCaches();
                } else if (loadCursor_ == 9) {
                    repairBays.prewarmDrawCaches(lighting);
                    basementStorage.prewarmDrawCaches();
                } else if (loadCursor_ == 10) {
                    lighting.prewarmEffectsAssets();
                    salvageSystem.prewarmDrawCaches();
                } else if (loadCursor_ == 11) {
                    hud.prewarmResources();
                    worldMap.prewarmResources();
                    mechLoadout.prewarmResources();
                    (void)ensureFxaaShader();
                } else {
                    const size_t propIdx = loadCursor_ - 12u;
                    if (propIdx >= propsBuildings.size()) break;
                    propsBuildings[propIdx].prewarmRenderCache();
                }
                ++loadCursor_;
                if (!withinBudget()) return false;
            }
            loadCursor_ = 0;
            loadStage_ = 11;
            if (!withinBudget()) return false;
        } else if (loadStage_ == 11) {
            // Incrementally pre-bake BOTH Near-LOD and Mid-LOD VAOs for
            // every 150u city chunk so walking between blocks triggers
            // zero lazy GPU mesh uploads or unloads during gameplay.
            while (cityChunks.prewarmNextChunk(buildings)) {
                if (!withinBudget()) return false;
            }
            // Drain any temporary VAOs replaced during match construction so
            // live gameplay frame 1 begins with an empty deferred-unload queue.
            flushAllDeferredMeshUnloads();
            loadStage_ = kLoadStageDone;
            return true;
        }
    }
    return loadStage_ >= kLoadStageDone;
}

Game::Game(MatchConfig matchConfig, CityLayout prebuiltLayout, bool deferredLoad)
    : config(matchConfig.normalized()),
      cityLayout(std::move(prebuiltLayout)),
      arena(cityLayout.arenaSize, cityLayout.northExtension,
            cityLayout.southExtension, cityLayout.eastExtension,
            cityLayout.westExtension) {
    if (!deferredLoad) {
        while (!stepDeferredLoad(1.0e6)) {}
    }
}

Game::Game(MatchConfig matchConfig)
    : Game(matchConfig, makeLayoutForConfig(matchConfig.normalized()),
           /*deferredLoad=*/false) {}

void Game::configureSpawns() {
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

AIRobot* Game::spawnFactoryReplacement(const MilitaryBaseSystem::CompletedOrder& order,
                                 int spawnTeam) {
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
    robot->setPanicEnabled(config.isSurvival());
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

AIRobot* Game::spawnCompanionAlly(const Vector3* posOverride,
                            float yawOverride,
                            AllyCommandMode initialMode) {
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

void Game::dockCompanionAllyToFactory() {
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

void Game::equipAiShoulderMissiles(AIRobot& robot) {
    const RobotClass cls = robot.build().robotClass;
    // SR3 heavy small robot ALWAYS carries shoulder-mounted homing missiles on BOTH shoulders.
    if (cls == RobotClass::SmallSR3) {
        robot.rig.setShoulderMissiles(/*rightSide=*/true, /*leftSide=*/true);
        return;
    }
    if (!config.isSurvival()) {
        // Skirmish matches: all robots carry shoulder-mounted homing missiles.
        if (cls == RobotClass::ScoutSR1 || cls == RobotClass::MediumMR1 ||
            cls == RobotClass::MediumMR3) {
            robot.rig.setShoulderMissiles(/*rightSide=*/true, /*leftSide=*/false);
        } else {
            robot.rig.setShoulderMissiles(/*rightSide=*/false, /*leftSide=*/true);
        }
        return;
    }
    // New Game (Survival): other enemy AI robots are not equipped with shoulder missiles.
    if (robot.teamId != kPlayerTeam) {
        robot.rig.setShoulderMissiles(/*rightSide=*/false, /*leftSide=*/false);
    }
}

void Game::applyNewGameTieredEquipment(AIRobot& robot) {
    if (!config.isSurvival()) return;
    const RobotClass cls = robot.build().robotClass;
    if (cls != RobotClass::Standard && cls != RobotClass::ScoutSR1 &&
        cls != RobotClass::SmallSR3 && cls != RobotClass::Heavy &&
        cls != RobotClass::MediumMR1 && cls != RobotClass::MediumMR3) {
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

GameSaveData Game::captureSaveData() const {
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

void Game::syncSkillsToSystems(bool preserveCurrentHp) {
    player.applySkills(skills, preserveCurrentHp);
    rocketSystem.setSkillMultipliers(skills.weaponDamageMultiplier(),
                                     skills.kineticReloadMultiplier());
}

void Game::applySaveData(const GameSaveData& data) {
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

