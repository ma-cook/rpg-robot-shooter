#include "game/GameSession.hpp"

void Game::refreshFixtureLights(const Vector3& cameraPos) {
    // Tiny 8.5u building wall sconces only visibly light nearby walls;
    // capping their dynamic point lights at 90u (while their emissive
    // glow orbs remain visible to 1200u) keeps GPU light tiles lean.
    constexpr float kFixturePointRadius = 90.0f;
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
    fixtureCandidatesScratch_.clear();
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
                fixtureCandidatesScratch_.push_back(RankedFixtureRef{dSq, fixture});
            }
        }
    }
    std::sort(fixtureCandidatesScratch_.begin(), fixtureCandidatesScratch_.end(),
              [](const RankedFixtureRef& a, const RankedFixtureRef& b) {
                  return a.distance < b.distance;
              });
    for (const RankedFixtureRef& candidate : fixtureCandidatesScratch_) {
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
        // Only activate Central Basement interior lights when actually inside or
        // beside the Central Basement — NEVER when standing at the bottom of a
        // deep surface crater or inside the distant South Robot Base basement!
        const bool inSouthBasement =
            southMilitaryBase.hasBasement() &&
            southMilitaryBase.inBasementHorizontalBounds(cameraPos.x, cameraPos.z, 18.0f);
        const bool inCentralBasement =
            !inSouthBasement &&
            arena.inBasementHorizontalBounds(cameraPos.x, cameraPos.z, 18.0f);
        const bool underground = inCentralBasement && cameraPos.y < 1.5f;
        const bool nearRamp = cameraPos.z <= -40.0f && cameraPos.z >= -146.0f &&
                              std::fabs(cameraPos.x - cityLayout.basement.rampX) <= 32.0f;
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
                // Keep reserved=false so ceiling lamps never evict or outrank
                // robot headlights in the light pool or 12-slot screen tiles.
                id = lighting.registerPointLight(
                    lp, tint, intensity, radius, /*flickers=*/false, 0,
                    /*managed=*/true, /*lifetime=*/0.0f, /*reserved=*/false);
            }
        }

        // Dedicated cool-cyan / teal / amber monitor-alcove & console-desk bounce lights
        // inside the Command & Monitor Room (active only when underground near the room).
        if (cityLayout.basement.hasCommandSideRoom) {
            const BasementSpec& b = cityLayout.basement;
            const float crMidX = (b.commandRoomMinX + b.commandRoomMaxX) * 0.5f;
            const float crMidZ = (b.commandRoomMinZ + b.commandRoomMaxZ) * 0.5f;
            const float cdx = cameraPos.x - crMidX;
            const float cdz = cameraPos.z - crMidZ;
            const bool allowCmdLights = underground && (cdx * cdx + cdz * cdz <= 115.0f * 115.0f);
            struct CmdLightSpec { Vector3 pos; Vector3 tint; float intensity; float radius; };
            const CmdLightSpec specs[6] = {
                // Center East panoramic display cyan screen wash
                {Vector3{b.commandRoomMaxX - 11.0f, b.floorY + 10.2f, crMidZ},
                 Vector3{0.34f, 0.84f, 1.0f}, 3.6f, 38.0f},
                // Journal Command Station console task light (highlights sloped keys & dials)
                {Vector3{b.commandRoomMaxX - 7.5f, b.floorY + 6.2f, crMidZ},
                 Vector3{0.48f, 0.92f, 1.0f}, 2.4f, 20.0f},
                // South monitor alcove teal/cyan wash
                {Vector3{crMidX, b.floorY + 9.6f, b.commandRoomMinZ + 11.5f},
                 Vector3{0.32f, 0.90f, 0.82f}, 2.9f, 34.0f},
                // North monitor alcove cyan/amber wash
                {Vector3{crMidX, b.floorY + 9.6f, b.commandRoomMaxZ - 11.5f},
                 Vector3{0.46f, 0.84f, 0.96f}, 2.9f, 34.0f},
                // West SW corner mainframe server rack warm-amber accent wash
                {Vector3{b.commandRoomMinX + 9.5f, b.floorY + 8.6f, b.commandRoomMinZ + 12.5f},
                 Vector3{0.92f, 0.72f, 0.42f}, 2.2f, 26.0f},
                // West NW corner mainframe server rack warm-amber accent wash
                {Vector3{b.commandRoomMinX + 9.5f, b.floorY + 8.6f, b.commandRoomMaxZ - 12.5f},
                 Vector3{0.92f, 0.72f, 0.42f}, 2.2f, 26.0f},
            };
            for (size_t i = 0; i < commandRoomLightIds_.size(); ++i) {
                int& id = commandRoomLightIds_[i];
                if (id >= 0 && !allowCmdLights) {
                    lighting.unregisterPointLight(id);
                    id = -1;
                } else if (id < 0 && allowCmdLights) {
                    id = lighting.registerPointLight(
                        specs[i].pos, specs[i].tint, specs[i].intensity, specs[i].radius,
                        /*flickers=*/false, 0, /*managed=*/true, /*lifetime=*/0.0f,
                        /*reserved=*/false);
                }
            }
        }
    }
}

Vector3 Game::aiLookDirection(const AIRobot& robot) const {
    const float pitch = robot.rig.armAimPitch;
    const float horizontal = std::cos(pitch);
    return Vector3Normalize(Vector3{std::sin(robot.yaw) * horizontal,
                                    std::sin(pitch),
                                    std::cos(robot.yaw) * horizontal});
}

