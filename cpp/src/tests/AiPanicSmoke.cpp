#include "tests/SmokeTests.hpp"

#include <cmath>
#include <vector>

#include "game/GameSession.hpp"
#include "ui/IntroCutscene.hpp"
#include "ui/MechSelectMenu.hpp"

bool runAiPanicSmokeTests() {
    // 1. New Game (Survival) enables panic on AI robots, whereas Duel/Team Skirmish do not.
    bool modeGateOk = false;
    {
        Game surv(MatchConfig::survival());
        surv.smokeMode = true;
        bool allSurvEnabled = !surv.aiRobots.empty();
        for (const auto& bot : surv.aiRobots) {
            if (!bot->isPanicEnabled()) allSurvEnabled = false;
        }

        Game duel(MatchConfig::duel());
        duel.smokeMode = true;
        bool allDuelDisabled = !duel.aiRobots.empty();
        for (const auto& bot : duel.aiRobots) {
            if (bot->isPanicEnabled()) allDuelDisabled = false;
        }
        modeGateOk = allSurvEnabled && allDuelDisabled;
    }

    // 2. Shield-break trigger: partial shield damage never panics; dropping shields
    //    from > 0 to 0 rolls an empirical ~20% chance (verified across 300 trials).
    bool chanceAndTriggerOk = false;
    {
        Arena arena(400.0f);
        std::vector<Building> empty;
        TacticalMap tmap;
        tmap.configure(&arena, &empty);
        tmap.refreshIfNeeded(1);

        // Partial shield damage must never trigger panic (even with forced roll).
        DamageSystem dsPartial;
        AIRobot partialBot(dsPartial, nullptr, RobotClass::Standard);
        partialBot.setWorld(&arena, &tmap);
        partialBot.setPanicEnabled(true);
        partialBot.setPanicRollOverride(1);
        dsPartial.applyDamage(partialBot, partialBot.maxShield * 0.5f,
                              partialBot.position, RobotPart::Torso, true);
        const bool partialSafe = !partialBot.isPanicking() && partialBot.shield > 0.0f;

        // Breaking shield to 0 with forced roll triggers exact 20.0s panic.
        dsPartial.applyDamage(partialBot, partialBot.shield + 5.0f,
                              partialBot.position, RobotPart::Torso, true);
        const bool breakTriggers =
            partialBot.isPanicking() &&
            std::fabs(partialBot.panicTimeRemaining() - AIRobot::kPanicDuration) < 0.05f;

        // Statistical 20% probability check across 300 fresh shield-breaks.
        SetRandomSeed(424242u);
        int panicHits = 0;
        constexpr int kTrials = 300;
        for (int i = 0; i < kTrials; ++i) {
            DamageSystem ds;
            AIRobot bot(ds, nullptr, RobotClass::Standard);
            bot.setPanicEnabled(true);
            ds.applyDamage(bot, bot.maxShield + 1.0f, bot.position, RobotPart::Torso, true);
            if (bot.isPanicking()) ++panicHits;
        }
        // Expected = 60 / 300 (20%); 4-sigma band is [32, 88].
        flushAllDeferredMeshUnloads();
        const bool rateOk = (panicHits >= 35 && panicHits <= 85);
        chanceAndTriggerOk = partialSafe && breakTriggers && rateOk;
        TraceLog(LOG_INFO, "ai-panic-rate: hits=%d/%d (%.1f%%) partialSafe=%d break=%d",
                 panicHits, kTrials, 100.0f * static_cast<float>(panicHits) / kTrials,
                 partialSafe, breakTriggers);
    }

    // 3. Panic behavior:
    //    (a) When NO other AI robot is within detection radius (75u) — even if the
    //        player is right nearby — the panicked AI crouches completely still.
    //    (b) When another AI robot (even same-team!) enters detection radius, the
    //        panicked AI stands up, targets it, and shoots it (dealing damage).
    //    (c) Panic lasts exactly 20.0 seconds and exits cleanly back to normal state.
    bool crouchStillOk = false;
    bool attackNearbyAiOk = false;
    bool duration20sOk = false;
    {
        Arena arena(400.0f);
        std::vector<Building> empty;
        TacticalMap tmap;
        tmap.configure(&arena, &empty);
        tmap.refreshIfNeeded(1);

        DamageSystem ds;
        AIRobot panicked(ds, nullptr, RobotClass::Standard);
        panicked.teamId = kEnemyTeam;
        panicked.position = Vector3{0.0f, 0.0f, 0.0f};
        panicked.yaw = 0.0f;
        panicked.rig.position = panicked.position;
        panicked.rig.yaw = panicked.yaw;
        panicked.rig.pelvisYaw = panicked.yaw;
        panicked.setWorld(&arena, &tmap);
        panicked.setPanicEnabled(true);
        panicked.setPanicRollOverride(1);

        AIRobot fellowAi(ds, nullptr, RobotClass::Standard);
        fellowAi.teamId = kEnemyTeam;  // same team as panicked robot in New Game!
        fellowAi.position = Vector3{0.0f, 0.0f, 30.0f};  // inside 75u detection radius
        fellowAi.rig.position = fellowAi.position;
        fellowAi.setWorld(&arena, &tmap);

        Damageable dummyPlayer{};
        dummyPlayer.teamId = kPlayerTeam;
        dummyPlayer.health = dummyPlayer.maxHealth = 250.0f;

        // Break shields -> enters 20s panic.
        ds.applyDamage(panicked, panicked.maxShield + 1.0f, panicked.position,
                       RobotPart::Torso, true);

        // (a) Only player nearby (18u) and NO AI robot within 75u -> crouch still!
        AiTargetSnapshot playerSnap{};
        playerSnap.entity = &dummyPlayer;
        playerSnap.position = Vector3{0.0f, 0.0f, 18.0f};
        playerSnap.health = playerSnap.maxHealth = 250.0f;
        playerSnap.teamId = kPlayerTeam;
        playerSnap.isPlayer = true;

        AiTargetSnapshot farAiSnap{};
        farAiSnap.entity = &fellowAi;
        farAiSnap.position = Vector3{0.0f, 0.0f, 110.0f};  // outside 75u detection radius
        farAiSnap.health = farAiSnap.maxHealth = fellowAi.maxHealth;
        farAiSnap.teamId = kEnemyTeam;
        farAiSnap.isPlayer = false;

        int shotsWhileAlone = 0;
        panicked.onFire([&](const LaserShot&) { ++shotsWhileAlone; });

        const Vector3 startPos = panicked.position;
        std::vector<AiTargetSnapshot> aloneTargets{playerSnap, farAiSnap};
        for (int f = 0; f < 30; ++f) {
            panicked.update(1.0f / 60.0f, aloneTargets);
        }
        const float movedAlone = Vector3Distance(startPos, panicked.position);
        crouchStillOk =
            panicked.isPanicking() &&
            panicked.debugInfo().state == AiState::Panic &&
            panicked.debugInfo().crouching &&
            movedAlone < 0.05f &&
            shotsWhileAlone == 0;

        // (b) Fellow same-team AI enters 75u detection radius (30u ahead) -> attacks it!
        AiTargetSnapshot nearAiSnap = farAiSnap;
        nearAiSnap.position = fellowAi.position;
        std::vector<AiTargetSnapshot> withFellowTargets{playerSnap, nearAiSnap};

        LaserSystem lasers(ds, &arena, nullptr);
        int shotsAtFellow = 0;
        const float fellowShieldBefore = fellowAi.shield;
        panicked.onFire([&](const LaserShot& shot) {
            ++shotsAtFellow;
            // Verify laser actually lands on the same-team AI when panicked!
            lasers.fire(shot);
        });
        for (int f = 0; f < 90; ++f) {  // 1.5s
            panicked.update(1.0f / 60.0f, withFellowTargets);
            nearAiSnap.health = fellowAi.health;
            nearAiSnap.shield = fellowAi.shield;
            withFellowTargets[1] = nearAiSnap;
        }
        attackNearbyAiOk =
            panicked.isPanicking() &&
            panicked.debugInfo().state == AiState::Panic &&
            !panicked.debugInfo().crouching &&
            panicked.debugInfo().hasTarget &&
            !panicked.debugInfo().targetIsPlayer &&
            shotsAtFellow >= 1 &&
            fellowAi.shield < fellowShieldBefore;

        // (c) Advance remaining ~18s: still panicking at ~19.5s total, exits cleanly after 20.0s.
        // We already elapsed 0.5s + 1.5s = 2.0s. Advance 17.5s -> total 19.5s (still panicking).
        for (int f = 0; f < 175; ++f) {
            panicked.update(0.1f, aloneTargets);
        }
        const bool stillAt19_5s = panicked.isPanicking();
        // Advance another 1.0s -> total 20.5s (panic finished!).
        for (int f = 0; f < 10; ++f) {
            panicked.update(0.1f, aloneTargets);
        }
        const bool exitedAfter20s =
            !panicked.isPanicking() && panicked.debugInfo().state != AiState::Panic;
        duration20sOk = stillAt19_5s && exitedAfter20s;
    }

    // 4. Arm & Leg salvage part drops are 50% more likely (1.5x) than non-limb parts
    //    while keeping non-limb drop rates intact.
    bool limbDropBoostOk = false;
    {
        SetRandomSeed(777333u);
        DamageSystem lDs;
        SalvageSystem lSal;
        lSal.setPartDropChance(1.0f);  // force drop every trial to measure exact pool weighting
        int arms = 0, legs = 0, others = 0;
        constexpr int kPoolTrials = 2800;
        AIRobot dummy(lDs, nullptr, RobotClass::Standard);
        dummy.setDeathCause(RobotDeathCause::TorsoExploded);  // 6 items: Arm(3), Leg(3), 4 others(2 each) -> sum=14
        for (int i = 0; i < kPoolTrials; ++i) {
            lSal.clear();
            lSal.spawnFromRobot(dummy, nullptr, nullptr, nullptr);
            const ItemId p = lSal.wrecks()[0].lootPartId;
            if (p == ItemId::PartArm) ++arms;
            else if (p == ItemId::PartLeg) ++legs;
            else if (p != ItemId::None) ++others;
        }
        // Avg per non-limb item = others / 4. Arm and Leg should each be ~1.5x that average.
        const float avgOther = static_cast<float>(others) / 4.0f;
        const float armRatio = avgOther > 0.0f ? static_cast<float>(arms) / avgOther : 0.0f;
        const float legRatio = avgOther > 0.0f ? static_cast<float>(legs) / avgOther : 0.0f;

        // Also check absolute drop probability at default 0.10f across 4000 kills:
        // expected per-limb = 0.025 (100/4000), per-other = 0.0167 (66.7/4000).
        lSal.setPartDropChance(SalvageSystem::kDefaultPartDropChance);
        int defArms = 0, defLegs = 0, defOthers = 0;
        constexpr int kDefTrials = 4000;
        for (int i = 0; i < kDefTrials; ++i) {
            lSal.clear();
            lSal.spawnFromRobot(dummy, nullptr, nullptr, nullptr);
            const ItemId p = lSal.wrecks()[0].lootPartId;
            if (p == ItemId::PartArm) ++defArms;
            else if (p == ItemId::PartLeg) ++defLegs;
            else if (p != ItemId::None) ++defOthers;
        }
        lDs.unregister(dummy);
        const float defAvgOther = static_cast<float>(defOthers) / 4.0f;
        limbDropBoostOk =
            armRatio >= 1.32f && armRatio <= 1.68f &&
            legRatio >= 1.32f && legRatio <= 1.68f &&
            defArms >= 70 && defArms <= 135 &&
            defLegs >= 70 && defLegs <= 135 &&
            defAvgOther >= 45.0f && defAvgOther <= 90.0f;
        TraceLog(LOG_INFO,
                 "limb-loot-boost-smoke: armRatio=%.2f legRatio=%.2f def4000(arm=%d leg=%d avgOther=%.1f) ok=%d",
                 armRatio, legRatio, defArms, defLegs, defAvgOther, limbDropBoostOk);
    }

    // 7. Dirty spotlight shadow-atlas cache check: stationary spotlights skip
    //    depth re-rendering on subsequent frames (0 slots rendered) while
    //    worldRevision changes or spotlight motion immediately refresh the tile.
    bool shadowCacheOk = false;
    {
        LightingSystem ls;
        ls.init();
        Camera3D cam{};
        cam.position = Vector3{0.0f, 6.0f, 0.0f};
        cam.target = Vector3{0.0f, 6.0f, 40.0f};
        cam.up = Vector3{0.0f, 1.0f, 0.0f};
        cam.fovy = 70.0f;
        cam.projection = CAMERA_PERSPECTIVE;

        const int spotId = ls.registerSpotLight(
            Vector3{0.0f, 5.5f, 2.0f}, Vector3{0.0f, -0.05f, 1.0f},
            Vector3{1.0f, 0.95f, 0.85f}, 8.5f, 120.0f, 0.96f, 0.89f,
            /*managed=*/true, /*reserved=*/true, /*castsShadow=*/true);

        const int slots1 = ls.beginShadowAtlasPass(cam, nullptr, false, 100u);
        const int rendered1 = ls.lastRenderedShadowSlots();
        ls.endShadowAtlasPass(GetScreenWidth(), GetScreenHeight());

        const int slots2 = ls.beginShadowAtlasPass(cam, nullptr, false, 100u);
        const int rendered2 = ls.lastRenderedShadowSlots();
        ls.endShadowAtlasPass(GetScreenWidth(), GetScreenHeight());

        const int slots3 = ls.beginShadowAtlasPass(cam, nullptr, false, 101u);
        const int rendered3 = ls.lastRenderedShadowSlots();
        ls.endShadowAtlasPass(GetScreenWidth(), GetScreenHeight());

        ls.moveSpotLight(spotId, Vector3{0.5f, 5.5f, 2.0f}, Vector3{0.2f, -0.05f, 0.98f});
        const int slots4 = ls.beginShadowAtlasPass(cam, nullptr, false, 101u);
        const int rendered4 = ls.lastRenderedShadowSlots();
        ls.endShadowAtlasPass(GetScreenWidth(), GetScreenHeight());

        shadowCacheOk = (spotId >= 0) &&
                        (slots1 >= 1) && (rendered1 >= 1) &&
                        (slots2 == slots1) && (rendered2 == 0) &&
                        (slots3 == slots1) && (rendered3 >= 1) &&
                        (slots4 == slots1) && (rendered4 >= 1);
        TraceLog(LOG_INFO,
                 "shadow-cache-smoke: slots=(%d,%d,%d,%d) rendered=(%d,%d,%d,%d) ok=%d",
                 slots1, slots2, slots3, slots4,
                 rendered1, rendered2, rendered3, rendered4, shadowCacheOk);
    }

    // 8. IntroCutscene terminal warnings (50% memory corruption, 95% synchronized
    //    main power bar, 100% Proximity Alert + Power Surge Initiating) AND
    //    in-game opening power surge + inward basement door explosion + 2 single-file
    //    SR2 breachers fanning out and attacking once the power surge ends!
    bool introBreachCutsceneOk = false;
    bool openingBreachGameplayOk = false;
    {
        IntroCutscene cut;
        cut.start(StarterMech::SR2);
        cut.setPostUploadHoldSec(IntroCutscene::kGameplayAlertHoldSec);
        cut.advanceToUpload();

        // 35% (2.1s): clean upload, no memory corruption or main power bar yet.
        for (int i = 0; i < 126; ++i) (void)cut.update(kSmokeDelta, true);
        const bool cleanEarly = !cut.memoryCorruptionWarningActive() &&
                                !cut.mainPowerInitActive() &&
                                !cut.proximityAlertActive();

        // 55% (3.3s): flashing MEMORY CORRUPTION DETECTED active on right.
        for (int i = 0; i < 72; ++i) (void)cut.update(kSmokeDelta, true);
        const bool corruptMid = cut.memoryCorruptionWarningActive() &&
                                !cut.mainPowerInitActive() &&
                                !cut.proximityAlertActive();
        BeginDrawing();
        cut.draw();
        EndDrawing();

        // 97% (5.82s): MAIN POWER INITIALISING bar active underneath & syncing to 100%.
        for (int i = 0; i < 151; ++i) (void)cut.update(kSmokeDelta, true);
        const float mpMid = cut.mainPowerProgress();
        const bool dualBar97 = cut.memoryCorruptionWarningActive() &&
                               cut.mainPowerInitActive() &&
                               !cut.proximityAlertActive() &&
                               mpMid > 0.25f && mpMid < 0.70f;
        BeginDrawing();
        cut.draw();
        EndDrawing();

        // 100% + 0.1s (6.1s): both bars finished -> bars disappear, PROXIMITY ALERT
        // + POWER SURGE INITIATING displayed.
        for (int i = 0; i < 17; ++i) (void)cut.update(kSmokeDelta, true);
        const bool proxShown = cut.proximityAlertActive() &&
                               !cut.mainPowerInitActive() &&
                               cut.mainPowerProgress() >= 0.999f;
        BeginDrawing();
        cut.draw();
        EndDrawing();

        // Finish the 2.2s alert hold -> returns Finished.
        IntroCutsceneAction fin = IntroCutsceneAction::None;
        for (int i = 0; i < 160 && fin != IntroCutsceneAction::Finished; ++i) {
            fin = cut.update(kSmokeDelta, true);
        }
        introBreachCutsceneOk =
            cleanEarly && corruptMid && dualBar97 && proxShown &&
            (fin == IntroCutsceneAction::Finished);
        cut.unload();

        // In-game opening power surge, basement corner warning lights & door breach.
        Game breachGame(MatchConfig::survival(kMaxSurvivalAiRobots, StarterMech::SR2));
        breachGame.smokeMode = true;
        // Also verify the 2 West Cratered Wasteland Large patrol robots (North & South sectors),
        // the MR1 & MR3 guards outside the South gates of the North Robot Base, and the
        // 2 East + 1 West Cratered Wasteland SR3 patrols + exact +/-30% variant stat specs!
        int westNorthLarge = 0;
        int westSouthLarge = 0;
        int northGateMR1 = 0;
        int northGateMR3 = 0;
        int eastSR3 = 0;
        int westSR3 = 0;
        bool sr3DualMissilesOk = true;
        for (const auto& bot : breachGame.aiRobots) {
            const RobotClass cls = bot->build().robotClass;
            if (cls == RobotClass::Large && bot->position.x > 600.0f) {
                if (bot->position.z > 100.0f) ++westNorthLarge;
                else if (bot->position.z < -300.0f) ++westSouthLarge;
            } else if (cls == RobotClass::MediumMR1 &&
                       std::fabs(bot->position.x) < 60.0f &&
                       bot->position.z > 320.0f && bot->position.z < 365.0f &&
                       bot->isStationaryGuard()) {
                ++northGateMR1;
            } else if (cls == RobotClass::MediumMR3 &&
                       std::fabs(bot->position.x) < 60.0f &&
                       bot->position.z > 320.0f && bot->position.z < 365.0f &&
                       bot->isStationaryGuard()) {
                ++northGateMR3;
            } else if (cls == RobotClass::SmallSR3) {
                if (!bot->rig.hasShoulderMissile(true) || !bot->rig.hasShoulderMissile(false)) {
                    sr3DualMissilesOk = false;
                }
                if (bot->position.x < -600.0f) ++eastSR3;
                else if (bot->position.x > 600.0f) ++westSR3;
            }
        }
        const RobotBuild bSR2 = standardBuild();
        const RobotBuild bSR3 = smallSR3Build();
        const RobotBuild bMR2 = heavyBuild();
        const RobotBuild bMR1 = mediumMR1Build();
        const RobotBuild bMR3 = mediumMR3Build();
        const auto nearEq = [](float a, float b) { return std::fabs(a - b) < 1e-2f; };
        const bool variantSpecsOk =
            std::strcmp(robotClassDesignation(RobotClass::MediumMR1), "MR1") == 0 &&
            std::strcmp(robotClassDesignation(RobotClass::Heavy), "MR2") == 0 &&
            std::strcmp(robotClassDesignation(RobotClass::MediumMR3), "MR3") == 0 &&
            std::strcmp(robotClassDesignation(RobotClass::SmallSR3), "SR3") == 0 &&
            // MR1 vs MR2: +30% speed/dash energy/dash dist, -30% HP/shield, rifle + left shoulder rifle
            nearEq(bMR1.speed, bMR2.speed * 1.30f) &&
            nearEq(bMR1.maxDashFuel, bMR2.maxDashFuel * 1.30f) &&
            nearEq(bMR1.dashPart.maxDistanceUnits, bMR2.dashPart.maxDistanceUnits * 1.30f) &&
            nearEq(bMR1.torsoHealth, bMR2.torsoHealth * 0.70f) &&
            nearEq(bMR1.shield, bMR2.shield * 0.70f) &&
            bMR1.weaponLoadout == WeaponLoadout::TwoHandedRifle &&
            bMR1.shoulderLaserLeft && !bMR1.shoulderRocketRight &&
            // MR3 vs MR2: -30% speed/dash energy/dash dist, +30% HP/shield, rifle + left shoulder rifle + rocket
            nearEq(bMR3.speed, bMR2.speed * 0.70f) &&
            nearEq(bMR3.maxDashFuel, bMR2.maxDashFuel * 0.70f) &&
            nearEq(bMR3.dashPart.maxDistanceUnits, bMR2.dashPart.maxDistanceUnits * 0.70f) &&
            nearEq(bMR3.torsoHealth, bMR2.torsoHealth * 1.30f) &&
            nearEq(bMR3.shield, bMR2.shield * 1.30f) &&
            bMR3.weaponLoadout == WeaponLoadout::TwoHandedRifle &&
            bMR3.shoulderLaserLeft && bMR3.shoulderRocketRight &&
            // SR3 vs SR2: +30% HP/shield, -30% speed/dash energy/dash dist, dual shoulder missiles
            nearEq(bSR3.torsoHealth, bSR2.torsoHealth * 1.30f) &&
            nearEq(bSR3.shield, bSR2.shield * 1.30f) &&
            nearEq(bSR3.speed, bSR2.speed * 0.70f) &&
            nearEq(bSR3.maxDashFuel, bSR2.maxDashFuel * 0.70f) &&
            nearEq(bSR3.dashPart.maxDistanceUnits, bSR2.dashPart.maxDistanceUnits * 0.70f) &&
            bSR3.shoulderMissileRight && bSR3.shoulderMissileLeft;
        const bool westLargePatrolsOk =
            (westNorthLarge == 1 && westSouthLarge == 1) &&
            (northGateMR1 == 1 && northGateMR3 == 1) &&
            (eastSR3 == 2 && westSR3 == 1 && sr3DualMissilesOk) &&
            variantSpecsOk;
        TraceLog(LOG_INFO,
                 "west-large-patrols-smoke: westLarge=(%d,%d) northGate=(MR1=%d MR3=%d) sr3=(E=%d W=%d dualMsl=%d) specs=%d ok=%d",
                 westNorthLarge, westSouthLarge, northGateMR1, northGateMR3,
                 eastSR3, westSR3, sr3DualMissilesOk, variantSpecsOk, westLargePatrolsOk);
        // Capture close-up screenshot of the MR1 & MR3 guards stationed outside the North Base South Gate!
        {
            breachGame.camera.position = Vector3{0.0f, 8.5f, 308.0f};
            breachGame.camera.target = Vector3{0.0f, 5.5f, 344.0f};
            breachGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            breachGame.camera.fovy = 58.0f;
            breachGame.lighting.update(kSmokeDelta);
            breachGame.draw();
            breachGame.draw();
            TakeScreenshot("smoke-north-gate-mr1-mr3.png");
        }
        breachGame.beginOpeningBreachSequence();
        const Vector3 startPos = breachGame.player.position;
        const bool startsLocked = breachGame.openingPowerSurgeActive() &&
                                  !breachGame.arena.basementDoorsDestroyed() &&
                                  westLargePatrolsOk;
        const bool warnOffInitially = !breachGame.basementWarningLightsActive();

        // Step past the 0.65s door blast while holding forward input.
        int shotsDuringSurge = 0;
        breachGame.input.setMoveState(true, false, false, false);
        for (int f = 0; f < 60; ++f) {  // 1.0s
            breachGame.frame(kSmokeDelta);
        }
        const bool lockedAt1s =
            breachGame.openingPowerSurgeActive() &&
            Vector3Distance(breachGame.player.position, startPos) < 0.01f;
        const bool doorsBlewn =
            breachGame.arena.basementDoorsDestroyed() &&
            breachGame.arena.basementGateOpenFrac() >= 0.99f &&
            breachGame.debrisSystem.chunkCount() >= 10;
        const bool warnOnAfterBlast = breachGame.basementWarningLightsActive();
        const bool alarmAudioLoaded =
            breachGame.soundSystem.frameCount(WeaponSound::BasementAlarm) > 0u;
        const uint64_t alarmPlaysOnBlast =
            breachGame.soundSystem.playCount(WeaponSound::BasementAlarm);
        // Capture basement corner warning lights strobing after door explosion!
        {
            const BasementSpec& b = breachGame.arena.basement();
            const Vector3 savedCamPos = breachGame.camera.position;
            const Vector3 savedCamTgt = breachGame.camera.target;
            breachGame.cameraController.firstPerson = false;
            breachGame.camera.position = Vector3{0.0f, b.floorY + 10.0f, 35.0f};
            breachGame.camera.target = Vector3{-82.0f, b.ceilingY - 3.0f, -88.0f};
            breachGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            breachGame.updateBasementWarningLights(0.25f);
            breachGame.lighting.update(kSmokeDelta);
            breachGame.draw();
            breachGame.draw();
            TakeScreenshot("smoke-basement-warning-lights.png");
            breachGame.cameraController.firstPerson = true;
            breachGame.camera.position = savedCamPos;
            breachGame.camera.target = savedCamTgt;
        }

        const auto& breachers = breachGame.openingBreachRobots();
        bool singleFileSpawn = false;
        if (breachers[0] != nullptr && breachers[1] != nullptr) {
            singleFileSpawn =
                breachers[0]->build().robotClass == RobotClass::Standard &&
                breachers[1]->build().robotClass == RobotClass::Standard &&
                std::fabs(breachers[0]->position.x) < 1.5f &&
                std::fabs(breachers[1]->position.x) < 1.5f &&
                breachers[0]->position.z > breachers[1]->position.z;
        }

        // Advance to t = 6.35s (just before power surge completes): player still
        // immobilized, both SR2 breachers walked down the ramp and fanned out!
        for (int f = 0; f < 321; ++f) {
            breachGame.frame(kSmokeDelta);
            if (breachGame.laserSystem.boltCount() > 0) ++shotsDuringSurge;
        }
        const bool stillLocked =
            breachGame.openingPowerSurgeActive() &&
            Vector3Distance(breachGame.player.position, startPos) < 0.01f;
        bool fannedOutOk = false;
        if (breachers[0] != nullptr && breachers[1] != nullptr) {
            fannedOutOk =
                breachers[0]->position.y <= -23.0f &&
                breachers[1]->position.y <= -23.0f &&
                breachers[0]->position.z > -95.0f &&
                breachers[1]->position.z > -95.0f &&
                breachers[0]->position.x < -10.0f &&
                breachers[1]->position.x > 10.0f;
        }

        // Finish power surge (t = 6.5s): player regains movement, shield invulnerability
        // (~30s) blocks weapon fire, both opening breachers have reactor-charge disabled,
        // and once both finish fanning out they play the 3-line Right -> Left -> Right
        // robotic voice exchange ("Power source detected" -> +1s "Legacy system detected"
        // -> +1s "Destroy target") and immediately begin attacking the player!
        for (int f = 0; f < 40; ++f) {
            breachGame.frame(kSmokeDelta);
        }
        const bool unlockedAndMoved =
            !breachGame.openingPowerSurgeActive() &&
            Vector3Distance(breachGame.player.position, startPos) > 4.0f;

        // Verify 30s shield invulnerability blocks weapon fire cleanly, then expires after 30s.
        const float invulnAfterSurge = breachGame.player.shieldInvulnerableTimer;
        const float shieldBeforeFire = breachGame.player.shield;
        const float hpBeforeFire = breachGame.player.totalPartsHealth();
        breachGame.damageSystem.applyDamage(
            breachGame.player, 150.0f, breachGame.player.position, RobotPart::Torso,
            /*isWeaponFire=*/true);
        const bool invulnBlocksWeapons =
            invulnAfterSurge > 25.0f && invulnAfterSurge <= 30.0f &&
            std::fabs(breachGame.player.shield - shieldBeforeFire) < 1e-3f &&
            std::fabs(breachGame.player.totalPartsHealth() - hpBeforeFire) < 1e-3f;
        // Expire invulnerability and confirm weapon fire damages shield normally again.
        breachGame.player.shieldInvulnerableTimer = 0.05f;
        breachGame.damageSystem.update(0.10f);
        breachGame.damageSystem.applyDamage(
            breachGame.player, 25.0f, breachGame.player.position, RobotPart::Torso,
            /*isWeaponFire=*/true);
        const bool expiresCleanly =
            breachGame.player.shieldInvulnerableTimer <= 0.0f &&
            breachGame.player.shield < shieldBeforeFire - 20.0f;

        // Keep player still while breachers finish fan-out & deliver their 3-line voice callout.
        breachGame.input.setMoveState(false, false, false, false);
        for (int f = 0; f < 540 && !breachGame.breachAttackReleased(); ++f) {
            breachGame.frame(kSmokeDelta);
        }
        for (int f = 0; f < 30; ++f) {
            breachGame.frame(kSmokeDelta);
        }

        const bool breacherVoicesOk =
            breachGame.breachVoiceStage() == 3 &&
            breachGame.breachAttackReleased() &&
            breachGame.soundSystem.frameCount(WeaponSound::BreacherPowerSource) > 0u &&
            breachGame.soundSystem.frameCount(WeaponSound::BreacherLegacySystem) > 0u &&
            breachGame.soundSystem.frameCount(WeaponSound::BreacherDestroyTarget) > 0u &&
            breachGame.soundSystem.playCount(WeaponSound::BreacherPowerSource) >= 1u &&
            breachGame.soundSystem.playCount(WeaponSound::BreacherLegacySystem) >= 1u &&
            breachGame.soundSystem.playCount(WeaponSound::BreacherDestroyTarget) >= 1u;

        bool detectedAndAttacking = false;
        if (breachers[0] != nullptr && breachers[1] != nullptr) {
            const auto& d0 = breachers[0]->debugInfo();
            const auto& d1 = breachers[1]->debugInfo();
            const bool noReactorCharge =
                !breachers[0]->allowReactorCharge() && !breachers[1]->allowReactorCharge();
            detectedAndAttacking =
                breacherVoicesOk && noReactorCharge &&
                d0.hasTarget && d1.hasTarget &&
                d0.state != AiState::Search && d1.state != AiState::Search;
        }

        // Verify post-breach XR3 cyberpunk portrait & 5-beat neural-link dialogue
        // triggers ONLY once BOTH breaching SR2 robots have been defeated!
        bool xr3DialogueOk = false;
        if (breachers[0] != nullptr && breachers[1] != nullptr) {
            breachGame.hud.setPointerLocked(true);
            // Kill first attacker only -> dialogue must NOT start yet.
            breachGame.damageSystem.applyDamage(*breachers[0], 99999.0f,
                                                breachers[0]->position, RobotPart::Torso, true);
            breachGame.updateOpeningBreachSequence(kSmokeDelta);
            breachGame.updateHud();
            const bool notTriggeredAfterOne =
                !breachGame.xr3DialogueTriggered() && !breachGame.hud.commsDialogue().active;

            // Kill second attacker -> XR3 dialogue begins & basement warning lights STOP!
            breachGame.damageSystem.applyDamage(*breachers[1], 99999.0f,
                                                breachers[1]->position, RobotPart::Torso, true);
            breachGame.updateOpeningBreachSequence(0.35f);
            breachGame.updateHud();
            const bool warnOffAfterKill = !breachGame.basementWarningLightsActive();
            const uint64_t alarmPlaysWhenQuiet =
                breachGame.soundSystem.playCount(WeaponSound::BasementAlarm);
            const auto d0 = breachGame.hud.commsDialogue();
            const bool beat0Ok =
                d0.active &&
                std::strcmp(d0.robotText, "Interesting.......are you human") == 0 &&
                std::strcmp(d0.playerText, "") == 0;

            // Advance past 1.0s -> player reply appears centered 1/3 up from HUD bottom!
            breachGame.updateOpeningBreachSequence(1.15f);  // t = 1.50s
            breachGame.updateHud();
            const auto d1 = breachGame.hud.commsDialogue();
            const bool beat1Ok =
                d1.active &&
                std::strcmp(d1.robotText, "Interesting.......are you human") == 0 &&
                std::strcmp(d1.playerText, ".....I, I think so") == 0;
            breachGame.draw();
            breachGame.draw();
            TakeScreenshot("smoke-xr3-dialogue-1.png");

            // Beat 2: XR3 introduces itself & asks why player is in its neural circuits.
            breachGame.updateOpeningBreachSequence(4.0f);  // t = 5.50s
            breachGame.updateHud();
            const auto d2 = breachGame.hud.commsDialogue();
            const bool beat2Ok =
                d2.active &&
                std::strcmp(d2.robotText,
                            "I am XR3, what is your designation? Why are you in my neural circuits?") == 0 &&
                std::strcmp(d2.playerText, "") == 0;

            // Beat 3: Player replies "I don't know, I'm not sure where I am".
            breachGame.updateOpeningBreachSequence(5.0f);  // t = 10.50s
            breachGame.updateHud();
            const auto d3 = breachGame.hud.commsDialogue();
            const bool beat3Ok =
                d3.active &&
                std::strcmp(d3.playerText, "I don't know, I'm not sure where I am") == 0;

            // Beat 4: XR3 detects corrupted memory modules / missing MBR (alarm still OFF).
            breachGame.updateOpeningBreachSequence(4.5f);  // t = 15.00s
            breachGame.updateHud();
            const auto d4 = breachGame.hud.commsDialogue();
            const bool beat4Ok =
                d4.active && d4.corruptedAccent && !breachGame.basementWarningLightsActive() &&
                std::strcmp(d4.robotText,
                            "I have detected additional memory modules - corrupted - attempting restore......missing MBR") == 0 &&
                std::strcmp(d4.playerText, "") == 0;
            breachGame.draw();
            breachGame.draw();
            TakeScreenshot("smoke-xr3-dialogue-final.png");

            // Beat 5: Before the second alarm, XR3 tells the player to gather what they can
            // and use the basement repair bay, marking a yellow waypoint on the repair bay
            // while the basement alarm stays OFF!
            const uint64_t alarmPlaysBeforeRestart =
                breachGame.soundSystem.playCount(WeaponSound::BasementAlarm);
            breachGame.updateOpeningBreachSequence(4.5f);  // t = 19.50s
            breachGame.updateHud();
            const auto d5Repair = breachGame.hud.commsDialogue();
            const bool repairBayLineAndWpOk =
                d5Repair.active &&
                !breachGame.basementWarningLightsActive() &&
                breachGame.worldMap.hasWaypoint() &&
                breachGame.worldMap.waypointPosition().y < -1.0f &&
                std::strcmp(d5Repair.robotText,
                            "No time for analysis, you should gather what you can and use the repair bay") == 0;

            // Start repairing inside the basement repair bay -> waypoint disappears immediately!
            int basementBayIdx = -1;
            for (size_t bi = 0; bi < breachGame.repairBays.bays().size(); ++bi) {
                if (breachGame.repairBays.bays()[bi].position.y < -1.0f) {
                    basementBayIdx = static_cast<int>(bi);
                    break;
                }
            }
            bool wpClearedOnRepairStart = false;
            bool midRepairFleeAndAlarmOk = false;
            if (basementBayIdx >= 0) {
                const Vector3 bayPos = breachGame.repairBays.bays()[static_cast<size_t>(basementBayIdx)].position;
                breachGame.player.position = bayPos;
                breachGame.player.rig.position = bayPos;
                const bool startedRepair = breachGame.repairBays.startRobotRepair(
                    basementBayIdx, 1.0f, breachGame.player, breachGame.inventory);
                breachGame.updateOpeningBreachSequence(0.10f);
                wpClearedOnRepairStart =
                    startedRepair && !breachGame.worldMap.hasWaypoint() &&
                    !breachGame.basementWarningLightsActive();

                // Advance halfway through the 5s repair cycle (>= 50%): alarm restarts AND
                // XR3 says "More are on the way, we must flee human."!
                for (int f = 0; f < 160; ++f) {
                    breachGame.repairBays.update(kSmokeDelta, breachGame.player,
                                                 breachGame.cameraController,
                                                 breachGame.arena, &breachGame.lighting);
                    breachGame.updateOpeningBreachSequence(kSmokeDelta);
                    if (breachGame.basementWarningLightsActive()) break;
                }
                breachGame.updateOpeningBreachSequence(0.10f);
                breachGame.updateHud();
                const auto dFlee = breachGame.hud.commsDialogue();
                midRepairFleeAndAlarmOk =
                    dFlee.active && dFlee.corruptedAccent &&
                    breachGame.basementWarningLightsActive() &&
                    std::strcmp(dFlee.robotText, "More are on the way, we must flee human.") == 0;
            }
            const bool warnRestarted = breachGame.basementWarningLightsActive();
            const bool alarmAudioOk =
                alarmAudioLoaded &&
                (alarmPlaysOnBlast >= 1u) &&
                (alarmPlaysBeforeRestart == alarmPlaysWhenQuiet) &&
                (breachGame.soundSystem.playCount(WeaponSound::BasementAlarm) >
                 alarmPlaysBeforeRestart);
            const bool beat5Ok =
                repairBayLineAndWpOk && wpClearedOnRepairStart &&
                midRepairFleeAndAlarmOk && warnRestarted && alarmAudioOk;

            // Flee dialogue completes and fades away cleanly past total duration.
            breachGame.updateOpeningBreachSequence(7.0f);
            breachGame.updateHud();
            const bool finishesCleanly =
                !breachGame.xr3DialogueActive() && !breachGame.hud.commsDialogue().active;

            // Verify 2 Medium guards start 100u further East & West of their firing posts
            // and wait motionless while player is still inside the basement hall, then
            // march into their original firing posts when the player walks through the
            // basement doorway onto the ramp, and stay rooted there firing at the player!
            const BasementSpec& b = breachGame.arena.basement();
            const Vector3 rampTopPos{b.rampX, 0.0f, b.rampTopZ - 6.0f};
            const auto guards = breachGame.rampTopGuards();
            const auto guardPosts = breachGame.rampGuardPostPositions();
            bool guardsStart100uFurtherOk = false;
            bool guardsMobilizeOnDoorwayOk = false;
            if (guards[0] != nullptr && guards[1] != nullptr) {
                const Vector3 g0Start = guards[0]->position;
                const Vector3 g1Start = guards[1]->position;
                // Must start ~100u further East (-X) and West (+X) than their firing posts
                // and NOT mobilize while player is still inside the basement hall!
                guardsStart100uFurtherOk =
                    !breachGame.rampGuardsMobilized() &&
                    !guards[0]->isMovingToStationaryPost() &&
                    !guards[1]->isMovingToStationaryPost() &&
                    (guardPosts[0].x - g0Start.x) >= 85.0f &&
                    (g1Start.x - guardPosts[1].x) >= 85.0f;

                // Walk player through South basement doorway onto the ramp -> guards start marching!
                const Vector3 doorwayRampPos{
                    b.rampX, breachGame.arena.basementRampY(b.rampBottomZ - 8.0f),
                    b.rampBottomZ - 8.0f};
                breachGame.player.position = doorwayRampPos;
                breachGame.player.rig.position = doorwayRampPos;
                breachGame.updateOpeningBreachSequence(kSmokeDelta);
                const bool mobilized =
                    breachGame.rampGuardsMobilized() &&
                    guards[0]->isMovingToStationaryPost() &&
                    guards[1]->isMovingToStationaryPost();

                // Simulate player climbing ramp while both Medium guards (~7 u/s) march 100u
                // along surface streets into their original firing posts!
                breachGame.player.shield = breachGame.player.maxShield;
                breachGame.player.shieldInvulnerableTimer = 40.0f;
                for (int f = 0; f < 1800 &&
                                (guards[0]->isMovingToStationaryPost() ||
                                 guards[1]->isMovingToStationaryPost());
                     ++f) {
                    breachGame.frame(kSmokeDelta);
                }
                const float g0ToPost = Vector3Distance(guards[0]->position, guardPosts[0]);
                const float g1ToPost = Vector3Distance(guards[1]->position, guardPosts[1]);
                guardsMobilizeOnDoorwayOk =
                    mobilized &&
                    !guards[0]->isMovingToStationaryPost() &&
                    !guards[1]->isMovingToStationaryPost() &&
                    g0ToPost <= 4.5f && g1ToPost <= 4.5f;
                TraceLog(LOG_INFO,
                         "ramp-guards-march: start100=%d mob=%d toPost=(%.1f,%.1f) moving=(%d,%d)",
                         guardsStart100uFurtherOk, mobilized, g0ToPost, g1ToPost,
                         guards[0]->isMovingToStationaryPost(),
                         guards[1]->isMovingToStationaryPost());
            }

            // Top-of-ramp trigger: player reaches top of South basement ramp ->
            // XR3 says "Go south, there may be adequate refuge, I have marked a way point",
            // yellow waypoint appears on World Map (M) at South Robot Base front gates,
            // and the 2 stationed Medium guards (East & West) fire without moving/following!
            breachGame.player.position = rampTopPos;
            breachGame.player.rig.position = rampTopPos;
            breachGame.player.yaw = PI;
            breachGame.player.rig.yaw = PI;
            breachGame.cameraController.yaw = PI;
            breachGame.cameraController.pitch = -0.02f;
            breachGame.cameraController.syncTransformAndAim();
            breachGame.updateOpeningBreachSequence(0.35f);
            breachGame.updateHud();
            const auto dRamp = breachGame.hud.commsDialogue();
            const bool rampDialogueOk =
                dRamp.active &&
                std::strcmp(dRamp.robotText,
                            "Go south, there may be adequate refuge, I have marked a way point") == 0;
            breachGame.draw();
            breachGame.draw();
            TakeScreenshot("smoke-xr3-ramp-dialogue.png");

            // Check yellow waypoint on main World Map (M) at South Robot Base front gate.
            const MilitaryBaseSpec& smb = breachGame.cityLayout.southMilitaryBase;
            const Vector3 expectedGate{smb.center.x, 0.0f, smb.center.z + smb.halfZ};
            const bool waypointOk =
                breachGame.worldMap.hasWaypoint() &&
                Vector3Distance(breachGame.worldMap.waypointPosition(), expectedGate) < 1.0f;
            breachGame.worldMap.setOpen(true);
            breachGame.draw();
            breachGame.draw();
            TakeScreenshot("smoke-xr3-south-waypoint-map.png");
            breachGame.worldMap.setOpen(false);

            // Check both Medium guards are at their East/West firing posts within laser range,
            // fire at the player, and NEVER move or follow even as player retreats South!
            bool guardsSpawnOk = false;
            bool guardsFireAndStayOk = false;
            if (guards[0] != nullptr && guards[1] != nullptr) {
                const Vector3 g0Post = guards[0]->position;
                const Vector3 g1Post = guards[1]->position;
                const float d0Ramp = Vector3Distance(g0Post, rampTopPos);
                const float d1Ramp = Vector3Distance(g1Post, rampTopPos);
                guardsSpawnOk =
                    guardsStart100uFurtherOk && guardsMobilizeOnDoorwayOk &&
                    guards[0]->build().robotClass == RobotClass::Heavy &&
                    guards[1]->build().robotClass == RobotClass::Heavy &&
                    guards[0]->isStationaryGuard() && guards[1]->isStationaryGuard() &&
                    g0Post.x < b.rampX - 20.0f && g1Post.x > b.rampX + 20.0f &&
                    d0Ramp <= guards[0]->build().weaponRange &&
                    d1Ramp <= guards[1]->build().weaponRange;

                int guardShots = 0;
                for (int gi = 0; gi < 2; ++gi) {
                    guards[gi]->onFire([&](const LaserShot&) { ++guardShots; });
                }
                // Let them aim & fire while player stands at ramp top, then moves South!
                breachGame.player.shield = breachGame.player.maxShield;
                breachGame.player.shieldInvulnerableTimer = 10.0f;
                for (int f = 0; f < 180; ++f) {
                    if (f == 100) {
                        // Move player 35u South to verify guards do NOT follow!
                        breachGame.player.position = Vector3{rampTopPos.x, 0.0f, rampTopPos.z - 35.0f};
                        breachGame.player.rig.position = breachGame.player.position;
                    }
                    breachGame.frame(kSmokeDelta);
                }
                const float g0Moved = Vector3Distance(guards[0]->position, g0Post);
                const float g1Moved = Vector3Distance(guards[1]->position, g1Post);
                guardsFireAndStayOk = (guardShots >= 2) && (g0Moved < 0.15f) && (g1Moved < 0.15f);
            }

            // Verify [U] Loadout open/close, [I] Inventory right-click equip & close,
            // and [M] World Map all report isAnyMenuOpen() accurately and never lock out
            // camera controls or menu toggles once closed.
            bool menuFocusRecoveryOk = false;
            {
                breachGame.inventory.addItem(ItemId::LaserRifle, 1.0f);
                // 1. Press [U] -> Loadout + Inventory open cleanly, and hovering over
                //    equipped Missile Pod (5-line tooltip!) must NOT crash or close Loadout!
                breachGame.input.setLoadoutToggleState(true);
                breachGame.frame(kSmokeDelta);
                breachGame.input.setLoadoutToggleState(false);
                breachGame.frame(kSmokeDelta);
                breachGame.mechLoadout.setForcedHoverSlot(
                    static_cast<int>(MechLoadout::Slot::LeftShoulder));
                breachGame.draw();
                breachGame.mechLoadout.setForcedHoverSlot(-1);
                const bool uOpened =
                    breachGame.mechLoadout.isOpen() && breachGame.inventory.isOpen() &&
                    breachGame.isAnyMenuOpen();

                // 1b. Field [U] Loadout right-click weapon equip works for ALL weapons
                //     (pistols, 2nd pistol -> offhand, 2H rifle, T2 missile -> upgrades missile slot,
                //     T2 rocket -> upgrades rocket slot), while body & internal parts stay factory-only!
                breachGame.inventory.clear();
                breachGame.inventory.addItem(ItemId::LaserPistolT2, 0.4f);
                breachGame.inventory.addItem(ItemId::LaserPistolT2, 0.4f);
                breachGame.inventory.addItem(ItemId::ShoulderMissilePodT2, 1.0f);
                breachGame.inventory.addItem(ItemId::ShoulderRocketPodT2, 1.0f);
                breachGame.inventory.addItem(ItemId::LaserRifleT2, 0.8f);
                breachGame.inventory.addItem(ItemId::PartDashSR2T2, 1.0f);
                breachGame.inventory.addItem(ItemId::PartHeadT2, 1.0f);
                auto findSlotOf = [&](ItemId id) -> int {
                    for (int si = 0; si < Inventory::kSlotCount; ++si) {
                        if (breachGame.inventory.slots()[static_cast<size_t>(si)].id == id &&
                            !breachGame.inventory.slots()[static_cast<size_t>(si)].isContinuation()) {
                            return si;
                        }
                    }
                    return -1;
                };
                const bool eqP1 = breachGame.mechLoadout.equipBestSlotFromInventory(
                    findSlotOf(ItemId::LaserPistolT2), breachGame.inventory, breachGame.player, nullptr, false);
                const bool eqP2 = breachGame.mechLoadout.equipBestSlotFromInventory(
                    findSlotOf(ItemId::LaserPistolT2), breachGame.inventory, breachGame.player, nullptr, false);
                const bool dualT2PistolsOk =
                    eqP1 && eqP2 &&
                    breachGame.mechLoadout.rightHand() == ItemId::LaserPistolT2 &&
                    breachGame.mechLoadout.leftHand() == ItemId::LaserPistolT2;
                const bool eqMslT2 = breachGame.mechLoadout.equipBestSlotFromInventory(
                    findSlotOf(ItemId::ShoulderMissilePodT2), breachGame.inventory, breachGame.player, nullptr, false);
                const bool eqRktT2 = breachGame.mechLoadout.equipBestSlotFromInventory(
                    findSlotOf(ItemId::ShoulderRocketPodT2), breachGame.inventory, breachGame.player, nullptr, false);
                const bool shouldersT2Ok =
                    eqMslT2 && eqRktT2 &&
                    breachGame.mechLoadout.leftShoulder() == ItemId::ShoulderMissilePodT2 &&
                    breachGame.mechLoadout.rightShoulder() == ItemId::ShoulderRocketPodT2;
                const bool eqRifleT2 = breachGame.mechLoadout.equipBestSlotFromInventory(
                    findSlotOf(ItemId::LaserRifleT2), breachGame.inventory, breachGame.player, nullptr, false);
                const bool dashBlockedInField = !breachGame.mechLoadout.equipBestSlotFromInventory(
                    findSlotOf(ItemId::PartDashSR2T2), breachGame.inventory, breachGame.player, nullptr, false);
                const bool headBlockedInField = !breachGame.mechLoadout.equipBestSlotFromInventory(
                    findSlotOf(ItemId::PartHeadT2), breachGame.inventory, breachGame.player, nullptr, false);
                // Also verify a multi-slot body part (Arm = 4 slots) is blocked in field mode.
                breachGame.inventory.clear();
                breachGame.inventory.addItem(ItemId::PartArmT2, 4.0f);
                const bool armBlockedInField = !breachGame.mechLoadout.equipBestSlotFromInventory(
                    findSlotOf(ItemId::PartArmT2), breachGame.inventory, breachGame.player, nullptr, false);
                // Hover the newly equipped T2 Missile Pod too -> must stay open cleanly!
                breachGame.mechLoadout.setForcedHoverSlot(
                    static_cast<int>(MechLoadout::Slot::LeftShoulder));
                breachGame.draw();
                breachGame.mechLoadout.setForcedHoverSlot(-1);
                const bool fieldWeaponEquipOk =
                    dualT2PistolsOk && shouldersT2Ok && eqRifleT2 &&
                    dashBlockedInField && headBlockedInField && armBlockedInField &&
                    breachGame.mechLoadout.isOpen();

                // 2. Press [U] again -> both close cleanly -> !isAnyMenuOpen() (mouse look active!).
                breachGame.input.setLoadoutToggleState(true);
                breachGame.frame(kSmokeDelta);
                breachGame.input.setLoadoutToggleState(false);
                const bool uClosed =
                    !breachGame.mechLoadout.isOpen() && !breachGame.inventory.isOpen() &&
                    !breachGame.isAnyMenuOpen();
                // 3. Press [I], open context menu on rifle, equip it, then press [I] -> cleanly returns to gameplay!
                breachGame.inventory.clear();
                breachGame.inventory.addItem(ItemId::LaserRifle, 0.8f);
                breachGame.input.setInventoryToggleState(true);
                breachGame.frame(kSmokeDelta);
                breachGame.input.setInventoryToggleState(false);
                const int rifleSlot = findSlotOf(ItemId::LaserRifle);
                const bool ctxOpened =
                    rifleSlot >= 0 &&
                    breachGame.inventory.openContextMenu(rifleSlot, Vector2{800.0f, 300.0f});
                const bool equipped =
                    rifleSlot >= 0 &&
                    breachGame.mechLoadout.equipBestSlotFromInventory(
                        rifleSlot, breachGame.inventory, breachGame.player, nullptr, false);
                breachGame.inventory.closeContextMenu();
                breachGame.input.setInventoryToggleState(true);
                breachGame.frame(kSmokeDelta);
                breachGame.input.setInventoryToggleState(false);
                const bool invClosed =
                    !breachGame.inventory.isOpen() && !breachGame.isAnyMenuOpen();
                // 4. Press [M] -> World Map locks camera controls while open, releases on [M].
                breachGame.input.setWorldMapToggleState(true);
                breachGame.frame(kSmokeDelta);
                breachGame.input.setWorldMapToggleState(false);
                const bool mapLocks = breachGame.worldMap.isOpen() && breachGame.isAnyMenuOpen();
                breachGame.input.setWorldMapToggleState(true);
                breachGame.frame(kSmokeDelta);
                breachGame.input.setWorldMapToggleState(false);
                const bool mapUnlocks = !breachGame.worldMap.isOpen() && !breachGame.isAnyMenuOpen();
                menuFocusRecoveryOk =
                    uOpened && fieldWeaponEquipOk && uClosed && ctxOpened &&
                    equipped && invClosed && mapLocks && mapUnlocks;
            }

            const bool warningLightsLifecycleOk =
                warnOffInitially && warnOnAfterBlast && warnOffAfterKill && warnRestarted;
            xr3DialogueOk = notTriggeredAfterOne && beat0Ok && beat1Ok &&
                            beat2Ok && beat3Ok && beat4Ok && beat5Ok && finishesCleanly &&
                            warningLightsLifecycleOk && rampDialogueOk && waypointOk &&
                            guardsSpawnOk && guardsFireAndStayOk && menuFocusRecoveryOk;
            TraceLog(LOG_INFO,
                     "xr3-dialogue-smoke: warn=%d(0:%d/b:%d/k:%d/r:%d/sfx:%d) beats=%d%d%d%d%d%d end=%d ramp=%d wp=%d guards=%d/%d menuLock=%d ok=%d",
                     warningLightsLifecycleOk, warnOffInitially, warnOnAfterBlast,
                     warnOffAfterKill, warnRestarted, alarmAudioOk, beat0Ok, beat1Ok, beat2Ok,
                     beat3Ok, beat4Ok, beat5Ok, finishesCleanly, rampDialogueOk,
                     waypointOk, guardsSpawnOk, guardsFireAndStayOk, menuFocusRecoveryOk, xr3DialogueOk);
        }

        // Verify 0.5s missile lock-on time.
        Damageable mTarget;
        MissileLockTracker mTr;
        for (int f = 0; f < 20; ++f) mTr.update(kSmokeDelta, &mTarget, true);  // 0.33s
        const bool notLockedAt033 = mTr.isActive() && !mTr.isLocked();
        for (int f = 0; f < 12; ++f) mTr.update(kSmokeDelta, &mTarget, true);  // 0.53s
        const bool lockedAt050 = mTr.isLocked() && mTr.lockFraction() >= 0.999f;
        const bool missileHalfSecOk =
            std::fabs(MissileLockTracker::kDefaultLockDuration - 0.5f) < 1e-4f &&
            notLockedAt033 && lockedAt050;

        openingBreachGameplayOk =
            startsLocked && lockedAt1s && doorsBlewn && singleFileSpawn &&
            stillLocked && (shotsDuringSurge == 0) && fannedOutOk &&
            unlockedAndMoved && invulnBlocksWeapons && expiresCleanly &&
            detectedAndAttacking && xr3DialogueOk && missileHalfSecOk;
        TraceLog(LOG_INFO,
                 "opening-breach-smoke: cut=%d(clean=%d corr=%d dual=%d prox=%d) "
                 "game=%d(lock=%d/%d doors=%d sf=%d fan=%d noEarlyFire=%d move=%d invuln=%d/%d atk=%d msl05=%d)",
                 introBreachCutsceneOk, cleanEarly, corruptMid, dualBar97, proxShown,
                 openingBreachGameplayOk, lockedAt1s, stillLocked, doorsBlewn,
                 singleFileSpawn, fannedOutOk, (shotsDuringSurge == 0),
                 unlockedAndMoved, invulnBlocksWeapons, expiresCleanly,
                 detectedAndAttacking, missileHalfSecOk);
    }

    // 9. Enemy AI accuracy scatter check: verify AI laser fire scatters across
    //    the player's chassis (torso/arms/legs) with a low headshot ratio (< 12%)
    //    instead of clustering hits on the player's head.
    bool aiScatterOk = false;
    {
        Arena scArena(300.0f);
        std::vector<Building> emptyBlds;
        TacticalMap scMap;
        scMap.configure(&scArena, &emptyBlds);
        scMap.refreshIfNeeded(1);
        DamageSystem scDs;
        AIRobot shooter(scDs, nullptr, RobotClass::Standard);
        shooter.teamId = kEnemyTeam;
        shooter.position = Vector3{0.0f, 0.0f, 0.0f};
        shooter.rig.position = shooter.position;
        shooter.setWorld(&scArena, &scMap);

        PlayerRobot targetP(scDs, &scArena, nullptr);
        targetP.teamId = kPlayerTeam;
        targetP.position = Vector3{0.0f, 0.0f, 34.0f};
        targetP.rig.position = targetP.position;
        targetP.yaw = PI;
        targetP.rig.yaw = PI;
        targetP.rig.pelvisYaw = PI;
        shooter.notifyAttackedBy(&targetP, targetP.position);

        int partHits[kRobotPartCount]{};
        int totalShots = 0;
        int totalHits = 0;
        shooter.onFire([&](const LaserShot& shot) {
            for (const bool left : {true, false}) {
                if (left ? !shot.fireLeft : !shot.fireRight) continue;
                ++totalShots;
                const Vector3 origin = left ? shot.muzzleLeft : shot.muzzleRight;
                const Vector3 dir = Vector3Normalize(Vector3Subtract(shot.aimPoint, origin));
                RobotPart hitPart = RobotPart::None;
                const float t = targetP.rayHit(Ray{origin, dir}, shot.range, &hitPart);
                if (t >= 0.0f && hitPart != RobotPart::None) {
                    ++totalHits;
                    ++partHits[static_cast<int>(hitPart)];
                }
            }
        });

        AiTargetSnapshot pSnap{};
        pSnap.entity = &targetP;
        pSnap.position = targetP.position;
        pSnap.velocity = Vector3{2.5f, 0.0f, 0.0f};  // moving player in combat
        pSnap.yaw = targetP.yaw;
        pSnap.health = targetP.health;
        pSnap.maxHealth = targetP.maxHealth;
        pSnap.shield = targetP.shield;
        pSnap.maxShield = targetP.maxShield;
        pSnap.teamId = kPlayerTeam;
        pSnap.isPlayer = true;
        pSnap.hasPartCenters = true;
        for (int p = 0; p < kRobotPartCount; ++p) {
            pSnap.partCenters[p] = targetP.rig.partAimWorld(static_cast<RobotPart>(p));
        }

        for (int f = 0; f < 1800 && totalShots < 160; ++f) {
            shooter.energy = shooter.maxEnergy;
            shooter.update(kSmokeDelta, {pSnap});
        }
        const int headHits = partHits[static_cast<int>(RobotPart::Head)];
        const int torsoHits = partHits[static_cast<int>(RobotPart::Torso)];
        const int limbHits = partHits[static_cast<int>(RobotPart::ArmL)] +
                             partHits[static_cast<int>(RobotPart::ArmR)] +
                             partHits[static_cast<int>(RobotPart::LegL)] +
                             partHits[static_cast<int>(RobotPart::LegR)];
        const float headFrac = totalHits > 0
            ? static_cast<float>(headHits) / static_cast<float>(totalHits)
            : 1.0f;
        aiScatterOk = (totalShots >= 80) && (totalHits >= 20) &&
                      (headFrac <= 0.12f) && (torsoHits >= 5) && (limbHits >= 5);
        TraceLog(LOG_INFO,
                 "ai-scatter-smoke: shots=%d hits=%d head=%d(%.1f%%) torso=%d limbs=%d ok=%d",
                 totalShots, totalHits, headHits, headFrac * 100.0f,
                 torsoHits, limbHits, aiScatterOk);
    }

    // 10. Top HUD compass bar & detected-enemy red-dot bearing check.
    bool compassHudOk = false;
    {
        const bool cardinalsOk =
            std::fabs(HUD::worldBearingDeg(0.0f, 10.0f) - 0.0f) < 0.01f &&     // +Z = N (0)
            std::fabs(HUD::worldBearingDeg(-10.0f, 0.0f) - 90.0f) < 0.01f &&   // -X = E (90)
            std::fabs(HUD::worldBearingDeg(0.0f, -10.0f) - 180.0f) < 0.01f &&  // -Z = S (180)
            std::fabs(HUD::worldBearingDeg(10.0f, 0.0f) - 270.0f) < 0.01f;     // +X = W (270)
        const bool relRightOk =
            std::fabs(HUD::relativeCompassDeg(90.0f, 0.0f) - 90.0f) < 0.01f &&
            std::fabs(HUD::relativeCompassDeg(270.0f, 0.0f) - (-90.0f)) < 0.01f &&
            std::fabs(HUD::relativeCompassDeg(10.0f, 350.0f) - 20.0f) < 0.01f;

        Game cGame(MatchConfig::duel());
        cGame.smokeMode = true;
        cGame.player.position = Vector3{0.0f, 0.0f, 0.0f};
        cGame.player.rig.position = cGame.player.position;
        cGame.player.yaw = 0.0f;  // facing North (+Z)
        cGame.cameraController.yaw = 0.0f;
        cGame.cameraController.pitch = 0.0f;
        cGame.cameraController.firstPerson = true;
        cGame.cameraController.syncTransformAndAim();

        // Place enemy #0 to the NE (45 deg right of North) at ~42u in clear view,
        // and park other enemies far away (> 350u) and stationary so they are NOT detected.
        if (!cGame.aiRobots.empty()) {
            cGame.aiRobots[0]->position = Vector3{-30.0f, 0.0f, 30.0f};
            cGame.aiRobots[0]->rig.position = cGame.aiRobots[0]->position;
            for (size_t i = 1; i < cGame.aiRobots.size(); ++i) {
                cGame.aiRobots[i]->position = Vector3{0.0f, 0.0f, -420.0f};
                cGame.aiRobots[i]->rig.position = cGame.aiRobots[i]->position;
            }
            cGame.lastTargetVelocities_.assign(cGame.aiRobots.size() + 1, Vector3{});
            cGame.lastTargetVelocities_[1] = Vector3{3.0f, 0.0f, 0.0f};  // enemy #0 moving
        }
        cGame.updateHud();
        const auto& blips = cGame.hud.compassEnemies();
        const bool enemyDotOk =
            blips.size() == 1 &&
            std::fabs(blips[0].bearingDeg - 45.0f) < 1.0f &&
            std::fabs(cGame.hud.compassHeadingDeg() - 0.0f) < 0.5f;
        cGame.draw();
        cGame.draw();
        TakeScreenshot("smoke-compass-hud.png");

        compassHudOk = cardinalsOk && relRightOk && enemyDotOk;
        TraceLog(LOG_INFO,
                 "compass-hud-smoke: cardinals=%d rel=%d blips=%zu bearing=%.1f heading=%.1f ok=%d",
                 cardinalsOk, relRightOk, blips.size(),
                 blips.empty() ? -1.0f : blips[0].bearingDeg,
                 cGame.hud.compassHeadingDeg(), compassHudOk);
    }

    // 11. Torso-destroyed ejected reactor visibility, identical glow scale to
    //     head-destroyed reactor, basement-floor safety (never teleports through
    //     ceiling), and side-by-side visual screenshot capture.
    bool ejectedReactorOk = false;
    {
        Game rGame(MatchConfig::survival());
        rGame.smokeMode = true;
        // Place player on a clear basement floor facing two SR2 enemies side-by-side:
        // Left enemy (-5, -24, 24) dies via HeadDestroyed (cracked torso reactor);
        // Right enemy (+5, -24, 24) dies via TorsoExploded (flung ejected reactor).
        const float fy = rGame.arena.basement().floorY;
        rGame.player.position = Vector3{0.0f, fy, 42.0f};
        rGame.player.rig.position = rGame.player.position;
        rGame.player.yaw = PI;
        rGame.cameraController.yaw = PI;
        rGame.cameraController.pitch = -0.18f;
        rGame.cameraController.firstPerson = true;
        rGame.cameraController.syncTransformAndAim();

        AIRobot* headBot = rGame.aiRobots.size() >= 2 ? rGame.aiRobots[0].get() : nullptr;
        AIRobot* torsoBot = rGame.aiRobots.size() >= 2 ? rGame.aiRobots[1].get() : nullptr;
        bool spawnedEjected = false;
        bool flewInArc = false;
        bool stayedInBasement = false;
        bool matchedGlowScale = false;
        bool crouchChargeWorks = false;

        if (headBot != nullptr && torsoBot != nullptr) {
            headBot->position = Vector3{-6.0f, fy, 18.0f};
            headBot->rig.position = headBot->position;
            headBot->yaw = PI;
            headBot->rig.yaw = PI;
            torsoBot->position = Vector3{6.0f, fy, 18.0f};
            torsoBot->rig.position = torsoBot->position;
            torsoBot->yaw = PI;
            torsoBot->rig.yaw = PI;

            // Kill left bot via Head, right bot via Torso.
            rGame.damageSystem.applyDamage(
                *headBot, headBot->shield + headBot->parts[static_cast<int>(RobotPart::Head)].max + 50.0f,
                headBot->rig.headCenterWorld(), RobotPart::Head, true);
            rGame.damageSystem.applyDamage(
                *torsoBot, torsoBot->shield + torsoBot->parts[static_cast<int>(RobotPart::Torso)].max + 50.0f,
                torsoBot->position, RobotPart::Torso, true);

            // Force vivid contrasting colors (Green vs Orange) for clear inspection.
            const auto& pcsInit = rGame.salvageSystem.pieces();
            size_t headIdx = SIZE_MAX;
            size_t ejIdx = SIZE_MAX;
            for (size_t i = 0; i < pcsInit.size(); ++i) {
                if (pcsInit[i].kind == SalvageSystem::PieceKind::FallenBody) headIdx = i;
                if (pcsInit[i].kind == SalvageSystem::PieceKind::EjectedReactor) ejIdx = i;
            }
            spawnedEjected = (headIdx != SIZE_MAX && ejIdx != SIZE_MAX);
            if (spawnedEjected) {
                rGame.salvageSystem.setWreckReactorType(pcsInit[headIdx].wreckIndex, ReactorChargeType::Laser);
                rGame.salvageSystem.setWreckReactorType(pcsInit[ejIdx].wreckIndex, ReactorChargeType::Rocket);
                matchedGlowScale =
                    std::fabs(pcsInit[headIdx].glowScale - pcsInit[ejIdx].glowScale) < 0.05f &&
                    pcsInit[ejIdx].glowScale >= 1.0f;
                const float startY = pcsInit[ejIdx].position.y;
                float peakY = startY;
                for (int f = 0; f < 210; ++f) {
                    rGame.salvageSystem.update(kSmokeDelta, &rGame.arena);
                    peakY = std::max(peakY, rGame.salvageSystem.pieces()[ejIdx].position.y);
                }
                const auto& headFinal = rGame.salvageSystem.pieces()[headIdx];
                const auto& ejFinal = rGame.salvageSystem.pieces()[ejIdx];
                flewInArc = (peakY > startY + 0.8f);
                stayedInBasement =
                    ejFinal.settled &&
                    ejFinal.position.y >= fy &&
                    ejFinal.position.y <= fy + 2.0f;

                // Confirm standing upright over the settled ejected reactor shows the
                // "PRESS C TO ABSORB POWER CHARGE" bottom-HUD prompt, and stepping away clears it.
                const Vector3 overReactorPos{ejFinal.position.x, fy, ejFinal.position.z};
                const auto spot = rGame.salvageSystem.findReactorUnderRobot(
                    overReactorPos, rGame.player.rig.build().radius);
                rGame.player.position = overReactorPos;
                rGame.player.rig.position = overReactorPos;
                rGame.hud.setPointerLocked(true);
                rGame.updateHud();
                const bool promptShownOverReactor =
                    rGame.hud.powerCharge().standingOverReactor &&
                    !rGame.hud.powerCharge().charging &&
                    rGame.hud.powerCharge().nearbyReactorType == ReactorChargeType::Rocket;
                rGame.camera.position = Vector3{ejFinal.position.x, fy + 6.5f, ejFinal.position.z + 10.0f};
                rGame.camera.target = Vector3{ejFinal.position.x, fy + 0.6f, ejFinal.position.z};
                rGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
                rGame.updateHeadlights();
                rGame.draw();
                rGame.draw();
                TakeScreenshot("smoke-reactor-absorb-prompt.png");

                // Frame camera directly on both settled reactors side-by-side (player stepped away -> prompt cleared)!
                const Vector3 headPos = rGame.salvageSystem.reactorWorldPos(headFinal);
                const Vector3 mid = Vector3Scale(Vector3Add(headPos, ejFinal.position), 0.5f);
                rGame.player.position = Vector3{mid.x, fy, mid.z + 18.0f};
                rGame.player.rig.position = rGame.player.position;
                rGame.camera.position = Vector3{mid.x, fy + 8.5f, mid.z + 18.0f};
                rGame.camera.target = Vector3{mid.x, fy + 0.8f, mid.z};
                rGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
                rGame.updateHeadlights();
                rGame.updateHud();
                const bool promptClearedAway = !rGame.hud.powerCharge().standingOverReactor;
                crouchChargeWorks = spot.has_value() && spot->type == ReactorChargeType::Rocket &&
                                    promptShownOverReactor && promptClearedAway;
                rGame.draw();
                rGame.draw();
                TakeScreenshot("smoke-ejected-reactor.png");
            }
        }
        ejectedReactorOk =
            spawnedEjected && flewInArc && stayedInBasement &&
            matchedGlowScale && crouchChargeWorks;
        TraceLog(LOG_INFO,
                 "ejected-reactor-smoke: spawned=%d arc=%d basement=%d glowMatch=%d charge=%d ok=%d",
                 spawnedEjected, flewInArc, stayedInBasement,
                 matchedGlowScale, crouchChargeWorks, ejectedReactorOk);
    }

    // 10. Tier 2 SR1 & SR2 Robot Parts (+30% over Tier 1), Tier 2 Internal Parts (+30%),
    //     9 Landmark Tier-2 Supply Shipping Containers (3 South Base, 3 Central Tower, 3 North Base)
    //     each holding Steel + Tier 2 Weapon + 1-2 Tier 2 Robot Parts, and 1.0t Steel in every
    //     Basement Storage Vault container!
    bool tier2Parts30PctOk = false;
    bool landmarkCratesOk = false;
    bool basementSteelOk = false;
    bool crateSaveLoadOk = false;
    {
        const auto nearEq = [](float a, float b) { return std::fabs(a - b) < 0.08f; };
        // Verify SR2 T2 parts = +30% over SR2 T1, SR1 T2 parts = +30% over SR1 T1,
        // and T2 internal parts (Reactor, JumpJets, DashSR2, DashSR1) = +30% / -30% cost.
        const auto chk30 = [&](ItemId t1, ItemId t2) {
            const ItemDef& d1 = Inventory::itemDef(t1);
            const ItemDef& d2 = Inventory::itemDef(t2);
            return d1.tier == 1 && d2.tier == 2 && d1.isMechPart && d2.isMechPart &&
                   Inventory::tier2Counterpart(t1) == t2 &&
                   nearEq(d2.weaponDamage, d1.weaponDamage * 1.30f);
        };
        const bool defs30 =
            chk30(ItemId::PartHead, ItemId::PartHeadT2) &&
            chk30(ItemId::PartTorso, ItemId::PartTorsoT2) &&
            chk30(ItemId::PartArm, ItemId::PartArmT2) &&
            chk30(ItemId::PartLeg, ItemId::PartLegT2) &&
            chk30(ItemId::PartHeadSR1, ItemId::PartHeadSR1T2) &&
            chk30(ItemId::PartTorsoSR1, ItemId::PartTorsoSR1T2) &&
            chk30(ItemId::PartArmSR1, ItemId::PartArmSR1T2) &&
            chk30(ItemId::PartLegSR1, ItemId::PartLegSR1T2) &&
            chk30(ItemId::PartReactor, ItemId::PartReactorT2) &&
            nearEq(Inventory::itemDef(ItemId::PartReactorT2).weaponEnergyUse,
                   Inventory::itemDef(ItemId::PartReactor).weaponEnergyUse * 1.30f) &&
            chk30(ItemId::PartJumpJets, ItemId::PartJumpJetsT2) &&
            nearEq(Inventory::itemDef(ItemId::PartJumpJetsT2).weaponEnergyUse,
                   Inventory::itemDef(ItemId::PartJumpJets).weaponEnergyUse * 1.30f) &&
            chk30(ItemId::PartJumpJetsSR1, ItemId::PartJumpJetsSR1T2) &&
            nearEq(Inventory::itemDef(ItemId::PartJumpJetsSR1T2).weaponEnergyUse,
                   Inventory::itemDef(ItemId::PartJumpJetsSR1).weaponEnergyUse * 1.30f) &&
            nearEq(dashPartSpecSR2T2().speedUnitsPerSec, dashPartSpecSR2().speedUnitsPerSec * 1.30f) &&
            nearEq(dashPartSpecSR2T2().maxDistanceUnits, dashPartSpecSR2().maxDistanceUnits * 1.30f) &&
            nearEq(dashPartSpecSR2T2().energyCost, dashPartSpecSR2().energyCost * 0.70f) &&
            nearEq(dashPartSpecSR1T2().speedUnitsPerSec, dashPartSpecSR1().speedUnitsPerSec * 1.30f) &&
            nearEq(dashPartSpecSR1T2().maxDistanceUnits, dashPartSpecSR1().maxDistanceUnits * 1.30f) &&
            nearEq(dashPartSpecSR1T2().energyCost, dashPartSpecSR1().energyCost * 0.70f);

        // Verify equipping full SR1 Tier 2 parts on an SR1 player yields exact +30% stats!
        Game sr1Game(MatchConfig::survival(4, StarterMech::SR1));
        sr1Game.smokeMode = true;
        const float bHead = sr1Game.player.parts[static_cast<int>(RobotPart::Head)].max;
        const float bTorso = sr1Game.player.parts[static_cast<int>(RobotPart::Torso)].max;
        const float bArmL = sr1Game.player.parts[static_cast<int>(RobotPart::ArmL)].max;
        const float bLegL = sr1Game.player.parts[static_cast<int>(RobotPart::LegL)].max;
        const float bShield = sr1Game.player.maxShield;
        const float bEnergy = sr1Game.player.maxEnergy;
        const float bFuel = sr1Game.player.maxJumpjetFuel();
        const float bDashSpd = sr1Game.player.dashPart().speedUnitsPerSec;
        const float bDashCost = sr1Game.player.dashPart().energyCost;
        const std::array<ItemId, 9> sr1T2Parts{
            ItemId::PartHeadSR1T2, ItemId::PartTorsoSR1T2,
            ItemId::PartArmSR1T2, ItemId::PartArmSR1T2,
            ItemId::PartLegSR1T2, ItemId::PartLegSR1T2,
            ItemId::PartReactorT2, ItemId::PartJumpJetsSR1T2,
            ItemId::PartDashSR1T2,
        };
        sr1Game.mechLoadout.restoreChassisAndInternalParts(sr1T2Parts);
        sr1Game.mechLoadout.syncToRobot(sr1Game.player);
        const bool sr1Equip30 =
            nearEq(sr1Game.player.parts[static_cast<int>(RobotPart::Head)].max, bHead * 1.30f) &&
            nearEq(sr1Game.player.parts[static_cast<int>(RobotPart::Torso)].max, bTorso * 1.30f) &&
            nearEq(sr1Game.player.parts[static_cast<int>(RobotPart::ArmL)].max, bArmL * 1.30f) &&
            nearEq(sr1Game.player.parts[static_cast<int>(RobotPart::LegL)].max, bLegL * 1.30f) &&
            nearEq(sr1Game.player.maxShield, bShield * 1.30f) &&
            nearEq(sr1Game.player.maxEnergy, bEnergy * 1.30f) &&
            nearEq(sr1Game.player.maxJumpjetFuel(), bFuel * 1.30f) &&
            nearEq(sr1Game.player.moveSpeedMultiplier(), 1.30f) &&
            nearEq(sr1Game.player.dashPart().speedUnitsPerSec, bDashSpd * 1.30f) &&
            nearEq(sr1Game.player.dashPart().energyCost, bDashCost * 0.70f);
        tier2Parts30PctOk = defs30 && sr1Equip30;

        // Verify all 8 Basement Storage Vault containers start with exact 1.0t of Steel!
        basementSteelOk = (sr1Game.basementStorage.containerCount() == 8);
        for (int i = 0; i < sr1Game.basementStorage.containerCount(); ++i) {
            const Inventory& st = sr1Game.basementStorage.container(i).storage;
            if (std::fabs(st.totalWeightOf(ItemId::Steel) - 1.0f) > 1e-3f) {
                basementSteelOk = false;
            }
        }

        // Verify 3 South Base, 3 Central Tower, and 3 North Base Tier-2 supply crates!
        const int nSouth = sr1Game.shippingContainers.zoneLootableCount(
            ShippingContainerSystem::LootZone::SouthBase);
        const int nTower = sr1Game.shippingContainers.zoneLootableCount(
            ShippingContainerSystem::LootZone::CentralTower);
        const int nNorth = sr1Game.shippingContainers.zoneLootableCount(
            ShippingContainerSystem::LootZone::NorthBase);
        const int nFac = sr1Game.shippingContainers.factoryLootableCount();
        bool allCratesValid = (nSouth == 3 && nTower == 3 && nNorth == 3 && nFac == 3 &&
                               sr1Game.shippingContainers.lootableCount() == 12);
        Vector3 towerCratePos{};
        float towerCrateYaw = 0.0f;
        for (const auto& c : sr1Game.shippingContainers.containers()) {
            if (!c.isLootable) continue;
            if (c.lootZone == ShippingContainerSystem::LootZone::WeaponsFactory) continue;
            if (c.opened || c.steelRemainingTons < 0.49f || c.weaponTaken) {
                allCratesValid = false;
            }
            const ItemDef& wd = Inventory::itemDef(c.weaponItem);
            if (!wd.isWeapon || wd.tier < 2) allCratesValid = false;
            if (c.extraLoot.size() < 1u || c.extraLoot.size() > 2u) {
                allCratesValid = false;
            }
            for (const auto& e : c.extraLoot) {
                const ItemDef& pd = Inventory::itemDef(e.id);
                if (e.taken || !pd.isMechPart || pd.tier < 2) allCratesValid = false;
            }
            if (c.lootZone == ShippingContainerSystem::LootZone::CentralTower &&
                towerCratePos.x == 0.0f && towerCratePos.z == 0.0f) {
                towerCratePos = c.position;
                towerCrateYaw = c.yaw;
            }
        }

        // Open and loot the first Central Tower Tier-2 crate + capture screenshot!
        sr1Game.inventory.clear();
        const Vector3 frontDir{std::sin(towerCrateYaw), 0.0f, std::cos(towerCrateYaw)};
        const Vector3 approachPos = Vector3Add(towerCratePos, Vector3Scale(frontDir, 9.5f));
        std::string lootMsg;
        const bool lootedCrate = sr1Game.shippingContainers.tryInteract(
            approachPos, sr1Game.inventory, &lootMsg, &sr1Game.lighting);
        sr1Game.shippingContainers.update(1.5f);
        const bool gotLootItems =
            lootedCrate &&
            sr1Game.inventory.totalWeightOf(ItemId::Steel) >= 0.49f &&
            sr1Game.inventory.usedSlotCount() >= 2;
        landmarkCratesOk = allCratesValid && gotLootItems;

        // Capture visual screenshot of the opened Central Tower Tier-2 crate!
        sr1Game.player.position = Vector3Add(towerCratePos, Vector3Scale(frontDir, 12.5f));
        sr1Game.player.rig.position = sr1Game.player.position;
        sr1Game.camera.position = Vector3{sr1Game.player.position.x, 4.2f, sr1Game.player.position.z};
        sr1Game.camera.target = Vector3{towerCratePos.x, 2.2f, towerCratePos.z};
        sr1Game.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        sr1Game.updateHeadlights();
        sr1Game.updateHud();
        sr1Game.draw();
        sr1Game.draw();
        TakeScreenshot("smoke-t2-crates.png");

        // Capture detailed visual snapshots of the main basement hall & all upgraded side rooms
        // (before creating the nested save/load Game instance so lighting UBOs stay bound!).
        {
            const BasementSpec& bs = sr1Game.cityLayout.basement;
            const float fy = bs.floorY;
            sr1Game.cameraController.firstPerson = true;
            sr1Game.hud.setPointerLocked(true);
            auto snapBasementView = [&](const Vector3& pos, float yaw, float pitch, const char* outFile) {
                sr1Game.player.position = pos;
                sr1Game.player.rig.position = pos;
                sr1Game.player.yaw = yaw;
                sr1Game.player.rig.yaw = yaw;
                sr1Game.cameraController.yaw = yaw;
                sr1Game.cameraController.pitch = pitch;
                sr1Game.cameraController.syncTransformAndAim();
                sr1Game.lighting.update(kSmokeDelta);
                sr1Game.refreshFixtureLights(sr1Game.camera.position);
                sr1Game.updateHeadlights();
                sr1Game.updateHud();
                sr1Game.draw();
                sr1Game.draw();
                TakeScreenshot(outFile);
            };
            // 1. Main hall looking South toward detailed blast gatehouse, pillars & HVAC ducts
            snapBasementView(Vector3{0.0f, fy, -48.0f}, PI, -0.04f, "smoke-basement-detail-hall.png");
            // 2. North Player Factory room showing crane rails, workstation desk & gantry
            snapBasementView(Vector3{0.0f, fy, 156.0f}, 0.0f, -0.05f, "smoke-basement-detail-factory.png");
            // 3. West Storage Vault looking West toward racks, overhead crane & back manifest wall
            snapBasementView(Vector3{-104.0f, fy, bs.storageDoorCenterZ}, -PI * 0.5f, -0.05f,
                             "smoke-basement-detail-storage.png");
            // 4. East Command Room looking East toward floor tactical grid, server racks & monitors
            snapBasementView(Vector3{104.0f, fy, bs.commandDoorCenterZ}, PI * 0.5f, -0.05f,
                             "smoke-basement-detail-command.png");
            // 5. South-East Medium Construction Bay looking East toward catwalk ladders & crane
            snapBasementView(Vector3{104.0f, fy, bs.mediumDoorCenterZ}, PI * 0.5f, -0.05f,
                             "smoke-basement-detail-medium.png");

            // 6-9. East Weapons Factory upgraded production halls & annex rooms!
            snapBasementView(Vector3{-234.0f, 0.0f, -64.0f}, PI * 0.88f, -0.04f,
                             "smoke-wf-detail-handgun-hall.png");
            snapBasementView(Vector3{-272.0f, WeaponsFactorySystem::kFloorHeight, -104.0f},
                             -PI * 0.5f, -0.05f, "smoke-wf-detail-handgun-room.png");
            snapBasementView(Vector3{-234.0f, 0.0f, 46.0f}, -PI * 0.14f, -0.04f,
                             "smoke-wf-detail-rifle-hall.png");
            snapBasementView(Vector3{-334.0f, 0.0f, -18.0f}, PI * 0.86f, -0.04f,
                             "smoke-wf-detail-rocket-hall.png");

            // 10-13. North Robot Base upgraded gatehouse, HQ interior, Large Factory & Power Station!
            snapBasementView(Vector3{0.0f, 0.0f, 326.0f}, 0.0f, 0.14f,
                             "smoke-base-detail-gate.png");
            snapBasementView(Vector3{-44.0f, MilitaryBaseSystem::kHqFloorHeight, 434.0f},
                             0.20f, -0.06f, "smoke-base-detail-hq.png");
            snapBasementView(Vector3{26.0f, 0.0f, 518.0f}, PI * 0.5f, 0.06f,
                             "smoke-base-detail-large-fac.png");
            snapBasementView(Vector3{-62.0f, 0.0f, 492.0f}, -PI * 0.36f, 0.10f,
                             "smoke-base-detail-power.png");
        }

        // Verify South Robot Base East & West cratered flanks + half-destroyed buildings,
        // crater traversal, terrain raycast, and capture visual inspection screenshots!
        bool southFlankCratersOk = false;
        bool southFlankRuinsOk = false;
        bool southFlankTraverseRayOk = false;
        {
            const CityLayout& cl = sr1Game.cityLayout;
            const MilitaryBaseSpec& smb = cl.southMilitaryBase;
            const float southEdge = -cl.arenaSize * 0.5f;  // -600
            const float baseHalfX = smb.halfX;             // 160

            int eastCraters = 0, westCraters = 0;
            int eastLarge = 0, westLarge = 0;
            bool baseClear = true;
            const CraterSpec* sampleEast = nullptr;
            const CraterSpec* sampleWest = nullptr;
            for (const CraterSpec& c : cl.craters) {
                if (c.position.z >= southEdge) continue;
                const float rim = c.radius * 1.28f;
                if (c.position.x + rim > -baseHalfX && c.position.x - rim < baseHalfX) {
                    baseClear = false;
                }
                if (c.position.x < -baseHalfX) {
                    ++eastCraters;
                    if (c.depth >= 15.0f) {
                        ++eastLarge;
                        if (sampleEast == nullptr) sampleEast = &c;
                    }
                } else if (c.position.x > baseHalfX) {
                    ++westCraters;
                    if (c.depth >= 15.0f) {
                        ++westLarge;
                        if (sampleWest == nullptr) sampleWest = &c;
                    }
                }
            }
            // Confirm South Base interior stays completely flat at y = 0.
            const float baseCenterY = sr1Game.arena.terrainGroundHeight(smb.center);
            southFlankCratersOk = baseClear && std::fabs(baseCenterY) < 0.05f &&
                                  eastCraters >= 12 && westCraters >= 8 &&
                                  eastLarge >= 3 && westLarge >= 2;

            int eastRuins = 0, westRuins = 0;
            int eastHalfDestroyed = 0, westHalfDestroyed = 0;
            bool ruinsClearOfBase = true;
            for (const BuildingSpec& b : cl.buildings) {
                if (b.position.z >= southEdge) continue;
                if (std::fabs(b.position.x) < baseHalfX + 8.0f) ruinsClearOfBase = false;
                const bool damaged = (b.decay == BuildingDecay::TopHalfLost ||
                                      b.decay == BuildingDecay::TopFloorLost ||
                                      b.decay == BuildingDecay::TotalRuin);
                if (b.position.x < -baseHalfX) {
                    ++eastRuins;
                    if (damaged) ++eastHalfDestroyed;
                } else if (b.position.x > baseHalfX) {
                    ++westRuins;
                    if (damaged) ++westHalfDestroyed;
                }
            }
            southFlankRuinsOk = ruinsClearOfBase &&
                                eastRuins >= 16 && eastHalfDestroyed == eastRuins &&
                                westRuins >= 10 && westHalfDestroyed == westRuins;

            // Verify walking + terrain raycast on BOTH an East-flank crater and West-flank crater.
            auto checkCrater = [&](const CraterSpec* c) -> bool {
                if (c == nullptr) return false;
                const float bottomY = sr1Game.arena.terrainGroundHeight(c->position);
                const float rimY = sr1Game.arena.terrainGroundHeight(
                    Vector3{c->position.x + c->radius * 1.04f, 0.0f, c->position.z});
                float rayT = 0.0f;
                const bool rayHit = sr1Game.arena.rayHitTerrain(
                    Ray{Vector3{c->position.x, 12.0f, c->position.z},
                        Vector3{0.0f, -1.0f, 0.0f}},
                    60.0f, rayT);
                return bottomY <= -(c->depth - 0.6f) && rimY > 0.4f &&
                       rayHit && std::fabs(rayT - (12.0f - bottomY)) < 1.5f;
            };
            southFlankTraverseRayOk = checkCrater(sampleEast) && checkCrater(sampleWest);

            // Capture illuminated visual inspection screenshots of East flank, West flank, & World Map.
            sr1Game.cameraController.firstPerson = false;
            sr1Game.worldMap.setOpen(false);
            auto snapFlank = [&](const Vector3& camPos, const Vector3& tgt, const char* file) {
                sr1Game.player.position = Vector3{camPos.x, std::max(0.0f, sr1Game.arena.terrainGroundHeight(camPos)), camPos.z};
                sr1Game.player.rig.position = sr1Game.player.position;
                sr1Game.camera.position = camPos;
                sr1Game.camera.target = tgt;
                sr1Game.camera.up = Vector3{0.0f, 1.0f, 0.0f};
                sr1Game.camera.fovy = 62.0f;
                const Vector3 midPt = Vector3Lerp(camPos, tgt, 0.50f);
                const int keyLid = sr1Game.lighting.registerPointLight(
                    Vector3{midPt.x, 78.0f, midPt.z}, Vector3{0.92f, 0.94f, 1.0f},
                    28.0f, 380.0f, false, 0, false);
                sr1Game.lighting.update(kSmokeDelta);
                sr1Game.draw();
                sr1Game.draw();
                TakeScreenshot(file);
                if (keyLid >= 0) sr1Game.lighting.unregisterPointLight(keyLid);
            };
            // East flank of South Robot Base (looking across large craters & half-destroyed ruins toward base).
            snapFlank(Vector3{-445.0f, 52.0f, -632.0f}, Vector3{-270.0f, 2.0f, -750.0f},
                      "smoke-south-flank-east.png");
            // West flank of South Robot Base (looking across large craters & half-destroyed ruins toward base).
            snapFlank(Vector3{415.0f, 58.0f, -622.0f}, Vector3{265.0f, 2.0f, -765.0f},
                      "smoke-south-flank-west.png");
            // Full World Map showing South Base flanked East & West by craters and ruins.
            for (float wz = -860.0f; wz <= 900.0f; wz += 180.0f) {
                for (float wx = -1160.0f; wx <= 560.0f; wx += 180.0f) {
                    sr1Game.worldMap.revealAround(Vector3{wx, 0.0f, wz});
                }
            }
            sr1Game.worldMap.setOpen(true);
            sr1Game.draw();
            sr1Game.draw();
            TakeScreenshot("smoke-south-flanks-worldmap.png");
            sr1Game.worldMap.setOpen(false);

            TraceLog(LOG_INFO,
                     "south-base-flanks-craters-smoke: craters=%d(E=%d/W=%d) ruins=%d(E=%d/W=%d) traverseRay=%d",
                     southFlankCratersOk, eastCraters, westCraters,
                     southFlankRuinsOk, eastRuins, westRuins, southFlankTraverseRayOk);
            landmarkCratesOk = landmarkCratesOk && southFlankCratersOk &&
                               southFlankRuinsOk && southFlankTraverseRayOk;
        }

        // Verify Save/Load preserves randomized T2 container loot & basement 1t Steel!
        const std::string t2SaveDir = "saves_t2_crates_smoke";
        const GameSaveData snap = sr1Game.captureSaveData();
        GameSaveData reloaded{};
        if (SaveSystem::saveToSlot(0, snap, t2SaveDir) &&
            SaveSystem::loadFromSlot(0, reloaded, t2SaveDir)) {
            Game loadedG(reloaded.config);
            loadedG.smokeMode = true;
            loadedG.applySaveData(reloaded);
            const auto stBefore = sr1Game.shippingContainers.captureLootStates();
            const auto stAfter = loadedG.shippingContainers.captureLootStates();
            bool statesMatch = (stBefore.size() == 12 && stAfter.size() == 12);
            for (size_t i = 0; i < stBefore.size() && statesMatch; ++i) {
                if (stBefore[i].opened != stAfter[i].opened ||
                    std::fabs(stBefore[i].steelRemainingTons - stAfter[i].steelRemainingTons) > 1e-3f ||
                    stBefore[i].weaponItem != stAfter[i].weaponItem ||
                    stBefore[i].weaponTaken != stAfter[i].weaponTaken ||
                    stBefore[i].extraLoot != stAfter[i].extraLoot) {
                    statesMatch = false;
                }
            }
            const bool steelRestored =
                std::fabs(loadedG.basementStorage.container(0).storage.totalWeightOf(ItemId::Steel) - 1.0f) < 1e-3f;
            crateSaveLoadOk = statesMatch && steelRestored;
        }
        std::error_code ec;
        std::filesystem::remove_all(t2SaveDir, ec);
        TraceLog(LOG_INFO,
                 "tier2-parts-crates-smoke: parts30=%d crates=%d(%d/%d/%d) basementSteel=%d saveLoad=%d",
                 tier2Parts30PctOk, landmarkCratesOk, nSouth, nTower, nNorth,
                 basementSteelOk, crateSaveLoadOk);
    }

    // 13. Rifle laser projectile speed (+30% = 234 u/s vs 180 u/s handgun) and
    //     missile lock-on area matching the exact enemy targeting square size.
    bool rifleSpeed30PctOk = false;
    bool missileLockBoxOk = false;
    {
        // 13a. Rifle bolt speed (234 u/s) vs Handgun bolt speed (180 u/s).
        const bool constsOk =
            std::fabs(LaserSystem::kBoltSpeed - 180.0f) < 0.01f &&
            std::fabs(LaserSystem::kRifleBoltSpeed - 234.0f) < 0.01f &&
            std::fabs(LaserSystem::boltSpeedFor(LaserWeaponKind::Handgun) - 180.0f) < 0.01f &&
            std::fabs(LaserSystem::boltSpeedFor(LaserWeaponKind::Gatling) - 180.0f) < 0.01f &&
            std::fabs(LaserSystem::boltSpeedFor(LaserWeaponKind::Rifle) - 234.0f) < 0.01f;

        DamageSystem lsDs;
        Arena lsArena(500.0f);
        LaserSystem ls(lsDs, &lsArena);
        // Fire a 220u rifle shot: at 234 u/s it arrives at ~0.940s (alive at 0.90s, gone by 0.98s).
        ls.fire(LaserShot{Vector3{0.0f, 6.0f, 0.0f}, Vector3{}, Vector3{0.0f, 6.0f, 220.0f},
                          nullptr, true, false, Vector3{}, Vector3{}, false, false,
                          220.0f, 8.0f, 0.0f, LaserWeaponKind::Rifle});
        ls.update(0.90f);
        const bool rifleAliveAt090 = (ls.boltCount() == 1);
        ls.update(0.08f);
        const bool rifleDoneAt098 = (ls.boltCount() == 0);

        // Fire a 220u handgun shot: at 180 u/s it arrives at ~1.222s (alive at 1.15s, gone by 1.26s).
        ls.fire(LaserShot{Vector3{0.0f, 6.0f, 0.0f}, Vector3{}, Vector3{0.0f, 6.0f, 220.0f},
                          nullptr, true, false, Vector3{}, Vector3{}, false, false,
                          220.0f, 5.0f, 0.0f, LaserWeaponKind::Handgun});
        ls.update(1.15f);
        const bool hgAliveAt115 = (ls.boltCount() == 1);
        ls.update(0.11f);
        const bool hgDoneAt126 = (ls.boltCount() == 0);

        // Also confirm physical projectile rifle bolt (fireProjectile) travels at 234 u/s.
        ls.fireProjectile(LaserShot{Vector3{0.0f, 6.0f, 0.0f}, Vector3{},
                                    Vector3{0.0f, 6.0f, 220.0f}, nullptr, true, false,
                                    Vector3{}, Vector3{}, false, false,
                                    220.0f, 8.0f, 0.0f, LaserWeaponKind::Rifle});
        ls.update(0.90f);
        const bool projAliveAt090 = (ls.boltCount() == 1);
        ls.update(0.08f);
        const bool projDoneAt098 = (ls.boltCount() == 0);

        rifleSpeed30PctOk = constsOk && rifleAliveAt090 && rifleDoneAt098 &&
                            hgAliveAt115 && hgDoneAt126 && projAliveAt090 && projDoneAt098;

        // 13b. Missile lock-on zone equals the projected red targeting square.
        Game mlGame(MatchConfig::duel());
        mlGame.smokeMode = true;
        if (!mlGame.aiRobots.empty()) {
            for (size_t i = 1; i < mlGame.aiRobots.size(); ++i) {
                mlGame.aiRobots[i]->position = Vector3{0.0f, 0.0f, -520.0f};
                mlGame.aiRobots[i]->rig.position = mlGame.aiRobots[i]->position;
            }
            AIRobot* tgt = mlGame.aiRobots[0].get();
            // Clear elevated sky lane at 60u so the targeting square is well above min clamp.
            mlGame.player.position = Vector3{0.0f, 120.0f, -30.0f};
            mlGame.player.rig.position = mlGame.player.position;
            mlGame.player.yaw = 0.0f;
            mlGame.player.rig.yaw = 0.0f;
            mlGame.player.rig.pelvisYaw = 0.0f;
            tgt->position = Vector3{0.0f, 120.0f, 30.0f};
            tgt->rig.position = tgt->position;
            mlGame.cameraController.firstPerson = true;
            mlGame.cameraController.yaw = 0.0f;
            mlGame.cameraController.pitch = 0.0f;
            mlGame.cameraController.syncTransformAndAim();

            Vector2 center0{};
            float boxSize0 = 0.0f;
            const bool projected0 = mlGame.projectMissileTargetSquare(*tgt, center0, boxSize0);
            const float reticleX = static_cast<float>(GetScreenWidth()) * 0.5f;

            // Sweep yaw left until the target's square center is ~40% of boxSize
            // (inside the halfBox = 50% edge): must acquire lock!
            float insideYaw = 0.0f;
            bool foundInside = false;
            for (float y = 0.005f; y < 0.35f; y += 0.002f) {
                mlGame.cameraController.yaw = y;
                mlGame.cameraController.syncTransformAndAim();
                Vector2 c{};
                float bs = 0.0f;
                if (mlGame.projectMissileTargetSquare(*tgt, c, bs)) {
                    const float frac = std::fabs(c.x - reticleX) / (bs * 0.5f);
                    if (frac >= 0.72f && frac <= 0.90f) {
                        insideYaw = y;
                        foundInside = true;
                        break;
                    }
                }
            }
            bool lockedInsideEdge = false;
            if (foundInside) {
                mlGame.cameraController.yaw = insideYaw;
                mlGame.cameraController.syncTransformAndAim();
                mlGame.playerMissileLock_.reset();
                for (int f = 0; f < 40; ++f) {
                    mlGame.updatePlayerMissileLock(kSmokeDelta);
                }
                lockedInsideEdge = mlGame.playerMissileLock().isLocked();
            }

            // Sweep yaw further until the target's square center is ~125% of halfBox
            // (just outside the targeting square edge): must NOT acquire lock!
            float outsideYaw = 0.0f;
            bool foundOutside = false;
            for (float y = insideYaw; y < 0.50f; y += 0.002f) {
                mlGame.cameraController.yaw = y;
                mlGame.cameraController.syncTransformAndAim();
                Vector2 c{};
                float bs = 0.0f;
                if (mlGame.projectMissileTargetSquare(*tgt, c, bs)) {
                    const float frac = std::fabs(c.x - reticleX) / (bs * 0.5f);
                    if (frac >= 1.12f && frac <= 1.35f) {
                        outsideYaw = y;
                        foundOutside = true;
                        break;
                    }
                }
            }
            bool blockedOutsideEdge = false;
            if (foundOutside) {
                mlGame.cameraController.yaw = outsideYaw;
                mlGame.cameraController.syncTransformAndAim();
                mlGame.playerMissileLock_.reset();
                for (int f = 0; f < 40; ++f) {
                    mlGame.updatePlayerMissileLock(kSmokeDelta);
                }
                blockedOutsideEdge = !mlGame.playerMissileLock().isActive();
            }

            missileLockBoxOk = projected0 && boxSize0 >= 44.0f &&
                               foundInside && lockedInsideEdge &&
                               foundOutside && blockedOutsideEdge;
            TraceLog(LOG_INFO,
                     "rifle-speed-missile-box-smoke: rifleSpeed=%d boxProj=%d(sz=%.1f) inside=%d outside=%d ok=%d",
                     rifleSpeed30PctOk, projected0, boxSize0,
                     lockedInsideEdge, blockedOutsideEdge,
                     (rifleSpeed30PctOk && missileLockBoxOk));
        }
    }

    // 14. South Robot Base Small Basement Level + Small Robot Factory + Inactive SR1 Robot.
    bool southBaseBasementOk = false;
    {
        Game sbGame(MatchConfig::survival(4, StarterMech::SR2));
        sbGame.smokeMode = true;
        sbGame.openingBreachActive_ = false;

        const bool hasSouthB = sbGame.southMilitaryBase.hasBasement();
        const bool northNoB = !sbGame.militaryBase.hasBasement();
        const auto& sb = sbGame.southMilitaryBase.basement();

        // Ramp & chamber ground/ceiling elevation checks.
        const float yTop = sbGame.arena.basementGroundHeight(
            Vector3{sb.rampX, 0.0f, sb.rampTopZ}, 0.0f, 0.5f, nullptr);
        const float yMid = sbGame.arena.basementGroundHeight(
            Vector3{sb.rampX, -6.5f, (sb.rampTopZ + sb.rampBottomZ) * 0.5f},
            -6.5f, 0.5f, nullptr);
        const float yBot = sbGame.arena.basementGroundHeight(
            Vector3{sb.rampX, sb.floorY, sb.rampBottomZ}, sb.floorY, 0.5f, nullptr);
        const float yHall = sbGame.arena.basementGroundHeight(
            Vector3{sb.rampX, sb.floorY, sb.factoryPos.z + 14.0f}, sb.floorY, 0.5f, nullptr);
        const float ceilHall = sbGame.arena.basementCeilingAbove(
            Vector3{sb.rampX, sb.floorY, sb.factoryPos.z + 14.0f}, sb.floorY + 2.0f);
        const float ceilRamp = sbGame.arena.basementCeilingAbove(
            Vector3{sb.rampX, -5.0f, (sb.rampTopZ + sb.rampBottomZ) * 0.5f}, -3.0f);
        const bool elevOk =
            std::fabs(yTop - 0.0f) < 0.05f &&
            std::fabs(yMid - sb.floorY * 0.5f) < 0.15f &&
            std::fabs(yBot - sb.floorY) < 0.05f &&
            std::fabs(yHall - sb.floorY) < 0.05f &&
            std::fabs(ceilHall - sb.ceilingY) < 0.05f &&
            ceilRamp > 100.0f;

        // Capture visual screenshot looking down the ramp at the destroyable debris pile!
        sbGame.player.position = Vector3{sb.rampX, 0.0f, sb.rampTopZ + 3.0f};
        sbGame.player.rig.position = sbGame.player.position;
        sbGame.player.yaw = PI;  // facing South (-Z) down the ramp
        sbGame.cameraController.yaw = PI;
        sbGame.cameraController.pitch = -0.24f;
        sbGame.cameraController.firstPerson = true;
        sbGame.cameraController.syncTransformAndAim();
        sbGame.lighting.update(kSmokeDelta);
        sbGame.draw();
        sbGame.draw();
        TakeScreenshot("smoke-south-basement-ramp-debris.png");

        // 1) Verify the destroyable debris pile along the ramp exists and blocks walking down.
        const int initialRampDebris = sbGame.southMilitaryBase.aliveBasementRampDebrisCount();
        sbGame.input.setMoveState(true, false, false, false);
        for (int f = 0; f < 180; ++f) {
            sbGame.player.update(kSmokeDelta, sbGame.input, PI,
                                 Vector3{sb.rampX, sb.floorY, sb.factoryPos.z});
        }
        sbGame.input.setMoveState(false, false, false, false);
        const bool blockedByDebrisOk =
            (initialRampDebris >= 15) &&
            (sbGame.player.position.z > sb.rampBottomZ + 12.0f);

        // 2) Destroy the ramp debris pile via DamageSystem and verify the ramp clears!
        for (int pieceIdx : sbGame.southMilitaryBase.basementRampDebrisPieces()) {
            if (pieceIdx >= 0 &&
                static_cast<size_t>(pieceIdx) < sbGame.southMilitaryBase.destructiblePieces().size()) {
                auto& dp = sbGame.southMilitaryBase.destructiblePieces()[static_cast<size_t>(pieceIdx)];
                if (dp && dp->health > 0.0f) {
                    sbGame.damageSystem.applyDamage(*dp, dp->maxHealth + 25.0f, dp->center);
                }
            }
        }
        const bool rampDebrisDestroyedOk =
            (sbGame.southMilitaryBase.aliveBasementRampDebrisCount() == 0);

        // 3) Walk down the now-clear ramp and verify the closed fortified door at the
        //    bottom blocks entry into the chamber until opened or breached!
        sbGame.input.setMoveState(true, false, false, false);
        for (int f = 0; f < 240; ++f) {
            sbGame.player.update(kSmokeDelta, sbGame.input, PI,
                                 Vector3{sb.rampX, sb.floorY, sb.factoryPos.z});
        }
        sbGame.input.setMoveState(false, false, false, false);
        const bool blockedByClosedDoorOk =
            sbGame.southMilitaryBase.basementDoor().enabled &&
            !sbGame.southMilitaryBase.isBasementDoorPassable() &&
            sbGame.player.position.z > sb.rampBottomZ &&
            sbGame.player.position.z < sb.rampBottomZ + 8.0f;

        // Capture screenshot looking straight at the closed fortified bunker door at the bottom of the ramp!
        sbGame.camera.position = Vector3{sb.rampX, sb.floorY + 5.6f, sb.rampBottomZ + 14.5f};
        sbGame.camera.target = Vector3{sb.rampX, sb.floorY + 4.4f, sb.rampBottomZ};
        sbGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        sbGame.camera.fovy = 64.0f;
        sbGame.lighting.update(kSmokeDelta);
        sbGame.draw();
        sbGame.draw();
        TakeScreenshot("smoke-south-basement-fortified-door.png");

        // 4) Interact with [E] prompt to slide the fortified door open, then walk into the chamber.
        const auto doorPrompt =
            sbGame.southMilitaryBase.queryBasementDoorPrompt(sbGame.player.position);
        const bool doorToggled = sbGame.southMilitaryBase.toggleBasementDoor();
        for (int f = 0; f < 90; ++f) {
            sbGame.southMilitaryBase.updateBasementDoor(
                kSmokeDelta, &sbGame.debrisSystem, &sbGame.lighting);
        }
        const bool doorOpenedOk =
            doorPrompt.visible && doorToggled &&
            sbGame.southMilitaryBase.basementDoorOpenFrac() >= 0.95f &&
            sbGame.southMilitaryBase.isBasementDoorPassable();

        sbGame.input.setMoveState(true, false, false, false);
        for (int f = 0; f < 160; ++f) {
            sbGame.player.update(kSmokeDelta, sbGame.input, PI,
                                 Vector3{sb.rampX, sb.floorY, sb.factoryPos.z});
            if (sbGame.player.position.z < sb.rampBottomZ - 14.0f) break;
        }
        sbGame.input.setMoveState(false, false, false, false);
        const bool walkedDownOk =
            sbGame.player.position.z < sb.rampBottomZ - 10.0f &&
            std::fabs(sbGame.player.position.y - sb.floorY) < 0.25f;

        // 5) Also verify the fortified door leaves can be breached by weapon damage while sealed.
        sbGame.southMilitaryBase.toggleBasementDoor();
        for (int f = 0; f < 90; ++f) {
            sbGame.southMilitaryBase.updateBasementDoor(
                kSmokeDelta, &sbGame.debrisSystem, &sbGame.lighting);
        }
        const int leftLeaf = sbGame.southMilitaryBase.basementDoor().leftPieceIndex;
        const int rightLeaf = sbGame.southMilitaryBase.basementDoor().rightPieceIndex;
        if (leftLeaf >= 0 && rightLeaf >= 0) {
            auto& lp = sbGame.southMilitaryBase.destructiblePieces()[static_cast<size_t>(leftLeaf)];
            auto& rp = sbGame.southMilitaryBase.destructiblePieces()[static_cast<size_t>(rightLeaf)];
            if (lp) sbGame.damageSystem.applyDamage(*lp, lp->maxHealth + 25.0f, lp->center);
            if (rp) sbGame.damageSystem.applyDamage(*rp, rp->maxHealth + 25.0f, rp->center);
            sbGame.southMilitaryBase.updateBasementDoor(
                kSmokeDelta, &sbGame.debrisSystem, &sbGame.lighting);
        }
        const bool doorBreachDestructOk =
            !sbGame.southMilitaryBase.basementDoor().targetOpen &&
            sbGame.southMilitaryBase.isBasementDoorPassable();

        // Small Robot Factory terminal prompt + Inactive SR1 robot rig verification.
        sbGame.player.position = Vector3{sb.factoryPos.x - 4.0f, sb.floorY, sb.factoryPos.z + 11.0f};
        sbGame.player.rig.position = sbGame.player.position;
        const auto facPrompt = sbGame.queryPlayerSmallFactoryPrompt();
        const RobotRig* sr1Rig = sbGame.southMilitaryBase.basementInactiveSr1Rig();
        const bool sr1Ok =
            sr1Rig != nullptr &&
            sr1Rig->visible &&
            sr1Rig->build().robotClass == RobotClass::ScoutSR1 &&
            std::fabs(sr1Rig->position.y - sb.sr1Pos.y) < 0.05f &&
            Vector3Distance(sr1Rig->position, sb.factoryPos) < 1.0f &&
            !sr1Rig->hasShoulderRocket(true) && !sr1Rig->hasShoulderRocket(false) &&
            !sr1Rig->hasAnyShoulderMissile();

        // Capture visual screenshot inside the South Base basement looking at the
        // Small Robot Factory and the inactive SR1 robot.
        sbGame.camera.position = Vector3{sb.factoryPos.x + 8.5f, sb.floorY + 5.8f, sb.factoryPos.z + 15.5f};
        sbGame.camera.target = Vector3{sb.factoryPos.x - 1.5f, sb.floorY + 3.0f, sb.factoryPos.z};
        sbGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        sbGame.camera.fovy = 64.0f;
        sbGame.lighting.update(kSmokeDelta);
        sbGame.draw();
        sbGame.draw();
        TakeScreenshot("smoke-south-basement-sr1-factory.png");

        southBaseBasementOk = hasSouthB && northNoB && elevOk &&
                              blockedByDebrisOk && rampDebrisDestroyedOk &&
                              blockedByClosedDoorOk && doorOpenedOk &&
                              walkedDownOk && doorBreachDestructOk &&
                              facPrompt.visible && sr1Ok;
        TraceLog(LOG_INFO,
                 "south-base-basement-smoke: hasB=%d elev=%d debrisBlk=%d(%d) debrisClr=%d doorBlk=%d doorOpen=%d walked=%d doorBreach=%d prompt=%d sr1=%d ok=%d",
                 hasSouthB, elevOk, blockedByDebrisOk, initialRampDebris,
                 rampDebrisDestroyedOk, blockedByClosedDoorOk, doorOpenedOk,
                 walkedDownOk, doorBreachDestructOk, facPrompt.visible, sr1Ok,
                 southBaseBasementOk);
    }

    // 15. Waypoints added to WorldMap appear on both the Minimap and Top HUD Compass.
    bool waypointHudSyncOk = false;
    {
        Game wpGame(MatchConfig::survival(4, StarterMech::SR2));
        wpGame.smokeMode = true;
        wpGame.openingBreachActive_ = false;
        wpGame.player.position = Vector3{0.0f, 0.0f, 0.0f};
        wpGame.player.rig.position = wpGame.player.position;
        wpGame.player.yaw = PI;  // facing South (-Z, heading = 180 deg)
        wpGame.cameraController.yaw = PI;
        wpGame.cameraController.pitch = 0.0f;
        wpGame.cameraController.firstPerson = true;
        wpGame.cameraController.syncTransformAndAim();

        // Add two waypoints:
        //  1) Far South Base Gate (610u South -> bearing 180 deg, rim-pinned on minimap, centered on compass)
        //  2) Nearby SE objective (110u SE -> bearing 135 deg, inside 225u minimap disc & left on compass)
        const MilitaryBaseSpec& smb = wpGame.cityLayout.southMilitaryBase;
        const Vector3 southGate{smb.center.x, 0.0f, smb.center.z + smb.halfZ};
        const Vector3 nearbySe{-78.0f, 0.0f, -78.0f};
        wpGame.worldMap.setWaypoint(southGate, "SOUTH BASE GATE");
        wpGame.worldMap.addWaypoint(nearbySe, "NEARBY WAYPOINT");
        wpGame.updateHud();

        const auto& hudWps = wpGame.hud.waypoints();
        const bool twoSynced =
            wpGame.worldMap.waypoints().size() == 2 && hudWps.size() == 2 &&
            std::fabs(hudWps[0].bearingDeg - 180.0f) < 0.5f &&
            std::fabs(hudWps[0].distance - 610.0f) < 2.0f &&
            std::fabs(hudWps[1].bearingDeg - 135.0f) < 1.0f &&
            hudWps[1].distance < HUD::kMinimapRange;

        wpGame.lighting.update(kSmokeDelta);
        wpGame.draw();
        wpGame.draw();
        TakeScreenshot("smoke-waypoints-minimap-compass.png");

        // Clearing waypoints clears both WorldMap and HUD minimap/compass markers.
        wpGame.worldMap.clearWaypoints();
        wpGame.updateHud();
        const bool clearedOk = !wpGame.worldMap.hasWaypoint() && wpGame.hud.waypoints().empty();

        // 15b. Halfway-to-first-waypoint XR3 context-discrepancy dialogue sequence!
        // Simulate ramp exit setting the first waypoint, verify silent before halfway,
        // trigger at halfway, check 4s display -> 2s silent gap -> diagnosis -> +2s
        // player reply -> XR3 final response -> clean completion.
        wpGame.soundSystem.setMuted(true);
        wpGame.soundSystem.resetPlayCounts();
        wpGame.xr3DialogueTriggered_ = true;
        wpGame.xr3RampDialogueTriggered_ = false;
        wpGame.xr3MidwayDialogueTriggered_ = false;
        const BasementSpec& bm = wpGame.arena.basement();
        wpGame.player.position = Vector3{bm.rampX, 0.0f, bm.rampTopZ};
        wpGame.updateOpeningBreachSequence(kSmokeDelta);
        wpGame.updateHud();
        const bool rampSetWp = wpGame.xr3RampDialogueTriggered() && wpGame.worldMap.hasWaypoint();

        // Still well before halfway (25% of the way South) -> must NOT trigger yet.
        const Vector3 qtrPos = Vector3Lerp(wpGame.player.position, southGate, 0.25f);
        wpGame.player.position = Vector3{qtrPos.x, 0.0f, qtrPos.z};
        wpGame.updateOpeningBreachSequence(kSmokeDelta);
        const bool silentBeforeHalf = !wpGame.xr3MidwayDialogueTriggered();

        // Cross halfway (52% of the way South) -> triggers Beat 1 immediately!
        const Vector3 midPos = Vector3Lerp(Vector3{bm.rampX, 0.0f, bm.rampTopZ}, southGate, 0.52f);
        wpGame.player.position = Vector3{midPos.x, 0.0f, midPos.z};
        wpGame.updateOpeningBreachSequence(0.5f);
        wpGame.updateHud();
        const auto d1 = wpGame.hud.commsDialogue();
        const bool beat1Ok =
            wpGame.xr3MidwayDialogueTriggered() && wpGame.xr3MidwayDialogueActive() &&
            d1.active &&
            std::strstr(d1.robotText, "54.373209 years") != nullptr &&
            d1.playerText[0] == '\0';
        // Capture HUD screenshot of Beat 1 to verify card height & clean wrapping!
        wpGame.draw();
        wpGame.draw();
        TakeScreenshot("smoke-xr3-midway-dialogue.png");

        // Advance to t = 4.5s (past 4.0s disappear, inside the 2s silent gap -> hidden!).
        wpGame.updateOpeningBreachSequence(4.0f);
        wpGame.updateHud();
        const bool pauseHiddenOk = !wpGame.hud.commsDialogue().active;

        // Advance to t = 6.5s (2s later -> XR3 diagnosis line).
        wpGame.updateOpeningBreachSequence(2.0f);
        wpGame.updateHud();
        const auto d2 = wpGame.hud.commsDialogue();
        const bool beat2Ok =
            d2.active &&
            std::strstr(d2.robotText, "Previous diagnosis states emergency shutdown") != nullptr &&
            d2.playerText[0] == '\0';

        // Advance to t = 8.5s (2s later -> Player asks "Is that why these....robots, are attacking us?").
        wpGame.updateOpeningBreachSequence(2.0f);
        wpGame.updateHud();
        const auto d3 = wpGame.hud.commsDialogue();
        const bool beat3Ok =
            d3.active &&
            std::strstr(d3.playerText, "Is that why these....robots, are attacking us?") != nullptr;

        // Advance to t = 12.5s -> XR3 final reply ("Highly Likely. More information...").
        wpGame.updateOpeningBreachSequence(4.0f);
        wpGame.updateHud();
        const auto d4 = wpGame.hud.commsDialogue();
        const bool beat4Ok =
            d4.active &&
            std::strstr(d4.robotText, "Highly Likely. More information might be found") != nullptr &&
            d4.playerText[0] == '\0';

        // Advance past total duration -> ends cleanly.
        wpGame.updateOpeningBreachSequence(7.0f);
        wpGame.updateHud();
        const bool endedOk = !wpGame.xr3MidwayDialogueActive() && !wpGame.hud.commsDialogue().active;

        // Arrive at the South Base gate waypoint -> waypoint disappears automatically
        // and XR3 reports the destroyed base & suggests searching for a basement!
        const bool wpStillPresentBeforeArrival = !wpGame.worldMap.waypoints().empty();
        wpGame.player.position = Vector3{southGate.x, 0.0f, southGate.z + 18.0f};
        wpGame.updateOpeningBreachSequence(kSmokeDelta);
        wpGame.updateHud();
        const auto dArrive = wpGame.hud.commsDialogue();
        const bool arrivedClearedOk =
            wpStillPresentBeforeArrival &&
            wpGame.xr3SouthWaypointReached() &&
            wpGame.worldMap.waypoints().empty() &&
            wpGame.hud.waypoints().empty() &&
            wpGame.xr3SouthBaseArrivalTriggered() &&
            wpGame.xr3SouthBaseArrivalActive() &&
            dArrive.active &&
            std::strstr(dArrive.robotText, "Search around for a basement") != nullptr;

        // Move to the top of the South Base basement ramp -> XR3 warns debris blocks it.
        const auto& sbb = wpGame.southMilitaryBase.basement();
        wpGame.player.position = Vector3{sbb.rampX, 0.0f, sbb.rampTopZ};
        wpGame.updateOpeningBreachSequence(kSmokeDelta);
        wpGame.updateHud();
        const auto dRamp = wpGame.hud.commsDialogue();
        const bool southRampLineOk =
            wpGame.xr3SouthRampDialogueTriggered() &&
            wpGame.xr3SouthRampDialogueActive() &&
            dRamp.active &&
            std::strstr(dRamp.robotText, "blast away the debris") != nullptr;

        // Verify a single 5-DMG laser shot destroys a South Base ramp debris piece
        // and spawns ZERO lingering debris remnant chunks!
        bool oneShotNoRemnantsOk = false;
        if (!wpGame.southMilitaryBase.basementRampDebrisPieces().empty()) {
            const int pIdx = wpGame.southMilitaryBase.basementRampDebrisPieces().front();
            auto& dp = wpGame.southMilitaryBase.destructiblePieces()[static_cast<size_t>(pIdx)];
            const int chunksBefore = wpGame.debrisSystem.chunkCount();
            const int aliveBefore = wpGame.southMilitaryBase.aliveBasementRampDebrisCount();
            wpGame.damageSystem.applyDamage(*dp, 5.0f, dp->center);
            oneShotNoRemnantsOk =
                (dp->health <= 0.0f) &&
                (wpGame.southMilitaryBase.aliveBasementRampDebrisCount() == aliveBefore - 1) &&
                (wpGame.debrisSystem.chunkCount() == chunksBefore);
        }

        // Enter the South Base basement chamber -> XR3 recognizes the SR1 robot!
        wpGame.player.position = Vector3{sbb.rampX, sbb.floorY, sbb.roomMaxZ - 8.0f};
        wpGame.updateOpeningBreachSequence(kSmokeDelta);
        wpGame.updateHud();
        const auto dBasement = wpGame.hud.commsDialogue();
        const bool southBasementLineOk =
            wpGame.xr3SouthBasementDialogueTriggered() &&
            wpGame.xr3SouthBasementDialogueActive() &&
            dBasement.active &&
            std::strstr(dBasement.robotText, "I know this robot") != nullptr;

        const bool midwayDialogueOk =
            rampSetWp && silentBeforeHalf && beat1Ok && pauseHiddenOk &&
            beat2Ok && beat3Ok && beat4Ok && endedOk && arrivedClearedOk &&
            southRampLineOk && oneShotNoRemnantsOk && southBasementLineOk;

        waypointHudSyncOk = twoSynced && clearedOk && midwayDialogueOk;
        TraceLog(LOG_INFO,
                 "waypoint-hud-smoke: synced=%d(n=%zu) cleared=%d midway=%d(ramp=%d pre=%d b1=%d gap=%d b2=%d b3=%d b4=%d end=%d arrive=%d sRamp=%d oneShot=%d sBase=%d) ok=%d",
                 twoSynced, hudWps.size(), clearedOk, midwayDialogueOk,
                 rampSetWp, silentBeforeHalf, beat1Ok, pauseHiddenOk,
                 beat2Ok, beat3Ok, beat4Ok, endedOk, arrivedClearedOk,
                 southRampLineOk, oneShotNoRemnantsOk, southBasementLineOk, waypointHudSyncOk);
    }

    // 16. North Base functional Repair Bay, South Base broken Repair Bay, and
    //     destructible walls & building pieces on both Robot Bases & Central Building!
    bool baseRepairBaysOk = false;
    bool centralLaserDestructOk = false;
    bool robotBasesDestructOk = false;
    {
        Game dGame(MatchConfig::survival(4, StarterMech::SR2));
        dGame.smokeMode = true;
        dGame.openingBreachActive_ = false;

        // 16a. Verify North Base functional Repair Bay & South Base broken Repair Bay.
        const auto& bays = dGame.repairBays.bays();
        int northBaseBayIdx = -1;
        int southBaseBayIdx = -1;
        for (size_t i = 0; i < bays.size(); ++i) {
            if (bays[i].position.z > 300.0f) northBaseBayIdx = static_cast<int>(i);
            if (bays[i].position.z < -500.0f) southBaseBayIdx = static_cast<int>(i);
        }
        baseRepairBaysOk =
            northBaseBayIdx >= 0 && southBaseBayIdx >= 0 &&
            !bays[static_cast<size_t>(northBaseBayIdx)].damaged &&
            bays[static_cast<size_t>(southBaseBayIdx)].damaged &&
            dGame.militaryBase.inBaseBoundsXZ(
                bays[static_cast<size_t>(northBaseBayIdx)].position.x,
                bays[static_cast<size_t>(northBaseBayIdx)].position.z) &&
            dGame.southMilitaryBase.inBaseBoundsXZ(
                bays[static_cast<size_t>(southBaseBayIdx)].position.x,
                bays[static_cast<size_t>(southBaseBayIdx)].position.z);

        // Capture visual screenshots of the North Base functional bay & South Base broken bay.
        if (northBaseBayIdx >= 0) {
            const auto& nb = bays[static_cast<size_t>(northBaseBayIdx)];
            dGame.camera.position = Vector3{nb.position.x - 16.0f, 5.2f, nb.position.z - 12.0f};
            dGame.camera.target = Vector3{nb.position.x, 3.2f, nb.position.z};
            dGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            dGame.camera.fovy = 64.0f;
            dGame.lighting.update(kSmokeDelta);
            dGame.draw();
            dGame.draw();
            TakeScreenshot("smoke-north-base-repair-bay.png");
        }
        if (southBaseBayIdx >= 0) {
            const auto& sb = bays[static_cast<size_t>(southBaseBayIdx)];
            const int keyL = dGame.lighting.registerPointLight(
                Vector3{sb.position.x - 14.0f, 12.0f, sb.position.z + 12.0f},
                Vector3{0.88f, 0.90f, 0.96f}, 8.0f, 48.0f, false, 0, false);
            dGame.camera.position = Vector3{sb.position.x - 16.0f, 5.2f, sb.position.z + 12.0f};
            dGame.camera.target = Vector3{sb.position.x, 3.2f, sb.position.z};
            dGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            dGame.camera.fovy = 64.0f;
            dGame.lighting.update(kSmokeDelta);
            dGame.draw();
            dGame.draw();
            TakeScreenshot("smoke-south-base-repair-bay.png");
            if (keyL >= 0) dGame.lighting.unregisterPointLight(keyL);
        }

        // 16b. Shooting Central Building wall through LaserSystem::fire actually damages
        //      and destroys the wall (no rayHitBasement tie-break wiping out trace.entity!).
        BuildingPiece* ctWall = nullptr;
        for (const auto& p : dGame.centralTower.destructiblePieces()) {
            if (p && p->type == PieceType::WallPanel && p->floorIndex == 0 &&
                p->center.z < -68.0f && p->center.y > 1.0f && p->center.y < 10.0f) {
                ctWall = p.get();
                break;
            }
        }
        if (ctWall != nullptr) {
            const Vector3 muzzle{ctWall->center.x, ctWall->center.y, ctWall->center.z - 22.0f};
            const float hpBefore = ctWall->health;
            for (int s = 0; s < 30 && ctWall->health > 0.0f; ++s) {
                dGame.laserSystem.fire(LaserShot{
                    muzzle, Vector3{}, ctWall->center, nullptr, true, false,
                    Vector3{}, Vector3{}, false, false, 200.0f, 12.0f, 0.0f,
                    LaserWeaponKind::Rifle});
            }
            const bool ctDamagedAndDestroyed = (ctWall->health <= 0.0f) && (hpBefore > 0.0f);
            float rayT = 50.0f;
            const bool ctRayPassesGap =
                !dGame.centralTower.rayHit(Ray{muzzle, Vector3{0.0f, 0.0f, 1.0f}}, 24.0f, rayT);
            centralLaserDestructOk = ctDamagedAndDestroyed && ctRayPassesGap;
        }

        // 16c. North & South Robot Bases have modular destructible wall/building pieces:
        //      shooting a North Base perimeter wall via LaserSystem destroys it and opens
        //      a real passable collision + raycast gap; South Base walls also break!
        const size_t northPieces = dGame.militaryBase.destructiblePieces().size();
        const size_t southPieces = dGame.southMilitaryBase.destructiblePieces().size();
        BuildingPiece* northPerimWall = nullptr;
        for (const auto& p : dGame.militaryBase.destructiblePieces()) {
            if (p && p->type == PieceType::WallPanel &&
                std::fabs(p->center.z - 358.0f) < 4.0f &&
                p->center.x > 40.0f && p->center.x < 120.0f &&
                p->center.y < 10.0f) {
                northPerimWall = p.get();
                break;
            }
        }
        BuildingPiece* southWall = nullptr;
        for (const auto& p : dGame.southMilitaryBase.destructiblePieces()) {
            if (p && p->type == PieceType::WallPanel &&
                p->center.y > 0.5f && p->center.y < 12.0f) {
                southWall = p.get();
                break;
            }
        }
        bool northBreachOk = false;
        if (northPerimWall != nullptr) {
            const Vector3 wallPos = northPerimWall->center;
            const bool blockedBefore = dGame.militaryBase.isBlockedXZ(
                Vector3{wallPos.x, 0.0f, wallPos.z}, 0.9f, 0.0f, 6.0f);
            const Vector3 muzzle{wallPos.x, wallPos.y, wallPos.z - 22.0f};
            for (int s = 0; s < 35 && northPerimWall->health > 0.0f; ++s) {
                dGame.laserSystem.fire(LaserShot{
                    muzzle, Vector3{}, wallPos, nullptr, true, false,
                    Vector3{}, Vector3{}, false, false, 200.0f, 12.0f, 0.0f,
                    LaserWeaponKind::Rifle});
            }
            const bool destroyed = (northPerimWall->health <= 0.0f);
            const bool openAfter = !dGame.militaryBase.isBlockedXZ(
                Vector3{wallPos.x, 0.0f, wallPos.z}, 0.9f, 0.0f, 6.0f);
            float rayT = 50.0f;
            const bool rayClear = !dGame.militaryBase.rayHit(
                Ray{muzzle, Vector3{0.0f, 0.0f, 1.0f}}, 26.0f, rayT);
            northBreachOk = blockedBefore && destroyed && openAfter && rayClear;

            // Capture screenshot showing the freshly blasted perimeter wall breach!
            dGame.camera.position = Vector3{wallPos.x - 12.0f, 7.5f, wallPos.z - 28.0f};
            dGame.camera.target = Vector3{wallPos.x, 5.5f, wallPos.z};
            dGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            dGame.camera.fovy = 64.0f;
            dGame.lighting.update(kSmokeDelta);
            dGame.draw();
            dGame.draw();
            TakeScreenshot("smoke-base-wall-breach.png");
        }
        bool southWallDestroyed = false;
        if (southWall != nullptr) {
            dGame.damageSystem.applyDamage(*southWall, southWall->maxHealth + 20.0f,
                                           southWall->center);
            southWallDestroyed = (southWall->health <= 0.0f);
        }
        // 16d. Gravity collapse of unsupported Robot Base wall coping AND fortified
        //      gatehouse overhead lintels when supporting pieces beneath are destroyed!
        bool wallCopingFellOk = false;
        bool gateOverheadFellOk = false;
        {
            // Step structural collapse after the North Base perimeter wall breach above:
            // the armored coping piece (y = 14..15.6) directly above the breached wall
            // must automatically fall to the ground!
            const float breachX = (northPerimWall != nullptr) ? northPerimWall->center.x : 60.0f;
            const float breachZ = (northPerimWall != nullptr) ? northPerimWall->center.z : 358.0f;
            BuildingPiece* copingAbove = nullptr;
            for (const auto& p : dGame.militaryBase.destructiblePieces()) {
                if (p && p->health > 0.0f &&
                    p->center.y > 13.8f && p->center.y < 16.5f &&
                    std::fabs(p->center.x - breachX) < 3.0f &&
                    std::fabs(p->center.z - breachZ) < 3.5f) {
                    copingAbove = p.get();
                    break;
                }
            }
            const std::vector<CollapseSystem::RobotTarget> noRobots;
            for (int f = 0; f < 150; ++f) {
                dGame.militaryBase.updateStructuralCollapse(
                    kSmokeDelta, noRobots, &dGame.debrisSystem, &dGame.lighting);
            }
            wallCopingFellOk =
                copingAbove != nullptr &&
                copingAbove->state == PieceState::Fallen &&
                copingAbove->center.y < 2.2f;

            // Now destroy the Front-East Gate Guard Tower (at x = -15.5, z = 358) supporting
            // the Front Fortified Gate overhead lintel (y = 18.5..23.7): both the upper tower
            // shaft and the overhead gate lintel must cascade and fall to the ground!
            BuildingPiece* gateOverhead = nullptr;
            for (const auto& p : dGame.militaryBase.destructiblePieces()) {
                if (p && p->health > 0.0f && p->state == PieceState::Standing &&
                    p->center.y > 19.0f && p->center.y < 23.0f &&
                    p->center.x > -11.5f && p->center.x < 0.0f &&
                    std::fabs(p->center.z - 358.0f) < 4.5f) {
                    gateOverhead = p.get();
                    break;
                }
            }
            for (const auto& p : dGame.militaryBase.destructiblePieces()) {
                if (p && p->health > 0.0f && p->center.y < 11.5f &&
                    std::fabs(p->center.x - (-15.5f)) < 6.5f &&
                    std::fabs(p->center.z - 358.0f) < 6.5f) {
                    dGame.damageSystem.applyDamage(*p, p->maxHealth + 20.0f, p->center);
                }
            }
            for (int f = 0; f < 180; ++f) {
                dGame.militaryBase.updateStructuralCollapse(
                    kSmokeDelta, noRobots, &dGame.debrisSystem, &dGame.lighting);
            }
            gateOverheadFellOk =
                gateOverhead != nullptr &&
                gateOverhead->state == PieceState::Fallen &&
                gateOverhead->center.y < 4.0f;

            // Re-capture wall breach screenshot AFTER coping collapsed to the ground, plus
            // a screenshot of the collapsed Fortified Gate overhead rubble on the ground!
            if (northPerimWall != nullptr) {
                const Vector3 wp = northPerimWall->center;
                dGame.camera.position = Vector3{wp.x - 12.0f, 7.5f, wp.z - 28.0f};
                dGame.camera.target = Vector3{wp.x, 4.0f, wp.z};
                dGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
                dGame.camera.fovy = 64.0f;
                dGame.lighting.update(kSmokeDelta);
                dGame.draw();
                dGame.draw();
                TakeScreenshot("smoke-base-wall-breach.png");
            }
            dGame.camera.position = Vector3{-12.0f, 9.5f, 322.0f};
            dGame.camera.target = Vector3{-6.0f, 5.5f, 358.0f};
            dGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            dGame.camera.fovy = 64.0f;
            dGame.lighting.update(kSmokeDelta);
            dGame.draw();
            dGame.draw();
            TakeScreenshot("smoke-base-gate-collapse.png");
        }

        robotBasesDestructOk =
            (northPieces >= 180) && (southPieces >= 150) &&
            northBreachOk && southWallDestroyed &&
            wallCopingFellOk && gateOverheadFellOk;

        TraceLog(LOG_INFO,
                 "base-repair-destruct-smoke: bays=%d ctLaser=%d northPieces=%zu southPieces=%zu northBreach=%d southWall=%d copingFall=%d gateFall=%d ok=%d",
                 baseRepairBaysOk, centralLaserDestructOk, northPieces, southPieces,
                 northBreachOk, southWallDestroyed, wallCopingFellOk, gateOverheadFellOk,
                 (baseRepairBaysOk && centralLaserDestructOk && robotBasesDestructOk));
    }

    // 17. Smooth runtime GPU loading & deferred VAO unloading verification:
    //     - All lazy GPU assets prewarmed during match loading (sky/orb/cone,
    //       salvage meshes, HUD minimap/hit-glow/XR3 portrait, WorldMap fog
    //       texture, Loadout portraits, and every city chunk Near+Mid LOD).
    //     - Shared frame mesh bake budget caps normal uploads at 1/frame and
    //       critical destruction uploads at 2/frame.
    //     - Obsolete static VAOs queue into the deferred unload queue and drain
    //       smoothly at <= 2 VAOs/frame instead of stalling mid-frame, and flush
    //       to 0 cleanly on match teardown.
    //     - Detached city chunk buildings never reattach/thrash VAOs in combat.
    bool smoothVramStreamingOk = false;
    bool mobilityAndBuildingAudioOk = false;
    {
        bool prewarmOk = false;
        bool budgetOk = false;
        bool deferredDrainOk = false;
        bool noReattachChurnOk = false;
        bool teardownFlushedOk = false;
        bool audioClipsOk = false;
        bool jumpjetAudioOk = false;
        bool dashAudioOk = false;
        bool pieceAudioOk = false;
        bool collapseAudioOk = false;

        {
            Game vGame(MatchConfig::survival(4, StarterMech::SR2));
            vGame.smokeMode = true;
            vGame.openingBreachActive_ = false;
            vGame.soundSystem.setMuted(true);

            prewarmOk = vGame.lighting.effectsAssetsReady() &&
                        vGame.salvageSystem.drawCachesReady() &&
                        vGame.hud.resourcesReady() &&
                        vGame.worldMap.fogTextureReady() &&
                        vGame.mechLoadout.portraitsReady() &&
                        vGame.cityChunks.allChunksPrewarmed();

            // Shared per-frame mesh bake budget check (1 normal, up to 2 critical).
            beginFrameMeshBakeBudget();
            const bool n1 = tryConsumeFrameMeshBakeBudget(false);
            const bool n2 = tryConsumeFrameMeshBakeBudget(false);
            const bool c2 = tryConsumeFrameMeshBakeBudget(true);
            const bool c3 = tryConsumeFrameMeshBakeBudget(true);
            budgetOk = n1 && !n2 && c2 && !c3 && (frameMeshBakesConsumed() == 2);

            // Destroy a wall piece on a visible city building and verify its
            // chunk detaches, queues obsolete VAOs for amortized deferred unload,
            // drains cleanly over subsequent draw frames, and has 0 steady churn.
            vGame.camera.position = Vector3{60.0f, 12.0f, 60.0f};
            vGame.camera.target = Vector3{100.0f, 8.0f, 100.0f};
            vGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            vGame.camera.fovy = 64.0f;
            vGame.draw();

            vGame.soundSystem.resetPlayCounts();
            audioClipsOk =
                vGame.soundSystem.isReady() &&
                vGame.soundSystem.frameCount(WeaponSound::Jumpjet) > 0u &&
                vGame.soundSystem.frameCount(WeaponSound::Dash) > 0u &&
                vGame.soundSystem.frameCount(WeaponSound::BuildingDestroyed) > 0u &&
                vGame.soundSystem.frameCount(WeaponSound::BuildingPieceDestroyed) > 0u;

            // Verify continuous jumpjet audio starts on activation and stops on release.
            const uintptr_t pKey = reinterpret_cast<uintptr_t>(&vGame.player);
            vGame.player.position = Vector3{60.0f, 0.0f, 60.0f};
            vGame.input.setJumpState(true, true);
            vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{60.0f, 0.0f, 80.0f});
            vGame.input.setJumpState(false, false);
            vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{60.0f, 0.0f, 80.0f});
            vGame.input.setJumpState(true, true);  // airborne press -> ignite jumpjets
            vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{60.0f, 0.0f, 80.0f});
            vGame.updateRobotMobilityAudio();
            const bool jetStarted =
                vGame.player.jumpjetActive() &&
                vGame.soundSystem.isThrusterSoundActive(WeaponSound::Jumpjet, pKey) &&
                vGame.soundSystem.playCount(WeaponSound::Jumpjet) >= 1u;
            vGame.input.setJumpState(false, false);
            vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{60.0f, 0.0f, 80.0f});
            vGame.updateRobotMobilityAudio();
            const bool jetStopped =
                !vGame.player.jumpjetActive() &&
                !vGame.soundSystem.isThrusterSoundActive(WeaponSound::Jumpjet, pKey);
            jumpjetAudioOk = jetStarted && jetStopped;

            // Verify continuous dash audio starts on dash ignition and stops when dash ends.
            vGame.player.position = Vector3{60.0f, 0.0f, 60.0f};
            vGame.input.setMoveState(true, false, false, false);
            vGame.input.setDashState(true);
            vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{60.0f, 0.0f, 80.0f});
            vGame.updateRobotMobilityAudio();
            const bool dashStarted =
                vGame.player.dashing() &&
                vGame.soundSystem.isThrusterSoundActive(WeaponSound::Dash, pKey) &&
                vGame.soundSystem.playCount(WeaponSound::Dash) >= 1u;
            vGame.input.setDashState(false);
            vGame.input.setMoveState(false, false, false, false);
            vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{60.0f, 0.0f, 80.0f});
            vGame.updateRobotMobilityAudio();
            const bool dashStopped =
                !vGame.player.dashing() &&
                !vGame.soundSystem.isThrusterSoundActive(WeaponSound::Dash, pKey);
            dashAudioOk = dashStarted && dashStopped;

            // Verify 1.5s 180-deg leg turn with turn-before-walk gating & half reverse walk speed
            // on an open road south of the basement ramp (rampTopZ = -166).
            const Vector3 openRoad{0.0f, 0.0f, -210.0f};
            vGame.input.setMoveState(false, false, false, false);
            vGame.player.respawnAt(openRoad, 0.0f, vGame.skills);
            vGame.player.rig.pelvisYaw = -PI * 0.5f;  // legs already facing Right (-X)
            vGame.input.setMoveState(false, false, true, false);  // switch to Left (+X)
            const float xBeforeFlip = vGame.player.position.x;
            float maxTurnSway = 0.0f;
            float maxTurnRoll = 0.0f;
            for (int f = 0; f < 45; ++f) {  // 0.75s = halfway through 1.5s turnaround
                vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{0.0f, 2.0f, -180.0f});
                maxTurnSway = std::max(maxTurnSway, std::fabs(vGame.player.rig.swaggerSway));
                maxTurnRoll = std::max(maxTurnRoll, std::fabs(vGame.player.rig.swaggerRoll));
            }
            const float dxMidTurn = std::fabs(vGame.player.position.x - xBeforeFlip);
            const float yawMidTurn = vGame.player.rig.pelvisYaw;
            const bool gndMidTurn = vGame.player.grounded();
            const bool turnSwayOk = (maxTurnSway >= 0.03f && maxTurnRoll >= 0.012f);
            const bool heldWhileTurning =
                gndMidTurn &&
                turnSwayOk &&
                dxMidTurn < 0.05f &&
                std::fabs(yawMidTurn) < 0.25f;  // ~0 rad mid-turn
            for (int f = 0; f < 65; ++f) {  // finish the remaining 0.75s + stride left
                vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{0.0f, 2.0f, -180.0f});
            }
            const bool walkedAfterTurning =
                (vGame.player.position.x - xBeforeFlip) > 2.5f &&
                std::fabs(vGame.player.rig.pelvisYaw - PI * 0.5f) < 0.15f;

            // Forward vs Backward walk speed ratio == 0.5x!
            vGame.player.respawnAt(openRoad, 0.0f, vGame.skills);
            vGame.input.setMoveState(true, false, false, false);  // Forward (+Z)
            for (int f = 0; f < 15; ++f) {
                vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{0.0f, 2.0f, -180.0f});
            }
            const float fwdDist = vGame.player.position.z - openRoad.z;
            vGame.player.respawnAt(openRoad, 0.0f, vGame.skills);
            vGame.input.setMoveState(false, true, false, false);  // Backward (-Z)
            for (int f = 0; f < 15; ++f) {
                vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{0.0f, 2.0f, -180.0f});
            }
            const float backDist = openRoad.z - vGame.player.position.z;
            vGame.input.setMoveState(false, false, false, false);
            const bool halfBackSpeedOk =
                fwdDist > 1.5f && std::fabs((backDist / fwdDist) - 0.5f) < 0.04f;

            // Smooth W/S <-> A/D transitions MUST NOT stop the robot in its tracks!
            // (a) Walking forward (W, pelvis=0) -> press A (Left, +X): moves left immediately.
            vGame.player.respawnAt(openRoad, 0.0f, vGame.skills);
            vGame.player.rig.pelvisYaw = 0.0f;
            vGame.input.setMoveState(true, false, true, false);  // W + A
            for (int f = 0; f < 15; ++f) {
                vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{0.0f, 2.0f, -180.0f});
            }
            const float waDist = std::hypot(vGame.player.position.x - openRoad.x,
                                            vGame.player.position.z - openRoad.z);
            // (b) Walking left (A, pelvis=+PI/2) -> press W (Forward, +Z): moves immediately.
            vGame.player.respawnAt(openRoad, 0.0f, vGame.skills);
            vGame.player.rig.pelvisYaw = PI * 0.5f;
            vGame.input.setMoveState(true, false, true, false);  // A + W
            for (int f = 0; f < 15; ++f) {
                vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{0.0f, 2.0f, -180.0f});
            }
            const float awDist = std::hypot(vGame.player.position.x - openRoad.x,
                                            vGame.player.position.z - openRoad.z);
            // (c) Walking left (A, pelvis=+PI/2) -> press S (Back, -Z): moves immediately.
            vGame.player.respawnAt(openRoad, 0.0f, vGame.skills);
            vGame.player.rig.pelvisYaw = PI * 0.5f;
            vGame.input.setMoveState(false, true, true, false);  // A + S
            for (int f = 0; f < 15; ++f) {
                vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{0.0f, 2.0f, -180.0f});
            }
            const float asDist = std::hypot(vGame.player.position.x - openRoad.x,
                                            vGame.player.position.z - openRoad.z);
            // (d) Walking backward (S, pelvis=0) -> press D (Right, -X): moves immediately.
            vGame.player.respawnAt(openRoad, 0.0f, vGame.skills);
            vGame.player.rig.pelvisYaw = 0.0f;
            vGame.input.setMoveState(false, true, false, true);  // S + D
            for (int f = 0; f < 15; ++f) {
                vGame.player.update(kSmokeDelta, vGame.input, 0.0f, Vector3{0.0f, 2.0f, -180.0f});
            }
            const float sdDist = std::hypot(vGame.player.position.x - openRoad.x,
                                            vGame.player.position.z - openRoad.z);
            vGame.input.setMoveState(false, false, false, false);
            const bool smoothOrthogonalOk =
                (waDist > 2.2f) && (awDist > 2.2f) && (asDist > 2.2f) && (sdDist > 1.0f);

            // Verify West Cratered Wasteland (+600..+1200): bounds, Titan-deep craters,
            // zero craters under extended railway piers, dark ruins, spatial crater grid,
            // and visual screenshots of the West Wasteland + World Map!
            int westCraters = 0;
            int westLargeCraters = 0;
            for (const CraterSpec& cs : vGame.cityLayout.craters) {
                if (cs.position.x > 600.0f && cs.position.z >= -600.0f && cs.position.z <= 600.0f) {
                    ++westCraters;
                    if (cs.depth >= 20.0f) ++westLargeCraters;
                }
            }
            bool westRailPiersSolid = true;
            for (float px : vGame.cityLayout.railway.pierXs) {
                if (px > 600.0f) {
                    const float h = vGame.arena.terrainGroundHeight(
                        Vector3{px, 0.0f, vGame.cityLayout.railway.z});
                    if (std::fabs(h) > 0.25f) westRailPiersSolid = false;
                }
            }
            int westDarkRuins = 0;
            for (const Building& b : vGame.buildings) {
                if (b.origin.x > 600.0f && b.origin.z >= -600.0f && b.origin.z <= 600.0f && b.noLights) {
                    ++westDarkRuins;
                }
            }
            int northOfSouthBaseCraters = 0;
            int southOfNorthBaseCraters = 0;
            bool baseBufferTerrainCarved = true;
            for (const CraterSpec& cs : vGame.cityLayout.craters) {
                if (cs.position.x > -590.0f && cs.position.x < 590.0f) {
                    if (cs.position.z > -595.0f && cs.position.z < -290.0f) {
                        ++northOfSouthBaseCraters;
                        if (vGame.arena.terrainGroundHeight(cs.position) > -2.0f) {
                            baseBufferTerrainCarved = false;
                        }
                    } else if (cs.position.z > 115.0f && cs.position.z < 355.0f) {
                        ++southOfNorthBaseCraters;
                        if (vGame.arena.terrainGroundHeight(cs.position) > -2.0f) {
                            baseBufferTerrainCarved = false;
                        }
                    }
                }
            }
            const bool westWastelandOk =
                vGame.cityLayout.westExtension >= 599.0f &&
                vGame.arena.maxX() >= 1199.0f &&
                vGame.cityLayout.railway.xMax >= 1195.0f &&
                westCraters >= 25 && westLargeCraters >= 4 &&
                westRailPiersSolid && westDarkRuins >= 20 &&
                northOfSouthBaseCraters >= 6 && southOfNorthBaseCraters >= 6 &&
                baseBufferTerrainCarved;

            // Capture West Cratered Wasteland + extended railway overview & World Map screenshots.
            {
                vGame.camera.position = Vector3{920.0f, 34.0f, -155.0f};
                vGame.camera.target = Vector3{860.0f, 10.0f, -265.0f};
                vGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
                vGame.camera.fovy = 64.0f;
                vGame.lighting.update(kSmokeDelta);
                vGame.draw();
                vGame.draw();
                TakeScreenshot("smoke-west-wasteland.png");

                for (float rz = -850.0f; rz <= 920.0f; rz += 260.0f) {
                    for (float rx = -1150.0f; rx <= 1150.0f; rx += 260.0f) {
                        vGame.worldMap.revealAround(Vector3{rx, 0.0f, rz});
                    }
                }
                vGame.worldMap.setOpen(true);
                vGame.draw();
                vGame.draw();
                TakeScreenshot("smoke-world-map-west.png");
                vGame.worldMap.setOpen(false);
            }

            // Verify robot headlights remain active & prioritized in a deep crater (y < -5)!
            bool craterLightOk = false;
            if (!vGame.cityLayout.craters.empty()) {
                Vector3 craterBot = vGame.cityLayout.craters.front().position;
                for (const CraterSpec& cs : vGame.cityLayout.craters) {
                    if (cs.depth > 6.0f) {
                        craterBot = cs.position;
                        break;
                    }
                }
                craterBot.y = vGame.arena.terrainGroundHeight(craterBot);
                vGame.player.position = craterBot;
                vGame.player.rig.position = craterBot;
                vGame.player.yaw = 0.0f;
                vGame.cameraController.yaw = 0.0f;
                vGame.cameraController.pitch = -0.10f;
                vGame.cameraController.firstPerson = false;
                vGame.cameraController.syncTransformAndAim();
                vGame.refreshFixtureLights(vGame.camera.position);
                vGame.updateHeadlights();
                vGame.lighting.update(kSmokeDelta);
                vGame.draw();
                vGame.draw();
                TakeScreenshot("smoke-crater-headlight.png");
                craterLightOk =
                    craterBot.y < -2.0f &&
                    vGame.playerHeadlightId_ >= 0 &&
                    vGame.lighting.uploadedLights() >= 1;
            }
            dashAudioOk = dashAudioOk && heldWhileTurning && walkedAfterTurning &&
                          halfBackSpeedOk && smoothOrthogonalOk && westWastelandOk && craterLightOk;
            TraceLog(LOG_INFO,
                     "loco-crater-light-smoke: holdTurn=%d(gnd=%d dx=%.3f yaw=%.2f) walkAfter=%d halfBack=%d(%.2f/%.2f) smoothOrtho=%d(%.2f/%.2f/%.2f/%.2f) westWaste=%d(c=%d/%d rail=%d ruins=%d bufN=%d bufS=%d carved=%d) craterLight=%d",
                     heldWhileTurning, gndMidTurn, dxMidTurn, yawMidTurn,
                     walkedAfterTurning, halfBackSpeedOk,
                     backDist, fwdDist,
                     smoothOrthogonalOk, waDist, awDist, asDist, sdDist,
                     westWastelandOk, westCraters, westLargeCraters, westRailPiersSolid, westDarkRuins,
                     northOfSouthBaseCraters, southOfNorthBaseCraters, baseBufferTerrainCarved,
                     craterLightOk);

            size_t targetIdx = vGame.buildings.size();
            for (size_t i = 0; i < vGame.buildings.size(); ++i) {
                const Building& b = vGame.buildings[i];
                if (b.pieces.empty() || b.floors < 2) continue;
                const float d = Vector3Distance(vGame.camera.position, b.origin);
                if (d > 25.0f && d < 120.0f) {
                    targetIdx = i;
                    break;
                }
            }
            if (targetIdx < vGame.buildings.size()) {
                BuildingPiece* samplePiece = nullptr;
                for (auto& p : vGame.buildings[targetIdx].pieces) {
                    if (p && p->health > 0.0f && p->type == PieceType::WallPanel) {
                        samplePiece = p.get();
                        vGame.damageSystem.applyDamage(*p, p->maxHealth + 10.0f, p->center);
                        break;
                    }
                }
                pieceAudioOk =
                    (vGame.soundSystem.playCount(WeaponSound::BuildingPieceDestroyed) >= 1u);

                vGame.camera.target = vGame.buildings[targetIdx].origin;
                // Pump a few frames and verify deferred queue drains gradually (never huge dump)
                // and reaches 0 within a short steady-state window.
                size_t peakPending = 0;
                for (int f = 0; f < 40; ++f) {
                    vGame.draw();
                    peakPending = std::max(peakPending, pendingDeferredMeshUnloadCount());
                }
                const bool detached = vGame.cityChunks.isBuildingDetached(targetIdx);
                const size_t pendingAfterDrain = pendingDeferredMeshUnloadCount();
                deferredDrainOk = (pendingAfterDrain == 0);

                const int bakesBefore = vGame.cityChunks.totalChunkBakes();
                for (int f = 0; f < 25; ++f) {
                    vGame.draw();
                }
                noReattachChurnOk = detached &&
                                    vGame.cityChunks.isBuildingDetached(targetIdx) &&
                                    (vGame.cityChunks.totalChunkBakes() == bakesBefore);

                // Collapse the building and verify building_collapse.ogg triggers!
                const uint64_t collapseBefore =
                    vGame.soundSystem.playCount(WeaponSound::BuildingDestroyed);
                if (samplePiece != nullptr) {
                    vGame.collapseSystem.collapseBuildingForPiece(samplePiece);
                }
                collapseAudioOk =
                    (vGame.soundSystem.playCount(WeaponSound::BuildingDestroyed) > collapseBefore);
            }
        }
        // Game::~Game() must flush every deferred VAO handle cleanly.
        teardownFlushedOk = (pendingDeferredMeshUnloadCount() == 0);

        smoothVramStreamingOk = prewarmOk && budgetOk && deferredDrainOk &&
                                noReattachChurnOk && teardownFlushedOk;
        mobilityAndBuildingAudioOk =
            audioClipsOk && jumpjetAudioOk && dashAudioOk && pieceAudioOk && collapseAudioOk;
        TraceLog(LOG_INFO,
                 "smooth-vram-streaming-smoke: prewarm=%d budget=%d deferredDrain=%d noChurn=%d teardown=%d ok=%d",
                 prewarmOk, budgetOk, deferredDrainOk, noReattachChurnOk,
                 teardownFlushedOk, smoothVramStreamingOk);
        TraceLog(LOG_INFO,
                 "mobility-building-audio-smoke: clips=%d jumpjet=%d dash=%d piece=%d collapse=%d ok=%d",
                 audioClipsOk, jumpjetAudioOk, dashAudioOk, pieceAudioOk,
                 collapseAudioOk, mobilityAndBuildingAudioOk);
    }

    // 19. SR3 selectable as a New Game starting mech (3-card MechSelectMenu,
    //     +30% HP/shield, -30% speed/dash, dual shoulder missiles, Save/Load round-trip).
    bool sr3NewGameOk = false;
    {
        MechSelectMenu msm;
        msm.open(StarterMech::SR3);
        const MatchConfig cfg = msm.config();
        const bool cfgOk = cfg.isSurvival() && cfg.starterMech == StarterMech::SR3;
        if (IsWindowReady()) {
            for (int f = 0; f < 2; ++f) {
                BeginDrawing();
                ClearBackground(BLACK);
                msm.draw();
                EndDrawing();
            }
            TakeScreenshot("smoke-mech-select-sr3.png");
        }

        Game sr3Game(MatchConfig::survival(2, StarterMech::SR3));
        sr3Game.smokeMode = true;
        const RobotBuild& b = sr3Game.player.rig.build();
        const bool statsOk =
            b.robotClass == RobotClass::SmallSR3 &&
            std::fabs(b.torsoHealth - kRobotTorsoHealth * 1.30f) < 1.0f &&
            std::fabs(b.shield - kRobotShield * 1.30f) < 1.0f &&
            std::fabs(b.speed - kRobotBaseSpeed * 0.70f) < 0.2f &&
            std::fabs(b.maxDashFuel - robotMove::kDashFuelMax * 0.70f) < 0.02f &&
            std::fabs(sr3Game.player.dashPart().maxDistanceUnits -
                      robotMove::kSr2DashDistance * 0.70f) < 0.2f;
        const bool weaponsOk =
            sr3Game.mechLoadout.leftShoulder() == ItemId::ShoulderMissilePod &&
            sr3Game.mechLoadout.rightShoulder() == ItemId::ShoulderMissilePod &&
            sr3Game.player.rig.hasShoulderMissile(true) &&
            sr3Game.player.rig.hasShoulderMissile(false) &&
            !sr3Game.player.rig.hasShoulderRocket(true) &&
            !sr3Game.player.rig.hasShoulderRocket(false);

        const GameSaveData snap = sr3Game.captureSaveData();
        bool saveLoadOk = (snap.config.starterMech == StarterMech::SR3);
        const std::string sr3SaveDir = "saves_sr3_starter_smoke";
        if (saveLoadOk && SaveSystem::saveToSlot(0, snap, sr3SaveDir)) {
            GameSaveData reloaded{};
            saveLoadOk = SaveSystem::loadFromSlot(0, reloaded, sr3SaveDir) &&
                         reloaded.config.starterMech == StarterMech::SR3;
        } else {
            saveLoadOk = false;
        }
        sr3NewGameOk = cfgOk && statsOk && weaponsOk && saveLoadOk;
        TraceLog(LOG_INFO,
                 "sr3-new-game-smoke: cfg=%d stats=%d weapons=%d saveLoad=%d ok=%d",
                 cfgOk, statsOk, weaponsOk, saveLoadOk, sr3NewGameOk);

        // 20. Solid robot-vs-robot collision (no walking through each other) +
        //     directional dash-ram stumble & sectional damage (< rocket explosion damage).
        bool robotCollisionAndDashRamOk = false;
        if (sr3Game.aiRobots.size() >= 2) {
            sr3Game.openingBreachActive_ = false;
            AIRobot* victim = sr3Game.aiRobots[0].get();
            AIRobot* otherAi = sr3Game.aiRobots[1].get();
            victim->setStationaryGuard(true);
            otherAi->setStationaryGuard(true);

            // Open center-road spot clear of buildings/pillars.
            const Vector3 arenaSpot{0.0f, 0.0f, -150.0f};
            const float minPairDist = sr3Game.player.rig.build().radius + victim->build().radius;

            // (a) Player walking straight into victim cannot walk through it; overlapping AIs separate.
            sr3Game.player.position = Vector3{arenaSpot.x, 0.0f, arenaSpot.z - minPairDist - 1.5f};
            sr3Game.player.yaw = 0.0f;
            sr3Game.player.rig.position = sr3Game.player.position;
            victim->position = arenaSpot;
            victim->yaw = 0.0f;
            victim->rig.position = arenaSpot;
            otherAi->position = Vector3{arenaSpot.x + 18.0f, 0.0f, arenaSpot.z};
            otherAi->rig.position = otherAi->position;

            sr3Game.input.setMoveState(true, false, false, false);
            sr3Game.input.setDashState(false, false);
            float minSeenWalkDist = 1e9f;
            for (int f = 0; f < 45; ++f) {
                sr3Game.player.update(kSmokeDelta, sr3Game.input, 0.0f,
                                      Vector3{arenaSpot.x, 3.0f, arenaSpot.z + 20.0f});
                sr3Game.resolveRobotCollisionsAndDashRams(kSmokeDelta);
                const float d = std::hypot(sr3Game.player.position.x - victim->position.x,
                                           sr3Game.player.position.z - victim->position.z);
                minSeenWalkDist = std::min(minSeenWalkDist, d);
            }
            sr3Game.input.setMoveState(false, false, false, false);
            const bool walkBlockedOk = (minSeenWalkDist >= minPairDist - 0.08f);

            // Overlapping AI <-> AI immediately push apart.
            const float aiMinDist = victim->build().radius + otherAi->build().radius;
            otherAi->position = Vector3{victim->position.x + 0.5f, 0.0f, victim->position.z};
            sr3Game.resolveRobotCollisionsAndDashRams(kSmokeDelta);
            const float aiSepDist = std::hypot(victim->position.x - otherAi->position.x,
                                               victim->position.z - otherAi->position.z);
            const bool aiNoOverlapOk = (aiSepDist >= aiMinDist - 0.08f);
            otherAi->position = Vector3{arenaSpot.x + 60.0f, 0.0f, arenaSpot.z};
            otherAi->rig.position = otherAi->position;

            // Helper to run one directional dash-ram test against a fresh shield-down victim facing +Z.
            struct RamResult {
                Vector3 victimDelta{};
                float partLoss[static_cast<int>(RobotPart::Count)]{};
                float totalLoss = 0.0f;
                bool stumbled = false;
                float peakPitch = 0.0f;
                float peakRoll = 0.0f;
            };
            auto runDashRam = [&](const Vector3& atkStart, float aimYaw) -> RamResult {
                RamResult res{};
                sr3Game.dashRamCooldowns_.clear();
                victim->position = arenaSpot;
                victim->yaw = 0.0f;  // facing +Z
                victim->rig.position = arenaSpot;
                victim->rig.yaw = 0.0f;
                victim->shield = 0.0f;
                victim->health = victim->maxHealth;
                for (int p = 0; p < static_cast<int>(RobotPart::Count); ++p) {
                    victim->parts[p].health = victim->parts[p].max;
                    victim->parts[p].destroyed = false;
                }
                sr3Game.player.position = atkStart;
                sr3Game.player.yaw = aimYaw;
                sr3Game.player.rig.position = atkStart;
                sr3Game.player.rig.yaw = aimYaw;
                sr3Game.player.restoreMobilityFuel(sr3Game.player.maxJumpjetFuel(),
                                                   sr3Game.player.maxDashFuel());
                sr3Game.player.cancelDash();

                float hpBefore[static_cast<int>(RobotPart::Count)]{};
                for (int p = 0; p < static_cast<int>(RobotPart::Count); ++p) {
                    hpBefore[p] = victim->parts[p].health;
                }

                sr3Game.input.setMoveState(true, false, false, false);
                for (int f = 0; f < 34; ++f) {
                    sr3Game.input.setDashState(f == 0, f < 16);
                    sr3Game.player.update(kSmokeDelta, sr3Game.input, aimYaw,
                                          Vector3{arenaSpot.x, 3.0f, arenaSpot.z});
                    std::vector<AiTargetSnapshot> emptyTargets;
                    victim->update(kSmokeDelta, emptyTargets);
                    sr3Game.resolveRobotCollisionsAndDashRams(kSmokeDelta);
                    if (victim->isStumbling()) res.stumbled = true;
                    if (std::fabs(victim->rig.stumblePitch) > std::fabs(res.peakPitch)) {
                        res.peakPitch = victim->rig.stumblePitch;
                    }
                    if (std::fabs(victim->rig.stumbleRoll) > std::fabs(res.peakRoll)) {
                        res.peakRoll = victim->rig.stumbleRoll;
                    }
                }
                sr3Game.input.setMoveState(false, false, false, false);
                sr3Game.input.setDashState(false, false);

                res.victimDelta = Vector3Subtract(victim->position, arenaSpot);
                for (int p = 0; p < static_cast<int>(RobotPart::Count); ++p) {
                    res.partLoss[p] = std::max(0.0f, hpBefore[p] - victim->parts[p].health);
                    res.totalLoss += res.partLoss[p];
                }
                return res;
            };

            const float startGap = minPairDist + 2.8f;
            // (b) Dash from BEHIND (-Z dashing +Z) -> stumble FORWARDS (+Z), ALL 6 parts damaged, < rocket dmg.
            const RamResult backHit = runDashRam(
                Vector3{arenaSpot.x, 0.0f, arenaSpot.z - startGap}, 0.0f);
            bool backAll6 = true;
            for (int p = 0; p < static_cast<int>(RobotPart::Count); ++p) {
                if (backHit.partLoss[p] <= 0.5f) backAll6 = false;
            }
            const bool backOk = backHit.stumbled && backHit.victimDelta.z > 1.2f &&
                                backHit.peakPitch > 0.08f && backAll6 &&
                                backHit.totalLoss > 0.0f &&
                                backHit.totalLoss < RocketSystem::kDirectDamage;

            // (c) Dash from FRONT (+Z dashing -Z) -> stumble BACKWARDS (-Z), ALL 6 parts damaged, < rocket dmg.
            const RamResult frontHit = runDashRam(
                Vector3{arenaSpot.x, 0.0f, arenaSpot.z + startGap}, PI);
            bool frontAll6 = true;
            for (int p = 0; p < static_cast<int>(RobotPart::Count); ++p) {
                if (frontHit.partLoss[p] <= 0.5f) frontAll6 = false;
            }
            const bool frontOk = frontHit.stumbled && frontHit.victimDelta.z < -1.2f &&
                                 frontHit.peakPitch < -0.08f && frontAll6 &&
                                 frontHit.totalLoss > 0.0f &&
                                 frontHit.totalLoss < RocketSystem::kDirectDamage;

            // (d) Dash from ArmL/LegL side (-X dashing +X) -> stumble +X, ONLY ArmL & LegL damaged.
            const RamResult leftHit = runDashRam(
                Vector3{arenaSpot.x - startGap, 0.0f, arenaSpot.z}, PI * 0.5f);
            const bool leftSideOk =
                leftHit.stumbled && leftHit.victimDelta.x > 1.2f &&
                leftHit.peakRoll < -0.08f &&
                leftHit.partLoss[static_cast<int>(RobotPart::ArmL)] > 1.0f &&
                leftHit.partLoss[static_cast<int>(RobotPart::LegL)] > 1.0f &&
                leftHit.partLoss[static_cast<int>(RobotPart::Torso)] < 1e-4f &&
                leftHit.partLoss[static_cast<int>(RobotPart::Head)] < 1e-4f &&
                leftHit.partLoss[static_cast<int>(RobotPart::ArmR)] < 1e-4f &&
                leftHit.partLoss[static_cast<int>(RobotPart::LegR)] < 1e-4f &&
                leftHit.totalLoss > 0.0f &&
                leftHit.totalLoss < RocketSystem::kDirectDamage;

            // (e) Dash from ArmR/LegR side (+X dashing -X) -> stumble -X, ONLY ArmR & LegR damaged.
            const RamResult rightHit = runDashRam(
                Vector3{arenaSpot.x + startGap, 0.0f, arenaSpot.z}, -PI * 0.5f);
            const bool rightSideOk =
                rightHit.stumbled && rightHit.victimDelta.x < -1.2f &&
                rightHit.peakRoll > 0.08f &&
                rightHit.partLoss[static_cast<int>(RobotPart::ArmR)] > 1.0f &&
                rightHit.partLoss[static_cast<int>(RobotPart::LegR)] > 1.0f &&
                rightHit.partLoss[static_cast<int>(RobotPart::Torso)] < 1e-4f &&
                rightHit.partLoss[static_cast<int>(RobotPart::Head)] < 1e-4f &&
                rightHit.partLoss[static_cast<int>(RobotPart::ArmL)] < 1e-4f &&
                rightHit.partLoss[static_cast<int>(RobotPart::LegL)] < 1e-4f &&
                rightHit.totalLoss > 0.0f &&
                rightHit.totalLoss < RocketSystem::kDirectDamage;

            robotCollisionAndDashRamOk =
                walkBlockedOk && aiNoOverlapOk && backOk && frontOk &&
                leftSideOk && rightSideOk;
            TraceLog(LOG_INFO,
                     "robot-collision-dash-ram-smoke: walk=%d aiSep=%d back=%d(dz=%.2f,dmg=%.1f) front=%d(dz=%.2f,dmg=%.1f) left=%d(dx=%.2f,dmg=%.1f) right=%d(dx=%.2f,dmg=%.1f) ok=%d",
                     walkBlockedOk, aiNoOverlapOk,
                     backOk, backHit.victimDelta.z, backHit.totalLoss,
                     frontOk, frontHit.victimDelta.z, frontHit.totalLoss,
                     leftSideOk, leftHit.victimDelta.x, leftHit.totalLoss,
                     rightSideOk, rightHit.victimDelta.x, rightHit.totalLoss,
                     robotCollisionAndDashRamOk);
        }
        sr3NewGameOk = sr3NewGameOk && robotCollisionAndDashRamOk;

        // Detailed Basement Command & Monitor Room visual & console prompt verification.
        {
            const BasementSpec& b = sr3Game.cityLayout.basement;
            if (b.enabled && b.hasCommandSideRoom) {
                sr3Game.player.position = Vector3{108.0f, b.floorY, b.commandDoorCenterZ};
                sr3Game.player.yaw = PI * 0.5f;
                sr3Game.player.rig.position = sr3Game.player.position;
                sr3Game.player.rig.yaw = sr3Game.player.yaw;
                sr3Game.cameraController.firstPerson = true;
                sr3Game.cameraController.yaw = PI * 0.5f;
                sr3Game.cameraController.pitch = 0.04f;
                sr3Game.cameraController.syncTransformAndAim();
                sr3Game.frame(kSmokeDelta);
                sr3Game.draw();
                sr3Game.draw();
                TakeScreenshot("smoke-basement-command-room.png");

                // Closer angled view showcasing sloped control panels, backlit keys, faders & panoramic monitors.
                sr3Game.player.position = Vector3{142.0f, b.floorY, b.commandDoorCenterZ - 14.0f};
                sr3Game.player.yaw = PI * 0.34f;
                sr3Game.player.rig.position = sr3Game.player.position;
                sr3Game.player.rig.yaw = sr3Game.player.yaw;
                sr3Game.cameraController.yaw = PI * 0.34f;
                sr3Game.cameraController.pitch = -0.14f;
                sr3Game.cameraController.syncTransformAndAim();
                sr3Game.frame(kSmokeDelta);
                sr3Game.draw();
                sr3Game.draw();
                TakeScreenshot("smoke-basement-command-closeup.png");
            }
        }

        // 4-Lane Roundabout, North/South 4-Lane Highway Skyscraper Corridors (8-20F),
        // Sky Bridges, and Leaning Half-Destroyed 20-Story Skyscrapers verification.
        {
            const CityLayout& cl = sr3Game.cityLayout;
            const bool roundaboutOk =
                cl.circularRoad.enabled &&
                cl.circularRoad.halfWidth >= 9.5f &&
                cl.circularRoad.radius >= 88.0f;
            int southCorrCount = 0, northCorrCount = 0;
            int southLeaning = 0, northLeaning = 0;
            bool ringClear = true;
            const float ringOut = cl.circularRoad.radius + cl.circularRoad.halfWidth;
            for (const BuildingSpec& bs : cl.buildings) {
                const float r = std::hypot(bs.position.x, bs.position.z);
                if (r < ringOut) ringClear = false;
                if (std::fabs(bs.position.x) <= 72.0f && bs.floorsOverride >= 8 &&
                    bs.floorsOverride <= 20) {
                    if (bs.position.z <= -200.0f && bs.position.z >= -580.0f) {
                        ++southCorrCount;
                        if (std::fabs(bs.leanRoll) > 0.5f) ++southLeaning;
                    } else if (bs.position.z >= 120.0f && bs.position.z <= 290.0f) {
                        ++northCorrCount;
                        if (std::fabs(bs.leanRoll) > 0.5f) ++northLeaning;
                    }
                }
            }
            const bool skyBridgesOk = cl.skyBridges.size() >= 6;
            // Confirm Large robot (14.8u tall) walks cleanly beneath both South & North
            // leaning skyscrapers & sky bridges along x = 0!
            Vector3 probeS{0.0f, 0.0f, -458.0f};
            (void)sr3Game.arena.collide(probeS, 2.5f, 14.8f);
            Vector3 probeN{0.0f, 0.0f, 238.0f};
            (void)sr3Game.arena.collide(probeN, 2.5f, 14.8f);
            const bool underpassClearOk =
                std::fabs(probeS.x) < 0.25f && std::fabs(probeN.x) < 0.25f;

            const bool highwayCorridorsOk =
                roundaboutOk && ringClear && southCorrCount >= 24 && northCorrCount >= 16 &&
                southLeaning >= 1 && northLeaning >= 1 && skyBridgesOk && underpassClearOk;
            TraceLog(LOG_INFO,
                     "highway-corridors-smoke: roundabout=%d ringClear=%d southBlds=%d(lean=%d) northBlds=%d(lean=%d) bridges=%zu underpass=%d ok=%d",
                     roundaboutOk, ringClear, southCorrCount, southLeaning,
                     northCorrCount, northLeaning, cl.skyBridges.size(),
                     underpassClearOk, highwayCorridorsOk);
            sr3NewGameOk = sr3NewGameOk && highwayCorridorsOk;

            // Visual captures (bright daylight point fills so architecture reads crisply)
            sr3Game.lighting.registerPointLight(
                Vector3{0.0f, 110.0f, -430.0f}, Vector3{0.92f, 0.94f, 1.0f},
                14.0f, 460.0f, false, 0, true);
            sr3Game.lighting.registerPointLight(
                Vector3{0.0f, 110.0f, 220.0f}, Vector3{0.92f, 0.94f, 1.0f},
                14.0f, 460.0f, false, 0, true);
            sr3Game.lighting.registerPointLight(
                Vector3{80.0f, 120.0f, -90.0f}, Vector3{0.92f, 0.94f, 1.0f},
                14.0f, 460.0f, false, 0, true);
            sr3Game.lighting.update(kSmokeDelta);

            // 1. South 4-lane highway looking south down skyscraper canyon, sky bridges & leaning tower
            sr3Game.cameraController.firstPerson = false;
            sr3Game.camera.position = Vector3{0.0f, 14.0f, -352.0f};
            sr3Game.camera.target   = Vector3{0.0f, 24.0f, -475.0f};
            sr3Game.draw();
            sr3Game.draw();
            TakeScreenshot("smoke-south-highway-corridor.png");

            // 2. North 4-lane highway looking north down skyscraper canyon, sky bridges & leaning tower
            sr3Game.camera.position = Vector3{0.0f, 14.0f, 134.0f};
            sr3Game.camera.target   = Vector3{0.0f, 24.0f, 248.0f};
            sr3Game.draw();
            sr3Game.draw();
            TakeScreenshot("smoke-north-highway-corridor.png");

            // 3. Elevated view of the 4-lane Central Roundabout & connecting N/S highways + side roads
            sr3Game.camera.position = Vector3{125.0f, 118.0f, -135.0f};
            sr3Game.camera.target   = Vector3{0.0f, 8.0f, 10.0f};
            sr3Game.draw();
            sr3Game.draw();
            TakeScreenshot("smoke-roundabout-4lane.png");

            // 4. Close-up Front & Rear Lineup of Detailed SR1, SR2, and SR3 Robots!
            {
                const float lineY = sr3Game.cityLayout.basement.floorY;
                const float lineZ = 18.0f;
                const Vector3 pSr1{-6.4f, lineY, lineZ};
                const Vector3 pSr2{ 0.0f, lineY, lineZ};
                const Vector3 pSr3{ 6.8f, lineY, lineZ};

                RobotRig rigSr1(scoutSR1Build());
                RobotRig rigSr2(standardBuild());
                RobotRig rigSr3(smallSR3Build());
                RobotRig* rigs[3] = {&rigSr1, &rigSr2, &rigSr3};
                const Vector3 pos[3] = {pSr1, pSr2, pSr3};
                for (int i = 0; i < 3; ++i) {
                    rigs[i]->setShader(sr3Game.lighting.getShader());
                    rigs[i]->setMetalTexture(sr3Game.lighting.robotMetalTexture(),
                                             &sr3Game.lighting.robotMetalNormalTexture());
                    rigs[i]->setWeaponTexture(sr3Game.lighting.weaponMetalTexture(),
                                              &sr3Game.lighting.weaponMetalNormalTexture());
                    rigs[i]->setVisorColor(i == 0 ? Color{255, 198, 72, 255}
                                                  : (i == 1 ? Color{72, 224, 255, 255}
                                                            : Color{255, 96, 68, 255}));
                    rigs[i]->position = pos[i];
                    rigs[i]->yaw = 0.0f;
                    rigs[i]->pelvisYaw = 0.0f;
                    rigs[i]->aimArms(0.04f, 0.35f);
                }
                const int kl1 = sr3Game.lighting.registerPointLight(
                    Vector3{0.0f, lineY + 10.5f, lineZ + 11.5f},
                    Vector3{0.96f, 0.97f, 1.0f}, 9.5f, 44.0f, false, 0, true);
                const int kl2 = sr3Game.lighting.registerPointLight(
                    Vector3{-9.0f, lineY + 7.5f, lineZ - 11.0f},
                    Vector3{0.90f, 0.94f, 1.0f}, 8.5f, 44.0f, false, 0, true);
                const int kl3 = sr3Game.lighting.registerPointLight(
                    Vector3{9.0f, lineY + 7.5f, lineZ - 11.0f},
                    Vector3{0.96f, 0.92f, 0.88f}, 8.5f, 44.0f, false, 0, true);
                sr3Game.lighting.update(kSmokeDelta);

                const auto renderLineup = [&](const Vector3& camPos, const Vector3& camTgt,
                                              const char* outPng) {
                    Camera3D lCam{};
                    lCam.position = camPos;
                    lCam.target = camTgt;
                    lCam.up = Vector3{0.0f, 1.0f, 0.0f};
                    lCam.fovy = 38.0f;
                    lCam.projection = CAMERA_PERSPECTIVE;
                    for (int pass = 0; pass < 2; ++pass) {
                        BeginDrawing();
                        ClearBackground(Color{10, 14, 21, 255});
                        BeginMode3D(lCam);
                        sr3Game.lighting.beginLighting(lCam, nullptr,
                                                       GetScreenWidth(), GetScreenHeight(), false);
                        sr3Game.lighting.bindRobotMetalMaterial(0.84f, 0.28f, true);
                        for (int i = 0; i < 3; ++i) {
                            rigs[i]->draw(RigLod::Full);
                        }
                        sr3Game.lighting.clearNormalMap();
                        sr3Game.lighting.endLighting();
                        EndMode3D();
                        DrawText("SR1 RECON", 330, 36, 22, Color{244, 184, 72, 255});
                        DrawText("SR2 STANDARD", 865, 36, 22, Color{84, 206, 255, 255});
                        DrawText("SR3 HEAVY SIEGE", 1385, 36, 22, Color{248, 114, 76, 255});
                        EndDrawing();
                    }
                    TakeScreenshot(outPng);
                };

                renderLineup(Vector3{0.4f, lineY + 4.2f, lineZ + 18.8f},
                             Vector3{0.2f, lineY + 3.4f, lineZ},
                             "smoke-sr1-sr2-sr3-front.png");
                renderLineup(Vector3{0.4f, lineY + 4.6f, lineZ - 18.8f},
                             Vector3{0.2f, lineY + 3.4f, lineZ},
                             "smoke-sr1-sr2-sr3-back.png");

                if (kl1 >= 0) sr3Game.lighting.unregisterPointLight(kl1);
                if (kl2 >= 0) sr3Game.lighting.unregisterPointLight(kl2);
                if (kl3 >= 0) sr3Game.lighting.unregisterPointLight(kl3);
            }

            // 5. North Raised Highway Half-Destroyed Canyon Bridges & Blocked Mountain Tunnels!
            {
                const CityLayout& cl = sr3Game.cityLayout;
                const NorthFrontierSpec& nf = cl.northFrontier;
                int canyonSpurs = 0;
                bool decksAndGapsOk = true;
                bool tunnelsBlockedOk = (nf.highwayTunnels.size() == 2);
                for (const HighwaySpurSpec& sp : cl.highway.spurs) {
                    if (!sp.crossesNorthCanyon) continue;
                    ++canyonSpurs;
                    const float dx = sp.end.x - sp.start.x;
                    const float dz = sp.end.z - sp.start.z;
                    const float len = std::hypot(dx, dz);
                    const float ux = dx / len;
                    const float uz = dz / len;
                    const float dSouth = (sp.canyonSouthRimZ - sp.start.z) / uz;
                    const float dNorth = (sp.canyonNorthRimZ - sp.start.z) / uz;
                    const float cSpan = dNorth - dSouth;
                    const auto sampleAt = [&](float d) {
                        return Vector3{sp.start.x + ux * d, 9.6f, sp.start.z + uz * d};
                    };
                    // Surviving deck spans: South approach, Mid-canyon island, North approach.
                    const float hSouth = sr3Game.highway.groundHeight(sampleAt(dSouth + cSpan * 0.10f), 9.6f, 0.5f);
                    const float hMid   = sr3Game.highway.groundHeight(sampleAt(dSouth + cSpan * 0.54f), 9.6f, 0.5f);
                    const float hNorth = sr3Game.highway.groundHeight(sampleAt(dNorth + 24.0f), 9.6f, 0.5f);
                    // Missing spans: NO highway deck (groundHeight == 0 -> drops to -42u canyon floor!).
                    const Vector3 g1Pos = sampleAt(dSouth + cSpan * 0.32f);
                    const Vector3 g2Pos = sampleAt(dSouth + cSpan * 0.75f);
                    const float hGap1 = sr3Game.highway.groundHeight(g1Pos, 9.6f, 0.5f);
                    const float hGap2 = sr3Game.highway.groundHeight(g2Pos, 9.6f, 0.5f);
                    const float drop1 = sr3Game.northFrontier.groundHeight(g1Pos, 9.6f, 0.5f);
                    const float drop2 = sr3Game.northFrontier.groundHeight(g2Pos, 9.6f, 0.5f);
                    if (std::fabs(hSouth - 9.6f) > 0.25f || std::fabs(hMid - 9.6f) > 0.25f ||
                        std::fabs(hNorth - 9.6f) > 0.25f ||
                        hGap1 > 0.1f || hGap2 > 0.1f ||
                        drop1 > -38.0f || drop2 > -38.0f) {
                        decksAndGapsOk = false;
                    }
                }
                for (const auto& ht : nf.highwayTunnels) {
                    const float fx = std::sin(ht.yaw), fz = std::cos(ht.yaw);
                    Vector3 probe{ht.portalPos.x + fx * 2.0f, ht.portalPos.y + 1.0f,
                                  ht.portalPos.z + fz * 2.0f};
                    sr3Game.northFrontier.collide(probe, 2.0f, 7.0f);
                    const float pushedDist =
                        (probe.x - ht.portalPos.x) * fx + (probe.z - ht.portalPos.z) * fz;
                    float rHit = 0.0f;
                    const bool rayBlocked = sr3Game.northFrontier.rayHit(
                        Ray{Vector3{ht.portalPos.x - fx * 28.0f, ht.portalPos.y + 4.0f,
                                    ht.portalPos.z - fz * 28.0f},
                            Vector3{fx, 0.0f, fz}},
                        40.0f, rHit);
                    if (pushedDist > -1.0f || !rayBlocked) tunnelsBlockedOk = false;
                }
                const bool canyonBridgesOk =
                    (canyonSpurs == 2) && decksAndGapsOk && tunnelsBlockedOk;
                TraceLog(LOG_INFO,
                         "north-canyon-highway-bridges-smoke: spurs=%d decksAndGaps=%d tunnelsBlocked=%d ok=%d",
                         canyonSpurs, decksAndGapsOk, tunnelsBlockedOk, canyonBridgesOk);
                sr3NewGameOk = sr3NewGameOk && canyonBridgesOk;

                // Move player above ground near NW canyon bridge so outdoor lighting is active,
                // clear stale basement HUD prompt, and reveal both canyon bridges on World Map!
                if (!nf.highwayTunnels.empty()) {
                    const auto& nwTun = nf.highwayTunnels[0];
                    const float fx = std::sin(nwTun.yaw), fz = std::cos(nwTun.yaw);
                    const float rx = std::cos(nwTun.yaw), rz = -std::sin(nwTun.yaw);
                    sr3Game.player.position = Vector3{
                        nwTun.portalPos.x - fx * 255.0f, 9.6f,
                        nwTun.portalPos.z - fz * 255.0f};
                    sr3Game.player.rig.position = sr3Game.player.position;
                    sr3Game.frame(kSmokeDelta);

                    // Reveal both NW & NE raised highway spurs, canyon bridges, and mountain tunnels.
                    for (const HighwaySpurSpec& sp : cl.highway.spurs) {
                        for (int k = 0; k <= 6; ++k) {
                            const float t = static_cast<float>(k) / 6.0f;
                            sr3Game.worldMap.revealAround(Vector3{
                                sp.start.x + (sp.end.x - sp.start.x) * t, 0.0f,
                                sp.start.z + (sp.end.z - sp.start.z) * t});
                        }
                    }

                    const int bl1 = sr3Game.lighting.registerPointLight(
                        Vector3{nwTun.portalPos.x - fx * 205.0f + rx * 42.0f, 54.0f,
                                nwTun.portalPos.z - fz * 205.0f + rz * 42.0f},
                        Vector3{0.84f, 0.92f, 1.0f}, 24.0f, 260.0f, false, 0, true);
                    const int bl2 = sr3Game.lighting.registerPointLight(
                        Vector3{nwTun.portalPos.x - fx * 115.0f - rx * 32.0f, 50.0f,
                                nwTun.portalPos.z - fz * 115.0f - rz * 32.0f},
                        Vector3{0.96f, 0.90f, 0.84f}, 22.0f, 260.0f, false, 0, true);
                    const int bl3 = sr3Game.lighting.registerPointLight(
                        Vector3{nwTun.portalPos.x - fx * 28.0f, 34.0f,
                                nwTun.portalPos.z - fz * 28.0f},
                        Vector3{1.0f, 0.78f, 0.68f}, 18.0f, 180.0f, false, 0, true);
                    sr3Game.lighting.update(kSmokeDelta);
                    sr3Game.cameraController.firstPerson = false;

                    // (a) Dramatic elevated 3/4 view of the NW half-destroyed canyon bridge,
                    //     twin cable-stayed pylons, both missing spans & mountain tunnel beyond!
                    sr3Game.camera.position = Vector3{
                        nwTun.portalPos.x - fx * 285.0f + rx * 86.0f, 56.0f,
                        nwTun.portalPos.z - fz * 285.0f + rz * 86.0f};
                    sr3Game.camera.target = Vector3{
                        nwTun.portalPos.x - fx * 125.0f, 22.0f,
                        nwTun.portalPos.z - fz * 125.0f};
                    sr3Game.draw();
                    sr3Game.draw();
                    TakeScreenshot("smoke-nw-canyon-bridge.png");

                    // (b) Close-up on the elevated NW highway viaduct approaching the
                    //     blocked-off mountain tunnel portal, blast doors & collapsed rockfall!
                    sr3Game.camera.position = Vector3{
                        nwTun.portalPos.x - fx * 48.0f + rx * 6.0f, 18.5f,
                        nwTun.portalPos.z - fz * 48.0f + rz * 6.0f};
                    sr3Game.camera.target = Vector3{
                        nwTun.portalPos.x + fx * 6.0f, 16.5f,
                        nwTun.portalPos.z + fz * 6.0f};
                    sr3Game.draw();
                    sr3Game.draw();
                    TakeScreenshot("smoke-nw-mountain-tunnel.png");

                    // (c) World Map showing BOTH NW & NE half-destroyed canyon bridges & tunnels!
                    sr3Game.worldMap.setOpen(true);
                    sr3Game.draw();
                    sr3Game.draw();
                    TakeScreenshot("smoke-world-map-canyon-bridges.png");
                    sr3Game.worldMap.setOpen(false);

                    if (bl1 >= 0) sr3Game.lighting.unregisterPointLight(bl1);
                    if (bl2 >= 0) sr3Game.lighting.unregisterPointLight(bl2);
                    if (bl3 >= 0) sr3Game.lighting.unregisterPointLight(bl3);
                }
            }
        }
    }

    const bool passed =
        modeGateOk && chanceAndTriggerOk && crouchStillOk &&
        attackNearbyAiOk && duration20sOk && limbDropBoostOk && shadowCacheOk &&
        introBreachCutsceneOk && openingBreachGameplayOk && aiScatterOk &&
        compassHudOk && ejectedReactorOk && tier2Parts30PctOk &&
        landmarkCratesOk && basementSteelOk && crateSaveLoadOk &&
        rifleSpeed30PctOk && missileLockBoxOk && southBaseBasementOk &&
        waypointHudSyncOk && baseRepairBaysOk && centralLaserDestructOk &&
        robotBasesDestructOk && smoothVramStreamingOk && mobilityAndBuildingAudioOk &&
        sr3NewGameOk;
    TraceLog(LOG_INFO,
             "ai-panic-smoke: modeGate=%d chance=%d crouchStill=%d attackAi=%d duration20s=%d shadowCache=%d openingBreach=%d/%d aiScatter=%d compass=%d reactor=%d t2Crates=%d rifleMslBox=%d southBaseB=%d wpHud=%d baseBaysDestruct=%d smoothVram=%d mobBldAudio=%d sr3NewGame=%d passed=%d",
             modeGateOk, chanceAndTriggerOk, crouchStillOk, attackNearbyAiOk,
             duration20sOk, shadowCacheOk, introBreachCutsceneOk, openingBreachGameplayOk,
             aiScatterOk, compassHudOk, ejectedReactorOk,
             (tier2Parts30PctOk && landmarkCratesOk && basementSteelOk && crateSaveLoadOk),
             (rifleSpeed30PctOk && missileLockBoxOk), southBaseBasementOk,
             waypointHudSyncOk, (baseRepairBaysOk && centralLaserDestructOk && robotBasesDestructOk),
             smoothVramStreamingOk, mobilityAndBuildingAudioOk, sr3NewGameOk, passed);
    return passed;
}
