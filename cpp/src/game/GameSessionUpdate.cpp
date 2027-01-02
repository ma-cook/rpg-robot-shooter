#include "game/GameSession.hpp"

int Game::aiNumber(const AIRobot* robot) const {
    for (size_t i = 0; i < aiRobots.size(); ++i) {
        if (aiRobots[i].get() == robot) return static_cast<int>(i) + 1;
    }
    return 0;
}

int Game::aliveAiCount(int teamId) const {
    int alive = 0;
    for (const auto& robot : aiRobots) {
        if (robot->teamId == teamId && damageSystem.isAlive(*robot)) ++alive;
    }
    return alive;
}

int Game::totalAliveAi() const {
    int alive = 0;
    for (const auto& robot : aiRobots) {
        if (damageSystem.isAlive(*robot)) ++alive;
    }
    return alive;
}

AIRobot* Game::firstLivingAlly() const {
    for (const auto& robot : aiRobots) {
        if (robot->teamId == player.teamId && damageSystem.isAlive(*robot)) {
            return robot.get();
        }
    }
    return nullptr;
}

AIRobot* Game::primaryAi() const {
    return aiRobots.empty() ? nullptr : aiRobots.front().get();
}

Vector3 Game::skirmishFormationSlotPos(int slotIndex,
                                               const Vector3* anchorPos,
                                               const float* anchorYaw,
                                               float extraClearance) const {
    const Vector3 origin = (anchorPos != nullptr) ? *anchorPos : player.position;
    const float yawRef = (anchorYaw != nullptr) ? *anchorYaw : player.yaw;
    const int row = slotIndex / 2;
    const float side = (slotIndex % 2 == 0) ? -1.0f : 1.0f;  // alternating left / right wings
    const float lateral =
        ((row == 0) ? 10.0f : ((row == 1) ? 15.5f : 8.5f)) + extraClearance * 0.6f;
    const float back =
        ((row == 0) ? 10.0f : ((row == 1) ? 18.0f : 24.0f)) + extraClearance;
    const float sinY = std::sin(yawRef);
    const float cosY = std::cos(yawRef);
    const Vector3 fwd{sinY, 0.0f, cosY};
    const Vector3 right{-cosY, 0.0f, sinY};
    Vector3 desired{
        origin.x - fwd.x * back + right.x * (side * lateral),
        origin.y,
        origin.z - fwd.z * back + right.z * (side * lateral),
    };
    if (desired.y >= -6.0f && tacticalMap.ready()) {
        if (auto snapped = tacticalMap.snapToWalkable(desired)) {
            if (distanceXz(*snapped, desired) <= 14.0f) {
                desired.x = snapped->x;
                desired.z = snapped->z;
            }
        }
        desired.y = arena.terrainGroundHeight(desired);
    }
    return desired;
}

AllyCommandMode Game::skirmishAllyMode(const AIRobot* bot) const {
    if (bot == nullptr) return AllyCommandMode::Follow;
    const auto it = skirmishAllyModes_.find(bot);
    return (it != skirmishAllyModes_.end()) ? it->second : AllyCommandMode::Follow;
}

void Game::commandSkirmishAlly(AIRobot* bot, AllyCommandMode mode) {
    if (bot == nullptr || bot == companionAi_ || bot->teamId != kPlayerTeam) return;
    const AllyCommandMode eff =
        (mode == AllyCommandMode::Sentry) ? AllyCommandMode::Sentry : AllyCommandMode::Follow;
    skirmishAllyModes_[bot] = eff;
    syncSkirmishAllies();
}

void Game::syncSkirmishAllies() {
    if (!config.isTeamMode()) return;
    const bool alive = playerAlive();
    int followSlot = 0;
    for (const auto& robotPtr : aiRobots) {
        AIRobot* bot = robotPtr.get();
        if (bot == nullptr || bot == companionAi_ || bot->teamId != kPlayerTeam) continue;
        if (!damageSystem.isAlive(*bot)) continue;
        if (!alive) {
            // Player died (spectator mode): release allies to fight autonomously.
            bot->setCompanionMode(false, AllyCommandMode::Follow, bot->position, nullptr,
                                  bot->position);
            continue;
        }
        auto it = skirmishAllyModes_.find(bot);
        if (it == skirmishAllyModes_.end()) {
            it = skirmishAllyModes_.emplace(bot, AllyCommandMode::Follow).first;
        }
        const RobotClass cls = bot->build().robotClass;
        const float arriveRad =
            (cls == RobotClass::Titan) ? 7.5f : ((cls == RobotClass::Large) ? 5.2f : 3.2f);
        if (it->second == AllyCommandMode::Sentry) {
            bot->setCompanionMode(true, AllyCommandMode::Sentry, bot->position,
                                  lastPlayerTarget_, bot->position, arriveRad);
        } else {
            const Vector3 slotPos = skirmishFormationSlotPos(
                followSlot++, nullptr, nullptr, formationClearanceForClass(cls));
            bot->setCompanionMode(true, AllyCommandMode::Follow, slotPos,
                                  lastPlayerTarget_, slotPos, arriveRad);
        }
    }
}

AIRobot* Game::findNearbySkirmishAlly(int* outAllyNumber) const {
    if (!config.isTeamMode() || !playerAlive() || spectating_) return nullptr;
    constexpr float kInteractRange = 14.0f;
    AIRobot* best = nullptr;
    int bestNum = 1;
    float bestScore = 1e30f;
    int allyIdx = 0;
    for (const auto& robotPtr : aiRobots) {
        AIRobot* bot = robotPtr.get();
        if (bot == nullptr || bot == companionAi_ || bot->teamId != kPlayerTeam) continue;
        ++allyIdx;
        if (!damageSystem.isAlive(*bot)) continue;
        const float dist = Vector3Distance(player.position, bot->position);
        if (dist > kInteractRange) continue;
        const Vector3 toBot = Vector3Normalize(Vector3Subtract(bot->position, camera.position));
        const float aimAlign = std::clamp(
            Vector3DotProduct(cameraController.aimDirection, toBot), -1.0f, 1.0f);
        const float score = dist - aimAlign * 3.5f;
        if (score < bestScore) {
            bestScore = score;
            best = bot;
            bestNum = allyIdx;
        }
    }
    if (best != nullptr && outAllyNumber != nullptr) *outAllyNumber = bestNum;
    return best;
}

void Game::openSkirmishAllyMenu(AIRobot* target, int allyNum) {
    if (target == nullptr || !damageSystem.isAlive(*target)) return;
    skirmishAllyMenuTarget_ = target;
    skirmishAllyMenuNumber_ = std::max(1, allyNum);
}

Game::SkirmishAllyMenuLayout Game::computeSkirmishAllyMenuLayout() const {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float pw = 400.0f;
    const float ph = 248.0f;
    const float px = (sw - pw) * 0.5f;
    const float py = (sh - ph) * 0.5f;
    SkirmishAllyMenuLayout lay{};
    lay.panel = Rectangle{px, py, pw, ph};
    lay.followBtn = Rectangle{px + 20.0f, py + 60.0f, pw - 40.0f, 52.0f};
    lay.sentryBtn = Rectangle{px + 20.0f, py + 122.0f, pw - 40.0f, 52.0f};
    lay.closeBtn = Rectangle{px + 120.0f, py + 194.0f, pw - 240.0f, 34.0f};
    return lay;
}

