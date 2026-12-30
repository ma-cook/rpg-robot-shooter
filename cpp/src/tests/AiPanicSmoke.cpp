#include "tests/SmokeTests.hpp"

#include <cmath>
#include <vector>

#include "game/GameSession.hpp"
#include "ui/IntroCutscene.hpp"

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
        for (int i = 0; i < kPoolTrials; ++i) {
            lSal.clear();
            AIRobot dummy(lDs, nullptr, RobotClass::Standard);
            dummy.setDeathCause(RobotDeathCause::TorsoExploded);  // 6 items: Arm(3), Leg(3), 4 others(2 each) -> sum=14
            lSal.spawnFromRobot(dummy, nullptr, nullptr, nullptr);
            const ItemId p = lSal.wrecks()[0].lootPartId;
            if (p == ItemId::PartArm) ++arms;
            else if (p == ItemId::PartLeg) ++legs;
            else if (p != ItemId::None) ++others;
            lDs.unregister(dummy);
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
            AIRobot dummy(lDs, nullptr, RobotClass::Standard);
            dummy.setDeathCause(RobotDeathCause::TorsoExploded);
            lSal.spawnFromRobot(dummy, nullptr, nullptr, nullptr);
            const ItemId p = lSal.wrecks()[0].lootPartId;
            if (p == ItemId::PartArm) ++defArms;
            else if (p == ItemId::PartLeg) ++defLegs;
            else if (p != ItemId::None) ++defOthers;
            lDs.unregister(dummy);
        }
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

        // In-game opening power surge & basement door breach.
        Game breachGame(MatchConfig::survival(kMaxSurvivalAiRobots, StarterMech::SR2));
        breachGame.smokeMode = true;
        breachGame.beginOpeningBreachSequence();
        const Vector3 startPos = breachGame.player.position;
        const bool startsLocked = breachGame.openingPowerSurgeActive() &&
                                  !breachGame.arena.basementDoorsDestroyed();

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

        // Finish power surge (t = 6.5s) and run 2.5s more: player regains movement,
        // shield invulnerability (~30s) blocks weapon fire with 0 shield/HP loss,
        // and BOTH SR2 breachers detect the player and begin attacking!
        for (int f = 0; f < 160; ++f) {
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

        bool detectedAndAttacking = false;
        if (breachers[0] != nullptr && breachers[1] != nullptr) {
            const auto& d0 = breachers[0]->debugInfo();
            const auto& d1 = breachers[1]->debugInfo();
            detectedAndAttacking =
                d0.hasTarget && d1.hasTarget &&
                d0.state != AiState::Search && d1.state != AiState::Search;
        }
        breachGame.input.setMoveState(false, false, false, false);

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
            detectedAndAttacking && missileHalfSecOk;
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

    const bool passed =
        modeGateOk && chanceAndTriggerOk && crouchStillOk &&
        attackNearbyAiOk && duration20sOk && limbDropBoostOk && shadowCacheOk &&
        introBreachCutsceneOk && openingBreachGameplayOk && aiScatterOk;
    TraceLog(LOG_INFO,
             "ai-panic-smoke: modeGate=%d chance=%d crouchStill=%d attackAi=%d duration20s=%d shadowCache=%d openingBreach=%d/%d aiScatter=%d passed=%d",
             modeGateOk, chanceAndTriggerOk, crouchStillOk, attackNearbyAiOk,
             duration20sOk, shadowCacheOk, introBreachCutsceneOk, openingBreachGameplayOk,
             aiScatterOk, passed);
    return passed;
}