Vector3 Game::torchBeamDirection(const Vector3& lookDir) {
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

void Game::setPlayerLightsEnabled(bool enabled, bool showToast) {
    if (playerLightsEnabled_ == enabled) return;
    playerLightsEnabled_ = enabled;
    player.rig.setVisorColor(playerLightsEnabled_ ? kAllyVisorColor : ColorHex(0x141d28));
    updateHeadlights();
    if (showToast) {
        salvageToast_ = playerLightsEnabled_ ? "ROBOT LIGHTS: ON [F1]"
                                             : "ROBOT LIGHTS: OFF [F1]";
        salvageToastTimer_ = 2.0f;
    }
}

void Game::updateHeadlights() {
    const Vector3 lampColor{1.0f, 0.78f, 0.46f};  // lightpost amber
    const Vector3 aiRed{1.0f, 0.23f, 0.18f};

    // --- Player -------------------------------------------------------
    if (playerAlive() && playerLightsEnabled_) {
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
                    /*reserved=*/true, /*castsShadow=*/false);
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
    if (playerAlive() && playerLightsEnabled_ && !cameraController.firstPerson) {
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

    // --- Hostile AI radius activation: cap to the closest 8 active enemy
    //     spotlights within 180u so massive 20+ robot brawls never flood
    //     screen light tiles to 20 spotlights/pixel. ---
    headlightRefreshTimer_ -= lastFrameDt_;
    if (headlightRefreshTimer_ > 0.0f) return;
    headlightRefreshTimer_ = kAiHeadlightRefresh;

    constexpr int kMaxEnemySpotlights = 8;
    constexpr float kEnemySpotRadius = 180.0f;
    const float hysteresis = kEnemySpotRadius * LightingSystem::kLightHysteresis;

    struct Ranked {
        float distance;
        AIRobot* robot;
    };
    std::vector<Ranked> inRange;
    inRange.reserve(aiRobots.size());
    for (const auto& robot : aiRobots) {
        if (robot->teamId == kPlayerTeam) continue;
        if (!damageSystem.isAlive(*robot)) continue;
        const float d = distanceXz(robot->position, camera.position);
        const bool alreadyLit = aiHeadlightIds_.count(robot.get()) != 0;
        if (d <= (alreadyLit ? hysteresis : kEnemySpotRadius)) {
            inRange.push_back(Ranked{d, robot.get()});
        }
    }
    std::sort(inRange.begin(), inRange.end(),
              [](const Ranked& a, const Ranked& b) { return a.distance < b.distance; });
    if (static_cast<int>(inRange.size()) > kMaxEnemySpotlights) {
        inRange.resize(kMaxEnemySpotlights);
    }

    // Unregister any active enemy spotlight that fell outside the top-8 closest.
    for (auto it = aiHeadlightIds_.begin(); it != aiHeadlightIds_.end();) {
        bool keep = false;
        if (damageSystem.isAlive(*it->first)) {
            for (const Ranked& r : inRange) {
                if (r.robot == it->first) {
                    keep = true;
                    break;
                }
            }
        }
        if (!keep) {
            lighting.unregisterPointLight(it->second);
            it = aiHeadlightIds_.erase(it);
        } else {
            ++it;
        }
    }

    for (const Ranked& candidate : inRange) {
        if (aiHeadlightIds_.count(candidate.robot) != 0) continue;
        const Vector3 lookDir = aiLookDirection(*candidate.robot);
        const Vector3 dir = torchBeamDirection(lookDir);
        const Vector3 pos = Vector3Add(candidate.robot->rig.headCenterWorld(),
                                       Vector3Scale(lookDir, kHeadlightOffset));
        const int id = lighting.registerSpotLight(
            pos, dir, aiRed, kHeadlightIntensity, kHeadlightRadius,
            kHeadlightCosInner, kHeadlightCosOuter, /*managed=*/true,
            /*reserved=*/true);
        if (id >= 0) aiHeadlightIds_.emplace(candidate.robot, id);
    }
}

void Game::drawVisorGlows(const geom::Frustum* frustum) const {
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
    if (!cameraController.firstPerson && playerAlive() && playerLightsEnabled_) {
        glow(player.rig, player.yaw, kAllyVisorColor, true);
    }
    if (playerAlive() && playerLightsEnabled_) {
        detailGlows(player.rig, player.yaw, player.rig.pelvisYaw, kAllyVisorColor);
    }
    // Only emit the 9 extra per-limb detail glow strips on near Full-LOD
    // robots (< 60u) so distant crowds emit 1 visor cube instead of 10.
    const float detailRangeSq = kRigLodMidDistance * kRigLodMidDistance;
    for (const auto& robot : aiRobots) {
        if (!damageSystem.isAlive(*robot)) continue;
        const float distSq = Vector3DistanceSqr(camera.position, robot->position);
        if (distSq > visorRangeSq) continue;
        if (frustum != nullptr) {
            const float topH = robot->build().topHeight;
            if (!frustum->intersectsSphere(
                    Vector3{robot->position.x, robot->position.y + topH * 0.5f, robot->position.z},
                    topH + 1.0f)) {
                continue;
            }
        }
        const bool friendly = robot->teamId == kPlayerTeam;
        Color color = friendly ? kAllyVisorColor : kEnemyVisorColor;
        if (robot->isPanicking()) {
            // Rapid red/amber strobe makes panicking robots readable at a glance.
            const bool flashAmber = (static_cast<int>(time * 10.0f) & 1) == 0;
            color = flashAmber ? Color{255, 196, 40, 255} : kEnemyVisorColor;
        }
        glow(robot->rig, robot->yaw, color, friendly);
        if (distSq < detailRangeSq) {
            detailGlows(robot->rig, robot->yaw, robot->rig.pelvisYaw, color);
        }
    }
}

float Game::raycastConeLength(const Vector3& origin, const Vector3& dir,
                        float maxDist) const {
    float bestT = maxDist;
    const Ray ray{origin, dir};
    for (const BoundingBox& box : arena.obstacles()) {
        const float t = geom::rayAabb(origin, dir, box, bestT);
        if (t >= 0.0f && t < bestT) bestT = t;
    }
    // City buildings first via 2D DDA so nearby walls immediately shrink bestT!
    for (BuildingPiece* piece : arena.rayCandidates(origin, dir, bestT)) {
        if (piece == nullptr || piece->health <= 0.0f) continue;
        const float t = piece->rayHit(ray, bestT, nullptr);
        if (t >= 0.0f && t < bestT) bestT = t;
    }
    {
        float basementT = 0.0f;
        if (arena.rayHitBasement(ray, bestT, basementT) && basementT < bestT) {
            bestT = basementT;
        }
    }
    if (origin.y > 0.05f && dir.y < -0.005f) {
        const float groundT = -origin.y / dir.y;
        if (groundT >= 0.0f && groundT < bestT) {
            const Vector3 hitPt = Vector3Add(origin, Vector3Scale(dir, groundT));
            if (!arena.inBasementRampOpening(hitPt.x, hitPt.z, 0.5f)) {
                bestT = groundT;
            }
        }
    }
    return std::clamp(bestT, 0.25f, maxDist);
}

void Game::drawVolumetricHeadlightCones(const geom::Frustum& frustum) const {
    const float outerTan =
        std::sqrt(std::max(0.0f, 1.0f - kHeadlightCosOuter * kHeadlightCosOuter)) /
        kHeadlightCosOuter;

    struct CachedCone {
        Vector3 origin{};
        Vector3 dir{};
        float len = 0.0f;
        uint64_t navRev = 0u;
    };
    static std::unordered_map<const void*, CachedCone> sConeCache;
    const uint64_t curNavRev = damageSystem.navigationRevision();

    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();

    const auto emitCone = [&](const void* cacheKey, const Vector3& headPos,
                              const Vector3& lookDir, Color color) {
        const Vector3 dir = torchBeamDirection(lookDir);
        const Vector3 origin = Vector3Add(headPos, Vector3Scale(lookDir, kHeadlightOffset));
        const float dist = Vector3Distance(camera.position, origin);
        if (dist > 205.0f) {
            return;
        }
        const float maxBoundR = kVolumetricConeLength * 0.62f;
        const Vector3 roughMid =
            Vector3Add(origin, Vector3Scale(dir, kVolumetricConeLength * 0.5f));
        if (!frustum.intersectsSphere(roughMid, maxBoundR)) return;

        float coneLen = 0.0f;
        auto it = sConeCache.find(cacheKey);
        if (it != sConeCache.end() && it->second.navRev == curNavRev &&
            Vector3DistanceSqr(origin, it->second.origin) < 0.15f * 0.15f &&
            Vector3DotProduct(dir, it->second.dir) > 0.9994f) {
            coneLen = it->second.len;
        } else {
            coneLen = raycastConeLength(origin, dir, kVolumetricConeLength);
            sConeCache[cacheKey] = CachedCone{origin, dir, coneLen, curNavRev};
        }
        if (coneLen <= 0.35f) return;
        const float endRadius = coneLen * outerTan * 0.85f;
        const float fogFade =
            1.0f - std::clamp((dist - LightingSystem::kFogStart) /
                                  (205.0f - LightingSystem::kFogStart),
                              0.0f, 1.0f) * 0.72f;
        lighting.drawVolumetricCone(origin, dir, coneLen, endRadius,
                                    color, kVolumetricConeOpacity * 1.15f * fogFade);
    };

    if (playerAlive() && playerLightsEnabled_ && !cameraController.firstPerson) {
        const Vector3 aim = cameraController.aimDirection;
        const Vector3 lookDir = Vector3LengthSqr(aim) > 1e-6f
                                    ? Vector3Normalize(aim)
                                    : Vector3{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
        emitCone(&player, player.rig.headCenterWorld(), lookDir, Color{255, 200, 120, 255});
    }
    // Cap volumetric cones to the nearest 8 visible robots (already sorted
    // front-to-back in visibleRobotsScratch_) plus allied headlights.
    constexpr int kMaxEnemyCones = 8;
    int enemyConesDrawn = 0;
    for (const VisibleRobotRef& vr : visibleRobotsScratch_) {
        const AIRobot* robot = vr.robot;
        if (robot == nullptr || !damageSystem.isAlive(*robot)) continue;
        const bool friendly = robot->teamId == kPlayerTeam;
        if (!friendly && enemyConesDrawn >= kMaxEnemyCones) continue;
        if (!friendly) ++enemyConesDrawn;
        const Color color = friendly
                                ? Color{80, 165, 255, 255}
                                : Color{255, 65, 50, 255};
        emitCone(robot, robot->rig.headCenterWorld(), aiLookDirection(*robot), color);
    }

    rlEnableDepthMask();
    EndBlendMode();
}

void Game::broadcastGunshot(const Vector3& position, int sourceTeam) {
    // Throttle gunshot audio-alert scans per team (0.20s window unless the
    // shooter moved >24u) so 100/s Titan gatlings and 20-robot brawls don't
    // scan all 45 AI robots 10,000+ times per second.
    const int slot = (sourceTeam >= 0 && sourceTeam < 3) ? sourceTeam : 2;
    const double now = static_cast<double>(lighting.time());
    const float movedSq = Vector3DistanceSqr(position, lastGunshotBroadcastPos_[slot]);
    if (now - lastGunshotBroadcastTime_[slot] < 0.20 && movedSq < 24.0f * 24.0f) {
        return;
    }
    lastGunshotBroadcastTime_[slot] = now;
    lastGunshotBroadcastPos_[slot] = position;
    for (const auto& robot : aiRobots) {
        robot->notifyHostileShot(position, sourceTeam);
    }
}

bool Game::teammateInBeamCorridor(const AIRobot& robot,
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

AiTargetSnapshot Game::playerSnapshot() const {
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
    const RobotBuild& b = player.rig.build();
    snapshot.torsoHeight = b.torsoTopY;
    snapshot.headHeight = b.headY;
    snapshot.legHeight = b.legHeight;
    snapshot.shoulderX = b.shoulderX;
    snapshot.legOffsetX = b.legOffsetX;
    snapshot.hasPartCenters = !snapshot.dead;
    if (!snapshot.dead) {
        for (int p = 0; p < kRobotPartCount; ++p) {
            snapshot.partDestroyed[p] = player.parts[p].destroyed;
            snapshot.partCenters[p] = player.rig.partAimWorld(static_cast<RobotPart>(p));
        }
    }
    return snapshot;
}

AiTargetSnapshot Game::robotSnapshot(const AIRobot& robot) const {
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
    const RobotBuild& b = robot.build();
    snapshot.torsoHeight = b.torsoTopY;
    snapshot.headHeight = b.headY;
    snapshot.legHeight = b.legHeight;
    snapshot.shoulderX = b.shoulderX;
    snapshot.legOffsetX = b.legOffsetX;
    snapshot.hasPartCenters = !snapshot.dead;
    if (!snapshot.dead) {
        for (int p = 0; p < kRobotPartCount; ++p) {
            snapshot.partDestroyed[p] = robot.parts[p].destroyed;
            snapshot.partCenters[p] = robot.rig.partAimWorld(static_cast<RobotPart>(p));
        }
    }
    return snapshot;
}

const std::vector<AiTargetSnapshot>& Game::buildTargets() {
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

const std::vector<Vector3>& Game::robotPositions() {
    std::vector<Vector3>& positions = robotPositionScratch_;
    positions.clear();
    if (positions.capacity() < aiRobots.size() + 1) positions.reserve(aiRobots.size() + 1);
    positions.push_back(player.position);
    for (const auto& robot : aiRobots) {
        positions.push_back(robot->position);
    }
    return positions;
}

void Game::beginSpectating() {
    AIRobot* ally = firstLivingAlly();
    if (ally == nullptr) return;
    spectating_ = true;
    spectatorAi_ = ally;
    cameraController.setSpectatorTarget(ally);
    hud.setSpectator(true, aiNumber(ally));
    if (smokeMode) smokeSpectatorEntered_ = true;
}

void Game::refreshSpectator() {
    if (!spectating_) return;
    if (spectatorAi_ != nullptr && damageSystem.isAlive(*spectatorAi_)) return;
    AIRobot* ally = firstLivingAlly();
    if (ally == nullptr) return;
    spectatorAi_ = ally;
    cameraController.setSpectatorTarget(ally);
    hud.setSpectator(true, aiNumber(ally));
}

void Game::endMatch(const char* result, bool allowRespawn) {
    if (gameOver) return;
    gameOver = true;
    spectating_ = false;
    spectatorAi_ = nullptr;
    hud.setSpectator(false, 0);
    hud.showGameOver(result, allowRespawn);
    input.releasePointerLock();
}

void Game::respawnPlayer() {
    const Vector3 factoryPos =
        (cityLayout.basement.enabled && cityLayout.basement.hasSmallRobotFactory)
            ? cityLayout.basement.factorySpawnPos
            : playerSpawn;
    const float respawnYaw = (factoryPos.y < -1.0f) ? PI : 0.0f;

    const int lostExp = experience.applyDeathPenalty(0.20f);
    inventory.clear();
    inventory.setOpen(false);
    mechLoadout.setOpen(false);
    worldMap.setOpen(false);
    repairBays.closeModal();
    allyFactory.closeTerminal();
    allyFactory.closeAllyMenu();
    basementJournal.closeJournal();
    basementStorage.closeModal();

    // Restore complete stock chassis/internal parts at the Small Robot Factory
    // while preserving any upgraded Dash Unit & equipped weapons.
    auto respawnParts = mechLoadout.captureChassisAndInternalParts();
    const bool isSR1 = (player.rig.build().robotClass == RobotClass::ScoutSR1);
    respawnParts[0] = isSR1 ? ItemId::PartHeadSR1 : ItemId::PartHead;
    respawnParts[1] = isSR1 ? ItemId::PartTorsoSR1 : ItemId::PartTorso;
    respawnParts[2] = isSR1 ? ItemId::PartArmSR1 : ItemId::PartArm;
    respawnParts[3] = isSR1 ? ItemId::PartArmSR1 : ItemId::PartArm;
    respawnParts[4] = isSR1 ? ItemId::PartLegSR1 : ItemId::PartLeg;
    respawnParts[5] = isSR1 ? ItemId::PartLegSR1 : ItemId::PartLeg;
    respawnParts[6] = ItemId::PartReactor;
    respawnParts[7] = isSR1 ? ItemId::PartJumpJetsSR1 : ItemId::PartJumpJets;
    if (!MechLoadout::isDashPartItem(respawnParts[8])) {
        respawnParts[8] = isSR1 ? ItemId::PartDashSR1 : ItemId::PartDashSR2;
    }
    mechLoadout.restoreChassisAndInternalParts(respawnParts);
    player.respawnAt(factoryPos, respawnYaw, skills);
    mechLoadout.syncToRobot(player);
    player.powerCharge.resetAll();
    playerMissileLock_.reset();
    playerMissileTargetAi_ = nullptr;
    cameraController.setSpectatorTarget(nullptr);
    cameraController.yaw = respawnYaw;
    cameraController.pitch = 0.0f;
    gameOver = false;
    spectating_ = false;
    spectatorAi_ = nullptr;
    hud.setSpectator(false, 0);
    hud.clearGameOver();
    worldMap.revealAround(player.position);

    if (lostExp > 0) {
        salvageToast_ = TextFormat("RESPAWNED AT FACTORY  (-%d EXP | INVENTORY LOST)", lostExp);
    } else {
        salvageToast_ = "RESPAWNED AT FACTORY  (INVENTORY LOST)";
    }
    salvageToastTimer_ = 3.6f;
}

void Game::onRobotDeath(Damageable& entity) {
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

    // Immediately silence any active continuous jumpjet/dash thruster audio for the destroyed mech.
    if (playerDied) {
        soundSystem.stopThrustersForOwner(reinterpret_cast<uintptr_t>(&player));
    } else if (deadAi != nullptr) {
        soundSystem.stopThrustersForOwner(reinterpret_cast<uintptr_t>(deadAi));
    }

    // Play class-specific robot destruction sound effect.
    if (playerDied) {
        soundSystem.playWeapon(WeaponSound::SmallRobotDestroyed, player.position,
                               /*isPlayer=*/true);
    } else if (deadAi != nullptr) {
        WeaponSound destroySfx = WeaponSound::SmallRobotDestroyed;
        switch (deadAi->build().robotClass) {
            case RobotClass::ScoutSR1:  destroySfx = WeaponSound::SmallRobotDestroyed; break;
            case RobotClass::Standard:  destroySfx = WeaponSound::SmallRobotDestroyed; break;
            case RobotClass::SmallSR3:  destroySfx = WeaponSound::SmallRobotDestroyed; break;
            case RobotClass::MediumMR1: destroySfx = WeaponSound::MediumRobotDestroyed; break;
            case RobotClass::Heavy:     destroySfx = WeaponSound::MediumRobotDestroyed; break;
            case RobotClass::MediumMR3: destroySfx = WeaponSound::MediumRobotDestroyed; break;
            case RobotClass::Large:     destroySfx = WeaponSound::LargeRobotDestroyed; break;
            case RobotClass::Titan:     destroySfx = WeaponSound::TitanRobotDestroyed; break;
        }
        soundSystem.playWeapon(destroySfx, deadAi->position, false);
    }

    // Destroyed enemy AI robots explode (torso) or topple to the ground
    // (head) and leave examinable scrap metal wreckage behind.
    if (deadAi != nullptr) {
        deadAi->rig.visible = false;
        if (deadAi == companionAi_) {
            companionAi_ = nullptr;
            allyFactory.markDocked();
            salvageToast_ = "ALLIED SR2 DESTROYED - REBUILD AT BASEMENT FACTORY";
            salvageToastTimer_ = 3.2f;
        }
        if (deadAi->teamId != player.teamId) {
            salvageSystem.spawnFromRobot(*deadAi, &arena, &debrisSystem, &lighting);
            // Queue a 3-minute replacement at the matching North Military Base factory!
            if (militaryBase.isOperational()) {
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
        } else if (config.isTeamMode() && southMilitaryBase.isOperational()) {
            // Team Skirmish: operational South Base fabricates allied replacements!
            southMilitaryBase.queueReplacement(deadAi->build().robotClass,
                                               deadAi->position,
                                               deadAi->searchCenter());
        }
    }

    const bool canRespawnAtFactory =
        cityLayout.basement.enabled && cityLayout.basement.hasSmallRobotFactory;
    if (config.isDuel()) {
        if (playerDied) {
            endMatch("AI WINS", canRespawnAtFactory);
        } else if (totalAliveAi() == 0) {
            endMatch("YOU WIN", false);  // both the heavy bird robot and the smaller robot are down
        }
        return;
    }

    if (config.isFfa() || config.isSurvival()) {
        const int remainingFoes =
            config.isSurvival() ? aliveAiCount(kEnemyTeam) : totalAliveAi();
        if (playerDied) {
            endMatch("ROBOT DESTROYED", canRespawnAtFactory);
        } else if (remainingFoes == 0 && playerAlive()) {
            endMatch("YOU WIN", false);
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

void Game::handleFootstep(const Vector3& footPos, RobotClass cls, bool isPlayer) {
    float pitch = 1.0f;
    float volumeScale = 1.0f;
    float maxRange = 160.0f;
    switch (cls) {
        case RobotClass::ScoutSR1:
            pitch = 1.06f; volumeScale = 0.90f; maxRange = 145.0f; break;
        case RobotClass::Standard:
            pitch = 1.00f; volumeScale = 1.00f; maxRange = 160.0f; break;
        case RobotClass::SmallSR3:
            pitch = 0.95f; volumeScale = 1.05f; maxRange = 175.0f; break;
        case RobotClass::MediumMR1:
            pitch = 0.94f; volumeScale = 1.04f; maxRange = 185.0f; break;
        case RobotClass::Heavy:
            pitch = 0.90f; volumeScale = 1.08f; maxRange = 195.0f; break;
        case RobotClass::MediumMR3:
            pitch = 0.85f; volumeScale = 1.12f; maxRange = 210.0f; break;
        case RobotClass::Large:
            pitch = 0.78f; volumeScale = 1.15f; maxRange = 250.0f; break;
        case RobotClass::Titan:
            pitch = 0.65f; volumeScale = 1.25f; maxRange = 330.0f; break;
    }
    soundSystem.playFootstep(footPos, isPlayer, pitch, volumeScale, maxRange);
}

void Game::updateRobotMobilityAudio() {
    if (gameOver) {
        soundSystem.stopAllThrusters();
        return;
    }

    const auto thrusterPitchFor = [](RobotClass cls) -> float {
        switch (cls) {
            case RobotClass::ScoutSR1:  return 1.06f;
            case RobotClass::Standard:  return 1.00f;
            case RobotClass::SmallSR3:  return 0.96f;
            case RobotClass::MediumMR1: return 0.96f;
            case RobotClass::Heavy:     return 0.92f;
            case RobotClass::MediumMR3: return 0.88f;
            case RobotClass::Large:     return 0.84f;
            case RobotClass::Titan:     return 0.76f;
        }
        return 1.0f;
    };

    const bool pAlive = playerAlive() && !spectating_;
    const float pPitch = thrusterPitchFor(player.rig.build().robotClass);
    const uintptr_t playerKey = reinterpret_cast<uintptr_t>(&player);
    soundSystem.updateThrusterSound(WeaponSound::Jumpjet, playerKey,
                                    pAlive && player.jumpjetActive(),
                                    player.position, /*isPlayer=*/true, pPitch);
    soundSystem.updateThrusterSound(WeaponSound::Dash, playerKey,
                                    pAlive && player.dashing(),
                                    player.position, /*isPlayer=*/true, pPitch);

    for (const auto& robot : aiRobots) {
        if (!robot) continue;
        const bool alive = damageSystem.isAlive(*robot);
        const float aiPitch = thrusterPitchFor(robot->build().robotClass);
        const uintptr_t aiKey = reinterpret_cast<uintptr_t>(robot.get());
        soundSystem.updateThrusterSound(WeaponSound::Jumpjet, aiKey,
                                        alive && robot->jumpjetActive(),
                                        robot->position, /*isPlayer=*/false, aiPitch);
        soundSystem.updateThrusterSound(WeaponSound::Dash, aiKey,
                                        alive && robot->dashing(),
                                        robot->position, /*isPlayer=*/false, aiPitch);
    }
}

void Game::handleAiMissile(AIRobot& robot, const AIRobot::MissileLaunchEvent& ev) {
    broadcastGunshot(robot.position, robot.teamId);
    const float dmgMult = robot.powerCharge.damageMultiplierFor(ReactorChargeType::Missile);
    const int tier = robot.powerCharge.tierFor(ReactorChargeType::Missile);
    const bool mslT2 = robot.partTiers().shoulderMissile >= 2;
    if (rocketSystem.fireMissileSalvo(ev.origins, ev.launchDirection, &robot,
                                      ev.target, ev.targetPos, ev.targetAimHeight,
                                      /*isPlayer=*/false, dmgMult, tier, mslT2)) {
        const Vector3 lightCol =
            (tier >= 2) ? Vector3{0.72f, 0.24f, 1.0f}
                        : ((tier == 1) ? Vector3{1.0f, 0.52f, 0.12f}
                                       : Vector3{1.0f, 0.36f, 0.24f});
        lighting.registerPointLight(ev.origins[1], lightCol,
                                    5.5f, 18.0f, false, 0, false, 0.16f);
        soundSystem.playWeapon(WeaponSound::Rocket, ev.origins[1], false);
    }
}

void Game::handleAiRocket(AIRobot& robot, const Vector3& origin, const Vector3& dir) {
    broadcastGunshot(robot.position, robot.teamId);
    const float dmgMult = robot.powerCharge.damageMultiplierFor(ReactorChargeType::Rocket);
    const int tier = robot.powerCharge.tierFor(ReactorChargeType::Rocket);
    const bool rktT2 = robot.partTiers().shoulderRocket >= 2;
    if (rocketSystem.fireIndependent(origin, dir, &robot, dmgMult, tier, rktT2)) {
        const Vector3 lightCol =
            (tier >= 2) ? Vector3{0.72f, 0.24f, 1.0f} : Vector3{1.0f, 0.54f, 0.16f};
        lighting.registerPointLight(origin, lightCol,
                                    5.5f, 18.0f, false, 0, false, 0.14f);
        soundSystem.playWeapon(WeaponSound::Rocket, origin, false);
    }
}

void Game::handleAiArtillery(AIRobot& robot, const Vector3& origin,
                       const Vector3& launchVelocity) {
    broadcastGunshot(robot.position, robot.teamId);
    const float dmgMult = robot.powerCharge.damageMultiplierFor(ReactorChargeType::Rocket);
    const int tier = robot.powerCharge.tierFor(ReactorChargeType::Rocket);
    if (rocketSystem.fireArtilleryShell(origin, launchVelocity, &robot, dmgMult, tier)) {
        const Vector3 lightCol =
            (tier >= 2) ? Vector3{0.72f, 0.24f, 1.0f} : Vector3{1.0f, 0.48f, 0.14f};
        lighting.registerPointLight(origin, lightCol,
                                    9.0f, 30.0f, false, 0, false, 0.22f);
        soundSystem.playWeapon(WeaponSound::ArtilleryCannon, origin, false);
    }
}

void Game::handleAiTurretShot(AIRobot& robot, const LaserShot& shot) {
    if (!robot.isPanicking() && teammateInBeamCorridor(robot, shot) &&
        laserSystem.wouldHitFriendly(shot)) {
        return;
    }
    broadcastGunshot(robot.position, robot.teamId);
    LaserShot taggedShot = shot;
    taggedShot.weaponKind = LaserWeaponKind::Rifle;
    laserSystem.fireProjectile(taggedShot);
    soundSystem.playWeapon(WeaponSound::Rifle, robot.position, false);
}

void Game::handleAiShot(AIRobot& robot, const LaserShot& shot) {
    // Cheap geometric pre-check: `wouldHitFriendly` runs a full beam
    // raycast per muzzle, so only pay for it when a living teammate is
    // actually inside the (generously widened) beam corridor.
    // Panicking AI robots in New Game intentionally ignore teammate safety
    // so they can attack fellow AI robots in their detection radius.
    if (!robot.isPanicking() && teammateInBeamCorridor(robot, shot) &&
        laserSystem.wouldHitFriendly(shot)) {
        if (smokeMode) smokeAiAllyBlocked_ = true;
        robot.noteAllyBlockedShot();
        return;
    }
    broadcastGunshot(robot.position, robot.teamId);
    const float costPerBolt =
        shot.energyCost >= 0.0f ? shot.energyCost : kLaserCostPerBolt;
    const bool anyBarrel =
        shot.fireLeft || shot.fireRight || shot.fireShoulderLeft || shot.fireShoulderRight;
    const bool canAfford =
        robot.maxEnergy <= 0.0f || costPerBolt <= 1e-4f ||
        robot.energy + 1e-4f >= costPerBolt;
    const WeaponLoadout loadout = robot.build().weaponLoadout;
    LaserWeaponKind weaponKind = LaserWeaponKind::Handgun;
    WeaponSound sfx = WeaponSound::Handgun;
    if (loadout == WeaponLoadout::DualGatlings) {
        weaponKind = LaserWeaponKind::Gatling;
        sfx = WeaponSound::Gatling;
    } else if (loadout == WeaponLoadout::TwoHandedRifle ||
               loadout == WeaponLoadout::DualRifles) {
        weaponKind = LaserWeaponKind::Rifle;
        sfx = WeaponSound::Rifle;
    }
    LaserShot taggedShot = shot;
    taggedShot.weaponKind = weaponKind;
    const float effectiveBefore =
        player.totalPartsHealth() + damageSystem.getShield(player);
    laserSystem.fire(taggedShot);
    if (anyBarrel && canAfford) {
        soundSystem.playWeapon(sfx, robot.position, false);
    }
    const float effectiveAfter =
        player.totalPartsHealth() + damageSystem.getShield(player);
    const bool hitPlayer = effectiveAfter < effectiveBefore - 1e-3f;
    if (smokeMode && hitPlayer) smokePlayerDamaged_ = true;
    if (smokeMode && hitPlayer && !smokeAiBeamDone_ && smokeAiBeamFrames_ == 0) {
        smokeAiBeamFrames_ = 2;
    }
}

void Game::firePlayerVolley(const Vector3* aimOverride) {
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

    effectiveBeforeScratch_.clear();
    effectiveBeforeScratch_.reserve(aiRobots.size());
    for (const auto& robot : aiRobots) {
        effectiveBeforeScratch_.push_back(robot->totalPartsHealth() +
                                          damageSystem.getShield(*robot));
    }

    const RobotBuild& pb = player.rig.build();
    const float weaponRange =
        pb.weaponRange * (input.raiseArms() ? skills.aimedRangeMultiplier() : 1.0f);
    const float laserPowerMult =
        player.powerCharge.damageMultiplierFor(ReactorChargeType::Laser);
    const int laserPowerTier =
        player.powerCharge.tierFor(ReactorChargeType::Laser);
    const float weaponDamage =
        pb.weaponDamage * skills.weaponDamageMultiplier() * laserPowerMult;
    const float energyCost =
        mechLoadout.activeHandEnergyCost() * skills.laserEnergyCostMultiplier();
    const bool playerHasEnergy =
        player.maxEnergy <= 0.0f || energyCost <= 1e-4f ||
        player.energy + 1e-4f >= energyCost;
    LaserShot shot{muzzleRightArm, muzzleLeftArm, aim, &player, fireSlot0, fireSlot1,
                   Vector3{}, Vector3{}, false, false, weaponRange, weaponDamage,
                   energyCost,
                   mechLoadout.hasTwoHandedRifle() ? LaserWeaponKind::Rifle
                                                   : LaserWeaponKind::Handgun,
                   laserPowerTier};
    laserSystem.fire(shot);
    if (playerHasEnergy) {
        soundSystem.playWeapon(mechLoadout.hasTwoHandedRifle() ? WeaponSound::Rifle
                                                               : WeaponSound::Handgun,
                               player.position, /*isPlayer=*/true);
    }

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
        const bool hitThisBot = effectiveAfter < effectiveBeforeScratch_[i] - 1e-3f;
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
                lastPlayerTarget_ = &robot;
                robot.notifyAttackedBy(&player, player.position);
            }
        }
    }
}

bool Game::projectMissileTargetSquare(const AIRobot& bot,
                                      Vector2& outCenter,
                                      float& outBoxSize) const {
    const Vector3 camDelta = Vector3Subtract(camera.target, camera.position);
    if (Vector3LengthSqr(camDelta) < 1e-8f) {
        return false;
    }
    const Vector3 camFwd = Vector3Normalize(camDelta);
    const RobotBuild& tb = bot.build();
    const Vector3 centerW =
        Vector3Add(bot.position, Vector3{0.0f, tb.topHeight * 0.52f, 0.0f});
    const Vector3 topW =
        Vector3Add(bot.position, Vector3{0.0f, tb.topHeight, 0.0f});
    const Vector3 botW = bot.position;

    const Vector3 toTarget = Vector3Subtract(centerW, camera.position);
    if (Vector3DotProduct(toTarget, camFwd) <= 0.5f) {
        return false;
    }

    outCenter = GetWorldToScreen(centerW, camera);
    const Vector2 sTop = GetWorldToScreen(topW, camera);
    const Vector2 sBot = GetWorldToScreen(botW, camera);
    const float pixelH = std::fabs(sBot.y - sTop.y);
    outBoxSize = std::clamp(pixelH * 1.12f, 44.0f, 185.0f);
    return true;
}

void Game::updatePlayerMissileLock(float dt) {
    if (gameOver || spectating_ || !playerAlive() ||
        !mechLoadout.hasAnyShoulderMissile() ||
        player.parts[static_cast<int>(RobotPart::Torso)].destroyed) {
        playerMissileLock_.reset();
        playerMissileTargetAi_ = nullptr;
        return;
    }

    const Vector3 rayOrigin = camera.position;
    const Vector2 reticleScreen{
        static_cast<float>(GetScreenWidth()) * 0.5f + cameraController.aimSwayPixels.x,
        static_cast<float>(GetScreenHeight()) * 0.5f + cameraController.aimSwayPixels.y,
    };

    const AIRobot* reticleEnemy = nullptr;
    float bestMetric = 1e30f;
    const AIRobot* trackedAi = nullptr;
    bool trackedValid = false;

    const float maxMslRange =
        mechLoadout.hasTier2ShoulderMissile() ? RocketSystem::kMissileT2MaxRange
                                              : RocketSystem::kMissileMaxRange;
    for (const auto& robotPtr : aiRobots) {
        const AIRobot& bot = *robotPtr;
        if (bot.teamId == player.teamId || !damageSystem.isAlive(bot)) continue;

        const Vector3 chest = Vector3Add(bot.position, Vector3{0.0f, bot.build().torsoTopY, 0.0f});
        const float distFromPlayer = Vector3Distance(player.position, bot.position);
        const bool inRange = distFromPlayer <= maxMslRange;

        if (&bot == playerMissileLock_.target) {
            if (inRange) {
                trackedValid = true;
                trackedAi = &bot;
            }
        }
        if (!inRange) continue;

        // Lock-on zone matches the exact screen-space red targeting square
        // drawn around the enemy AI robot on the HUD.
        Vector2 boxCenter{};
        float boxSize = 0.0f;
        if (!projectMissileTargetSquare(bot, boxCenter, boxSize)) continue;

        const float halfBox = boxSize * 0.5f;
        const float dx = std::fabs(reticleScreen.x - boxCenter.x);
        const float dy = std::fabs(reticleScreen.y - boxCenter.y);
        if (dx > halfBox || dy > halfBox) continue;

        // Require clear line of sight to start/hold reticle on target.
        if (!tacticalMap.lineOfSight(rayOrigin, chest)) continue;

        const float metric =
            std::hypot(dx, dy) / std::max(halfBox, 1.0f) + distFromPlayer * 1e-4f;
        if (metric < bestMetric) {
            bestMetric = metric;
            reticleEnemy = &bot;
        }
    }

    playerMissileLock_.update(dt, reticleEnemy, trackedValid);
    if (playerMissileLock_.target == nullptr) {
        playerMissileTargetAi_ = nullptr;
    } else if (trackedAi != nullptr && playerMissileLock_.target == trackedAi) {
        playerMissileTargetAi_ = trackedAi;
    } else if (reticleEnemy != nullptr && playerMissileLock_.target == reticleEnemy) {
        playerMissileTargetAi_ = reticleEnemy;
    } else {
        playerMissileTargetAi_ = nullptr;
        for (const auto& robotPtr : aiRobots) {
            if (robotPtr.get() == playerMissileLock_.target && damageSystem.isAlive(*robotPtr)) {
                playerMissileTargetAi_ = robotPtr.get();
                break;
            }
        }
    }
}

bool Game::firePlayerMissiles() {
    if (gameOver || spectating_ || !playerAlive()) return false;
    if (player.parts[static_cast<int>(RobotPart::Torso)].destroyed) return false;
    if (!mechLoadout.hasAnyShoulderMissile()) return false;
    if (!playerMissileLock_.isLocked() || playerMissileTargetAi_ == nullptr) return false;
    if (!damageSystem.isAlive(*playerMissileTargetAi_)) return false;

    const bool hasRight = mechLoadout.hasShoulderMissile(true);
    const bool hasLeft = mechLoadout.hasShoulderMissile(false);
    const bool primaryRight = hasRight;
    Vector3 origins[3]{};
    for (int t = 0; t < 3; ++t) {
        origins[t] = player.rig.missileMuzzleWorld(primaryRight, t);
    }

    // Launch along the player's current aim angle (horizontal when aiming flat,
    // lofted upward over buildings when pitched up, or downward from high ground!).
    Vector3 launchDir = cameraController.aimDirection;
    if (Vector3LengthSqr(launchDir) < 1e-8f) {
        launchDir = Vector3{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
    } else {
        launchDir = Vector3Normalize(launchDir);
    }

    const float targetH = playerMissileTargetAi_->build().torsoTopY;
    const Vector3 targetPos = Vector3Add(
        playerMissileTargetAi_->position, Vector3{0.0f, targetH, 0.0f});

    const float missilePowerMult =
        player.powerCharge.damageMultiplierFor(ReactorChargeType::Missile);
    const int missilePowerTier =
        player.powerCharge.tierFor(ReactorChargeType::Missile);
    const bool mslT2 = mechLoadout.hasTier2ShoulderMissile();
    if (!rocketSystem.fireMissileSalvo(origins, launchDir, &player,
                                       playerMissileTargetAi_, targetPos, targetH,
                                       /*isPlayer=*/true, missilePowerMult,
                                       missilePowerTier, mslT2)) {
        return false;
    }
    // Dual shoulder missile mounts (e.g. SR3) simultaneously fire the second shoulder pod!
    if (hasRight && hasLeft) {
        Vector3 leftOrigins[3]{};
        for (int t = 0; t < 3; ++t) {
            leftOrigins[t] = player.rig.missileMuzzleWorld(false, t);
        }
        rocketSystem.fireMissileSalvo(leftOrigins, launchDir, &player,
                                      playerMissileTargetAi_, targetPos, targetH,
                                      /*isPlayer=*/false, missilePowerMult,
                                      missilePowerTier, mslT2);
    }

    player.rig.shoulderMissileLoaded = false;
    const Vector3 launchCol =
        (missilePowerTier >= 2) ? Vector3{0.72f, 0.24f, 1.0f}
                                : ((missilePowerTier == 1) ? Vector3{1.0f, 0.52f, 0.12f}
                                                           : Vector3{1.0f, 0.36f, 0.24f});
    lighting.registerPointLight(origins[1], launchCol,
                                5.5f, 18.0f, false, 0, false, 0.16f);
    soundSystem.playWeapon(WeaponSound::Rocket, origins[1], /*isPlayer=*/true);

    // Alert the locked enemy robot to the incoming salvo.
    for (const auto& robot : aiRobots) {
        if (robot.get() == playerMissileTargetAi_) {
            robot->notifyAttackedBy(&player, player.position);
            break;
        }
    }

    playerMissileLock_.reset();
    playerMissileTargetAi_ = nullptr;
    return true;
}

void Game::fireRocket() {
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
    const bool mk2Pod = mechLoadout.hasMk2ShoulderRocket();
    const bool t2Pod = mechLoadout.hasTier2ShoulderRocket();
    const float rocketPowerMult =
        player.powerCharge.damageMultiplierFor(ReactorChargeType::Rocket);
    const int rocketPowerTier =
        player.powerCharge.tierFor(ReactorChargeType::Rocket);
    if (rocketSystem.fire(origin, direction, &player, mk2Pod,
                          rocketPowerMult, rocketPowerTier, t2Pod)) {
        player.rig.shoulderRocketLoaded = false;
        const Vector3 launchCol =
            (rocketPowerTier >= 2) ? Vector3{0.72f, 0.24f, 1.0f}
                                   : Vector3{1.0f, 0.54f, 0.16f};
        lighting.registerPointLight(origin, launchCol,
                                    5.0f, 16.0f, false, 0, false, 0.14f);
        soundSystem.playWeapon(WeaponSound::Rocket, origin, /*isPlayer=*/true);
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

void Game::drawPlayerJumpjet() const {
    // Emissive nozzle-bell interior ignition cores in the lit world pass; the
    // full multi-layered volumetric plasma cones, Mach shock diamonds, ground
    // downwash rings, and exhaust particles render in drawThrusterEffects().
    const auto emitNozzleCores = [&](const RobotRig& rig) {
        const float strength = rig.jumpjetBlend;
        if (strength <= 0.02f) return;
        const float s = std::max(0.75f, rig.build().legHeight / 2.98f);
        const float rFoot = 0.16f * s * (0.75f + 0.25f * strength);
        const float rPack = 0.20f * s * (0.75f + 0.25f * strength);
        for (const bool left : {true, false}) {
            if (!rig.legDestroyed[left ? 0 : 1]) {
                const Vector3 foot = rig.footWorld(left);
                lighting.drawCube(Vector3{foot.x, foot.y - 0.08f * s, foot.z},
                                  Vector3{rFoot, rFoot * 0.85f, rFoot},
                                  ColorHex(0xfff4c8), 0.0f, true, 1.95f);
            }
            const Vector3 pack = rig.backThrusterWorld(left);
            lighting.drawCube(pack, Vector3{rPack, rPack, rPack},
                              ColorHex(0xfff2be), rig.yaw, true, 2.0f);
        }
    };
    if (player.jumpjetActive() || player.rig.jumpjetBlend > 0.02f) {
        emitNozzleCores(player.rig);
    }
    for (const VisibleRobotRef& vr : visibleRobotsScratch_) {
        if (vr.robot != nullptr &&
            (vr.robot->jumpjetActive() || vr.robot->rig.jumpjetBlend > 0.02f)) {
            emitNozzleCores(vr.robot->rig);
        }
    }
}

void Game::drawDashTrails() const {
    // Emissive nozzle ignition cores for dashing robots; the full afterburner
    // plumes, Mach shock diamonds, kinetic shockwave rings, aerodynamic
    // slipstream ribbons, and trailing spark/smoke wake render in drawThrusterEffects().
    const auto emitDashCores = [&](const RobotRig& rig) {
        const float strength = rig.dashBlend;
        if (strength <= 0.05f) return;
        const float s = std::max(0.75f, rig.build().legHeight / 2.98f);
        const bool scoutTint = (rig.build().robotClass == RobotClass::ScoutSR1 ||
                                rig.build().robotClass == RobotClass::MediumMR1);
        const Color coreCol = scoutTint ? ColorHex(0xc8f6ff) : ColorHex(0xffeec4);
        const float rPack = 0.22f * s * (0.75f + 0.25f * strength);
        for (const bool left : {true, false}) {
            lighting.drawCube(rig.backThrusterWorld(left),
                              Vector3{rPack, rPack, rPack}, coreCol, rig.yaw, true, 2.1f);
        }
    };
    if (player.dashing() || player.rig.dashBlend > 0.05f) emitDashCores(player.rig);
    for (const VisibleRobotRef& vr : visibleRobotsScratch_) {
        if (vr.robot != nullptr &&
            (vr.robot->dashing() || vr.robot->rig.dashBlend > 0.05f)) {
            emitDashCores(vr.robot->rig);
        }
    }
}

void Game::updateThrusterVfx(float dt) {
    if (dt <= 0.0f) return;

    auto nextRand = [&]() -> float {
        thrusterVfxRng_ ^= thrusterVfxRng_ << 13;
        thrusterVfxRng_ ^= thrusterVfxRng_ >> 17;
        thrusterVfxRng_ ^= thrusterVfxRng_ << 5;
        return static_cast<float>(thrusterVfxRng_ & 0xFFFFu) / 65535.0f;
    };
    auto randRange = [&](float lo, float hi) -> float {
        return lo + (hi - lo) * nextRand();
    };
    auto spawnParticle = [&](const Vector3& pos, const Vector3& vel, float life,
                             float startR, float endR, Color col, bool additive) {
        ThrusterParticle& p = thrusterParticles_[thrusterParticleCursor_];
        thrusterParticleCursor_ = (thrusterParticleCursor_ + 1u) % kMaxThrusterParticles;
        p.pos = pos;
        p.vel = vel;
        p.age = 0.0f;
        p.life = life;
        p.startRadius = startR;
        p.endRadius = endR;
        p.color = col;
        p.additive = additive;
    };

    // 1. Advance active thruster sparks, plasma embers, and smoke/dust puffs.
    for (ThrusterParticle& p : thrusterParticles_) {
        if (p.life <= 0.0f || p.age >= p.life) continue;
        p.age += dt;
        const float drag = p.additive ? std::exp(-2.8f * dt) : std::exp(-4.2f * dt);
        p.vel = Vector3Scale(p.vel, drag);
        if (!p.additive) {
            p.vel.y += 1.6f * dt;  // warm exhaust vapor rises gently
        } else {
            p.vel.y -= 5.5f * dt;  // hot metallic sparks arc slightly under gravity
        }
        p.pos = Vector3Add(p.pos, Vector3Scale(p.vel, dt));
    }

    // 2. Dynamic flickering thruster point light on the player robot when jetting/dashing.
    const bool pJet = playerAlive() && player.jumpjetActive();
    const bool pDash = playerAlive() && player.dashing();
    if (pJet || pDash) {
        const Vector3 backCenter = Vector3Scale(
            Vector3Add(player.rig.backThrusterWorld(true),
                       player.rig.backThrusterWorld(false)),
            0.5f);
        const float flick = 0.86f + 0.14f * std::sin(jetFlamePhase_ * 49.0f) +
                            0.08f * std::cos(jetFlamePhase_ * 83.0f);
        const bool scoutTint = (player.rig.build().robotClass == RobotClass::ScoutSR1);
        const Vector3 col = pDash
            ? (scoutTint ? Vector3{0.42f, 0.88f, 1.0f} : Vector3{1.0f, 0.62f, 0.24f})
            : Vector3{1.0f, 0.56f, 0.18f};
        const float intensity = (pDash ? 4.8f : 4.0f) * flick;
        const float radius = pDash ? 18.0f : 15.0f;
        if (playerThrusterLightId_ >= 0) {
            if (!lighting.updatePointLight(playerThrusterLightId_, backCenter, col,
                                           intensity, radius)) {
                playerThrusterLightId_ = -1;
            }
        }
        if (playerThrusterLightId_ < 0) {
            playerThrusterLightId_ = lighting.registerPointLight(
                backCenter, col, intensity, radius, /*flicker=*/false, 0,
                /*managed=*/true, /*lifetime=*/0.0f, /*reserved=*/false);
        }
    } else if (playerThrusterLightId_ >= 0) {
        lighting.unregisterPointLight(playerThrusterLightId_);
        playerThrusterLightId_ = -1;
    }

    // 3. Emit fresh sparks, embers, exhaust vapor, and ground downwash dust at ~60 Hz.
    thrusterEmitAccum_ += dt;
    constexpr float kEmitStep = 1.0f / 60.0f;
    int emitTicks = 0;
    while (thrusterEmitAccum_ >= kEmitStep && emitTicks < 3) {
        thrusterEmitAccum_ -= kEmitStep;
        ++emitTicks;

        auto emitForRobot = [&](const RobotRig& rig, bool jetting, bool dashing,
                                const Vector3& dashDir, const Vector3& pos) {
            const float s = std::max(0.75f, rig.build().legHeight / 2.98f);
            const bool scoutTint = (rig.build().robotClass == RobotClass::ScoutSR1 ||
                                    rig.build().robotClass == RobotClass::MediumMR1);
            const float sinY = std::sin(rig.yaw);
            const float cosY = std::cos(rig.yaw);

            if (jetting) {
                for (const bool left : {true, false}) {
                    // Backpack downward-aft plasma sparks + exhaust smoke puffs.
                    const Vector3 pack = rig.backThrusterWorld(left);
                    const Vector3 jetDir = Vector3Normalize(
                        Vector3{-sinY * 0.34f, -0.94f, -cosY * 0.34f});
                    const Vector3 jitter{randRange(-1.8f, 1.8f), randRange(-1.2f, 0.5f),
                                         randRange(-1.8f, 1.8f)};
                    spawnParticle(
                        pack,
                        Vector3Add(Vector3Scale(jetDir, randRange(13.0f, 20.0f) * s), jitter),
                        randRange(0.22f, 0.42f), 0.11f * s, 0.02f * s,
                        (nextRand() < 0.35f) ? Color{255, 240, 175, 255}
                                             : Color{255, 134, 34, 255},
                        true);
                    if (nextRand() < 0.55f) {
                        spawnParticle(
                            Vector3Add(pack, Vector3Scale(jetDir, 0.7f * s)),
                            Vector3Add(Vector3Scale(jetDir, randRange(5.5f, 9.0f) * s),
                                       Vector3{randRange(-1.4f, 1.4f), 0.0f, randRange(-1.4f, 1.4f)}),
                            randRange(0.38f, 0.65f), 0.18f * s, 0.72f * s,
                            Color{130, 126, 122, 105}, false);
                    }
                    // Foot thruster sparks.
                    if (!rig.legDestroyed[left ? 0 : 1] && nextRand() < 0.65f) {
                        const Vector3 foot = rig.footWorld(left);
                        spawnParticle(
                            foot,
                            Vector3{randRange(-2.4f, 2.4f), randRange(-15.0f, -9.5f) * s,
                                    randRange(-2.4f, 2.4f)},
                            randRange(0.18f, 0.34f), 0.09f * s, 0.02f * s,
                            Color{255, 175, 64, 255}, true);
                    }
                }
                // Ground downwash dust ring puffs when hovering within 14u of the surface.
                const float groundY = arena.inBasementHorizontalBounds(pos.x, pos.z, 2.0f) && pos.y < -0.45f
                    ? arena.basementGroundHeight(pos, pos.y, 0.5f, nullptr)
                    : arena.terrainGroundHeight(pos);
                const float hAbove = pos.y - groundY;
                if (hAbove >= -0.3f && hAbove < 14.0f * s) {
                    const float a = randRange(0.0f, 2.0f * PI);
                    const float ringR = (0.7f + 0.16f * std::max(0.0f, hAbove)) * s;
                    const float outSpeed = randRange(6.5f, 12.5f) * s;
                    spawnParticle(
                        Vector3{pos.x + std::cos(a) * ringR, groundY + 0.18f,
                                pos.z + std::sin(a) * ringR},
                        Vector3{std::cos(a) * outSpeed, randRange(0.6f, 2.2f),
                                std::sin(a) * outSpeed},
                        randRange(0.35f, 0.62f), 0.24f * s, 0.92f * s,
                        Color{156, 140, 118, 92}, false);
                }
            }

            if (dashing && Vector3LengthSqr(dashDir) > 1e-6f) {
                const Vector3 back = Vector3Normalize(Vector3{-dashDir.x, 0.0f, -dashDir.z});
                const Color hotCol = scoutTint ? Color{110, 232, 255, 255}
                                               : Color{255, 162, 52, 255};
                const Color coreSpark = scoutTint ? Color{225, 252, 255, 255}
                                                  : Color{255, 242, 185, 255};
                for (const bool left : {true, false}) {
                    const Vector3 pack = rig.backThrusterWorld(left);
                    const Vector3 spread{randRange(-2.2f, 2.2f), randRange(-1.4f, 1.8f),
                                         randRange(-2.2f, 2.2f)};
                    spawnParticle(
                        pack,
                        Vector3Add(Vector3Scale(back, randRange(16.0f, 26.0f) * s), spread),
                        randRange(0.20f, 0.42f), 0.12f * s, 0.02f * s,
                        (nextRand() < 0.42f) ? coreSpark : hotCol, true);
                    if (nextRand() < 0.60f) {
                        spawnParticle(
                            Vector3Add(pack, Vector3Scale(back, 0.9f * s)),
                            Vector3Add(Vector3Scale(back, randRange(5.0f, 10.0f) * s),
                                       Vector3{randRange(-1.5f, 1.5f), randRange(0.2f, 1.6f),
                                               randRange(-1.5f, 1.5f)}),
                            randRange(0.32f, 0.56f), 0.20f * s, 0.78f * s,
                            scoutTint ? Color{110, 152, 176, 86} : Color{134, 128, 120, 96},
                            false);
                    }
                    if (!rig.legDestroyed[left ? 0 : 1] && nextRand() < 0.70f) {
                        const Vector3 foot = rig.footWorld(left);
                        spawnParticle(
                            foot,
                            Vector3Add(Vector3Scale(back, randRange(12.0f, 21.0f) * s),
                                       Vector3{randRange(-1.6f, 1.6f), randRange(0.0f, 1.5f),
                                               randRange(-1.6f, 1.6f)}),
                            randRange(0.18f, 0.36f), 0.10f * s, 0.02f * s,
                            hotCol, true);
                    }
                }
            }
        };

        if (playerAlive() && (player.jumpjetActive() || player.dashing())) {
            emitForRobot(player.rig, player.jumpjetActive(), player.dashing(),
                         player.dashDirection(), player.position);
        }
        const float maxDistSq = 180.0f * 180.0f;
        for (const auto& robot : aiRobots) {
            if (!robot || !robot->rig.visible) continue;
            if (!robot->jumpjetActive() && !robot->dashing()) continue;
            if (Vector3DistanceSqr(camera.position, robot->position) > maxDistSq) continue;
            emitForRobot(robot->rig, robot->jumpjetActive(), robot->dashing(),
                         robot->dashDirection(), robot->position);
        }
    }
}

void Game::drawThrusterEffects(const geom::Frustum* frustum) const {
    const float time = lighting.time();
    const Vector3 camFwd = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
    const Vector3 camRight = Vector3Normalize(Vector3CrossProduct(camFwd, camera.up));
    const Vector3 camUp = Vector3CrossProduct(camRight, camFwd);

    // Helper: draw one multi-layered aerodynamic rocket-plume (nozzle throat ->
    // expansion bulge -> razor-sharp tapered plasma cone + Mach shock diamonds).
    const auto drawPlasmaPlume = [&](const Vector3& origin, const Vector3& dirUnit,
                                     float length, float baseRadius,
                                     Color outerCol, Color midCol, Color coreCol,
                                     float phaseSeed) {
        if (length <= 0.05f || baseRadius <= 0.01f) return;
        const float flick =
            0.86f + 0.10f * std::sin(time * 47.0f + phaseSeed) +
            0.06f * std::sin(time * 83.0f + phaseSeed * 1.7f);
        const float effLen = length * flick;
        const Vector3 bulgePt = Vector3Add(origin, Vector3Scale(dirUnit, effLen * 0.16f));
        const Vector3 tipOuter = Vector3Add(origin, Vector3Scale(dirUnit, effLen));
        const Vector3 tipMid = Vector3Add(origin, Vector3Scale(dirUnit, effLen * 0.78f));
        const Vector3 tipCore = Vector3Add(origin, Vector3Scale(dirUnit, effLen * 0.46f));

        // 1. Sleek nozzle expansion bell -> sharp tapered outer heat envelope.
        DrawCylinderEx(origin, bulgePt, baseRadius * 0.58f, baseRadius * 1.02f, 12, outerCol);
        DrawCylinderEx(bulgePt, tipOuter, baseRadius * 1.02f, baseRadius * 0.04f, 12, outerCol);
        // 2. Luminous mid plasma cone.
        DrawCylinderEx(origin, bulgePt, baseRadius * 0.42f, baseRadius * 0.66f, 10, midCol);
        DrawCylinderEx(bulgePt, tipMid, baseRadius * 0.66f, baseRadius * 0.02f, 10, midCol);
        // 3. Superheated white-cyan inner throat lance + nozzle core flare.
        DrawCylinderEx(origin, tipCore, baseRadius * 0.34f, baseRadius * 0.01f, 8, coreCol);
        DrawSphereEx(origin, baseRadius * 0.48f, 6, 6, coreCol);

        // 4. Supersonic Mach shock diamonds pulsing down the exhaust jet.
        const float pulseShift = 0.03f * std::sin(time * 65.0f + phaseSeed);
        for (int d = 0; d < 3; ++d) {
            const float t = 0.22f + static_cast<float>(d) * 0.22f + pulseShift;
            const float scaleD = 1.0f - static_cast<float>(d) * 0.24f;
            const Vector3 dPos = Vector3Add(origin, Vector3Scale(dirUnit, effLen * t));
            DrawSphereEx(dPos, baseRadius * 0.34f * scaleD, 6, 6, coreCol);
        }
    };

    // Helper: draw a glowing hollow kinetic shockwave ring as ONE batched RL_QUADS
    // ribbon (eliminates 24 individual DrawCylinderEx calls per ring!).
    const auto drawShockRing = [&](const Vector3& center, const Vector3& axisUnit,
                                   float radius, float tubeThickness, Color col) {
        const Vector3 upRef = (std::fabs(axisUnit.y) < 0.92f)
                                  ? Vector3{0.0f, 1.0f, 0.0f}
                                  : Vector3{1.0f, 0.0f, 0.0f};
        const Vector3 u = Vector3Normalize(Vector3CrossProduct(axisUnit, upRef));
        const Vector3 v = Vector3Normalize(Vector3CrossProduct(axisUnit, u));
        constexpr int kSegs = 24;
        const float rIn = std::max(0.05f, radius - tubeThickness * 1.1f);
        const float rOut = radius + tubeThickness * 1.1f;
        const Vector3 halfAx = Vector3Scale(axisUnit, tubeThickness * 0.85f);
        rlCheckRenderBatchLimit(kSegs * 8);
        rlBegin(RL_QUADS);
        rlColor4ub(col.r, col.g, col.b, col.a);
        for (int i = 0; i < kSegs; ++i) {
            const float a0 = (2.0f * PI * static_cast<float>(i)) / static_cast<float>(kSegs);
            const float a1 = (2.0f * PI * static_cast<float>(i + 1)) / static_cast<float>(kSegs);
            const Vector3 d0 = Vector3Add(Vector3Scale(u, std::cos(a0)), Vector3Scale(v, std::sin(a0)));
            const Vector3 d1 = Vector3Add(Vector3Scale(u, std::cos(a1)), Vector3Scale(v, std::sin(a1)));
            // Flat annulus quad + perpendicular cylindrical rim quad for 360-degree thickness.
            const Vector3 in0 = Vector3Add(center, Vector3Scale(d0, rIn));
            const Vector3 out0 = Vector3Add(center, Vector3Scale(d0, rOut));
            const Vector3 out1 = Vector3Add(center, Vector3Scale(d1, rOut));
            const Vector3 in1 = Vector3Add(center, Vector3Scale(d1, rIn));
            rlVertex3f(in0.x, in0.y, in0.z);
            rlVertex3f(out0.x, out0.y, out0.z);
            rlVertex3f(out1.x, out1.y, out1.z);
            rlVertex3f(in1.x, in1.y, in1.z);

            const Vector3 m0 = Vector3Add(center, Vector3Scale(d0, radius));
            const Vector3 m1 = Vector3Add(center, Vector3Scale(d1, radius));
            const Vector3 a0p = Vector3Add(m0, halfAx);
            const Vector3 a0n = Vector3Subtract(m0, halfAx);
            const Vector3 a1n = Vector3Subtract(m1, halfAx);
            const Vector3 a1p = Vector3Add(m1, halfAx);
            rlVertex3f(a0p.x, a0p.y, a0p.z);
            rlVertex3f(a0n.x, a0n.y, a0n.z);
            rlVertex3f(a1n.x, a1n.y, a1n.z);
            rlVertex3f(a1p.x, a1p.y, a1p.z);
        }
        rlEnd();
    };

    // Pass A: Batched camera-facing translucent exhaust smoke & downwash dust puffs
    // (1 single RL_QUADS draw call instead of up to ~150 immediate DrawSphereEx calls!).
    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthMask();
    rlBegin(RL_QUADS);
    for (const ThrusterParticle& p : thrusterParticles_) {
        if (p.additive || p.life <= 0.0f || p.age >= p.life) continue;
        const float t = std::clamp(p.age / p.life, 0.0f, 1.0f);
        const float rad = p.startRadius + (p.endRadius - p.startRadius) * t;
        if (frustum != nullptr && !frustum->intersectsSphere(p.pos, rad + 0.5f)) continue;
        const float alpha = (1.0f - t) * (1.0f - t);
        const unsigned char a = static_cast<unsigned char>(std::clamp(p.color.a * alpha, 0.0f, 255.0f));
        if (a <= 2) continue;
        rlCheckRenderBatchLimit(4);
        rlColor4ub(p.color.r, p.color.g, p.color.b, a);
        const Vector3 rx = Vector3Scale(camRight, rad);
        const Vector3 ry = Vector3Scale(camUp, rad);
        const Vector3 v0 = Vector3Subtract(Vector3Subtract(p.pos, rx), ry);
        const Vector3 v1 = Vector3Subtract(Vector3Add(p.pos, rx), ry);
        const Vector3 v2 = Vector3Add(Vector3Add(p.pos, rx), ry);
        const Vector3 v3 = Vector3Add(Vector3Subtract(p.pos, rx), ry);
        rlVertex3f(v0.x, v0.y, v0.z);
        rlVertex3f(v1.x, v1.y, v1.z);
        rlVertex3f(v2.x, v2.y, v2.z);
        rlVertex3f(v3.x, v3.y, v3.z);
    }
    rlEnd();
    rlEnableDepthMask();
    EndBlendMode();

    // Pass B: Additive volumetric plasma plumes, Mach diamonds, kinetic dash
    // shockwave rings, slipstream streaks, ground wash rings, and hot sparks.
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();

    const auto renderRobotThrusters = [&](const RobotRig& rig, const Vector3& pos,
                                          bool jetActive, bool dashActive,
                                          const Vector3& dashDir) {
        const float s = std::max(0.75f, rig.build().legHeight / 2.98f);
        const bool scoutTint = (rig.build().robotClass == RobotClass::ScoutSR1 ||
                                rig.build().robotClass == RobotClass::MediumMR1);
        const float sinY = std::sin(rig.yaw);
        const float cosY = std::cos(rig.yaw);

        // --- 1. Detailed Jump Jet Plumes (twin backpack + twin foot thrusters + ground wash) ---
        if (jetActive || rig.jumpjetBlend > 0.02f) {
            const float str = std::max(jetActive ? 0.45f : 0.0f, rig.jumpjetBlend);
            const Color outerJet{255, 86, 18, static_cast<unsigned char>(115 * str)};
            const Color midJet{255, 174, 48, static_cast<unsigned char>(185 * str)};
            const Color coreJet{210, 246, 255, static_cast<unsigned char>(235 * str)};
            const Vector3 packDir = Vector3Normalize(
                Vector3{-sinY * 0.34f, -0.94f, -cosY * 0.34f});

            for (const bool left : {true, false}) {
                const float seed = left ? 0.0f : 2.15f;
                drawPlasmaPlume(rig.backThrusterWorld(left), packDir,
                                (1.85f + 0.95f * str) * s, 0.25f * s * (0.75f + 0.25f * str),
                                outerJet, midJet, coreJet, seed);
                if (!rig.legDestroyed[left ? 0 : 1]) {
                    drawPlasmaPlume(rig.footWorld(left), Vector3{0.0f, -1.0f, 0.0f},
                                    (1.25f + 0.70f * str) * s, 0.19f * s * (0.75f + 0.25f * str),
                                    outerJet, midJet, coreJet, seed + 1.1f);
                }
            }

            // Ground downwash thermal blast rings when hovering close to the floor.
            const float groundY =
                (arena.inBasementHorizontalBounds(pos.x, pos.z, 2.0f) && pos.y < -0.45f)
                    ? arena.basementGroundHeight(pos, pos.y, 0.5f, nullptr)
                    : arena.terrainGroundHeight(pos);
            const float hAbove = pos.y - groundY;
            if (hAbove >= -0.25f && hAbove < 14.0f * s) {
                const float proximity = 1.0f - std::clamp(hAbove / (14.0f * s), 0.0f, 1.0f);
                const float wave = std::fmod(time * 2.8f, 1.0f);
                const Vector3 washCenter{pos.x, groundY + 0.10f, pos.z};
                drawShockRing(washCenter, Vector3{0.0f, 1.0f, 0.0f},
                              (0.95f + wave * 2.4f) * s, 0.09f * s * proximity,
                              Color{255, 146, 44,
                                    static_cast<unsigned char>(125 * proximity * (1.0f - wave) * str)});
                drawShockRing(washCenter, Vector3{0.0f, 1.0f, 0.0f},
                              (0.65f + std::fmod(wave + 0.5f, 1.0f) * 2.1f) * s,
                              0.07f * s * proximity,
                              Color{255, 212, 110,
                                    static_cast<unsigned char>(95 * proximity * str)});
            }
        }

        // --- 2. Detailed Dash Afterburners, Kinetic Shockwave Rings & Slipstream Ribbons ---
        if ((dashActive || rig.dashBlend > 0.05f) && Vector3LengthSqr(dashDir) > 1e-6f) {
            const float str = rig.dashBlend;
            const Vector3 back = Vector3Normalize(Vector3{-dashDir.x, 0.0f, -dashDir.z});
            const Vector3 rightVec{-back.z, 0.0f, back.x};
            const Color outerDash = scoutTint
                ? Color{38, 168, 255, static_cast<unsigned char>(125 * str)}
                : Color{255, 92, 22, static_cast<unsigned char>(125 * str)};
            const Color midDash = scoutTint
                ? Color{112, 232, 255, static_cast<unsigned char>(195 * str)}
                : Color{255, 182, 58, static_cast<unsigned char>(195 * str)};
            const Color coreDash = scoutTint
                ? Color{236, 254, 255, static_cast<unsigned char>(245 * str)}
                : Color{225, 248, 255, static_cast<unsigned char>(240 * str)};

            for (const bool left : {true, false}) {
                const float seed = left ? 0.4f : 2.9f;
                drawPlasmaPlume(rig.backThrusterWorld(left), back,
                                (2.65f + 1.45f * str) * s, 0.28f * s * (0.75f + 0.25f * str),
                                outerDash, midDash, coreDash, seed);
                if (!rig.legDestroyed[left ? 0 : 1]) {
                    drawPlasmaPlume(rig.footWorld(left), back,
                                    (1.85f + 1.15f * str) * s, 0.21f * s * (0.75f + 0.25f * str),
                                    outerDash, midDash, coreDash, seed + 1.3f);
                }
            }

            // 3 concentric expanding kinetic shockwave rings trailing aft of the torso.
            const Vector3 torsoCenter = Vector3Add(
                pos, Vector3{0.0f, rig.build().torsoTopY * 0.88f, 0.0f});
            const float ringCycle = std::fmod(time * 5.2f, 1.0f);
            for (int rIdx = 0; rIdx < 3; ++rIdx) {
                const float frac = std::fmod(ringCycle + static_cast<float>(rIdx) / 3.0f, 1.0f);
                const Vector3 rPos = Vector3Add(
                    torsoCenter, Vector3Scale(back, (0.9f + frac * 4.4f) * s));
                const float ringRad = (0.75f + frac * 1.65f) * s;
                const float ringAlpha = (1.0f - frac) * str;
                const Color rCol = scoutTint
                    ? Color{102, 234, 255, static_cast<unsigned char>(150 * ringAlpha)}
                    : Color{255, 194, 96, static_cast<unsigned char>(140 * ringAlpha)};
                drawShockRing(rPos, back, ringRad, 0.065f * s * (1.0f - 0.5f * frac), rCol);
            }

            // 4 aerodynamic glowing slipstream ribbons streaming off shoulders & hips.
            const float heights[2] = {rig.build().shoulderY, rig.build().legHeight * 0.92f};
            const float latOff = rig.build().shoulderX * 1.05f;
            const Color ribbonCol = scoutTint
                ? Color{150, 242, 255, static_cast<unsigned char>(135 * str)}
                : Color{190, 236, 255, static_cast<unsigned char>(120 * str)};
            for (int h = 0; h < 2; ++h) {
                for (const float side : {-1.0f, 1.0f}) {
                    const Vector3 p0 = Vector3Add(
                        Vector3{pos.x, pos.y + heights[h], pos.z},
                        Vector3Add(Vector3Scale(rightVec, side * latOff),
                                   Vector3Scale(back, 0.35f * s)));
                    const Vector3 p1 = Vector3Add(
                        p0, Vector3Scale(back, (3.2f + 1.8f * str) * s));
                    DrawCylinderEx(p0, p1, 0.048f * s, 0.008f * s, 5, ribbonCol);
                }
            }
        }
    };

    if (playerAlive() && (player.jumpjetActive() || player.rig.jumpjetBlend > 0.02f ||
                          player.dashing() || player.rig.dashBlend > 0.05f)) {
        renderRobotThrusters(player.rig, player.position,
                             player.jumpjetActive(), player.dashing(),
                             player.dashDirection());
    }
    for (const VisibleRobotRef& vr : visibleRobotsScratch_) {
        if (vr.robot == nullptr) continue;
        const AIRobot& bot = *vr.robot;
        if (bot.jumpjetActive() || bot.rig.jumpjetBlend > 0.02f ||
            bot.dashing() || bot.rig.dashBlend > 0.05f) {
            renderRobotThrusters(bot.rig, bot.position,
                                 bot.jumpjetActive(), bot.dashing(),
                                 bot.dashDirection());
        }
    }

    // Batched velocity-aligned additive sparks & plasma embers (1 RL_QUADS draw call!).
    rlBegin(RL_QUADS);
    for (const ThrusterParticle& p : thrusterParticles_) {
        if (!p.additive || p.life <= 0.0f || p.age >= p.life) continue;
        const float t = std::clamp(p.age / p.life, 0.0f, 1.0f);
        const float rad = p.startRadius + (p.endRadius - p.startRadius) * t;
        if (frustum != nullptr && !frustum->intersectsSphere(p.pos, rad + 1.0f)) continue;
        const float alpha = 1.0f - t;
        const unsigned char a = static_cast<unsigned char>(std::clamp(p.color.a * alpha, 0.0f, 255.0f));
        if (a <= 2) continue;
        const Vector3 tail = Vector3Subtract(p.pos, Vector3Scale(p.vel, 0.022f));
        Vector3 seg = Vector3Subtract(p.pos, tail);
        Vector3 side = Vector3CrossProduct(seg, camFwd);
        const float sLen = Vector3Length(side);
        side = (sLen > 1e-4f) ? Vector3Scale(side, rad / sLen) : Vector3Scale(camRight, rad);
        const Vector3 tailSide = Vector3Scale(side, 0.30f);
        rlCheckRenderBatchLimit(4);
        rlColor4ub(p.color.r, p.color.g, p.color.b, a);
        const Vector3 h0 = Vector3Subtract(p.pos, side);
        const Vector3 h1 = Vector3Add(p.pos, side);
        const Vector3 t1 = Vector3Add(tail, tailSide);
        const Vector3 t0 = Vector3Subtract(tail, tailSide);
        rlVertex3f(h0.x, h0.y, h0.z);
        rlVertex3f(h1.x, h1.y, h1.z);
        rlVertex3f(t1.x, t1.y, t1.z);
        rlVertex3f(t0.x, t0.y, t0.z);
    }
    rlEnd();

    rlEnableDepthMask();
    EndBlendMode();
}

void Game::drawFirstPersonMobilityOverlay() const {
    if (!cameraController.firstPerson || spectating_ || !playerAlive() || gameOver) return;
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const Vector2 center{sw * 0.5f, sh * 0.5f};
    const float time = lighting.time();

    // 1. First-person kinetic radial speed lines while dashing.
    const float dashStr = player.rig.dashBlend;
    if (player.dashing() && dashStr > 0.08f) {
        const bool scoutTint = (player.rig.build().robotClass == RobotClass::ScoutSR1);
        const Color streakBase = scoutTint ? Color{110, 236, 255, 255}
                                           : Color{180, 232, 255, 255};
        const float maxR = std::hypot(center.x, center.y);
        constexpr int kLineCount = 26;
        for (int i = 0; i < kLineCount; ++i) {
            const float fi = static_cast<float>(i);
            const float angle = (2.0f * PI * fi) / static_cast<float>(kLineCount) +
                                0.04f * std::sin(time * 24.0f + fi * 1.7f);
            const float pulse = std::fmod(time * 6.5f + fi * 0.37f, 1.0f);
            const float r0 = maxR * (0.64f + 0.16f * pulse);
            const float r1 = maxR * (0.86f + 0.18f * pulse);
            const Vector2 p0{center.x + std::cos(angle) * r0,
                             center.y + std::sin(angle) * r0};
            const Vector2 p1{center.x + std::cos(angle) * r1,
                             center.y + std::sin(angle) * r1};
            const float a = dashStr * (0.28f + 0.42f * (1.0f - pulse));
            DrawLineEx(p0, p1, 1.8f + 1.4f * (1.0f - pulse), Fade(streakBase, a));
        }
    }

    // 2. Subtle warm rising thermal updraft streaks along far screen edges during jumpjets.
    const float jetStr = player.rig.jumpjetBlend;
    if (player.jumpjetActive() && jetStr > 0.08f) {
        constexpr int kUpdraftCount = 12;
        for (int i = 0; i < kUpdraftCount; ++i) {
            const float fi = static_cast<float>(i);
            const bool leftEdge = (i % 2 == 0);
            const float edgeX = leftEdge ? (16.0f + std::fmod(fi * 23.0f, 68.0f))
                                         : (sw - 16.0f - std::fmod(fi * 23.0f, 68.0f));
            const float flow = std::fmod(time * 2.4f + fi * 0.29f, 1.0f);
            const float y0 = sh * (1.0f - flow);
            const float y1 = y0 + 48.0f + 36.0f * jetStr;
            const float a = jetStr * 0.34f * std::sin(PI * flow);
            DrawLineEx(Vector2{edgeX, y0}, Vector2{edgeX, y1}, 2.0f,
                       Fade(Color{255, 174, 72, 255}, a));
        }
    }
}

void Game::updateReactorPowerCharges(float dt) {
    if (dt <= 0.0f) return;

    const auto reactorLightCol = [](ReactorChargeType t, int tier) -> Vector3 {
        if (tier >= 2) return Vector3{0.72f, 0.24f, 1.0f};
        switch (t) {
            case ReactorChargeType::Laser:   return Vector3{0.20f, 1.0f, 0.45f};
            case ReactorChargeType::Rocket:  return Vector3{1.0f, 0.55f, 0.14f};
            case ReactorChargeType::Missile: return Vector3{1.0f, 0.22f, 0.22f};
            case ReactorChargeType::None:    break;
        }
        return Vector3{1.0f, 0.55f, 0.14f};
    };
    const auto weaponLabel = [](ReactorChargeType t) -> const char* {
        switch (t) {
            case ReactorChargeType::Laser:   return "LASER";
            case ReactorChargeType::Rocket:  return "ROCKET";
            case ReactorChargeType::Missile: return "MISSILE";
            case ReactorChargeType::None:    break;
        }
        return "WEAPON";
    };

    // 1. Player active buff timers & crouch-channeling over a fallen glowing reactor.
    player.powerCharge.update(dt);
    if (playerAlive() && !spectating_ && !repairBays.isBusy() && player.crouched()) {
        const auto spot = salvageSystem.findReactorUnderRobot(
            player.position, player.rig.build().radius);
        if (spot.has_value()) {
            if (player.powerCharge.charging &&
                player.powerCharge.chargingWreckIndex == static_cast<int>(spot->wreckIndex)) {
                player.powerCharge.chargeProgress += dt;
            } else {
                player.powerCharge.charging = true;
                player.powerCharge.chargingType = spot->type;
                player.powerCharge.chargingWreckIndex = static_cast<int>(spot->wreckIndex);
                player.powerCharge.chargeProgress = dt;
            }
            if (player.powerCharge.chargeProgress >= PowerChargeState::kChargeHoldTime) {
                if (salvageSystem.consumeReactor(spot->wreckIndex)) {
                    player.powerCharge.grantCharge(spot->type);
                    const int newTier = player.powerCharge.tierFor(spot->type);
                    lighting.registerPointLight(
                        Vector3Add(player.position, Vector3{0.0f, 2.2f, 0.0f}),
                        reactorLightCol(spot->type, newTier),
                        14.0f, 20.0f, false, 0, false, 0.55f);
                    salvageToast_ = TextFormat(
                        "%s POWER CHARGE LV%d (+%d%% DMG - 60s)",
                        weaponLabel(spot->type), newTier, newTier * 30);
                    salvageToastTimer_ = 3.2f;
                }
                player.powerCharge.clearChannel();
            }
        } else {
            player.powerCharge.clearChannel();
        }
    } else {
        player.powerCharge.clearChannel();
    }

    // 2. AI robots: tick 60s buff timers, seek nearby fallen reactors, and
    //    crouch-charge over them for 3.0 seconds!
    const bool anyReactors = salvageSystem.hasActiveReactors();
    for (const auto& botPtr : aiRobots) {
        AIRobot& bot = *botPtr;
        bot.powerCharge.update(dt);
        if (!damageSystem.isAlive(bot) || !anyReactors || !bot.allowReactorCharge()) {
            bot.powerCharge.clearChannel();
            bot.setReactorSeekTarget(std::nullopt);
            continue;
        }
        const auto under = salvageSystem.findReactorUnderRobot(bot.position, bot.build().radius);
        if (bot.crouching() && under.has_value()) {
            if (bot.powerCharge.charging &&
                bot.powerCharge.chargingWreckIndex == static_cast<int>(under->wreckIndex)) {
                bot.powerCharge.chargeProgress += dt;
            } else {
                bot.powerCharge.charging = true;
                bot.powerCharge.chargingType = under->type;
                bot.powerCharge.chargingWreckIndex = static_cast<int>(under->wreckIndex);
                bot.powerCharge.chargeProgress = dt;
            }
            if (bot.powerCharge.chargeProgress >= PowerChargeState::kChargeHoldTime) {
                if (salvageSystem.consumeReactor(under->wreckIndex)) {
                    bot.powerCharge.grantCharge(under->type);
                    const int newTier = bot.powerCharge.tierFor(under->type);
                    lighting.registerPointLight(
                        Vector3Add(bot.position, Vector3{0.0f, 2.4f, 0.0f}),
                        reactorLightCol(under->type, newTier),
                        12.0f, 18.0f, false, 0, false, 0.50f);
                }
                bot.powerCharge.clearChannel();
                bot.setReactorSeekTarget(std::nullopt);
            }
            continue;
        }
        bot.powerCharge.clearChannel();

        // Non-sentry / non-returning AI within 48u can seek a useful glowing reactor.
        if (bot.isPlayerCompanion() &&
            (bot.companionMode() == AllyCommandMode::Sentry ||
             bot.companionMode() == AllyCommandMode::ReturningToFactory)) {
            bot.setReactorSeekTarget(std::nullopt);
            continue;
        }
        const RobotBuild& rb = bot.build();
        const bool wantLaser = bot.powerCharge.tierFor(ReactorChargeType::Laser) < PowerChargeState::kMaxTier;
        const bool wantRocket =
            (rb.shoulderRocketRight || rb.shoulderRocketLeft || rb.shoulderArtillery) &&
            bot.powerCharge.tierFor(ReactorChargeType::Rocket) < PowerChargeState::kMaxTier;
        const bool wantMissile =
            bot.hasShoulderMissile() &&
            bot.powerCharge.tierFor(ReactorChargeType::Missile) < PowerChargeState::kMaxTier;
        if (wantLaser || wantRocket || wantMissile) {
            const auto nearR = salvageSystem.findNearestActiveReactor(
                bot.position, 48.0f, wantLaser, wantRocket, wantMissile);
            if (nearR.has_value()) {
                bot.setReactorSeekTarget(nearR->position);
            } else {
                bot.setReactorSeekTarget(std::nullopt);
            }
        } else {
            bot.setReactorSeekTarget(std::nullopt);
        }
    }
}

void Game::beginOpeningBreachSequence() {
    if (!arena.basement().enabled || !arena.basement().hasGate) return;
    openingBreachActive_ = true;
    openingDoorsExploded_ = false;
    openingSurgeElapsed_ = 0.0f;
    openingDoorBlastFxTimer_ = 0.0f;
    openingPostBlastElapsed_ = 0.0f;
    openingBreachRobots_ = {nullptr, nullptr};
    breachVoiceStage_ = 0;
    breachVoiceTimer_ = 0.0f;
    breachAttackReleased_ = false;
    xr3DialogueTriggered_ = false;
    xr3DialogueActive_ = false;
    xr3DialogueElapsed_ = 0.0f;
    xr3RepairBayWaypointSet_ = false;
    xr3RepairBayWaypointCleared_ = false;
    xr3AlarmRestarted_ = false;
    xr3FleeDialogueActive_ = false;
    xr3FleeDialogueElapsed_ = 0.0f;
    xr3RampDialogueTriggered_ = false;
    xr3RampDialogueActive_ = false;
    xr3RampDialogueElapsed_ = 0.0f;
    xr3MidwayDialogueTriggered_ = false;
    xr3MidwayDialogueActive_ = false;
    xr3MidwayDialogueElapsed_ = 0.0f;
    xr3FirstWaypointTarget_ = Vector3{};
    xr3FirstWaypointStartDist_ = 0.0f;
    xr3SouthWaypointReached_ = false;
    xr3SouthBaseArrivalTriggered_ = false;
    xr3SouthBaseArrivalActive_ = false;
    xr3SouthBaseArrivalElapsed_ = 0.0f;
    xr3SouthRampDialogueTriggered_ = false;
    xr3SouthRampDialogueActive_ = false;
    xr3SouthRampDialogueElapsed_ = 0.0f;
    xr3SouthBasementDialogueTriggered_ = false;
    xr3SouthBasementDialogueActive_ = false;
    xr3SouthBasementDialogueElapsed_ = 0.0f;
    dashRamCooldowns_.clear();
    rampGuardsSpawned_ = false;
    rampGuardsMobilized_ = false;
    rampTopGuards_ = {nullptr, nullptr};
    rampGuardPostPos_ = {};
    rampGuardStartPos_ = {};
    worldMap.clearWaypoint();
    setBasementWarningLights(false);
    // Initial power surge makes the player's shield invulnerable to weapons
    // fire for 30 seconds (plus protection through the surge activation).
    player.shield = player.maxShield;
    player.shieldInvulnerableTimer = kOpeningPowerSurgeDuration + kOpeningShieldInvulnDuration;

    // Orient the awakening player mech straight South (-Z) out of the North
    // Basement Small Robot Factory archway so the South blast door breach and
    // incoming SR2 squad play directly in front of the player's optic feed.
    player.yaw = PI;
    player.rig.yaw = PI;
    player.rig.pelvisYaw = PI;
    cameraController.firstPerson = true;
    player.rig.hideFace = true;
    cameraController.yaw = PI;
    cameraController.pitch = -0.02f;
    cameraController.syncTransformAndAim();
}

void Game::updateOpeningBreachSequence(float dt) {
    if (openingDoorBlastFxTimer_ > 0.0f) {
        openingDoorBlastFxTimer_ = std::max(0.0f, openingDoorBlastFxTimer_ - dt);
    }
    updateBasementWarningLights(dt);

    // Post-breach XR3 neural-link dialogue: begins as soon as the player finishes
    // defeating both breaching SR2 robots at the start of a New Game match,
    // shutting off the basement corner warning lights until XR3's MBR fault triggers
    // the second alarm wave.
    if (!openingBreachActive_ && openingDoorsExploded_ && !xr3DialogueTriggered_ &&
        playerAlive() && !gameOver &&
        openingBreachRobots_[0] != nullptr && openingBreachRobots_[1] != nullptr &&
        !damageSystem.isAlive(*openingBreachRobots_[0]) &&
        !damageSystem.isAlive(*openingBreachRobots_[1])) {
        xr3DialogueTriggered_ = true;
        xr3DialogueActive_ = true;
        xr3DialogueElapsed_ = 0.0f;
        setBasementWarningLights(false);
    }
    if (xr3DialogueActive_) {
        xr3DialogueElapsed_ += dt;
        // Right after XR3's "missing MBR" line, XR3 tells the player to gather
        // what they can and use the basement repair bay, marking a waypoint on it.
        // (The second alarm + "More are on the way" wait until halfway through repairing!)
        if (!xr3RepairBayWaypointSet_ && xr3DialogueElapsed_ >= kXr3BeatRepairBayStart) {
            xr3RepairBayWaypointSet_ = true;
            for (const auto& bay : repairBays.bays()) {
                if (bay.position.y < -1.0f) {
                    worldMap.setWaypoint(bay.position, "REPAIR BAY");
                    break;
                }
            }
        }
        if (xr3DialogueElapsed_ >= kXr3DialogueTotalDuration) {
            xr3DialogueActive_ = false;
        }
    }

    // Clear the basement repair bay waypoint the moment the player begins repairing,
    // and halfway through the repair cycle restart the basement alarm + deploy the
    // ramp-top guards + have XR3 warn "More are on the way, we must flee human."!
    if (xr3RepairBayWaypointSet_ && !xr3RepairBayWaypointCleared_ &&
        repairBays.cycleState() == RepairBaySystem::CycleState::Repairing) {
        xr3RepairBayWaypointCleared_ = true;
        if (!xr3RampDialogueTriggered_) {
            worldMap.clearWaypoint();
        }
    }
    if (xr3DialogueTriggered_ && !xr3AlarmRestarted_ &&
        repairBays.cycleState() == RepairBaySystem::CycleState::Repairing &&
        repairBays.cycleProgress() >= 0.5f) {
        xr3AlarmRestarted_ = true;
        xr3DialogueActive_ = false;
        xr3FleeDialogueActive_ = true;
        xr3FleeDialogueElapsed_ = 0.0f;
        setBasementWarningLights(true);
        spawnRampTopMediumGuards();
    }
    if (xr3FleeDialogueActive_) {
        xr3FleeDialogueElapsed_ += dt;
        if (xr3FleeDialogueElapsed_ >= kXr3FleeDialogueTotalDuration) {
            xr3FleeDialogueActive_ = false;
        }
    }

    // Ramp doorway trigger: the moment the player walks through the blown South
    // basement doorway and starts walking up the ramp, mobilize the 2 Medium
    // guards from their +100u East/West staging spots so they march into their
    // firing posts flanking the top of the ramp!
    if (xr3DialogueTriggered_ && !rampGuardsMobilized_ &&
        playerAlive() && !gameOver && arena.basement().enabled) {
        const BasementSpec& b = arena.basement();
        const bool inRampOrEmerging =
            (player.position.z <= b.rampBottomZ - 2.0f &&
             std::fabs(player.position.x - b.rampX) <= b.rampHalfWidth + 6.0f) ||
            (player.position.y >= -1.8f && player.position.z <= b.rampTopZ + 12.0f);
        if (inRampOrEmerging) {
            rampGuardsMobilized_ = true;
            spawnRampTopMediumGuards();
            const Vector3 rampMouth{b.rampX, 0.0f, b.rampTopZ - 8.0f};
            for (size_t s = 0; s < 2; ++s) {
                AIRobot* guard = rampTopGuards_[s];
                if (guard == nullptr || !damageSystem.isAlive(*guard)) continue;
                guard->moveToStationaryGuardPost(rampGuardPostPos_[s], rampMouth);
            }
        }
    }

    // Top-of-ramp trigger: once the player emerges from the basement ramp after
    // defeating the initial attackers, XR3 directs the player South, marks a
    // yellow waypoint at the South Robot Base front gates on the World Map (M),
    // and alerts the 2 East/West Medium guards to fire on the player!
    if (xr3DialogueTriggered_ && !xr3RampDialogueTriggered_ &&
        playerAlive() && !gameOver && arena.basement().enabled) {
        const BasementSpec& b = arena.basement();
        if (player.position.y >= -1.8f &&
            player.position.z <= b.rampTopZ + 12.0f &&
            std::fabs(player.position.x - b.rampX) <= 55.0f) {
            xr3RampDialogueTriggered_ = true;
            xr3RampDialogueActive_ = true;
            xr3RampDialogueElapsed_ = 0.0f;
            xr3DialogueActive_ = false;
            xr3FleeDialogueActive_ = false;
            spawnRampTopMediumGuards();
            if (!rampGuardsMobilized_) {
                rampGuardsMobilized_ = true;
                const Vector3 rampMouth{b.rampX, 0.0f, b.rampTopZ - 8.0f};
                for (size_t s = 0; s < 2; ++s) {
                    AIRobot* guard = rampTopGuards_[s];
                    if (guard == nullptr || !damageSystem.isAlive(*guard)) continue;
                    guard->moveToStationaryGuardPost(rampGuardPostPos_[s], rampMouth);
                }
            }

            const MilitaryBaseSpec& smb = cityLayout.southMilitaryBase;
            const Vector3 southGatePos{smb.center.x, 0.0f, smb.center.z + smb.halfZ};
            worldMap.setWaypoint(southGatePos, "SOUTH BASE GATE");
            xr3FirstWaypointTarget_ = southGatePos;
            xr3FirstWaypointStartDist_ = distanceXz(player.position, southGatePos);

            for (AIRobot* guard : rampTopGuards_) {
                if (guard == nullptr || !damageSystem.isAlive(*guard)) continue;
                guard->notifyAttackedBy(&player, player.position);
            }
        }
    }
    if (xr3RampDialogueActive_) {
        xr3RampDialogueElapsed_ += dt;
        if (xr3RampDialogueElapsed_ >= kXr3RampDialogueTotalDuration) {
            xr3RampDialogueActive_ = false;
        }
    }

    // Halfway-to-first-waypoint XR3 context-discrepancy dialogue: triggers once
    // the player has traveled at least halfway from the basement ramp mouth to
    // the marked South Robot Base gate waypoint.
    if (xr3RampDialogueTriggered_ && !xr3MidwayDialogueTriggered_ &&
        playerAlive() && !gameOver && xr3FirstWaypointStartDist_ > 1.0f) {
        const float distRemaining = distanceXz(player.position, xr3FirstWaypointTarget_);
        if (distRemaining <= xr3FirstWaypointStartDist_ * 0.5f) {
            xr3MidwayDialogueTriggered_ = true;
            xr3MidwayDialogueActive_ = true;
            xr3MidwayDialogueElapsed_ = 0.0f;
            xr3RampDialogueActive_ = false;
            xr3DialogueActive_ = false;
        }
    }
    // Disappear the South Base waypoint once the player arrives at the South Base gate
    // and have XR3 report that the base is destroyed and suggest searching for a basement.
    if (config.isSurvival() && !xr3SouthWaypointReached_ &&
        playerAlive() && !gameOver) {
        const MilitaryBaseSpec& smb = cityLayout.southMilitaryBase;
        const Vector3 southGateTarget =
            xr3RampDialogueTriggered_
                ? xr3FirstWaypointTarget_
                : Vector3{smb.center.x, 0.0f, smb.center.z + smb.halfZ};
        const float distToGate = distanceXz(player.position, southGateTarget);
        const bool enteredSouthBase =
            smb.enabled &&
            std::fabs(player.position.x - smb.center.x) <= smb.halfX + 12.0f &&
            player.position.z <= smb.center.z + smb.halfZ + 12.0f &&
            player.position.z >= smb.center.z - smb.halfZ - 12.0f;
        if (smb.enabled && (distToGate <= 42.0f || enteredSouthBase)) {
            xr3SouthWaypointReached_ = true;
            worldMap.removeWaypointByLabel("SOUTH BASE GATE");
            if (!xr3SouthBaseArrivalTriggered_) {
                xr3SouthBaseArrivalTriggered_ = true;
                xr3SouthBaseArrivalActive_ = true;
                xr3SouthBaseArrivalElapsed_ = 0.0f;
                xr3MidwayDialogueActive_ = false;
                xr3RampDialogueActive_ = false;
                xr3FleeDialogueActive_ = false;
                xr3DialogueActive_ = false;
            }
        }
    }
    if (xr3MidwayDialogueActive_) {
        xr3MidwayDialogueElapsed_ += dt;
        if (xr3MidwayDialogueElapsed_ >= kXr3MidwayTotalDuration) {
            xr3MidwayDialogueActive_ = false;
        }
    }
    if (xr3SouthBaseArrivalActive_) {
        xr3SouthBaseArrivalElapsed_ += dt;
        if (xr3SouthBaseArrivalElapsed_ >= kXr3SouthArrivalTotalDuration) {
            xr3SouthBaseArrivalActive_ = false;
        }
    }

    // South Base basement ramp top trigger: when the player reaches the top of
    // the ramp leading down into the South Base basement while debris blocks it,
    // XR3 warns: "It's blocked, blast away the debris".
    if (config.isSurvival() && southMilitaryBase.hasBasement() &&
        !xr3SouthRampDialogueTriggered_ && playerAlive() && !gameOver) {
        const auto& sb = southMilitaryBase.basement();
        const Vector3 rampTopPos{sb.rampX, 0.0f, sb.rampTopZ};
        const float distToRampTop = distanceXz(player.position, rampTopPos);
        const bool nearTopOfRamp =
            player.position.y >= -4.5f &&
            (distToRampTop <= 16.0f ||
             (std::fabs(player.position.x - sb.rampX) <= sb.rampHalfWidth + 6.0f &&
              player.position.z >= sb.rampTopZ - 14.0f &&
              player.position.z <= sb.rampTopZ + 12.0f));
        if (nearTopOfRamp && southMilitaryBase.aliveBasementRampDebrisCount() > 0) {
            xr3SouthRampDialogueTriggered_ = true;
            xr3SouthRampDialogueActive_ = true;
            xr3SouthRampDialogueElapsed_ = 0.0f;
            xr3SouthBaseArrivalActive_ = false;
            xr3MidwayDialogueActive_ = false;
            xr3RampDialogueActive_ = false;
        }
    }
    if (xr3SouthRampDialogueActive_) {
        xr3SouthRampDialogueElapsed_ += dt;
        if (xr3SouthRampDialogueElapsed_ >= kXr3SouthRampTotalDuration) {
            xr3SouthRampDialogueActive_ = false;
        }
    }

    // South Base basement entry trigger: after passing into the underground
    // chamber with the inactive SR1 robot, XR3 says:
    // "I know this robot, it must have been down here for maintenance when the update occured"
    if (config.isSurvival() && southMilitaryBase.hasBasement() &&
        !xr3SouthBasementDialogueTriggered_ && playerAlive() && !gameOver) {
        const auto& sb = southMilitaryBase.basement();
        const bool insideChamber =
            player.position.y <= sb.ceilingY - 1.5f &&
            player.position.x >= sb.roomMinX && player.position.x <= sb.roomMaxX &&
            player.position.z >= sb.roomMinZ && player.position.z <= sb.roomMaxZ - 1.5f;
        if (insideChamber) {
            xr3SouthBasementDialogueTriggered_ = true;
            xr3SouthBasementDialogueActive_ = true;
            xr3SouthBasementDialogueElapsed_ = 0.0f;
            xr3SouthRampDialogueActive_ = false;
            xr3SouthBaseArrivalActive_ = false;
            xr3MidwayDialogueActive_ = false;
            xr3RampDialogueActive_ = false;
        }
    }
    if (xr3SouthBasementDialogueActive_) {
        xr3SouthBasementDialogueElapsed_ += dt;
        if (xr3SouthBasementDialogueElapsed_ >= kXr3SouthBasementTotalDuration) {
            xr3SouthBasementDialogueActive_ = false;
        }
    }

    // Advance the opening breacher robots' fan-out & 3-line robotic voice callout
    // even after the player's power surge unlocks movement:
    //   Right robot (+X, [1]) -> "Power source detected"
    //   +1s after -> Left robot (-X, [0]) -> "Legacy system detected"
    //   +1s after -> Right robot (+X, [1]) -> "Destroy target" & both attack!
    if (openingDoorsExploded_ && !breachAttackReleased_ && !gameOver) {
        openingPostBlastElapsed_ += dt;
        AIRobot* leftBot = openingBreachRobots_[0];
        AIRobot* rightBot = openingBreachRobots_[1];
        const bool leftAlive = (leftBot != nullptr && damageSystem.isAlive(*leftBot));
        const bool rightAlive = (rightBot != nullptr && damageSystem.isAlive(*rightBot));

        const auto releaseBothToAttack = [&]() {
            breachAttackReleased_ = true;
            for (AIRobot* bot : openingBreachRobots_) {
                if (bot == nullptr || !damageSystem.isAlive(*bot)) continue;
                bot->setScriptedBreachHold(false);
                bot->setSearchAnchor(player.position);
                bot->setSearchCenter(player.position);
                bot->notifyAttackedBy(&player, player.position);
            }
        };

        if (!leftAlive || !rightAlive) {
            // If the player already destroyed one attacker early, release the survivor immediately.
            releaseBothToAttack();
        } else {
            const bool bothFannedOut =
                (leftBot->hasFinishedMarch() && rightBot->hasFinishedMarch()) ||
                (openingPostBlastElapsed_ >= kBreachFanOutFailsafe);
            if (breachVoiceStage_ == 0 && bothFannedOut) {
                breachVoiceStage_ = 1;
                breachVoiceTimer_ = 0.0f;
                soundSystem.playWeapon(WeaponSound::BreacherPowerSource,
                                       rightBot->position, /*isPlayer=*/false, 1.0f);
            } else if (breachVoiceStage_ >= 1) {
                breachVoiceTimer_ += dt;
                if (breachVoiceStage_ == 1 && breachVoiceTimer_ >= kBreachVoiceLine2Delay) {
                    breachVoiceStage_ = 2;
                    soundSystem.playWeapon(WeaponSound::BreacherLegacySystem,
                                           leftBot->position, /*isPlayer=*/false, 1.0f);
                } else if (breachVoiceStage_ == 2 && breachVoiceTimer_ >= kBreachVoiceLine3Delay) {
                    breachVoiceStage_ = 3;
                    soundSystem.playWeapon(WeaponSound::BreacherDestroyTarget,
                                           rightBot->position, /*isPlayer=*/false, 1.0f);
                    releaseBothToAttack();
                }
            }
        }
    }

    if (!openingBreachActive_) return;

    openingSurgeElapsed_ += dt;

    // 1. Mid-surge breach: blow the fortified South basement blast doors
    //    violently inward (+Z) and send 2 hostile SR2 AI robots marching down
    //    the South ramp in single file, then fanning out to either side!
    if (!openingDoorsExploded_ && openingSurgeElapsed_ >= kOpeningDoorBlastDelay) {
        openingDoorsExploded_ = true;
        const BasementSpec& b = arena.basement();
        arena.explodeBasementDoors();
        damageSystem.notifyNavigationDirtyBox(
            Vector3{b.rampX - b.rampHalfWidth - 4.0f, b.floorY, b.rampBottomZ - 6.0f},
            Vector3{b.rampX + b.rampHalfWidth + 4.0f, b.ceilingY + 2.0f, b.rampBottomZ + 6.0f},
            false);
        setBasementWarningLights(true);

        const Vector3 blastCenter{b.rampX, b.floorY + 7.5f, b.rampBottomZ + 1.0f};
        openingDoorBlastPos_ = blastCenter;
        openingDoorBlastFxTimer_ = kOpeningDoorBlastFxDuration;

        // Hurl heavy metallic blast-door chunks inward (+Z) into the basement hall.
        debrisSystem.spawnDirectionalBurst(
            blastCenter, Vector3{0.0f, 0.22f, 1.0f}, 54.0f, 2.0f, 28,
            PieceType::Pillar, b.floorY);

        // Bright transient explosion flash lighting up the South basement entrance.
        lighting.registerPointLight(
            Vector3{b.rampX, b.floorY + 9.5f, b.rampBottomZ + 6.0f},
            Vector3{1.0f, 0.56f, 0.20f}, 16.0f, 115.0f,
            /*flickers=*/false, 0, /*managed=*/false, /*lifetime=*/1.6f);

        // Booming subterranean blast audio.
        soundSystem.playWeapon(WeaponSound::ArtilleryExplosion, blastCenter, /*isPlayer=*/false);
        soundSystem.playWeapon(WeaponSound::RocketExplosion,
                               Vector3{b.rampX, b.floorY + 6.0f, player.position.z - 28.0f},
                               /*isPlayer=*/false, 0.78f);

        // Spawn 2 hostile SR2 AI robots in single file on the South ramp,
        // marching down into the basement through the blown doorway and
        // fanning out to the player's Left (-X, [0]) and Right (+X, [1]).
        const float startZs[2] = {b.rampBottomZ - 6.0f, b.rampBottomZ - 16.0f};
        const float fanXs[2] = {-26.0f, 26.0f};
        const unsigned int bodyCols[2] = {0x3c1f1au, 0x1e2530u};

        for (int s = 0; s < 2; ++s) {
            const Vector3 spawnPos{b.rampX, arena.basementRampY(startZs[s]), startZs[s]};
            auto robot = std::make_unique<AIRobot>(damageSystem, &debrisSystem,
                                                   RobotClass::Standard);
            robot->teamId = kEnemyTeam;
            robot->position = spawnPos;
            robot->yaw = 0.0f;  // facing North (+Z) down the ramp into the basement
            robot->rig.position = spawnPos;
            robot->rig.yaw = 0.0f;
            robot->rig.pelvisYaw = 0.0f;
            robot->rig.setShader(lighting.getShader());
            robot->rig.setMetalTexture(lighting.robotMetalTexture(),
                                       &lighting.robotMetalNormalTexture());
            robot->rig.setWeaponTexture(lighting.weaponMetalTexture(),
                                        &lighting.weaponMetalNormalTexture());
            robot->rig.setColors(bodyCols[s], 0xd88a3a);
            robot->rig.setVisorColor(kEnemyVisorColor);
            robot->setWorld(&arena, &tacticalMap);
            robot->setHighway(&highway);
            robot->setCollapseSystem(&collapseSystem);
            robot->setPanicEnabled(config.isSurvival());
            robot->setSearchRadius(kSurvivalSearchRadius);
            // Opening basement attackers never break off to crouch over a reactor power charge.
            robot->setAllowReactorCharge(false);

            std::vector<Vector3> breachPath{
                Vector3{b.rampX, b.floorY, b.rampBottomZ + 6.0f},   // single-file through doorway
                Vector3{b.rampX, b.floorY, b.rampBottomZ + 16.0f},  // single-file into hall
                Vector3{fanXs[s], b.floorY, b.rampBottomZ + 48.0f}, // fan out Left (-X) / Right (+X)
            };
            robot->setMarchWaypoints(std::move(breachPath), player.position);
            robot->setScriptedBreachHold(true);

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
            aiSpawns.push_back(spawnPos);
            collapseRobots.push_back(CollapseSystem::RobotTarget{
                rawPtr, &rawPtr->position, rawPtr->build().topHeight,
                rawPtr->build().radius, false, false});
            openingBreachRobots_[static_cast<size_t>(s)] = rawPtr;
        }
    }

    // 2. Power surge completes: unlock player movement and lock in the full 30s
    //    weapon-fire shield invulnerability (the 2 breaching SR2 robots finish
    //    fanning out, deliver their 3-line voice callout, then attack).
    if (openingSurgeElapsed_ >= kOpeningPowerSurgeDuration) {
        openingBreachActive_ = false;
        player.shield = player.maxShield;
        player.shieldInvulnerableTimer = kOpeningShieldInvulnDuration;
        salvageToast_ = "POWER SURGE COMPLETE  |  SHIELDS INVULNERABLE (30s)";
        salvageToastTimer_ = 3.2f;
    }
}

void Game::drawOpeningDoorExplosionFx() const {
    if (openingDoorBlastFxTimer_ <= 0.0f) return;
    const float u = 1.0f - (openingDoorBlastFxTimer_ / kOpeningDoorBlastFxDuration);
    const float fade = std::clamp(1.0f - u, 0.0f, 1.0f);
    const Vector3 blastPos =
        Vector3Add(openingDoorBlastPos_, Vector3{0.0f, u * 3.5f, u * 16.0f});

    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    // Blinding incandescent core + billowing inward orange fireball + shockwave halo.
    const float coreR = 2.8f + u * 8.5f;
    const float midR = 4.6f + u * 15.5f;
    const float ringR = 6.0f + u * 24.0f;
    DrawSphere(blastPos, coreR,
               Color{255, 245, 200, static_cast<unsigned char>(235.0f * fade * fade)});
    DrawSphere(Vector3Add(blastPos, Vector3{0.0f, 0.6f, 3.0f}), midR,
               Color{255, 138, 38, static_cast<unsigned char>(190.0f * fade)});
    DrawSphere(Vector3Add(blastPos, Vector3{-3.8f, -1.2f, 5.5f}), midR * 0.72f,
               Color{255, 92, 24, static_cast<unsigned char>(150.0f * fade)});
    DrawSphere(Vector3Add(blastPos, Vector3{3.8f, 1.4f, 6.0f}), midR * 0.68f,
               Color{255, 108, 30, static_cast<unsigned char>(145.0f * fade)});
    DrawSphere(blastPos, ringR,
               Color{255, 175, 82, static_cast<unsigned char>(62.0f * fade * fade)});
    rlEnableDepthMask();
    EndBlendMode();
}

std::array<Vector3, 4> Game::basementWarningLightPositions() const {
    const BasementSpec& b = arena.basement();
    const float xMin = b.center.x - b.halfX;
    const float xMax = b.center.x + b.halfX;
    const float zMin = b.center.z - b.halfZ;
    const float zMax = b.center.z + b.halfZ;
    const float y = b.ceilingY - 1.55f;
    constexpr float kInset = 3.6f;
    return {
        Vector3{xMin + kInset, y, zMin + kInset},  // SE corner
        Vector3{xMax - kInset, y, zMin + kInset},  // SW corner
        Vector3{xMin + kInset, y, zMax - kInset},  // NE corner
        Vector3{xMax - kInset, y, zMax - kInset},  // NW corner
    };
}

void Game::setBasementWarningLights(bool active) {
    if (basementWarningLightsActive_ == active) return;
    basementWarningLightsActive_ = active;
    if (!arena.basement().enabled) return;

    if (active) {
        basementWarningLightsPhase_ = 0.0f;
        basementAlarmSoundTimer_ = 0.0f;
        const auto corners = basementWarningLightPositions();
        const BasementSpec& b = arena.basement();
        for (size_t i = 0; i < 4; ++i) {
            if (basementWarningLightIds_[i] >= 0) {
                lighting.unregisterPointLight(basementWarningLightIds_[i]);
                basementWarningLightIds_[i] = -1;
            }
            // Shift light slightly inward from each corner wall so it washes both
            // corner walls, nearby pillars, and the floor in dramatic red light.
            const float inX = (corners[i].x < b.center.x) ? 3.2f : -3.2f;
            const float inZ = (corners[i].z < b.center.z) ? 3.2f : -3.2f;
            const Vector3 lightPos{corners[i].x + inX, corners[i].y - 1.4f, corners[i].z + inZ};
            basementWarningLightIds_[i] = lighting.registerPointLight(
                lightPos, Vector3{1.0f, 0.14f, 0.08f},
                14.0f, 128.0f, /*flickers=*/false, 0,
                /*managed=*/true, /*lifetime=*/0.0f, /*reserved=*/true);
        }
    } else {
        soundSystem.stopSound(WeaponSound::BasementAlarm);
        for (size_t i = 0; i < 4; ++i) {
            if (basementWarningLightIds_[i] >= 0) {
                lighting.unregisterPointLight(basementWarningLightIds_[i]);
                basementWarningLightIds_[i] = -1;
            }
        }
    }
}

void Game::updateBasementWarningLights(float dt) {
    if (!basementWarningLightsActive_ || dt <= 0.0f) return;
    basementWarningLightsPhase_ += dt * 5.4f;
    for (size_t i = 0; i < 4; ++i) {
        if (basementWarningLightIds_[i] < 0) continue;
        const float wave = 0.5f + 0.5f * std::sin(
            basementWarningLightsPhase_ + static_cast<float>(i) * (PI * 0.5f));
        const float intensity = 3.0f + 18.0f * wave * wave;
        lighting.setPointLightIntensity(basementWarningLightIds_[i], intensity);
    }

    // Pulse the industrial bunker klaxon alarm in sync with the corner warning lights,
    // spatialized from the nearest basement corner beacon (so it fades naturally as
    // the player flees up the ramp and out of the basement).
    basementAlarmSoundTimer_ -= dt;
    if (basementAlarmSoundTimer_ <= 0.0f) {
        basementAlarmSoundTimer_ = 1.35f;
        const auto corners = basementWarningLightPositions();
        Vector3 nearestCorner = corners[0];
        float bestDistSq = Vector3DistanceSqr(camera.position, corners[0]);
        for (size_t i = 1; i < 4; ++i) {
            const float dSq = Vector3DistanceSqr(camera.position, corners[i]);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                nearestCorner = corners[i];
            }
        }
        soundSystem.playWeapon(WeaponSound::BasementAlarm, nearestCorner, /*isPlayer=*/false, 1.0f);
    }
}

void Game::drawBasementWarningLights() const {
    if (!arena.basement().enabled) return;
    // Skip drawing underground corner fixtures when the camera is high above street level.
    if (camera.position.y > 14.0f) return;

    const BasementSpec& b = arena.basement();
    const auto corners = basementWarningLightPositions();
    const Color steelDark{42, 46, 52, 255};
    const Color steelTrim{74, 80, 88, 255};
    const Color cageCol{28, 30, 34, 255};

    for (size_t i = 0; i < 4; ++i) {
        const Vector3& p = corners[i];
        const float dirX = (p.x < b.center.x) ? -1.0f : 1.0f;
        const float dirZ = (p.z < b.center.z) ? -1.0f : 1.0f;

        // 1. Industrial steel corner mounting bracket anchored to ceiling & upper walls.
        DrawCube(Vector3{p.x, b.ceilingY - 0.30f, p.z}, 2.0f, 0.55f, 2.0f, steelDark);
        DrawCube(Vector3{p.x + dirX * 1.45f, p.y + 0.95f, p.z}, 2.6f, 0.42f, 0.65f, steelTrim);
        DrawCube(Vector3{p.x, p.y + 0.95f, p.z + dirZ * 1.45f}, 0.65f, 0.42f, 2.6f, steelTrim);
        // Heavy cast-metal beacon base collar & lower protective cap.
        DrawCylinderEx(Vector3{p.x, p.y + 0.85f, p.z}, Vector3{p.x, p.y + 0.35f, p.z},
                       0.92f, 0.86f, 12, steelDark);
        DrawCylinderEx(Vector3{p.x, p.y - 0.82f, p.z}, Vector3{p.x, p.y - 0.98f, p.z},
                       0.68f, 0.52f, 12, steelTrim);

        // 4 slender vertical steel cage ribs surrounding the rotating warning dome.
        for (int rib = 0; rib < 4; ++rib) {
            const float a = static_cast<float>(rib) * (PI * 0.5f) + PI * 0.25f;
            const float rx = p.x + std::cos(a) * 0.78f;
            const float rz = p.z + std::sin(a) * 0.78f;
            DrawCylinderEx(Vector3{rx, p.y + 0.40f, rz}, Vector3{rx, p.y - 0.85f, rz},
                           0.055f, 0.055f, 6, cageCol);
        }

        // 2. Beacon glass dome (dormant dark glass when OFF; blazing strobing crimson when ON).
        const float phase = basementWarningLightsPhase_ + static_cast<float>(i) * (PI * 0.5f);
        const float wave = 0.5f + 0.5f * std::sin(phase);
        const float pulse = wave * wave;
        if (basementWarningLightsActive_) {
            const Color domeCol{
                255,
                static_cast<unsigned char>(34 + 68 * pulse),
                static_cast<unsigned char>(18 + 30 * pulse),
                255};
            DrawCylinderEx(Vector3{p.x, p.y + 0.35f, p.z}, Vector3{p.x, p.y - 0.65f, p.z},
                           0.62f, 0.58f, 12, domeCol);
            DrawSphere(Vector3{p.x, p.y - 0.58f, p.z}, 0.58f, domeCol);

            // Additive rotating twin warning light beams + intense glowing siren halo.
            BeginBlendMode(BLEND_ADDITIVE);
            rlDisableDepthMask();
            const Vector3 corePos{p.x, p.y - 0.22f, p.z};
            DrawSphere(corePos, 1.35f + 0.85f * pulse,
                       Color{255, 58, 30, static_cast<unsigned char>(125 + 95 * pulse)});
            DrawSphere(corePos, 3.2f + 1.8f * pulse,
                       Color{255, 28, 16, static_cast<unsigned char>(38 + 46 * pulse)});

            // Twin opposite-facing rotating red beacon sweep beams.
            const float spin = basementWarningLightsPhase_ * 0.85f + static_cast<float>(i) * 1.1f;
            for (int arm = 0; arm < 2; ++arm) {
                const float ang = spin + static_cast<float>(arm) * PI;
                const Vector3 tip{
                    corePos.x + std::cos(ang) * 16.0f,
                    corePos.y - 3.6f,
                    corePos.z + std::sin(ang) * 16.0f};
                DrawCylinderEx(corePos, tip, 0.35f, 4.2f, 10,
                               Color{255, 36, 20, static_cast<unsigned char>(42 + 44 * pulse)});
            }
            rlEnableDepthMask();
            EndBlendMode();
        } else {
            DrawCylinderEx(Vector3{p.x, p.y + 0.35f, p.z}, Vector3{p.x, p.y - 0.65f, p.z},
                           0.62f, 0.58f, 12, Color{58, 16, 16, 255});
            DrawSphere(Vector3{p.x, p.y - 0.58f, p.z}, 0.58f, Color{48, 12, 12, 255});
        }
    }
}

void Game::spawnRampTopMediumGuards() {
    if (rampGuardsSpawned_ || !arena.basement().enabled) return;
    rampGuardsSpawned_ = true;

    const BasementSpec& b = arena.basement();
    const Vector3 rampMouth{b.rampX, 0.0f, b.rampTopZ - 8.0f};
    const Vector3 rampEye{rampMouth.x, 3.6f, rampMouth.z};
    const RobotBuild medB = heavyBuild();
    const unsigned int bodyCols[2] = {0x3c2018u, 0x222832u};

    auto findGuardSpot = [&](float sideSign) -> Vector3 {
        // sideSign = -1 -> East (-X), +1 -> West (+X).
        // First pass: clear footprint + unobstructed LOS directly to top of ramp within laser range.
        const float dzOffsets[] = {0.0f, -8.0f, 8.0f, -16.0f, 16.0f, -24.0f, 24.0f, -32.0f};
        for (float distX = 44.0f; distX <= 104.0f; distX += 6.0f) {
            for (float dz : dzOffsets) {
                const Vector3 cand{
                    b.rampX + sideSign * distX, 0.0f, rampMouth.z + dz};
                if (Vector3Distance(cand, rampMouth) > 118.0f) continue;
                if (arena.isBlockedXZ(cand, medB.radius + 0.9f, medB.topHeight)) continue;
                const Vector3 guardEye{cand.x, medB.shoulderY, cand.z};
                const float rayLen = Vector3Distance(rampEye, guardEye);
                if (rayLen < 1.0f) continue;
                const auto tr = laserSystem.traceBeam(
                    rampEye, guardEye, &player, rayLen, /*includeDebris=*/false);
                if (tr.distance >= rayLen - 2.0f) {
                    return cand;
                }
            }
        }
        // Fallback: any clear street-level position on the requested flank within laser range.
        for (float distX = 34.0f; distX <= 122.0f; distX += 6.0f) {
            for (float dz = -36.0f; dz <= 36.0f; dz += 6.0f) {
                const Vector3 cand{
                    b.rampX + sideSign * distX, 0.0f, rampMouth.z + dz};
                if (!arena.isBlockedXZ(cand, medB.radius + 0.6f, medB.topHeight)) {
                    return cand;
                }
            }
        }
        return Vector3{b.rampX + sideSign * 56.0f, 0.0f, rampMouth.z};
    };

    auto findStagingSpot = [&](const Vector3& postPos, float sideSign) -> Vector3 {
        // Start 100 units further East (-X) or West (+X) from the firing post on
        // a clear walkable spot with a short, clean surface nav path back to `postPos`.
        const float idealX = postPos.x + sideSign * 100.0f;
        const float dzOffsets[] = {0.0f, -6.0f, 6.0f, -12.0f, 12.0f, -18.0f, 18.0f, -24.0f, 24.0f, -32.0f, 32.0f};
        const float dxOffsets[] = {0.0f, 6.0f, -6.0f, 12.0f, -12.0f, 18.0f, -18.0f};
        std::vector<Vector3> testPath;
        Vector3 bestCand{};
        float bestPathLen = 1e30f;
        bool foundPath = false;
        const Vector3 dst = tacticalMap.ready()
                                ? tacticalMap.snapToWalkable(postPos).value_or(postPos)
                                : postPos;
        auto segmentClearForMedium = [&](const Vector3& a, const Vector3& b) -> bool {
            const float segLen = Vector3Distance(a, b);
            const int steps = std::max(1, static_cast<int>(std::ceil(segLen / 3.0f)));
            for (int k = 0; k <= steps; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                const Vector3 pt = Vector3Lerp(a, b, t);
                if (arena.isBlockedXZ(pt, medB.radius + 0.7f, medB.topHeight)) return false;
            }
            return true;
        };
        for (float dx : dxOffsets) {
            for (float dz : dzOffsets) {
                const Vector3 cand{idealX + sideSign * dx, 0.0f, postPos.z + dz};
                if (arena.isBlockedXZ(cand, medB.radius + 0.9f, medB.topHeight)) continue;
                if (tacticalMap.ready()) {
                    testPath.clear();
                    if (!tacticalMap.findPath(cand, dst, testPath) || testPath.empty()) continue;
                    // Verify every waypoint and segment clears the wider Medium chassis!
                    bool wideClear = segmentClearForMedium(cand, testPath.front()) &&
                                     segmentClearForMedium(testPath.back(), postPos);
                    float pathLen = Vector3Distance(cand, testPath.front());
                    for (size_t pi = 1; pi < testPath.size() && wideClear; ++pi) {
                        if (!segmentClearForMedium(testPath[pi - 1], testPath[pi])) {
                            wideClear = false;
                            break;
                        }
                        pathLen += Vector3Distance(testPath[pi - 1], testPath[pi]);
                    }
                    if (!wideClear) continue;
                    pathLen += Vector3Distance(testPath.back(), postPos);
                    if (pathLen < bestPathLen) {
                        bestPathLen = pathLen;
                        bestCand = cand;
                        foundPath = true;
                    }
                    if (pathLen <= 122.0f) return cand;
                } else {
                    return cand;
                }
            }
        }
        if (foundPath) return bestCand;
        for (float dx : dxOffsets) {
            for (float dz : dzOffsets) {
                const Vector3 cand{idealX + sideSign * dx, 0.0f, postPos.z + dz};
                if (!arena.isBlockedXZ(cand, medB.radius + 0.6f, medB.topHeight)) {
                    return cand;
                }
            }
        }
        return Vector3{idealX, 0.0f, postPos.z};
    };

    const float sideSigns[2] = {-1.0f, 1.0f};  // [0] = East (-X), [1] = West (+X)
    for (int s = 0; s < 2; ++s) {
        const Vector3 postPos = findGuardSpot(sideSigns[s]);
        const Vector3 spawnPos = findStagingSpot(postPos, sideSigns[s]);
        rampGuardPostPos_[static_cast<size_t>(s)] = postPos;
        rampGuardStartPos_[static_cast<size_t>(s)] = spawnPos;
        const float faceYaw = std::atan2(postPos.x - spawnPos.x, postPos.z - spawnPos.z);

        auto robot = std::make_unique<AIRobot>(damageSystem, &debrisSystem, RobotClass::Heavy);
        robot->teamId = kEnemyTeam;
        robot->position = spawnPos;
        robot->yaw = faceYaw;
        robot->rig.position = spawnPos;
        robot->rig.yaw = faceYaw;
        robot->rig.pelvisYaw = faceYaw;
        robot->rig.setShader(lighting.getShader());
        robot->rig.setMetalTexture(lighting.robotMetalTexture(),
                                   &lighting.robotMetalNormalTexture());
        robot->rig.setWeaponTexture(lighting.weaponMetalTexture(),
                                    &lighting.weaponMetalNormalTexture());
        robot->rig.setColors(bodyCols[s], 0xd88a3a);
        robot->rig.setVisorColor(kEnemyVisorColor);
        robot->setWorld(&arena, &tacticalMap);
        robot->setHighway(&highway);
        robot->setCollapseSystem(&collapseSystem);
        robot->setPanicEnabled(false);
        robot->setStationaryGuard(true);
        robot->setSearchAnchor(postPos);
        robot->setSearchCenter(postPos);
        robot->setSearchRadius(4.0f);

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
        aiSpawns.push_back(spawnPos);
        collapseRobots.push_back(CollapseSystem::RobotTarget{
            rawPtr, &rawPtr->position, rawPtr->build().topHeight,
            rawPtr->build().radius, false, false});
        rampTopGuards_[static_cast<size_t>(s)] = rawPtr;
    }
}

void Game::resolveRobotCollisionsAndDashRams(float dt) {
    // 1. Tick down per-pair dash-ram cooldowns so a single dash impacts once.
    for (size_t i = dashRamCooldowns_.size(); i-- > 0;) {
        dashRamCooldowns_[i].timer -= dt;
        if (dashRamCooldowns_[i].timer <= 0.0f) {
            dashRamCooldowns_[i] = dashRamCooldowns_.back();
            dashRamCooldowns_.pop_back();
        }
    }

    struct RobotBody {
        Damageable* entity = nullptr;
        PlayerRobot* playerPtr = nullptr;
        AIRobot* aiPtr = nullptr;
        Vector3* pos = nullptr;
        RobotRig* rig = nullptr;
        float radius = kRobotRadius;
        float topHeight = 6.0f;
        float yaw = 0.0f;
        float mass = 1.0f;
        bool dashing = false;
        Vector3 dashDir{};
        int teamId = kNeutralTeam;
    };

    auto classMass = [](RobotClass cls) -> float {
        switch (cls) {
            case RobotClass::ScoutSR1:  return 0.85f;
            case RobotClass::Standard:  return 1.00f;
            case RobotClass::SmallSR3:  return 1.25f;
            case RobotClass::MediumMR1: return 1.45f;
            case RobotClass::Heavy:     return 1.75f;
            case RobotClass::MediumMR3: return 2.15f;
            case RobotClass::Large:     return 3.60f;
            case RobotClass::Titan:     return 9.00f;
        }
        return 1.0f;
    };

    static std::vector<RobotBody> bodies;
    bodies.clear();
    bodies.reserve(aiRobots.size() + 1);
    if (playerAlive()) {
        const RobotBuild& pb = player.rig.build();
        bodies.push_back(RobotBody{
            &player, &player, nullptr, &player.position, &player.rig,
            pb.radius, pb.topHeight, player.yaw, classMass(pb.robotClass),
            player.dashing(), player.dashDirection(), player.teamId});
    }
    for (const auto& botPtr : aiRobots) {
        if (!botPtr || !damageSystem.isAlive(*botPtr)) continue;
        const RobotBuild& ab = botPtr->build();
        bodies.push_back(RobotBody{
            botPtr.get(), nullptr, botPtr.get(), &botPtr->position, &botPtr->rig,
            ab.radius, ab.topHeight, botPtr->yaw, classMass(ab.robotClass),
            botPtr->dashing(), botPtr->dashDirection(), botPtr->teamId});
    }
    if (bodies.size() < 2) return;

    auto onCooldown = [&](const Damageable* atk, const Damageable* vic) -> bool {
        for (const auto& cd : dashRamCooldowns_) {
            if (cd.attacker == atk && cd.victim == vic) return true;
        }
        return false;
    };

    auto applyDashImpact = [&](RobotBody& atk, RobotBody& vic) {
        if (!damageSystem.isAlive(*atk.entity) || !damageSystem.isAlive(*vic.entity)) return;
        if (onCooldown(atk.entity, vic.entity)) return;
        // Skip friendly-fire damage between teammates (still separated below).
        const bool hostile = (atk.teamId < 0 || vic.teamId < 0 || atk.teamId != vic.teamId);
        if (!hostile) return;

        // Classify impact side in the victim's facing frame (+Z forward, -X = ArmL/LegL, +X = ArmR/LegR).
        const float sinV = std::sin(vic.yaw);
        const float cosV = std::cos(vic.yaw);
        const Vector3 vicFwd{sinV, 0.0f, cosV};
        const Vector3 vicPlusX{cosV, 0.0f, -sinV};  // ArmR / LegR local +X axis
        const Vector3 rel = Vector3Subtract(*atk.pos, *vic.pos);
        const float localZ = rel.x * vicFwd.x + rel.z * vicFwd.z;
        const float localX = rel.x * vicPlusX.x + rel.z * vicPlusX.z;

        Vector3 stumbleDir{};
        float stumblePitch = 0.0f;
        float stumbleRoll = 0.0f;
        RobotPart hitParts[6]{};
        int hitPartCount = 0;

        if (std::fabs(localZ) >= std::fabs(localX)) {
            if (localZ < 0.0f) {
                // Dashed into from BEHIND -> stumble FORWARDS, damage ALL body parts.
                stumbleDir = vicFwd;
                stumblePitch = 0.38f;   // upper torso lurches forward (+Z)
            } else {
                // Dashed into from FRONT -> stumble BACKWARDS, damage ALL body parts.
                stumbleDir = Vector3Negate(vicFwd);
                stumblePitch = -0.38f;  // upper torso lurches backward (-Z)
            }
            hitParts[0] = RobotPart::Torso;
            hitParts[1] = RobotPart::Head;
            hitParts[2] = RobotPart::ArmL;
            hitParts[3] = RobotPart::ArmR;
            hitParts[4] = RobotPart::LegL;
            hitParts[5] = RobotPart::LegR;
            hitPartCount = 6;
        } else {
            if (localX < 0.0f) {
                // Hit from ArmL/LegL side (-X) -> stumble opposite (+X), damage ArmL & LegL only.
                stumbleDir = vicPlusX;
                stumbleRoll = -0.36f;
                hitParts[0] = RobotPart::ArmL;
                hitParts[1] = RobotPart::LegL;
                hitPartCount = 2;
            } else {
                // Hit from ArmR/LegR side (+X) -> stumble opposite (-X), damage ArmR & LegR only.
                stumbleDir = Vector3Negate(vicPlusX);
                stumbleRoll = 0.36f;
                hitParts[0] = RobotPart::ArmR;
                hitParts[1] = RobotPart::LegR;
                hitPartCount = 2;
            }
        }

        const Vector3 hitPt{
            (atk.pos->x + vic.pos->x) * 0.5f,
            std::max(atk.pos->y, vic.pos->y) + std::min(atk.topHeight, vic.topHeight) * 0.55f,
            (atk.pos->z + vic.pos->z) * 0.5f};

        // Apply total dash-ram damage strictly below RocketSystem::kDirectDamage (24 < 30).
        // Shields absorb first; any remaining hull damage splits evenly across the struck parts.
        constexpr float kTotalDmg = kDashRamTotalDamage;
        float shieldDrain = 0.0f;
        if (vic.entity->shield > 0.0f) {
            shieldDrain = std::min(vic.entity->shield, kTotalDmg);
            vic.entity->shield -= shieldDrain;
            vic.entity->shieldRechargeTimer = 0.0f;
            vic.entity->lastDamageWasWeaponFire = false;
            vic.entity->takeShieldDamage(shieldDrain, hitPt);
        }
        const float hullRemaining = kTotalDmg - shieldDrain;
        if (hullRemaining > 1e-4f && hitPartCount > 0) {
            // Count intact parts among the struck set so side-hits only damage intact limbs on that side.
            const PartVitals* vicParts =
                vic.playerPtr ? vic.playerPtr->parts : (vic.aiPtr ? vic.aiPtr->parts : nullptr);
            int aliveTargetCount = 0;
            for (int k = 0; k < hitPartCount; ++k) {
                if (vicParts == nullptr || !vicParts[static_cast<int>(hitParts[k])].destroyed) {
                    ++aliveTargetCount;
                }
            }
            if (aliveTargetCount > 0) {
                const float perPart = hullRemaining / static_cast<float>(aliveTargetCount);
                for (int k = 0; k < hitPartCount; ++k) {
                    if (!damageSystem.isAlive(*vic.entity)) break;
                    if (vicParts != nullptr &&
                        vicParts[static_cast<int>(hitParts[k])].destroyed) {
                        continue;
                    }
                    damageSystem.applyDamage(*vic.entity, perPart, hitPt, hitParts[k],
                                             /*isWeaponFire=*/false);
                }
            }
        } else if (shieldDrain > 0.0f) {
            vic.entity->takeDamage(0.0f, hitPt);
        }

        // Trigger directional stumble on victim (scaled by mass ratio so larger mechs resist more).
        const float massRatio = std::clamp(atk.mass / std::max(0.25f, vic.mass), 0.45f, 1.35f);
        const float stumbleSpeed = 22.0f * massRatio;
        const float stumbleDur = 0.58f;
        const float leanScale = std::clamp(massRatio, 0.45f, 1.15f);
        if (vic.playerPtr != nullptr) {
            vic.playerPtr->applyDashStumble(stumbleDir, stumbleSpeed, stumbleDur,
                                            stumblePitch * leanScale, stumbleRoll * leanScale);
        } else if (vic.aiPtr != nullptr) {
            vic.aiPtr->applyDashStumble(stumbleDir, stumbleSpeed, stumbleDur,
                                        stumblePitch * leanScale, stumbleRoll * leanScale);
            vic.aiPtr->notifyAttackedBy(atk.entity, *atk.pos);
        }

        // Stop attacker's dash cleanly on impact so it slams into the victim instead of passing through.
        if (atk.playerPtr != nullptr) {
            atk.playerPtr->cancelDash();
        } else if (atk.aiPtr != nullptr) {
            atk.aiPtr->cancelDash();
        }
        atk.dashing = false;
        vic.dashing = false;

        // Impact sparks, brief point-light flash & heavy metallic crash SFX.
        debrisSystem.spawnBurst(hitPt, 0.35f, 5, PieceType::Count);
        lighting.registerPointLight(hitPt, Vector3{1.0f, 0.72f, 0.35f},
                                    5.0f, 14.0f, false, 0, false, 0.14f);
        soundSystem.playWeapon(WeaponSound::RifleRobotHit, hitPt,
                               atk.playerPtr != nullptr || vic.playerPtr != nullptr);

        dashRamCooldowns_.push_back(DashRamCooldown{atk.entity, vic.entity, kDashRamCooldownSec});
    };

    // 2. Detect dash-ram impacts before position separation pushes bodies apart.
    for (size_t i = 0; i < bodies.size(); ++i) {
        for (size_t j = i + 1; j < bodies.size(); ++j) {
            RobotBody& a = bodies[i];
            RobotBody& b = bodies[j];
            if (!a.dashing && !b.dashing) continue;
            if (a.pos->y >= b.pos->y + b.topHeight - 0.15f ||
                b.pos->y >= a.pos->y + a.topHeight - 0.15f) {
                continue;
            }
            const float dx = b.pos->x - a.pos->x;
            const float dz = b.pos->z - a.pos->z;
            const float distSq = dx * dx + dz * dz;
            const float contactDist = a.radius + b.radius + 0.22f;
            if (distSq > contactDist * contactDist) continue;
            const float dist = std::sqrt(std::max(distSq, 1e-8f));
            const float nx = dx / dist;
            const float nz = dz / dist;

            const bool aRamsB = a.dashing && (a.dashDir.x * nx + a.dashDir.z * nz > 0.20f);
            const bool bRamsA = b.dashing && (b.dashDir.x * (-nx) + b.dashDir.z * (-nz) > 0.20f);
            if (aRamsB) applyDashImpact(a, b);
            if (bRamsA) applyDashImpact(b, a);
        }
    }

    // 3. Hard 2-pass iterative cylinder-vs-cylinder separation so robots NEVER walk
    //    or clip through each other (Player <-> AI and AI <-> AI).
    bool playerMoved = false;
    for (int iter = 0; iter < 2; ++iter) {
        for (size_t i = 0; i < bodies.size(); ++i) {
            for (size_t j = i + 1; j < bodies.size(); ++j) {
                RobotBody& a = bodies[i];
                RobotBody& b = bodies[j];
                if (!damageSystem.isAlive(*a.entity) || !damageSystem.isAlive(*b.entity)) continue;
                if (a.pos->y >= b.pos->y + b.topHeight - 0.15f ||
                    b.pos->y >= a.pos->y + a.topHeight - 0.15f) {
                    continue;
                }
                const float dx = b.pos->x - a.pos->x;
                const float dz = b.pos->z - a.pos->z;
                const float minDist = a.radius + b.radius;
                const float distSq = dx * dx + dz * dz;
                if (distSq >= minDist * minDist) continue;

                float nx = 1.0f;
                float nz = 0.0f;
                float dist = 0.0f;
                if (distSq > 1e-6f) {
                    dist = std::sqrt(distSq);
                    nx = dx / dist;
                    nz = dz / dist;
                }
                const float overlap = (minDist - dist) + 0.01f;
                const float invA = 1.0f / std::max(0.25f, a.mass);
                const float invB = 1.0f / std::max(0.25f, b.mass);
                const float sumInv = invA + invB;
                const float pushA = overlap * (invA / sumInv);
                const float pushB = overlap * (invB / sumInv);

                a.pos->x -= nx * pushA;
                a.pos->z -= nz * pushA;
                b.pos->x += nx * pushB;
                b.pos->z += nz * pushB;

                (void)arena.collide(*a.pos, a.radius, a.topHeight);
                repairBays.collide(*a.pos, a.radius, a.topHeight);
                (void)arena.collide(*b.pos, b.radius, b.topHeight);
                repairBays.collide(*b.pos, b.radius, b.topHeight);

                a.rig->position = *a.pos;
                b.rig->position = *b.pos;
                if (a.playerPtr != nullptr || b.playerPtr != nullptr) {
                    playerMoved = true;
                }
            }
        }
    }
    if (playerMoved && !spectating_) {
        cameraController.syncTransformAndAim();
    }
}