void Game::updateSkirmishAllyMenu() {
    if (!isSkirmishAllyMenuOpen()) {
        skirmishAllyMenuTarget_ = nullptr;
        return;
    }
    const SkirmishAllyMenuLayout lay = computeSkirmishAllyMenuLayout();
    const Vector2 mouse = GetMousePosition();
    const bool clicked = InputManager::uiConfirmPressed();
    if (IsKeyPressed(KEY_ESCAPE) || InputManager::uiBackPressed() ||
        (clicked && CheckCollisionPointRec(mouse, lay.closeBtn))) {
        closeSkirmishAllyMenu();
        return;
    }
    if (IsKeyPressed(KEY_ONE) || (clicked && CheckCollisionPointRec(mouse, lay.followBtn))) {
        commandSkirmishAlly(skirmishAllyMenuTarget_, AllyCommandMode::Follow);
        salvageToast_ = TextFormat("ALLY #%d: FOLLOWING IN FORMATION", skirmishAllyMenuNumber_);
        salvageToastTimer_ = 2.6f;
        closeSkirmishAllyMenu();
        return;
    }
    if (IsKeyPressed(KEY_TWO) || (clicked && CheckCollisionPointRec(mouse, lay.sentryBtn))) {
        commandSkirmishAlly(skirmishAllyMenuTarget_, AllyCommandMode::Sentry);
        salvageToast_ = TextFormat("ALLY #%d: HOLDING POSITION (SENTRY)", skirmishAllyMenuNumber_);
        salvageToastTimer_ = 2.6f;
        closeSkirmishAllyMenu();
        return;
    }
}

void Game::drawSkirmishAllyMenu() const {
    if (!isSkirmishAllyMenuOpen()) return;
    const SkirmishAllyMenuLayout lay = computeSkirmishAllyMenuLayout();
    const Vector2 mouse = GetMousePosition();
    const AllyCommandMode curMode = skirmishAllyMode(skirmishAllyMenuTarget_);
    const Color bg{6, 15, 13, 244};
    const Color hdr{10, 26, 22, 248};
    const Color border{64, 232, 162, 235};
    const Color txt{152, 250, 206, 255};
    const Color muted{86, 162, 132, 215};
    const Color slotBg{11, 24, 20, 232};
    const Color slotHov{18, 42, 34, 245};
    const Color valid{92, 250, 158, 255};

    DrawRectangleRec(lay.panel, bg);
    DrawRectangleLinesEx(lay.panel, 2.0f, border);
    DrawRectangle(static_cast<int>(lay.panel.x), static_cast<int>(lay.panel.y),
                  static_cast<int>(lay.panel.width), 46, hdr);
    DrawText(TextFormat("// SQUAD ALLY #%d COMMAND", skirmishAllyMenuNumber_),
             static_cast<int>(lay.panel.x + 16.0f), static_cast<int>(lay.panel.y + 10.0f),
             15, txt);
    DrawText(TextFormat("STATUS: ONLINE  |  SHIELD %.0f  |  MODE: %s",
                        skirmishAllyMenuTarget_->shield,
                        curMode == AllyCommandMode::Sentry ? "SENTRY" : "FOLLOW"),
             static_cast<int>(lay.panel.x + 16.0f), static_cast<int>(lay.panel.y + 30.0f),
             11, muted);

    auto drawBtn = [&](Rectangle r, const char* title, const char* desc, bool active) {
        const bool hov = CheckCollisionPointRec(mouse, r);
        DrawRectangleRec(r, active ? Color{20, 68, 52, 240} : (hov ? slotHov : slotBg));
        DrawRectangleLinesEx(r, (active || hov) ? 2.0f : 1.0f, active ? valid : border);
        DrawText(title, static_cast<int>(r.x + 14.0f), static_cast<int>(r.y + 8.0f),
                 14, active ? valid : txt);
        DrawText(desc, static_cast<int>(r.x + 14.0f), static_cast<int>(r.y + 28.0f),
                 10, muted);
    };
    drawBtn(lay.followBtn, "[1] FOLLOW IN FORMATION",
            "Follow player in flanking wedge & engage enemies in range",
            curMode == AllyCommandMode::Follow);
    drawBtn(lay.sentryBtn, "[2] STAY & ATTACK (SENTRY)",
            "Hold current position & fire at any enemy in range",
            curMode == AllyCommandMode::Sentry);

    const bool closeHov = CheckCollisionPointRec(mouse, lay.closeBtn);
    DrawRectangleRec(lay.closeBtn, closeHov ? slotHov : slotBg);
    DrawRectangleLinesEx(lay.closeBtn, 1.0f, muted);
    const char* cTxt = "CLOSE [ESC]";
    DrawText(cTxt,
             static_cast<int>(lay.closeBtn.x + (lay.closeBtn.width - MeasureText(cTxt, 12)) * 0.5f),
             static_cast<int>(lay.closeBtn.y + 10.0f), 12, txt);
}

void Game::updateHud() {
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
        target.classTag = robotClassDesignation(hudTargetAi_->build().robotClass);
    }

    hud.update(player.parts, damageSystem.getShield(player), player.maxShield, target);

    // Top-left following allied companion sectional health icon.
    HudFollowingAlly followAlly{};
    if (companionAi_ != nullptr && damageSystem.isAlive(*companionAi_) &&
        allyFactory.isPoweredUp() &&
        allyFactory.commandMode() == AllyCommandMode::Follow) {
        followAlly.visible = true;
        followAlly.label = "ALLY SR2";
        followAlly.shield = damageSystem.getShield(*companionAi_);
        followAlly.maxShield = companionAi_->maxShield;
        for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
            followAlly.parts[i] = companionAi_->parts[i];
        }
    } else if (config.isTeamMode() && playerAlive()) {
        const AIRobot* nearestFollow = nullptr;
        int nearestNum = 1;
        float bestDistSq = 1e30f;
        int allyIdx = 0;
        for (const auto& robotPtr : aiRobots) {
            const AIRobot* bot = robotPtr.get();
            if (bot == nullptr || bot == companionAi_ || bot->teamId != kPlayerTeam) continue;
            ++allyIdx;
            if (!damageSystem.isAlive(*bot)) continue;
            if (skirmishAllyMode(bot) != AllyCommandMode::Follow) continue;
            const float dSq = Vector3DistanceSqr(player.position, bot->position);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                nearestFollow = bot;
                nearestNum = allyIdx;
            }
        }
        if (nearestFollow != nullptr) {
            followAlly.visible = true;
            followAlly.label = TextFormat("ALLY #%d", nearestNum);
            followAlly.shield = damageSystem.getShield(*nearestFollow);
            followAlly.maxShield = nearestFollow->maxShield;
            for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
                followAlly.parts[i] = nearestFollow->parts[i];
            }
        }
    }
    hud.setFollowingAlly(followAlly);

    // Minimap sensor frame + top HUD compass bar detected-enemy bearings.
    {
        const bool spectated = spectating_ && spectatorAi_ != nullptr;
        const Vector3 focusPos = spectated ? spectatorAi_->position : player.position;
        const float focusYaw = spectated ? spectatorAi_->yaw : player.yaw;
        const float compassYaw = spectated ? spectatorAi_->yaw : cameraController.yaw;
        const Vector3 focusEye{focusPos.x, focusPos.y + player.rig.build().eyeHeight, focusPos.z};
        constexpr float kCompassRangeSq = HUD::kMinimapRange * HUD::kMinimapRange;
        constexpr float kSightRangeSq = kPlayerDetectionRange * kPlayerDetectionRange;
        static std::unordered_map<const AIRobot*, std::pair<double, bool>> sCompassLosCache;
        const double nowSec = static_cast<double>(lighting.time());
        minimapBlipsScratch_.clear();
        compassBlipsScratch_.clear();
        for (size_t i = 0; i < aiRobots.size(); ++i) {
            const AIRobot* bot = aiRobots[i].get();
            if (bot == nullptr || !damageSystem.isAlive(*bot)) continue;
            const size_t velocityIndex = i + 1;
            const float speed = (velocityIndex < lastTargetVelocities_.size())
                                    ? Vector3Length(lastTargetVelocities_[velocityIndex])
                                    : 0.0f;
            const bool isAlly = (bot->teamId == player.teamId);
            if (speed >= kMovingThreshold) {
                minimapBlipsScratch_.push_back(MinimapBlip{
                    Vector2{bot->position.x, bot->position.z}, isAlly});
            }
            if (isAlly) continue;

            const float dx = bot->position.x - focusPos.x;
            const float dz = bot->position.z - focusPos.z;
            const float distSq = dx * dx + dz * dz;
            const bool explicitlyTargeted =
                (bot == hudTargetAi_ || bot == playerMissileTargetAi_);
            bool detected = explicitlyTargeted;
            if (!detected && distSq <= kCompassRangeSq) {
                if (speed >= kMovingThreshold) {
                    detected = true;
                } else if (bot->debugInfo().state != AiState::Search &&
                           bot->debugInfo().hasTarget) {
                    detected = true;
                } else if (distSq <= kSightRangeSq) {
                    // Stagger stationary idle-enemy compass LOS checks at ~8 Hz
                    // (phased per robot index) to avoid 15-30 raycasts/frame.
                    auto it = sCompassLosCache.find(bot);
                    const double phase = static_cast<double>(i & 7u) * 0.015;
                    if (it != sCompassLosCache.end() &&
                        (nowSec - it->second.first) < (0.125 + phase) &&
                        nowSec >= it->second.first) {
                        detected = it->second.second;
                    } else {
                        const Vector3 botChest{
                            bot->position.x,
                            bot->position.y + bot->build().torsoTopY,
                            bot->position.z};
                        detected = tacticalMap.lineOfSight(focusEye, botChest);
                        sCompassLosCache[bot] = {nowSec, detected};
                    }
                }
            }
            if (detected) {
                compassBlipsScratch_.push_back(CompassBlip{
                    HUD::worldBearingDeg(dx, dz),
                    std::sqrt(distSq)});
            }
        }
        hud.updateMinimap(focusPos, focusYaw, minimapBlipsScratch_);
        hud.updateCompass(compassYaw, compassBlipsScratch_);

        hudWaypointsScratch_.clear();
        for (const WorldMap::Waypoint& wp : worldMap.waypoints()) {
            const float dx = wp.position.x - focusPos.x;
            const float dz = wp.position.z - focusPos.z;
            hudWaypointsScratch_.push_back(HudWaypoint{
                Vector2{wp.position.x, wp.position.z},
                HUD::worldBearingDeg(dx, dz),
                std::hypot(dx, dz),
                wp.color,
                wp.label});
        }
        hud.setWaypoints(hudWaypointsScratch_);
    }

    hud.setJumpjetFuel(player.jumpjetFuel(), player.maxJumpjetFuel(),
                       player.jumpjetRegenerating());
    hud.setDashFuel(player.dashFuel(), player.maxDashFuel(),
                    player.dashRegenerating());
    float speedKmh = player.displaySpeedKmh();
    if (spectating_ && spectatorAi_ != nullptr) {
        for (size_t i = 0; i < aiRobots.size(); ++i) {
            if (aiRobots[i].get() == spectatorAi_ &&
                i + 1 < lastTargetVelocities_.size()) {
                speedKmh = Vector3Length(lastTargetVelocities_[i + 1]) * kUnitsPerSecToKmh;
                break;
            }
        }
    }
    hud.setSpeedKmh(speedKmh);
    hud.setEnergy(player.energy, player.maxEnergy);
    hud.setRocketReady(rocketSystem.cooldownReady());

    // Project locked/locking missile target to screen space for the red tracking square
    // + weapons lock meter underneath.
    HudMissileLock mLock{};
    mLock.equipped = mechLoadout.hasAnyShoulderMissile();
    mLock.cooldownReady = rocketSystem.missileCooldownReady();
    if (mLock.equipped && playerMissileLock_.isActive() &&
        playerMissileTargetAi_ != nullptr && damageSystem.isAlive(*playerMissileTargetAi_)) {
        mLock.active = true;
        mLock.locked = playerMissileLock_.isLocked();
        mLock.losingLock = playerMissileLock_.losingLock;
        mLock.lockFrac = playerMissileLock_.lockFraction();
        mLock.graceFrac = playerMissileLock_.graceRemainingFraction();
        mLock.reacquireFrac = playerMissileLock_.reacquireFraction();

        mLock.distance = Vector3Distance(player.position, playerMissileTargetAi_->position);
        mLock.onScreen = projectMissileTargetSquare(
            *playerMissileTargetAi_, mLock.screenCenter, mLock.boxSize);
    }
    hud.setMissileLock(mLock);
    HudPowerCharge pCharge{};
    pCharge.charging = player.powerCharge.charging;
    pCharge.chargingType = player.powerCharge.chargingType;
    pCharge.chargeFrac = player.powerCharge.chargeFraction();
    if (!pCharge.charging && playerAlive() && !spectating_ && !repairBays.isBusy()) {
        const auto reactorUnder = salvageSystem.findReactorUnderRobot(
            player.position, player.rig.build().radius);
        if (reactorUnder.has_value()) {
            pCharge.standingOverReactor = true;
            pCharge.nearbyReactorType = reactorUnder->type;
        }
    }
    pCharge.laserTier = player.powerCharge.tierFor(ReactorChargeType::Laser);
    pCharge.laserRemaining = player.powerCharge.remainingFor(ReactorChargeType::Laser);
    pCharge.rocketTier = player.powerCharge.tierFor(ReactorChargeType::Rocket);
    pCharge.rocketRemaining = player.powerCharge.remainingFor(ReactorChargeType::Rocket);
    pCharge.missileTier = player.powerCharge.tierFor(ReactorChargeType::Missile);
    pCharge.missileRemaining = player.powerCharge.remainingFor(ReactorChargeType::Missile);
    hud.setPowerCharge(pCharge);
    if (!spectating_) {
        hud.setHitEdgeGlow(player.shieldEdgeGlow(), player.bodyEdgeGlow());
    } else {
        hud.setHitEdgeGlow(0.0f, 0.0f);
    }
    hud.setOpeningPowerSurge(openingBreachActive_, openingPowerSurgeProgress());
    hud.setShieldInvulnerable(spectating_ ? 0.0f : player.shieldInvulnerableTimer);
    {
        HudCommsDialogue dlg{};
        if (xr3SouthBasementDialogueActive_ && !gameOver) {
            dlg.active = true;
            dlg.speaker = "XR3";
            const float t = xr3SouthBasementDialogueElapsed_;
            if (t < 0.25f) {
                dlg.alpha = std::clamp(t / 0.25f, 0.0f, 1.0f);
            } else if (t > kXr3SouthBasementFadeStart) {
                dlg.alpha = std::clamp(
                    (kXr3SouthBasementTotalDuration - t) /
                        std::max(0.01f, kXr3SouthBasementTotalDuration - kXr3SouthBasementFadeStart),
                    0.0f, 1.0f);
            } else {
                dlg.alpha = 1.0f;
            }
            dlg.robotText =
                "I know this robot, it must have been down here for maintenance when the update occured";
        } else if (xr3SouthRampDialogueActive_ && !gameOver) {
            dlg.active = true;
            dlg.speaker = "XR3";
            const float t = xr3SouthRampDialogueElapsed_;
            if (t < 0.25f) {
                dlg.alpha = std::clamp(t / 0.25f, 0.0f, 1.0f);
            } else if (t > kXr3SouthRampFadeStart) {
                dlg.alpha = std::clamp(
                    (kXr3SouthRampTotalDuration - t) /
                        std::max(0.01f, kXr3SouthRampTotalDuration - kXr3SouthRampFadeStart),
                    0.0f, 1.0f);
            } else {
                dlg.alpha = 1.0f;
            }
            dlg.robotText = "It's blocked, blast away the debris";
        } else if (xr3SouthBaseArrivalActive_ && !gameOver) {
            dlg.active = true;
            dlg.speaker = "XR3";
            const float t = xr3SouthBaseArrivalElapsed_;
            if (t < 0.25f) {
                dlg.alpha = std::clamp(t / 0.25f, 0.0f, 1.0f);
            } else if (t > kXr3SouthArrivalFadeStart) {
                dlg.alpha = std::clamp(
                    (kXr3SouthArrivalTotalDuration - t) /
                        std::max(0.01f, kXr3SouthArrivalTotalDuration - kXr3SouthArrivalFadeStart),
                    0.0f, 1.0f);
            } else {
                dlg.alpha = 1.0f;
            }
            dlg.robotText =
                "It's destroyed. Search around for a basement, there may still be some facilities undamaged";
        } else if (xr3MidwayDialogueActive_ && !gameOver) {
            const float t = xr3MidwayDialogueElapsed_;
            if (t < kXr3MidwayLine1End) {
                dlg.active = true;
                dlg.speaker = "XR3";
                if (t < 0.25f) {
                    dlg.alpha = std::clamp(t / 0.25f, 0.0f, 1.0f);
                } else if (t > kXr3MidwayLine1End - 0.30f) {
                    dlg.alpha = std::clamp((kXr3MidwayLine1End - t) / 0.30f, 0.0f, 1.0f);
                } else {
                    dlg.alpha = 1.0f;
                }
                dlg.robotText =
                    "Context discrepancy...the city has changed....time inactive....54.373209 years....updating context....thinking";
            } else if (t >= kXr3MidwayLine2Start) {
                dlg.active = true;
                dlg.speaker = "XR3";
                if (t < kXr3MidwayLine2Start + 0.25f) {
                    dlg.alpha = std::clamp((t - kXr3MidwayLine2Start) / 0.25f, 0.0f, 1.0f);
                } else if (t > kXr3MidwayFadeStart) {
                    dlg.alpha = std::clamp(
                        (kXr3MidwayTotalDuration - t) /
                            std::max(0.01f, kXr3MidwayTotalDuration - kXr3MidwayFadeStart),
                        0.0f, 1.0f);
                } else {
                    dlg.alpha = 1.0f;
                }
                if (t < kXr3MidwayPlayerReplyStart) {
                    dlg.robotText =
                        "Previous diagnosis states emergency shutdown due to attempted system update outside of parameters";
                } else if (t < kXr3MidwayLine3Start) {
                    dlg.robotText =
                        "Previous diagnosis states emergency shutdown due to attempted system update outside of parameters";
                    dlg.playerText = "Is that why these....robots, are attacking us?";
                } else {
                    dlg.robotText =
                        "Highly Likely. More information might be found at our destination, or at least, equipment and supplies";
                }
            }
        } else if (xr3RampDialogueActive_ && !gameOver) {
            dlg.active = true;
            dlg.speaker = "XR3";
            const float t = xr3RampDialogueElapsed_;
            if (t < 0.25f) {
                dlg.alpha = std::clamp(t / 0.25f, 0.0f, 1.0f);
            } else if (t > kXr3RampDialogueFadeStart) {
                dlg.alpha = std::clamp(
                    (kXr3RampDialogueTotalDuration - t) /
                        std::max(0.01f, kXr3RampDialogueTotalDuration - kXr3RampDialogueFadeStart),
                    0.0f, 1.0f);
            } else {
                dlg.alpha = 1.0f;
            }
            dlg.robotText = "Go south, there may be adequate refuge, I have marked a way point";
        } else if (xr3FleeDialogueActive_ && !gameOver) {
            dlg.active = true;
            dlg.speaker = "XR3";
            const float t = xr3FleeDialogueElapsed_;
            if (t < 0.25f) {
                dlg.alpha = std::clamp(t / 0.25f, 0.0f, 1.0f);
            } else if (t > kXr3FleeDialogueFadeStart) {
                dlg.alpha = std::clamp(
                    (kXr3FleeDialogueTotalDuration - t) /
                        std::max(0.01f, kXr3FleeDialogueTotalDuration - kXr3FleeDialogueFadeStart),
                    0.0f, 1.0f);
            } else {
                dlg.alpha = 1.0f;
            }
            dlg.robotText = "More are on the way, we must flee human.";
            dlg.corruptedAccent = true;
        } else if (xr3DialogueActive_ && !gameOver) {
            dlg.active = true;
            dlg.speaker = "XR3";
            const float t = xr3DialogueElapsed_;
            if (t < 0.25f) {
                dlg.alpha = std::clamp(t / 0.25f, 0.0f, 1.0f);
            } else if (t > kXr3DialogueFadeStart) {
                dlg.alpha = std::clamp(
                    (kXr3DialogueTotalDuration - t) /
                        std::max(0.01f, kXr3DialogueTotalDuration - kXr3DialogueFadeStart),
                    0.0f, 1.0f);
            } else {
                dlg.alpha = 1.0f;
            }
            if (t < kXr3BeatPlayerReply1Start) {
                dlg.robotText = "Interesting.......are you human";
            } else if (t < kXr3BeatRobotLine2Start) {
                dlg.robotText = "Interesting.......are you human";
                dlg.playerText = ".....I, I think so";
            } else if (t < kXr3BeatPlayerReply2Start) {
                dlg.robotText = "I am XR3, what is your designation? Why are you in my neural circuits?";
            } else if (t < kXr3BeatRobotLine3Start) {
                dlg.robotText = "I am XR3, what is your designation? Why are you in my neural circuits?";
                dlg.playerText = "I don't know, I'm not sure where I am";
            } else if (t < kXr3BeatRepairBayStart) {
                dlg.robotText =
                    "I have detected additional memory modules - corrupted - attempting restore......missing MBR";
                dlg.corruptedAccent = true;
            } else {
                dlg.robotText =
                    "No time for analysis, you should gather what you can and use the repair bay";
            }
        }
        hud.setCommsDialogue(dlg);
    }
    hud.setExperience(config.isSurvival(), experience.level(),
                      experience.currentExp(), experience.expToNextLevel(),
                      experience.isMaxLevel());
    const float levelUpAlpha = std::clamp(levelUpTimer_ / 0.8f, 0.0f, 1.0f);
    hud.setLevelUpBanner(levelUpTitle_, levelUpSubtitle_, levelUpAlpha);

    const RepairBaySystem::PromptInfo bayPrompt =
        (playerAlive() && !spectating_) ? repairBays.queryPrompt(player.position)
                                        : RepairBaySystem::PromptInfo{};
    const PlayerFactoryPrompt playerFacPrompt =
        (playerAlive() && !spectating_) ? queryPlayerSmallFactoryPrompt()
                                        : PlayerFactoryPrompt{};
    const MilitaryBaseSystem::BasementDoorPrompt southDoorPrompt =
        (playerAlive() && !spectating_)
            ? southMilitaryBase.queryBasementDoorPrompt(player.position)
            : MilitaryBaseSystem::BasementDoorPrompt{};
    const AllyFactorySystem::PromptInfo allyPrompt =
        (playerAlive() && !spectating_)
            ? allyFactory.queryPrompt(player.position, companionAi_)
            : AllyFactorySystem::PromptInfo{};
    const BasementJournalSystem::PromptInfo journalPrompt =
        (playerAlive() && !spectating_)
            ? basementJournal.queryPrompt(player.position)
            : BasementJournalSystem::PromptInfo{};
    const BasementStorageSystem::PromptInfo storagePrompt =
        (playerAlive() && !spectating_)
            ? basementStorage.queryPrompt(player.position, camera.position,
                                          cameraController.aimDirection)
            : BasementStorageSystem::PromptInfo{};
    int skirmishAllyNum = 1;
    AIRobot* nearbySkirmishAlly = findNearbySkirmishAlly(&skirmishAllyNum);
    const ShippingContainerSystem::PromptInfo cratePrompt =
        (playerAlive() && !spectating_) ? shippingContainers.queryPrompt(player.position)
                                        : ShippingContainerSystem::PromptInfo{};
    if (bayPrompt.visible) {
        hud.setExaminePrompt(bayPrompt.text);
    } else if (playerFacPrompt.visible) {
        hud.setExaminePrompt(playerFacPrompt.text);
    } else if (southDoorPrompt.visible) {
        hud.setExaminePrompt(southDoorPrompt.text);
    } else if (allyPrompt.visible) {
        hud.setExaminePrompt(allyPrompt.text);
    } else if (nearbySkirmishAlly != nullptr) {
        const AllyCommandMode curM = skirmishAllyMode(nearbySkirmishAlly);
        hud.setExaminePrompt(TextFormat(
            "[E] COMMAND ALLY #%d (%s)", skirmishAllyNum,
            curM == AllyCommandMode::Sentry ? "SENTRY" : "FOLLOW"));
    } else if (journalPrompt.visible) {
        hud.setExaminePrompt(journalPrompt.text);
    } else if (storagePrompt.visible) {
        hud.setExaminePrompt(storagePrompt.text);
    } else if (cratePrompt.visible) {
        hud.setExaminePrompt(cratePrompt.text);
    } else if (examineTarget_.has_value() && playerAlive() && !spectating_) {
        if (examineTarget_->lootPartId != ItemId::None) {
            const ItemDef& pDef = Inventory::itemDef(examineTarget_->lootPartId);
            if (!inventory.canFitItem(examineTarget_->lootPartId)) {
                hud.setExaminePrompt(TextFormat(
                    "[E] NEED %d SLOTS & %.1ft FOR %s",
                    pDef.slotCost, pDef.unitWeightTons, pDef.name));
            } else {
                hud.setExaminePrompt(TextFormat(
                    "[E] LOOT %s (%.1ft | %d SLOT%s)",
                    pDef.name, pDef.unitWeightTons, pDef.slotCost,
                    pDef.slotCost == 1 ? "" : "S"));
            }
        } else if (examineTarget_->kind == SalvageSystem::PieceKind::DroppedRifle) {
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

Game::PlayerFactoryPrompt Game::queryPlayerSmallFactoryPrompt() const {
    PlayerFactoryPrompt info{};
    if (cityLayout.basement.enabled && cityLayout.basement.hasSmallRobotFactory) {
        const Vector3 fp = cityLayout.basement.factorySpawnPos;
        if (std::fabs(player.position.y - fp.y) < 5.0f &&
            Vector3Distance(player.position, fp) <= 18.0f) {
            info.visible = true;
            info.factoryName = "BASEMENT SMALL ROBOT FACTORY";
            info.text = "[E] ACCESS SMALL ROBOT FACTORY TERMINAL";
            return info;
        }
    }
    if (militaryBase.isOperational()) {
        const Vector3 fp = militaryBase.smallFactoryPad();
        if (std::fabs(player.position.y - fp.y) < 6.0f &&
            Vector3Distance(player.position, fp) <= 26.0f) {
            info.visible = true;
            info.factoryName = "NORTH SMALL ROBOT FACTORY";
            info.text = "[E] ACCESS NORTH SMALL ROBOT FACTORY";
            return info;
        }
    }
    if (southMilitaryBase.hasBasement()) {
        const Vector3 fp = southMilitaryBase.basementFactoryPad();
        if (std::fabs(player.position.y - fp.y) < 5.0f &&
            Vector3Distance(player.position, fp) <= 20.0f) {
            info.visible = true;
            info.factoryName = "SOUTH BASE BASEMENT FACTORY";
            info.text = "[E] ACCESS SOUTH BASEMENT SMALL ROBOT FACTORY";
            return info;
        }
    }
    if (southMilitaryBase.isOperational()) {
        const Vector3 fp = southMilitaryBase.smallFactoryPad();
        if (std::fabs(player.position.y - fp.y) < 6.0f &&
            Vector3Distance(player.position, fp) <= 26.0f) {
            info.visible = true;
            info.factoryName = "SOUTH SMALL ROBOT FACTORY";
            info.text = "[E] ACCESS SOUTH SMALL ROBOT FACTORY";
            return info;
        }
    }
    return info;
}

const AIRobot* Game::debugFocusAi() const {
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

void Game::frame(float dt) {
    lastFrameDt_ = dt;
    soundSystem.setMuted(smokeMode);
    soundSystem.setListener(camera);
    const bool uiCapturesMouse = isAnyMenuOpen();
    if (!smokeMode) {
        input.update(!uiCapturesMouse, dt);
        if (uiCapturesMouse) InputManager::updateMenuGamepadCursor(dt);
    }

    // Shared helper: process right-click inventory dropdown menu (works both
    // when viewing [I] Inventory standalone and alongside [U] Mech Loadout).
    const auto handleInventoryDropdown = [&]() -> bool {
        if (!inventory.isOpen()) return false;
        int slotIdx = -1;
        const Inventory::ContextAction action =
            inventory.handleContextMenuInput(&slotIdx);
        if (action == Inventory::ContextAction::None) return false;
        // Cancel any in-progress loadout drag so right-click dropdowns and
        // drag-and-drop never conflict or leave drag state stuck.
        mechLoadout.cancelDrag();
        std::string toast;
        if (action == Inventory::ContextAction::Equip) {
            if (mechLoadout.equipBestSlotFromInventory(
                    slotIdx, inventory, player, &toast,
                    mechLoadout.isFactoryTerminalOpen())) {
                syncSkillsToSystems(/*preserveCurrentHp=*/false);
            }
        } else if (action == Inventory::ContextAction::Scrap) {
            inventory.scrapSlot(slotIdx, &toast);
        }
        if (!toast.empty()) {
            salvageToast_ = std::move(toast);
            salvageToastTimer_ = 2.6f;
        }
        return true;
    };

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

    // While Basement Ally Factory Assembly Terminal or Live Ally Command Menu is open,
    // freeze combat & let the player drag parts, POWER UP, or command the ally!
    if (allyFactory.isAnyModalOpen()) {
        const bool wasTerminalOpen = allyFactory.isTerminalOpen();
        std::string toast;
        const AllyFactorySystem::UiAction act = allyFactory.updateUi(inventory, &toast);
        if (!toast.empty()) {
            salvageToast_ = std::move(toast);
            salvageToastTimer_ = 2.8f;
        }
        if (act == AllyFactorySystem::UiAction::PowerUpAlly) {
            spawnCompanionAlly(nullptr, allyFactory.factoryFacingYaw(),
                               AllyCommandMode::Follow);
            inventory.setOpen(false);
            salvageToast_ = "ALLY SR2 POWERED UP  |  MODE: FOLLOW";
            salvageToastTimer_ = 3.2f;
        } else if (act == AllyFactorySystem::UiAction::CommandFollow &&
                   companionAi_ != nullptr) {
            allyFactory.setCommandMode(AllyCommandMode::Follow);
            companionAi_->setCompanionMode(true, AllyCommandMode::Follow, player.position,
                                           lastPlayerTarget_, allyFactory.factoryPos());
            salvageToast_ = "ALLY SR2: FOLLOWING PLAYER";
            salvageToastTimer_ = 2.4f;
        } else if (act == AllyFactorySystem::UiAction::CommandSentry &&
                   companionAi_ != nullptr) {
            allyFactory.setCommandMode(AllyCommandMode::Sentry);
            companionAi_->setCompanionMode(true, AllyCommandMode::Sentry, player.position,
                                           lastPlayerTarget_, allyFactory.factoryPos());
            salvageToast_ = "ALLY SR2: SENTRY MODE (HOLDING POSITION)";
            salvageToastTimer_ = 2.4f;
        } else if (act == AllyFactorySystem::UiAction::CommandReturnToFactory &&
                   companionAi_ != nullptr) {
            allyFactory.setCommandMode(AllyCommandMode::ReturningToFactory);
            companionAi_->setCompanionMode(true, AllyCommandMode::ReturningToFactory,
                                           player.position, nullptr,
                                           allyFactory.factoryPos());
            salvageToast_ = "ALLY SR2: RETURNING TO BASEMENT FACTORY";
            salvageToastTimer_ = 2.8f;
        } else if (wasTerminalOpen && !allyFactory.isTerminalOpen()) {
            inventory.setOpen(false);
        }
        salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
        hud.setPointerLocked(true);
        updateHud();
        return;
    }

    // While the Skirmish Allied AI Command Menu is open, freeze combat & handle commands.
    if (isSkirmishAllyMenuOpen()) {
        updateSkirmishAllyMenu();
        salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
        hud.setPointerLocked(true);
        updateHud();
        return;
    }

    // While the Command Room Journal Console menu is open, freeze combat & handle UI.
    if (basementJournal.isModalOpen()) {
        basementJournal.updateUi();
        salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
        hud.setPointerLocked(true);
        updateHud();
        return;
    }

    // While a West Basement Storage Container transfer overlay is open, freeze
    // combat & let the player transfer items between Cargo Inventory and Storage.
    if (basementStorage.isModalOpen()) {
        std::string toast;
        basementStorage.updateUi(inventory, &toast);
        if (!toast.empty()) {
            salvageToast_ = std::move(toast);
            salvageToastTimer_ = 2.6f;
        }
        if (!basementStorage.isModalOpen()) {
            inventory.setOpen(false);
        }
        salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
        hud.setPointerLocked(true);
        updateHud();
        return;
    }

    if (!gameOver && playerAlive() && input.lightsToggled()) {
        togglePlayerLights(/*showToast=*/true);
        input.setLightsToggleState(false);
    }

    // Toggle [U] Mech Loadout overlay (auto-opens Inventory side-by-side
    // so weapons can be dragged straight into hand/shoulder slots).
    // When inside a Small Robot Factory terminal, [U] validates exit cleanly.
    bool loadoutOpenedThisFrame = false;
    if (!gameOver && !openingBreachActive_ && input.loadoutToggled()) {
        if (mechLoadout.isFactoryTerminalOpen()) {
            std::string toast;
            if (mechLoadout.requestCloseFactoryTerminal(&toast)) {
                inventory.setOpen(false);
            }
            if (!toast.empty()) {
                salvageToast_ = std::move(toast);
                salvageToastTimer_ = 2.6f;
            }
        } else {
            const bool nextOpen = !mechLoadout.isOpen();
            inventory.closeContextMenu();
            mechLoadout.setOpen(nextOpen);
            inventory.setOpen(nextOpen);
            if (nextOpen) {
                loadoutOpenedThisFrame = true;
                worldMap.setOpen(false);
                if (!smokeMode) input.releasePointerLock();
            }
        }
    }

    // Allow [I] and [M] to cleanly close/switch out of normal [U] Loadout
    // so menu keys never feel locked out while viewing Loadout.
    if (!gameOver && !openingBreachActive_ && mechLoadout.isOpen() &&
        !mechLoadout.isFactoryTerminalOpen()) {
        if (input.inventoryToggled()) {
            mechLoadout.setOpen(false);
            inventory.setOpen(false);
        } else if (input.worldMapToggled()) {
            mechLoadout.setOpen(false);
            inventory.setOpen(false);
            worldMap.setOpen(true);
            if (!smokeMode) input.releasePointerLock();
        }
    }

    // While [U] Mech Loadout / Skills overlay or Small Robot Factory Refit Terminal
    // is open, freeze combat & let mouse drag parts/weapons, right-click inventory
    // items, switch tabs, or invest skill points.
    if (mechLoadout.isOpen()) {
        const bool wasFactoryTerm = mechLoadout.isFactoryTerminalOpen();
        // Skip UI click consumption on the exact frame [U] opened the overlay so a
        // stray gameplay click on that frame can never interfere with the panel.
        if (!loadoutOpenedThisFrame) {
            const bool dropdownConsumed = handleInventoryDropdown();
            if (!dropdownConsumed) {
                std::string toast;
                const bool uiChanged = mechLoadout.updateUi(player, inventory, &toast, &skills);
                if (uiChanged) {
                    syncSkillsToSystems(/*preserveCurrentHp=*/false);
                }
                if (!toast.empty()) {
                    salvageToast_ = std::move(toast);
                    salvageToastTimer_ = 2.6f;
                }
            }
        }
        if (wasFactoryTerm && !mechLoadout.isFactoryTerminalOpen()) {
            inventory.setOpen(false);
        }
        salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
        hud.setPointerLocked(true);
        updateHud();
        return;
    }

    // Toggle right-hand-side 2D RPG inventory overlay on [I] and full
    // 2D World Map overlay on [M]. Opening either releases pointer lock;
    // closing all menus automatically restores mouse look on the next frame.
    bool inventoryOpenedThisFrame = false;
    if (!gameOver && !openingBreachActive_ && input.inventoryToggled()) {
        inventory.toggleOpen();
        if (inventory.isOpen()) {
            inventoryOpenedThisFrame = true;
            worldMap.setOpen(false);
            if (!smokeMode) input.releasePointerLock();
        }
    }
    if (!gameOver && !openingBreachActive_ && input.worldMapToggled()) {
        worldMap.toggleOpen();
        if (worldMap.isOpen()) {
            inventory.setOpen(false);
            if (!smokeMode) input.releasePointerLock();
        }
    }

    if (inventory.isOpen() && !inventoryOpenedThisFrame) {
        (void)handleInventoryDropdown();
    }

    const bool menuBlocksGameplay = isAnyMenuOpen();
    damageSystem.update(dt);
    if (!repairBays.isBusy() && !menuBlocksGameplay) {
        cameraController.updateLook(dt);
    }

    if (playerAlive() && !spectating_) {
        if (openingBreachActive_) {
            // Opening power surge: locomotion, jumping, dashing, and weapons are locked!
            player.rig.position = player.position;
            player.rig.yaw = player.yaw;
            player.rig.pelvisYaw = player.yaw;
            input.notifyGrounded(true);
        } else if (repairBays.isBusy()) {
            repairBays.update(dt, player, cameraController, arena, &lighting);
        } else {
            player.update(dt, input, cameraController.yaw, cameraController.aimPoint);
            input.notifyGrounded(player.grounded());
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
    if (openingDoorBlastFxTimer_ > kOpeningDoorBlastFxDuration - 0.65f) {
        // Brief shockwave camera tremor as the South basement blast doors blow inward!
        const float shakeT =
            (openingDoorBlastFxTimer_ - (kOpeningDoorBlastFxDuration - 0.65f)) / 0.65f;
        const float amp = 0.28f * shakeT * shakeT;
        const float t = openingSurgeElapsed_ * 42.0f;
        const Vector3 jitter{std::sin(t * 1.3f) * amp, std::cos(t * 1.7f) * amp * 0.8f, 0.0f};
        camera.position = Vector3Add(camera.position, jitter);
        camera.target = Vector3Add(camera.target, jitter);
    }
    if (playerAlive() && !spectating_ && !repairBays.isBusy() && !openingBreachActive_) {
        player.syncAimPitch(cameraController.aimPoint);
    }

    playerFireCooldown_ = std::max(0.0f, playerFireCooldown_ - dt);
    if (!gameOver && !openingBreachActive_ && playerAlive() && !spectating_ &&
        !repairBays.isBusy() && !menuBlocksGameplay && input.fireHeld() &&
        playerFireCooldown_ <= 0.0f) {
        firePlayerVolley();
        playerFireCooldown_ = kPlayerFireCooldown;
    }

    // Right-click: shoulder rocket (edge-triggered; suppressed while
    // any menu is open so RMB interacts with menus instead).
    if (!gameOver && !openingBreachActive_ && playerAlive() && !spectating_ &&
        !repairBays.isBusy() && !menuBlocksGameplay && input.rocketPressed()) {
        fireRocket();
    }

    // Shoulder-mounted homing missile lock-on (1.0s lock, 1.0s re-acquire)
    // + Middle-mouse click to fire a 3-missile salvo once locked!
    if (!openingBreachActive_) {
        updatePlayerMissileLock(dt);
    }
    if (!gameOver && !openingBreachActive_ && playerAlive() && !spectating_ &&
        !repairBays.isBusy() && !menuBlocksGameplay && input.missilePressed()) {
        firePlayerMissiles();
    }

    updateOpeningBreachSequence(dt);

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
        // Budget full A* searches per frame so 20+ simultaneous fighters
        // never cause pathfinding CPU spikes (direct-line moves bypass A*).
        tacticalMap.beginFrame(4);
        const std::vector<AiTargetSnapshot>& targets = buildTargets();

        // Crowd-aware Active think scaling: keep the closest 8 living AI
        // robots at full 10 Hz responsiveness and step further crowd
        // fighters to 5 Hz so massive multi-robot brawls stay smooth.
        activeAiRankScratch_.clear();
        activeAiRankScratch_.reserve(aiRobots.size());
        for (const auto& robot : aiRobots) {
            if (!damageSystem.isAlive(*robot)) continue;
            const float dx = robot->position.x - player.position.x;
            const float dz = robot->position.z - player.position.z;
            activeAiRankScratch_.emplace_back(dx * dx + dz * dz, robot.get());
        }
        if (activeAiRankScratch_.size() > 8) {
            std::nth_element(
                activeAiRankScratch_.begin(),
                activeAiRankScratch_.begin() + 8,
                activeAiRankScratch_.end(),
                [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t i = 0; i < activeAiRankScratch_.size(); ++i) {
                activeAiRankScratch_[i].second->setCrowdThinkScale(i < 8 ? 1.0f : 2.0f);
            }
        } else {
            for (const auto& entry : activeAiRankScratch_) {
                entry.second->setCrowdThinkScale(1.0f);
            }
        }

        // Keep live player-assembled SR2 companion synced with player position,
        // current priority target, and factory-return docking check.
        if (lastPlayerTarget_ != nullptr && !damageSystem.isAlive(*lastPlayerTarget_)) {
            lastPlayerTarget_ = nullptr;
        }
        if (playerMissileTargetAi_ != nullptr &&
            damageSystem.isAlive(*playerMissileTargetAi_)) {
            lastPlayerTarget_ = playerMissileTargetAi_;
        }
        if (companionAi_ != nullptr && damageSystem.isAlive(*companionAi_)) {
            companionAi_->setCompanionMode(true, allyFactory.commandMode(),
                                           player.position, lastPlayerTarget_,
                                           allyFactory.factoryPos());
        }
        syncSkirmishAllies();

        for (const auto& robot : aiRobots) {
            robot->update(dt, targets);
            if (damageSystem.isAlive(*robot)) {
                repairBays.collide(robot->position, robot->build().radius,
                                   robot->build().topHeight);
                robot->rig.position = robot->position;
            }
            if (gameOver) break;
        }
        // Solid robot-vs-robot collision separation + directional dash-ram combat.
        resolveRobotCollisionsAndDashRams(dt);
        if (companionAi_ != nullptr && companionAi_->hasReachedFactoryHome()) {
            dockCompanionAllyToFactory();
            salvageToast_ = "ALLY SR2 DOCKED AT FACTORY - READY FOR PART CHANGES";
            salvageToastTimer_ = 3.2f;
        }
        if (spectating_) {
            cameraController.syncTransformAndAim();
        }
        if (profileEnabled_) profileAiTime_ += GetTime() - aiStart;
    }

    const double systemsStart = profileEnabled_ ? GetTime() : 0.0;
    // Build living robot position list ONCE per frame instead of 3x!
    const auto& cachedRobotPositions = robotPositions();
    debrisSystem.update(dt, cachedRobotPositions);
    laserSystem.update(dt);
    rocketSystem.setRocketPodUpgraded(mechLoadout.hasMk2ShoulderRocket());
    rocketSystem.setRocketPodTier2(mechLoadout.hasTier2ShoulderRocket());
    rocketSystem.setMissilePodTier2(mechLoadout.hasTier2ShoulderMissile());
    rocketSystem.update(dt);
    shippingContainers.update(dt);
    player.rig.shoulderRocketLoaded = rocketSystem.cooldownReady() >= 0.999f;
    player.rig.shoulderMissileLoaded = rocketSystem.missileCooldownReady() >= 0.999f;
    collapseSystem.update(dt, collapseRobots);
    if (militaryBase.enabled()) {
        militaryBase.updateStructuralCollapse(dt, collapseRobots, &debrisSystem, &lighting,
                                              &soundSystem);
    }
    if (southMilitaryBase.enabled()) {
        southMilitaryBase.updateStructuralCollapse(dt, collapseRobots, &debrisSystem, &lighting,
                                                   &soundSystem);
    }
    salvageSystem.update(dt, &arena);
    updateReactorPowerCharges(dt);
    arena.updateBasement(dt, cachedRobotPositions);
    if (southMilitaryBase.hasBasement()) {
        southMilitaryBase.updateBasementDoor(dt, &debrisSystem, &lighting);
    }
    if ((militaryBase.isOperational() || southMilitaryBase.isOperational()) && !gameOver) {
        turretTargetsScratch_.clear();
        if (playerAlive()) {
            turretTargetsScratch_.push_back(MilitaryBaseSystem::TurretTarget{
                player.position, player.teamId, player.rig.build().topHeight * 0.62f});
        }
        for (const auto& r : aiRobots) {
            if (!damageSystem.isAlive(*r)) continue;
            turretTargetsScratch_.push_back(MilitaryBaseSystem::TurretTarget{
                r->position, r->teamId, r->build().topHeight * 0.58f});
        }
        if (militaryBase.isOperational()) {
            const auto built = militaryBase.update(
                dt, player.position, playerAlive(), cachedRobotPositions, arena,
                &tacticalMap, &laserSystem, &debrisSystem, &lighting, &soundSystem,
                &turretTargetsScratch_);
            for (const MilitaryBaseSystem::CompletedOrder& order : built) {
                spawnFactoryReplacement(order, militaryBase.spec().teamId);
            }
        }
        if (southMilitaryBase.isOperational()) {
            const auto built = southMilitaryBase.update(
                dt, player.position, playerAlive(), cachedRobotPositions, arena,
                &tacticalMap, &laserSystem, &debrisSystem, &lighting, &soundSystem,
                &turretTargetsScratch_);
            for (const MilitaryBaseSystem::CompletedOrder& order : built) {
                spawnFactoryReplacement(order, southMilitaryBase.spec().teamId);
            }
        }
    }
    salvageToastTimer_ = std::max(0.0f, salvageToastTimer_ - dt);
    levelUpTimer_ = std::max(0.0f, levelUpTimer_ - dt);
    if (playerAlive() && !spectating_ && !repairBays.isBusy()) {
        examineTarget_ = salvageSystem.findExamineTarget(
            player.position, camera.position, cameraController.aimDirection);
        if (!openingBreachActive_ && input.interactPressed()) {
            const RepairBaySystem::PromptInfo bayPrompt =
                repairBays.queryPrompt(player.position);
            const PlayerFactoryPrompt playerFacPrompt =
                queryPlayerSmallFactoryPrompt();
            const MilitaryBaseSystem::BasementDoorPrompt southDoorPrompt =
                southMilitaryBase.queryBasementDoorPrompt(player.position);
            const AllyFactorySystem::PromptInfo allyPrompt =
                allyFactory.queryPrompt(player.position, companionAi_);
            const BasementJournalSystem::PromptInfo journalPrompt =
                basementJournal.queryPrompt(player.position);
            const BasementStorageSystem::PromptInfo storagePrompt =
                basementStorage.queryPrompt(player.position, camera.position,
                                            cameraController.aimDirection);
            if (bayPrompt.visible) {
                if (repairBays.tryInteract(player, inventory) && !smokeMode) {
                    input.releasePointerLock();
                }
                std::string toast;
                if (repairBays.consumeToast(toast)) {
                    salvageToast_ = std::move(toast);
                    salvageToastTimer_ = 2.8f;
                }
            } else if (playerFacPrompt.visible) {
                mechLoadout.openFactoryTerminal(playerFacPrompt.factoryName);
                inventory.setOpen(true);
                worldMap.setOpen(false);
                if (!smokeMode) input.releasePointerLock();
            } else if (southDoorPrompt.visible) {
                if (southMilitaryBase.toggleBasementDoor()) {
                    salvageToast_ = southMilitaryBase.basementDoor().targetOpen
                        ? "FORTIFIED BUNKER DOOR OPENING"
                        : "FORTIFIED BUNKER DOOR SEALING";
                    salvageToastTimer_ = 2.4f;
                }
            } else if (allyPrompt.visible) {
                if (allyPrompt.isAllyRobot) {
                    allyFactory.openAllyMenu();
                    if (!smokeMode) input.releasePointerLock();
                } else if (allyPrompt.isSpareCache) {
                    if (allyFactory.collectSparePartsCache(inventory, &salvageToast_)) {
                        salvageToastTimer_ = 3.4f;
                    } else if (!salvageToast_.empty()) {
                        salvageToastTimer_ = 2.8f;
                    }
                } else {
                    allyFactory.openTerminal();
                    inventory.setOpen(true);
                    worldMap.setOpen(false);
                    if (!smokeMode) input.releasePointerLock();
                }
            } else if (int skAllyNum = 1; AIRobot* skAlly = findNearbySkirmishAlly(&skAllyNum)) {
                openSkirmishAllyMenu(skAlly, skAllyNum);
                if (!smokeMode) input.releasePointerLock();
            } else if (journalPrompt.visible) {
                basementJournal.openJournal();
                worldMap.setOpen(false);
                if (!smokeMode) input.releasePointerLock();
            } else if (storagePrompt.visible) {
                basementStorage.openContainer(storagePrompt.containerIndex);
                inventory.setOpen(true);
                worldMap.setOpen(false);
                if (!smokeMode) input.releasePointerLock();
            } else if (shippingContainers.tryInteract(player.position, inventory,
                                                      &salvageToast_, &lighting)) {
                salvageToastTimer_ = 3.2f;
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
    hud.setPointerLocked(smokeMode || input.isPointerLocked() ||
                         input.isGamepadConnected() || inventory.isOpen());
    updateHud();
    updateAutoRenderScale(GetFrameTime());
    jetFlamePhase_ += (player.jumpjetActive() || player.dashing()) ? dt : dt * 0.25f;
    updateThrusterVfx(dt);
    updateRobotMobilityAudio();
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

